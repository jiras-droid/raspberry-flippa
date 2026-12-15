/* server.c - control socket (always on) and optional tiny HTTP endpoint.
 * Both are served from the main poll loop, one short request per
 * connection, and both feed the same cmd_exec() so the HTTP API mirrors
 * exactly what the buttons and viperactl can do.
 *
 * The one long-lived connection is GET /api/events (Server-Sent Events):
 * the phone keeps it open and receives module data (VP_PUBLISH) and
 * "state changed" hints. Those sockets are non-blocking with a bounded
 * output buffer; a phone that falls too far behind is dropped and simply
 * reconnects (EventSource does that by itself). */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "core.h"
#include "b64.h"
#include "log.h"
#include "modmgr.h"
#include "server.h"

static int g_ctl = -1, g_http = -1;
static void http_reply(int c, int code, const char *type, const char *body, size_t len);

/* ---- SSE clients (GET /api/events) ------------------------------------ */
#define SSE_MAX      8
#define SSE_OUT_MAX  (512 * 1024)     /* per-client backlog before we drop it */
typedef struct { int fd; char *out; size_t len, cap; } sse_t;
static sse_t g_sse[SSE_MAX];
static double g_sse_last_ka;

static void sse_close(sse_t *c)
{
    if (c->fd >= 0) close(c->fd);
    free(c->out);
    memset(c, 0, sizeof *c);
    c->fd = -1;
}

static void sse_flush(sse_t *c)
{
    while (c->fd >= 0 && c->len) {
        ssize_t w = send(c->fd, c->out, c->len, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (w < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
            sse_close(c);
            return;
        }
        memmove(c->out, c->out + w, c->len - (size_t)w);
        c->len -= (size_t)w;
    }
}

static void sse_queue(sse_t *c, const char *a, size_t al, const char *b, size_t bl, const char *z, size_t zl)
{
    size_t need = c->len + al + bl + zl;
    if (need > SSE_OUT_MAX) { LOGW("event client too slow, dropped"); sse_close(c); return; }
    if (need > c->cap) {
        size_t nc = c->cap ? c->cap : 8192;
        while (nc < need) nc *= 2;
        char *n = realloc(c->out, nc);
        if (!n) { sse_close(c); return; }
        c->out = n; c->cap = nc;
    }
    memcpy(c->out + c->len, a, al); c->len += al;
    memcpy(c->out + c->len, b, bl); c->len += bl;
    memcpy(c->out + c->len, z, zl); c->len += zl;
    sse_flush(c);
}

static int sse_count(void)
{
    int n = 0;
    for (int i = 0; i < SSE_MAX; i++) n += g_sse[i].fd > 0;
    return n;
}

static void sse_broadcast(const char *head, const char *body, size_t bl, const char *tail)
{
    size_t hl = strlen(head), tl = strlen(tail);
    for (int i = 0; i < SSE_MAX; i++)
        if (g_sse[i].fd > 0) sse_queue(&g_sse[i], head, hl, body, bl, tail, tl);
}

/* modmgr hook: a module called VP_PUBLISH. b64 is already safe for JSON. */
static void on_publish(const char *module, const char *ch, const char *b64)
{
    if (!sse_count()) return;
    char head[200];
    snprintf(head, sizeof head, "event: data\ndata: {\"m\":\"%s\",\"ch\":\"%s\",\"t\":%.3f,\"b64\":\"",
             module, ch, now_s());
    sse_broadcast(head, b64, strlen(b64), "\"}\n\n");
}

void server_tick(void)
{
    if (mm_take_changed_ev()) sse_broadcast("event: state\ndata: {}\n\n", "", 0, "");
    double t = now_s();
    if (t - g_sse_last_ka > 15) { sse_broadcast(": ka\n\n", "", 0, ""); g_sse_last_ka = t; }
}

static void set_timeout(int fd)
{
    struct timeval tv = { 0, 300 * 1000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static void write_all(int fd, const char *b, size_t n)
{
    while (n) {
        ssize_t w = write(fd, b, n);
        if (w <= 0) return;
        b += w; n -= (size_t)w;
    }
}

int server_init(void)
{
    for (int i = 0; i < SSE_MAX; i++) g_sse[i].fd = -1;
    mm_set_publish_hook(on_publish);
    /* control socket */
    char dir[300];
    snprintf(dir, sizeof dir, "%s", g_cfg.ctl_sock);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir_p(dir); }
    unlink(g_cfg.ctl_sock);
    g_ctl = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_un su = { .sun_family = AF_UNIX };
    snprintf(su.sun_path, sizeof su.sun_path, "%s", g_cfg.ctl_sock);
    if (g_ctl < 0 || bind(g_ctl, (struct sockaddr *)&su, sizeof su) != 0 || listen(g_ctl, 4) != 0) {
        LOGE("ctl socket %s: %s", g_cfg.ctl_sock, strerror(errno));
        if (g_ctl >= 0) close(g_ctl);
        g_ctl = -1;
    } else {
        chmod(g_cfg.ctl_sock, 0660);
        LOGI("control socket %s", g_cfg.ctl_sock);
    }

    if (!g_cfg.http_enabled) return 0;
    g_http = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int one = 1;
    setsockopt(g_http, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons((uint16_t)g_cfg.http_port) };
    inet_pton(AF_INET, g_cfg.http_bind, &sa.sin_addr);
    if (g_http < 0 || bind(g_http, (struct sockaddr *)&sa, sizeof sa) != 0 || listen(g_http, 8) != 0) {
        LOGE("http %s:%d: %s", g_cfg.http_bind, g_cfg.http_port, strerror(errno));
        if (g_http >= 0) close(g_http);
        g_http = -1;
    } else {
        LOGI("http on %s:%d", g_cfg.http_bind, g_cfg.http_port);
    }
    return 0;
}

void server_shutdown(void)
{
    if (g_ctl >= 0) { close(g_ctl); unlink(g_cfg.ctl_sock); }
    if (g_http >= 0) close(g_http);
    for (int i = 0; i < SSE_MAX; i++) if (g_sse[i].fd > 0) sse_close(&g_sse[i]);
}

int server_fill_pollfds(struct pollfd *p, int max)
{
    int n = 0;
    if (g_ctl >= 0 && n < max) { p[n].fd = g_ctl; p[n].events = POLLIN; n++; }
    if (g_http >= 0 && n < max) { p[n].fd = g_http; p[n].events = POLLIN; n++; }
    for (int i = 0; i < SSE_MAX && n < max; i++)
        if (g_sse[i].fd > 0) {
            p[n].fd = g_sse[i].fd;
            p[n].events = POLLIN | (g_sse[i].len ? POLLOUT : 0);
            p[n].revents = 0;
            n++;
        }
    return n;
}

static void serve_ctl(int c)
{
    char line[256];
    ssize_t r = read(c, line, sizeof line - 1);
    if (r <= 0) return;
    line[r] = 0;
    sbuf_t o = { 0 };
    cmd_exec(line, &o);
    if (o.buf) write_all(c, o.buf, o.len);
    sb_free(&o);
}

static const char INDEX_HTML[] =
    "<!doctype html><html><head><meta name=viewport content='width=device-width'>"
    "<title>vipera</title><style>body{font-family:monospace;background:#111;color:#eee;margin:1em}"
    "button{margin:2px;padding:6px 10px}pre{background:#222;padding:8px;overflow:auto}</style></head>"
    "<body><h3>vipera</h3><div id=b></div><pre id=o></pre><pre id=s></pre><script>"
    "const T=new URLSearchParams(location.search).get('token')||'';"
    "const H={'X-Vipera-Token':T};"
    "async function g(p,m){return (await fetch(p,{method:m||'GET',headers:H})).text()}"
    "async function act(a){o.textContent=await g('/api/'+a,'POST');load()}"
    "function add(l,a){const x=document.createElement('button');x.textContent=l;x.onclick=()=>act(a);b.append(x)}"
    "function br(){b.append(document.createElement('br'))}"
    "async function load(){const t=await g('/api/list');s.textContent=await g('/api/status')+'\\n'+t;"
    "b.innerHTML='';add('rescan','rescan');add('stop all','stop');br();"
    "t.split('\\n').filter(l=>l.trim()&&l[0]!='(').forEach(l=>{const n=l.split(/\\s+/)[0];"
    "b.append(n+' ');add('start','start/'+n);add('stop','stop/'+n);br()})}"
    "load();setInterval(load,2000)</script></body></html>";

/* Serve <dir>/<name>. Only plain names: no "..", no "/". */
static int serve_file_from(int c, const char *dir, const char *name)
{
    static const struct { const char *ext, *type; } types[] = {
        {".html", "text/html; charset=utf-8"}, {".js", "text/javascript"},
        {".css", "text/css"}, {".svg", "image/svg+xml"}, {".png", "image/png"},
        {".webmanifest", "application/manifest+json"}, {".json", "application/json"},
    };
    if (strstr(name, "..") || strchr(name, '/') || !*name) return 0;
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 4 * 1024 * 1024) { fclose(f); return 0; }
    char *buf = malloc((size_t)n + 1);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); return 0; }
    fclose(f);
    const char *type = "application/octet-stream";
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
        size_t el = strlen(types[i].ext), nl = strlen(name);
        if (nl > el && !strcmp(name + nl - el, types[i].ext)) type = types[i].type;
    }
    http_reply(c, 200, type, buf, (size_t)n);
    free(buf);
    return 1;
}

static int serve_file(int c, const char *name) { return serve_file_from(c, g_cfg.http_web_dir, name); }

static void http_reply(int c, int code, const char *type, const char *body, size_t len)
{
    char hdr[256];
    int n = snprintf(hdr, sizeof hdr,
                     "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                     code, code == 200 ? "OK" : code == 401 ? "Unauthorized" :
                     code == 404 ? "Not Found" : code == 409 ? "Conflict" :
                     code == 413 ? "Too Large" : code == 503 ? "Busy" : "Bad Request", type, len);
    write_all(c, hdr, (size_t)n);
    write_all(c, body, len);
}

static int name_ok(const char *s, size_t max)
{
    size_t n = strlen(s);
    return n > 0 && n < max && strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789._-") == n && s[0] != '.';
}

/* POST /api/send/<module>/<channel>, raw body = payload */
static void api_send(int c, const char *rest, const char *body, size_t blen)
{
    char mod[64], ch[VP_CHANNEL_MAX];
    const char *sl = strchr(rest, '/');
    if (!sl || (size_t)(sl - rest) >= sizeof mod) { http_reply(c, 400, "text/plain", "bad path\n", 9); return; }
    memcpy(mod, rest, (size_t)(sl - rest));
    mod[sl - rest] = 0;
    snprintf(ch, sizeof ch, "%s", sl + 1);
    int rc = mm_send(mod, ch, body, blen);
    char msg[96];
    int code = rc == 0 ? 200 : rc == -ENOENT ? 404 : rc == -ESRCH ? 409 :
               rc == -EMSGSIZE ? 413 : rc == -EAGAIN ? 503 : 400;
    int n = snprintf(msg, sizeof msg, rc == 0 ? "OK\n" : "ERR %s\n",
                     rc == -ESRCH ? "module not running" : rc == -EAGAIN ? "module queue full" : strerror(-rc));
    http_reply(c, code, "text/plain", msg, (size_t)n);
}

static void start_events(int c)
{
    int slot = -1;
    for (int i = 0; i < SSE_MAX; i++) if (g_sse[i].fd <= 0) { slot = i; break; }
    if (slot < 0) { http_reply(c, 503, "text/plain", "too many listeners\n", 19); close(c); return; }
    static const char hdr[] = "HTTP/1.0 200 OK\r\nContent-Type: text/event-stream\r\n"
                              "Cache-Control: no-store\r\nConnection: keep-alive\r\n\r\n"
                              "retry: 2000\nevent: hello\ndata: {}\n\n";
    write_all(c, hdr, sizeof hdr - 1);
    fcntl(c, F_SETFL, fcntl(c, F_GETFL) | O_NONBLOCK);
    g_sse[slot].fd = c;
    LOGI("event listener connected (%d)", sse_count());
}

/* Read headers (+ body up to Content-Length). Returns header length or -1. */
static long read_request(int c, char *req, size_t cap, size_t *got)
{
    size_t n = 0;
    char *end = NULL;
    while (n < cap - 1) {
        ssize_t r = read(c, req + n, cap - 1 - n);
        if (r <= 0) break;
        n += (size_t)r;
        req[n] = 0;
        if ((end = strstr(req, "\r\n\r\n"))) break;
        if (n > 4096) break;                         /* headers too big */
    }
    *got = n;
    if (!end) return -1;
    long hl = (end - req) + 4;
    const char *cl = strcasestr(req, "\nContent-Length:");
    size_t want = cl ? strtoul(cl + 16, NULL, 10) : 0;
    if (want > cap - 1 - (size_t)hl) return -2;
    struct timeval tv = { 3, 0 };                    /* bodies get a bit longer */
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    while (n < (size_t)hl + want) {
        ssize_t r = read(c, req + n, (size_t)hl + want - n);
        if (r <= 0) return -1;
        n += (size_t)r;
    }
    *got = n;
    return hl;
}

/*
 * GET  /                    phone app (or a tiny built-in page)
 * GET  /m/<module>/<file>   a module's phone-side code (<module dir>/web/)
 * GET  /api/list | /api/status | /api/status/<name> | /api/logs/<name> | /api/version
 * GET  /api/state.json      everything the phone app shows
 * GET  /api/events          Server-Sent Events: module data + state hints
 * POST /api/start/<name> | /api/stop[/<name>] | /api/rescan | /api/key/<key>
 *      /api/enable/<name> | /api/disable/<name>
 * POST /api/send/<module>/<channel>   body = bytes for the module's VP_RECV
 * Token: header X-Vipera-Token, or ?token= (EventSource can't set headers).
 * Returns 1 if the socket was handed over (SSE) and must not be closed.
 */
static int serve_http(int c)
{
    static char req[VP_PUBLISH_MAX + 8192];
    size_t got = 0;
    long hl = read_request(c, req, sizeof req, &got);
    if (hl == -2) { http_reply(c, 413, "text/plain", "too large\n", 10); return 0; }
    if (hl < 0) { http_reply(c, 400, "text/plain", "bad\n", 4); return 0; }
    char method[8], path[256];
    if (sscanf(req, "%7s %255s", method, path) != 2) { http_reply(c, 400, "text/plain", "bad\n", 4); return 0; }
    const char *body = req + hl;
    size_t blen = got - (size_t)hl;

    char qtok[160] = "";
    char *q = strchr(path, '?');
    if (q) {
        *q++ = 0;
        const char *t = strstr(q, "token=");
        if (t && (t == q || t[-1] == '&')) sscanf(t + 6, "%159[^&]", qtok);
    }
    if (g_cfg.http_token[0] && !strncmp(path, "/api/", 5) && strcmp(path, "/api/ping") != 0) {
        const char *h = strcasestr(req, "\nX-Vipera-Token:");
        char tok[160] = "";
        if (h && h < req + hl) sscanf(h + 16, " %159s", tok);
        if (strcmp(tok, g_cfg.http_token) != 0 && strcmp(qtok, g_cfg.http_token) != 0) {
            http_reply(c, 401, "text/plain", "token\n", 6);
            return 0;
        }
    }
    if (!strcmp(path, "/")) {
        /* phone app if installed, else the minimal built-in page */
        if (!serve_file(c, "index.html"))
            http_reply(c, 200, "text/html", INDEX_HTML, sizeof INDEX_HTML - 1);
        return 0;
    }
    if (!strncmp(path, "/m/", 3)) {
        char mod[64], file[128], dir[512];
        if (sscanf(path + 3, "%63[^/]/%127s", mod, file) == 2 && name_ok(mod, sizeof mod) &&
            name_ok(file, sizeof file) && mm_find(mod)) {
            snprintf(dir, sizeof dir, "%s/web", mm_find(mod)->dir);
            if (serve_file_from(c, dir, file)) return 0;
        }
        http_reply(c, 404, "text/plain", "not found\n", 10);
        return 0;
    }
    if (strncmp(path, "/api/", 5) != 0) {
        if (!serve_file(c, path + 1)) http_reply(c, 404, "text/plain", "not found\n", 10);
        return 0;
    }
    int is_get = !strcmp(method, "GET");
    if (!strcmp(path, "/api/events") && is_get) { start_events(c); return 1; }
    if (!strncmp(path, "/api/send/", 10)) {
        if (is_get) { http_reply(c, 400, "text/plain", "use POST\n", 9); return 0; }
        api_send(c, path + 10, body, blen);
        return 0;
    }

    /* /api/a/b -> "a b" */
    char cmd[256];
    snprintf(cmd, sizeof cmd, "%s", path + 5);
    for (char *p = cmd; *p; p++) if (*p == '/') *p = ' ';
    if (!strcmp(cmd, "ping")) { http_reply(c, 200, "application/json", "{\"ok\":true}\n", 12); return 0; }
    int read_only = !strncmp(cmd, "state.json", 10) || !strncmp(cmd, "list", 4) || !strncmp(cmd, "status", 6) ||
                    !strncmp(cmd, "logs", 4) || !strncmp(cmd, "version", 7) ||
                    !strncmp(cmd, "help", 4);
    if (is_get && !read_only) { http_reply(c, 400, "text/plain", "use POST\n", 9); return 0; }
    sbuf_t o = { 0 };
    int rc = cmd_exec(cmd, &o);
    const char *type = !strncmp(cmd, "state.json", 10) ? "application/json" : "text/plain; charset=utf-8";
    http_reply(c, rc == 0 ? 200 : 400, type, o.buf ? o.buf : "", o.len);
    sb_free(&o);
    return 0;
}

int server_handle_fd(int fd)
{
    for (int i = 0; i < SSE_MAX; i++) {
        if (g_sse[i].fd <= 0 || g_sse[i].fd != fd) continue;
        char tmp[256];
        ssize_t r = recv(fd, tmp, sizeof tmp, MSG_DONTWAIT);
        if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
            sse_close(&g_sse[i]);                 /* phone went away */
            LOGI("event listener left (%d)", sse_count());
        } else {
            sse_flush(&g_sse[i]);
        }
        return 1;
    }
    if (fd != g_ctl && fd != g_http) return 0;
    int c = accept4(fd, NULL, NULL, SOCK_CLOEXEC);
    if (c < 0) return 1;
    set_timeout(c);
    int keep = 0;
    if (fd == g_ctl) serve_ctl(c); else keep = serve_http(c);
    if (!keep) close(c);
    return 1;
}
