/* server.c - control socket (always on) and optional tiny HTTP endpoint.
 * Both are served from the main poll loop, one short request per
 * connection, and both feed the same cmd_exec() so the HTTP API mirrors
 * exactly what the buttons and flippactl can do. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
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
#include "log.h"
#include "server.h"

static int g_ctl = -1, g_http = -1;
static void http_reply(int c, int code, const char *type, const char *body, size_t len);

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
}

int server_fill_pollfds(struct pollfd *p, int max)
{
    int n = 0;
    if (g_ctl >= 0 && n < max) { p[n].fd = g_ctl; p[n].events = POLLIN; n++; }
    if (g_http >= 0 && n < max) { p[n].fd = g_http; p[n].events = POLLIN; n++; }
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
    "<title>flippa</title><style>body{font-family:monospace;background:#111;color:#eee;margin:1em}"
    "button{margin:2px;padding:6px 10px}pre{background:#222;padding:8px;overflow:auto}</style></head>"
    "<body><h3>flippa</h3><div id=b></div><pre id=o></pre><pre id=s></pre><script>"
    "const T=new URLSearchParams(location.search).get('token')||'';"
    "const H={'X-Flippa-Token':T};"
    "async function g(p,m){return (await fetch(p,{method:m||'GET',headers:H})).text()}"
    "async function act(a){o.textContent=await g('/api/'+a,'POST');load()}"
    "function add(l,a){const x=document.createElement('button');x.textContent=l;x.onclick=()=>act(a);b.append(x)}"
    "function br(){b.append(document.createElement('br'))}"
    "async function load(){const t=await g('/api/list');s.textContent=await g('/api/status')+'\\n'+t;"
    "b.innerHTML='';add('rescan','rescan');add('stop all','stop');br();"
    "t.split('\\n').filter(l=>l.trim()&&l[0]!='(').forEach(l=>{const n=l.split(/\\s+/)[0];"
    "b.append(n+' ');add('start','start/'+n);add('stop','stop/'+n);br()})}"
    "load();setInterval(load,2000)</script></body></html>";

/* Serve a file from http.web_dir (phone app). Only plain names, no "..". */
static int serve_file(int c, const char *name)
{
    static const struct { const char *ext, *type; } types[] = {
        {".html", "text/html; charset=utf-8"}, {".js", "text/javascript"},
        {".css", "text/css"}, {".svg", "image/svg+xml"}, {".png", "image/png"},
        {".webmanifest", "application/manifest+json"}, {".json", "application/json"},
    };
    if (strstr(name, "..") || strchr(name, '/') || !*name) return 0;
    char path[512];
    snprintf(path, sizeof path, "%s/%s", g_cfg.http_web_dir, name);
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

static void http_reply(int c, int code, const char *type, const char *body, size_t len)
{
    char hdr[256];
    int n = snprintf(hdr, sizeof hdr,
                     "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                     code, code == 200 ? "OK" : code == 401 ? "Unauthorized" :
                     code == 404 ? "Not Found" : "Bad Request", type, len);
    (void)0;
    write_all(c, hdr, (size_t)n);
    write_all(c, body, len);
}

/*
 * GET  /                    tiny HTML control page
 * GET  /api/list | /api/status | /api/status/<name> | /api/logs/<name> | /api/version
 * POST /api/start/<name> | /api/stop[/<name>] | /api/rescan | /api/key/<key>
 *      /api/enable/<name> | /api/disable/<name>
 */
static void serve_http(int c)
{
    char req[2048];
    ssize_t r = read(c, req, sizeof req - 1);
    if (r <= 0) return;
    req[r] = 0;
    char method[8], path[256];
    if (sscanf(req, "%7s %255s", method, path) != 2) { http_reply(c, 400, "text/plain", "bad\n", 4); return; }

    if (g_cfg.http_token[0] && !strncmp(path, "/api/", 5) && strncmp(path, "/api/ping", 9) != 0) {
        const char *h = strcasestr(req, "\nX-Flippa-Token:");
        char tok[160] = "";
        if (h) sscanf(h + 16, " %159s", tok);
        if (strcmp(tok, g_cfg.http_token) != 0) { http_reply(c, 401, "text/plain", "token\n", 6); return; }
    }
    char *q = strchr(path, '?');
    if (q) *q = 0;                               /* ignore query strings */
    if (!strcmp(path, "/")) {
        /* phone app if installed, else the minimal built-in page */
        if (!serve_file(c, "index.html"))
            http_reply(c, 200, "text/html", INDEX_HTML, sizeof INDEX_HTML - 1);
        return;
    }
    if (strncmp(path, "/api/", 5) != 0) {
        if (!serve_file(c, path + 1)) http_reply(c, 404, "text/plain", "not found\n", 10);
        return;
    }

    /* /api/a/b -> "a b" */
    char cmd[256];
    snprintf(cmd, sizeof cmd, "%s", path + 5);
    for (char *p = cmd; *p; p++) if (*p == '/') *p = ' ';
    int is_get = !strcmp(method, "GET");
    if (!strcmp(cmd, "ping")) { http_reply(c, 200, "application/json", "{\"ok\":true}\n", 12); return; }
    int read_only = !strncmp(cmd, "state.json", 10) || !strncmp(cmd, "list", 4) || !strncmp(cmd, "status", 6) ||
                    !strncmp(cmd, "logs", 4) || !strncmp(cmd, "version", 7) ||
                    !strncmp(cmd, "help", 4);
    if (is_get && !read_only) { http_reply(c, 400, "text/plain", "use POST\n", 9); return; }
    sbuf_t o = { 0 };
    int rc = cmd_exec(cmd, &o);
    const char *type = !strncmp(cmd, "state.json", 10) ? "application/json" : "text/plain; charset=utf-8";
    http_reply(c, rc == 0 ? 200 : 400, type, o.buf ? o.buf : "", o.len);
    sb_free(&o);
}

int server_handle_fd(int fd)
{
    if (fd != g_ctl && fd != g_http) return 0;
    int c = accept4(fd, NULL, NULL, SOCK_CLOEXEC);
    if (c < 0) return 1;
    set_timeout(c);
    if (fd == g_ctl) serve_ctl(c); else serve_http(c);
    close(c);
    return 1;
}
