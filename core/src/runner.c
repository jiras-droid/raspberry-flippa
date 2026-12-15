/* flippa-runner - executes ONE module in an isolated process.
 *
 * The core forks + execs this binary for every module start. It dlopen()s
 * module.so, checks the ABI, calls init -> run (worker thread) -> cleanup,
 * and reports over the status pipe (see ipc.h). If the module segfaults or
 * hangs, only this process dies; the core's watchdog handles the rest.
 *
 *   usage: flippa-runner <path/to/module.so>
 *   env:   FLIPPA_STATUS_FD, FLIPPA_MODULE_NAME, FLIPPA_CAPS, FLIPPA_DATA_DIR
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

#include "flippa/module.h"
#include "hal/hal_internal.h"
#include "conf.h"
#include "ipc.h"

static int g_fd = 2;
static atomic_int g_stop, g_done;
static int g_run_rc;
static const fz_module_desc_t *g_desc;
static void *g_ctx;
static char g_name[64], g_data[256];
static char g_paths[4][384];
static conf_t *g_modconf;
static pthread_mutex_t g_conf_lock = PTHREAD_MUTEX_INITIALIZER;

static void emit(const char *fmt, ...)
{
    char buf[FZ_IPC_LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
    for (int i = 0; i < n; i++) if (buf[i] == '\n' || buf[i] == '\r') buf[i] = ' ';
    buf[n++] = '\n';
    ssize_t w = write(g_fd, buf, (size_t)n);
    (void)w;
}

/* ---- host API given to the module ------------------------------------ */
static void h_log(fz_log_level_t lvl, const char *fmt, ...)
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
static const char *h_path(fz_path_t w) { return ((unsigned)w < 4) ? g_paths[w] : ""; }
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

static fz_host_api_t g_host = {
    .abi_major = FZ_ABI_MAJOR, .abi_minor = FZ_ABI_MINOR,
    .struct_size = sizeof(fz_host_api_t),
    .log = h_log, .progress = h_progress, .heartbeat = h_heartbeat,
    .should_stop = h_should_stop, .path = h_path, .config_get = h_config_get,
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
    if (argc < 2) { fprintf(stderr, "usage: %s module.so\n", argv[0]); return FZ_RUNNER_LOAD; }
    const char *e;
    if ((e = getenv(FZ_ENV_STATUS_FD))) g_fd = atoi(e);
    snprintf(g_name, sizeof g_name, "%s", (e = getenv(FZ_ENV_NAME)) ? e : "unknown");
    snprintf(g_data, sizeof g_data, "%s", (e = getenv(FZ_ENV_DATA)) ? e : "/data");
    g_host.hal = hal_build(hal_caps_parse(getenv(FZ_ENV_CAPS)));

    snprintf(g_paths[FZ_PATH_MODULE_DIR], sizeof g_paths[0], "%s/modules/%s", g_data, g_name);
    snprintf(g_paths[FZ_PATH_CAPTURES],   sizeof g_paths[0], "%s/captures/%s", g_data, g_name);
    snprintf(g_paths[FZ_PATH_CONFIG],     sizeof g_paths[0], "%s/config/modules/%s", g_data, g_name);
    snprintf(g_paths[FZ_PATH_LOGS],       sizeof g_paths[0], "%s/logs/modules", g_data);
    mkdir_p(g_paths[FZ_PATH_CAPTURES]);

    /* Block stop signals in every thread; main thread waits for them. */
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGINT);
    pthread_sigmask(SIG_BLOCK, &set, NULL);

    void *so = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!so) {
        int mod = elf_machine(argv[1]), self = elf_machine("/proc/self/exe");
        if (mod >= 0 && self >= 0 && mod != self)
            emit("LOG 3 module.so was built for another CPU (ELF machine %d, this device %d). "
                 "Use ./build.sh for the Pi, ./build.sh --native for PC testing", mod, self);
        else
            emit("LOG 3 dlopen failed: %s", dlerror());
        emit("EXIT %d", -ENOEXEC);
        return FZ_RUNNER_LOAD;
    }
    fz_module_get_fn get = (fz_module_get_fn)dlsym(so, FZ_MODULE_SYMBOL);
    if (!get || !(g_desc = get())) {
        emit("LOG 3 missing symbol %s", FZ_MODULE_SYMBOL);
        emit("EXIT %d", -ENOENT);
        return FZ_RUNNER_LOAD;
    }
    if (g_desc->abi_major != FZ_ABI_MAJOR ||
        g_desc->struct_size < offsetof(fz_module_desc_t, cleanup) + sizeof(void *) ||
        !g_desc->init || !g_desc->run || !g_desc->stop || !g_desc->status || !g_desc->cleanup) {
        emit("LOG 3 ABI mismatch: module %u.%u, core %u.%u",
             g_desc->abi_major, g_desc->abi_minor, FZ_ABI_MAJOR, FZ_ABI_MINOR);
        emit("EXIT %d", -EPROTO);
        return FZ_RUNNER_ABI;
    }
    if (g_desc->name && strcmp(g_desc->name, g_name) != 0)
        emit("LOG 2 descriptor name '%s' differs from manifest name '%s'", g_desc->name, g_name);
    if (g_desc->abi_minor > FZ_ABI_MINOR)
        emit("LOG 2 module built for newer ABI minor %u (core %u); newer host fields absent",
             g_desc->abi_minor, FZ_ABI_MINOR);

    int rc = g_desc->init(&g_host, &g_ctx);
    if (rc != FZ_OK) {
        emit("LOG 3 module_init failed: %d (%s)", rc, strerror(-rc));
        emit("EXIT %d", rc);
        return FZ_RUNNER_FAILED;
    }
    emit("STATE RUNNING");

    pthread_t th;
    if (pthread_create(&th, NULL, run_thread, NULL) != 0) {
        g_desc->cleanup(g_ctx);
        emit("EXIT %d", -EAGAIN);
        return FZ_RUNNER_FAILED;
    }

    fz_status_t last = { .progress = -2 };
    while (!atomic_load(&g_done)) {
        struct timespec ts = { 0, 250 * 1000000L };
        int sig = sigtimedwait(&set, NULL, &ts);
        if (sig > 0 && !atomic_load(&g_stop)) {
            atomic_store(&g_stop, 1);
            emit("STATE STOPPING");
            g_desc->stop(g_ctx);
        }
        fz_status_t st;
        memset(&st, 0, sizeof st);
        st.progress = -1;
        if (g_desc->status(g_ctx, &st) == FZ_OK) {
            st.text[sizeof st.text - 1] = 0;
            if (st.progress != last.progress || strcmp(st.text, last.text) != 0) {
                emit("STAT %d %s", st.progress, st.text);
                last = st;
            }
        }
    }
    pthread_join(th, NULL);
    g_desc->cleanup(g_ctx);
    if (atomic_load(&g_stop) && g_run_rc == FZ_ERR_STOPPED) g_run_rc = FZ_OK;
    emit("EXIT %d", g_run_rc);
    return g_run_rc == FZ_OK ? FZ_RUNNER_OK : FZ_RUNNER_FAILED;
}
