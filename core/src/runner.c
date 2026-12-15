/* vipera-runner - executes ONE module in an isolated process.
 *
 * The core forks + execs this binary for every module start. It dlopen()s
 * module.so, checks the ABI, calls init -> run (worker thread) -> cleanup,
 * and reports over the status pipe (see ipc.h). If the module segfaults or
 * hangs, only this process dies; the core's watchdog handles the rest.
 *
 *   usage: vipera-runner <path/to/module.so>
 *   env:   VIPERA_STATUS_FD, VIPERA_INPUT_FD, VIPERA_MODULE_NAME, VIPERA_CAPS,
 *          VIPERA_DATA_DIR
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "vipera/module.h"
#include "hal/hal_internal.h"
#include "conf.h"
#include "ipc.h"
#include "b64.h"

static int g_fd = 2;
static atomic_int g_stop, g_done;
static int g_run_rc;
static const vp_module_desc_t *g_desc;
static void *g_ctx;
static char g_name[64], g_data[256];
static char g_paths[4][384];
static conf_t *g_modconf;
static pthread_mutex_t g_conf_lock = PTHREAD_MUTEX_INITIALIZER;

static pthread_mutex_t g_wlock = PTHREAD_MUTEX_INITIALIZER;

/* write a whole buffer; lines may be larger than PIPE_BUF, so keep writing */
static void write_all(const char *p, size_t n)
{
    while (n) {
        ssize_t w = write(g_fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return; }
        p += w; n -= (size_t)w;
    }
}

static void emit(const char *fmt, ...)
{
    char buf[VP_IPC_LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
    for (int i = 0; i < n; i++) if (buf[i] == '\n' || buf[i] == '\r') buf[i] = ' ';
    buf[n++] = '\n';
    pthread_mutex_lock(&g_wlock);
    write_all(buf, (size_t)n);
    pthread_mutex_unlock(&g_wlock);
}

/* ---- data channel ------------------------------------------------------ */
static int channel_ok(const char *ch)
{
    size_t n = ch ? strlen(ch) : 0;
    if (n == 0 || n >= VP_CHANNEL_MAX) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = ch[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

static int h_publish(const char *ch, const void *data, size_t len)
{
    if (!channel_ok(ch) || (!data && len)) return VP_ERR_INVAL;
    if (len > VP_PUBLISH_MAX) return -EMSGSIZE;
    size_t cap = 4 + VP_CHANNEL_MAX + b64_enc_len(len) + 3;
    char *line = malloc(cap);
    if (!line) return VP_ERR_NOMEM;
    int h = snprintf(line, cap, "PUB %s ", ch);
    size_t e = b64_encode(data, len, line + h);
    line[h + e] = '\n';
    pthread_mutex_lock(&g_wlock);
    write_all(line, (size_t)h + e + 1);
    pthread_mutex_unlock(&g_wlock);
    free(line);
    return VP_OK;
}

#define INQ_MAX 64
typedef struct { char ch[VP_CHANNEL_MAX]; unsigned char *data; size_t len; } inmsg_t;
static inmsg_t g_inq[INQ_MAX];
static int g_inq_head, g_inq_n;
static pthread_mutex_t g_inq_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_inq_cond;
static int g_in_fd = -1;

static void inq_push(const char *ch, unsigned char *data, size_t len)
{
    pthread_mutex_lock(&g_inq_lock);
    if (g_inq_n == INQ_MAX) {                       /* full: drop the oldest */
        free(g_inq[g_inq_head].data);
        g_inq_head = (g_inq_head + 1) % INQ_MAX;
        g_inq_n--;
    }
    inmsg_t *m = &g_inq[(g_inq_head + g_inq_n) % INQ_MAX];
    snprintf(m->ch, sizeof m->ch, "%s", ch);
    m->data = data;
    m->len = len;
    g_inq_n++;
    pthread_cond_signal(&g_inq_cond);
    pthread_mutex_unlock(&g_inq_lock);
}

/* reads "IN <ch> <b64>" lines from the core */
static void *input_thread(void *arg)
{
    (void)arg;
    size_t cap = VP_IPC_DATA_LINE_MAX, len = 0;
    char *buf = malloc(cap + 1);
    if (!buf) return NULL;
    for (;;) {
        ssize_t r = read(g_in_fd, buf + len, cap - len);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        len += (size_t)r;
        buf[len] = 0;
        char *s = buf, *nl;
        while ((nl = memchr(s, '\n', len - (size_t)(s - buf)))) {
            *nl = 0;
            char *ch = s + 3, *sp;
            if (!strncmp(s, "IN ", 3) && (sp = strchr(ch, ' '))) {
                *sp = 0;
                size_t bl = strlen(sp + 1);
                unsigned char *d = malloc(bl / 4 * 3 + 4);
                long n = d ? b64_decode(sp + 1, bl, d, bl / 4 * 3 + 4) : -1;
                if (n >= 0 && channel_ok(ch)) inq_push(ch, d, (size_t)n);
                else free(d);
            }
            s = nl + 1;
        }
        len -= (size_t)(s - buf);
        memmove(buf, s, len);
        if (len >= cap) len = 0;                    /* overlong line: drop */
    }
    free(buf);
    return NULL;
}

static int h_recv(char *ch, void *buf, size_t buflen, int timeout_ms)
{
    if (!ch || (!buf && buflen)) return VP_ERR_INVAL;
    pthread_mutex_lock(&g_inq_lock);
    if (g_inq_n == 0 && timeout_ms > 0) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_sec += timeout_ms / 1000;
        ts.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        while (g_inq_n == 0 && !atomic_load(&g_stop))
            if (pthread_cond_timedwait(&g_inq_cond, &g_inq_lock, &ts) == ETIMEDOUT) break;
    }
    if (g_inq_n == 0) { pthread_mutex_unlock(&g_inq_lock); return -EAGAIN; }
    inmsg_t m = g_inq[g_inq_head];
    g_inq_head = (g_inq_head + 1) % INQ_MAX;
    g_inq_n--;
    pthread_mutex_unlock(&g_inq_lock);
    snprintf(ch, VP_CHANNEL_MAX, "%s", m.ch);
    int rc;
    if (m.len > buflen) rc = -EMSGSIZE;
    else { if (m.len) memcpy(buf, m.data, m.len); rc = (int)m.len; }
    free(m.data);
    return rc;
}

/* ---- host API given to the module ------------------------------------ */
static void h_log(vp_log_level_t lvl, const char *fmt, ...)
{
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    emit("LOG %d %s", (int)lvl, msg);
}
static void h_progress(int pct, const char *msg) { emit("PROG %d %s", pct, msg ? msg : ""); }
static void h_heartbeat(void) { emit("HB"); }
static int  h_should_stop(void) { return atomic_load(&g_stop); }
static const char *h_path(vp_path_t w) { return ((unsigned)w < 4) ? g_paths[w] : ""; }
static const char *h_config_get(const char *key, const char *def)
{
    pthread_mutex_lock(&g_conf_lock);
    if (!g_modconf) {
        char p[512];
        g_modconf = conf_new();
        snprintf(p, sizeof p, "%s/config/modules/%s.conf", g_data, g_name);
        conf_load_file(g_modconf, p);
    }
    const char *v = conf_get(g_modconf, key, def);
    pthread_mutex_unlock(&g_conf_lock);
    return v;
}

static vp_host_api_t g_host = {
    .abi_major = VP_ABI_MAJOR, .abi_minor = VP_ABI_MINOR,
    .struct_size = sizeof(vp_host_api_t),
    .log = h_log, .progress = h_progress, .heartbeat = h_heartbeat,
    .should_stop = h_should_stop, .path = h_path, .config_get = h_config_get,
    .publish = h_publish, .recv = h_recv,
};

static void *run_thread(void *arg)
{
    (void)arg;
    g_run_rc = g_desc->run(g_ctx);
    atomic_store(&g_done, 1);
    return NULL;
}

/* e_machine of an ELF file, or -1 */
static int elf_machine(const char *path)
{
    unsigned char h[20];
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(h, 1, sizeof h, f);
    fclose(f);
    if (n < sizeof h || h[0] != 0x7f || h[1] != 'E' || h[2] != 'L' || h[3] != 'F') return -1;
    return h[18] | (h[19] << 8);   /* little-endian */
}

static void mkdir_p(const char *path)
{
    char tmp[384];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    mkdir(tmp, 0755);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s module.so\n", argv[0]); return VP_RUNNER_LOAD; }
    const char *e;
    if ((e = getenv(VP_ENV_STATUS_FD))) g_fd = atoi(e);
    snprintf(g_name, sizeof g_name, "%s", (e = getenv(VP_ENV_NAME)) ? e : "unknown");
    snprintf(g_data, sizeof g_data, "%s", (e = getenv(VP_ENV_DATA)) ? e : "/data");
    g_host.hal = hal_build(hal_caps_parse(getenv(VP_ENV_CAPS)));

    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&g_inq_cond, &ca);
    if ((e = getenv(VP_ENV_INPUT_FD))) g_in_fd = atoi(e);

    snprintf(g_paths[VP_PATH_MODULE_DIR], sizeof g_paths[0], "%s/modules/%s", g_data, g_name);
    snprintf(g_paths[VP_PATH_CAPTURES],   sizeof g_paths[0], "%s/captures/%s", g_data, g_name);
    snprintf(g_paths[VP_PATH_CONFIG],     sizeof g_paths[0], "%s/config/modules/%s", g_data, g_name);
    snprintf(g_paths[VP_PATH_LOGS],       sizeof g_paths[0], "%s/logs/modules", g_data);
    mkdir_p(g_paths[VP_PATH_CAPTURES]);

    /* Block stop signals in every thread; main thread waits for them. */
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGINT);
    pthread_sigmask(SIG_BLOCK, &set, NULL);

    if (g_in_fd >= 0) {
        pthread_t it;
        if (pthread_create(&it, NULL, input_thread, NULL) == 0) pthread_detach(it);
    }

    void *so = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!so) {
        int mod = elf_machine(argv[1]), self = elf_machine("/proc/self/exe");
        if (mod >= 0 && self >= 0 && mod != self)
            emit("LOG 3 module.so was built for another CPU (ELF machine %d, this device %d). "
                 "Use ./build.sh for the Pi, ./build.sh --native for PC testing", mod, self);
        else
            emit("LOG 3 dlopen failed: %s", dlerror());
        emit("EXIT %d", -ENOEXEC);
        return VP_RUNNER_LOAD;
    }
    vp_module_get_fn get = (vp_module_get_fn)dlsym(so, VP_MODULE_SYMBOL);
    if (!get || !(g_desc = get())) {
        emit("LOG 3 missing symbol %s", VP_MODULE_SYMBOL);
        emit("EXIT %d", -ENOENT);
        return VP_RUNNER_LOAD;
    }
    if (g_desc->abi_major != VP_ABI_MAJOR ||
        g_desc->struct_size < offsetof(vp_module_desc_t, cleanup) + sizeof(void *) ||
        !g_desc->init || !g_desc->run || !g_desc->stop || !g_desc->status || !g_desc->cleanup) {
        emit("LOG 3 ABI mismatch: module %u.%u, core %u.%u",
             g_desc->abi_major, g_desc->abi_minor, VP_ABI_MAJOR, VP_ABI_MINOR);
        emit("EXIT %d", -EPROTO);
        return VP_RUNNER_ABI;
    }
    if (g_desc->name && strcmp(g_desc->name, g_name) != 0)
        emit("LOG 2 descriptor name '%s' differs from manifest name '%s'", g_desc->name, g_name);
    if (g_desc->abi_minor > VP_ABI_MINOR)
        emit("LOG 2 module built for newer ABI minor %u (core %u); newer host fields absent",
             g_desc->abi_minor, VP_ABI_MINOR);

    int rc = g_desc->init(&g_host, &g_ctx);
    if (rc != VP_OK) {
        emit("LOG 3 module_init failed: %d (%s)", rc, strerror(-rc));
        emit("EXIT %d", rc);
        return VP_RUNNER_FAILED;
    }
    emit("STATE RUNNING");

    pthread_t th;
    if (pthread_create(&th, NULL, run_thread, NULL) != 0) {
        g_desc->cleanup(g_ctx);
        emit("EXIT %d", -EAGAIN);
        return VP_RUNNER_FAILED;
    }

    vp_status_t last = { .progress = -2 };
    while (!atomic_load(&g_done)) {
        struct timespec ts = { 0, 250 * 1000000L };
        int sig = sigtimedwait(&set, NULL, &ts);
        if (sig > 0 && !atomic_load(&g_stop)) {
            atomic_store(&g_stop, 1);
            emit("STATE STOPPING");
            pthread_mutex_lock(&g_inq_lock);
            pthread_cond_broadcast(&g_inq_cond);      /* wake VP_RECV waiters */
            pthread_mutex_unlock(&g_inq_lock);
            g_desc->stop(g_ctx);
        }
        vp_status_t st;
        memset(&st, 0, sizeof st);
        st.progress = -1;
        if (g_desc->status(g_ctx, &st) == VP_OK) {
            st.text[sizeof st.text - 1] = 0;
            if (st.progress != last.progress || strcmp(st.text, last.text) != 0) {
                emit("STAT %d %s", st.progress, st.text);
                last = st;
            }
        }
    }
    pthread_join(th, NULL);
    g_desc->cleanup(g_ctx);
    if (atomic_load(&g_stop) && g_run_rc == VP_ERR_STOPPED) g_run_rc = VP_OK;
    emit("EXIT %d", g_run_rc);
    return g_run_rc == VP_OK ? VP_RUNNER_OK : VP_RUNNER_FAILED;
}
