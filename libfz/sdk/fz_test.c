#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "fz_test.h"

static atomic_int g_stop, g_done;
static int g_rc;
static const fz_module_desc_t *g_d;
static void *g_ctx;

static void m_log(fz_log_level_t l, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[mod %c] ", "DIWE"[l & 3]);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}
static void m_progress(int p, const char *m) { fprintf(stderr, "[prog] %d %s\n", p, m ? m : ""); }
static void m_hb(void) {}
static int m_should_stop(void) { return atomic_load(&g_stop); }
static const char *m_path(fz_path_t w) { return "/tmp/fz-test"; }
static const char *m_cfg(const char *k, const char *d) { return d; }

#define NOSYS(...) { return -ENOSYS; }
static int n_gr(unsigned a, fz_gpio_dir_t b, fz_handle_t *c) NOSYS()
static int n_h(fz_handle_t h) NOSYS()
static int n_hi(fz_handle_t h, int v) NOSYS()
static int n_so(unsigned a, unsigned b, unsigned c, uint32_t d, fz_handle_t *e) NOSYS()
static int n_st(fz_handle_t h, const uint8_t *t, uint8_t *r, size_t n) NOSYS()
static int n_io(unsigned b, fz_handle_t *o) NOSYS()
static int n_ix(fz_handle_t h, uint16_t a, const uint8_t *w, size_t wl, uint8_t *r, size_t rl) NOSYS()
static int n_uo(const char *d, uint32_t b, fz_handle_t *o) NOSYS()
static int n_ur(fz_handle_t h, uint8_t *b, size_t n, int t) NOSYS()
static int n_uw(fz_handle_t h, const uint8_t *b, size_t n) NOSYS()
static int n_da(fz_display_info_t *i) NOSYS()
static int n_db(int x, int y, int w, int h, const void *p) NOSYS()
static int n_v(void) NOSYS()
static int n_iw(fz_key_t *k, int t) NOSYS()
static int n_ue(const char *f) NOSYS()
static int n_uh(const uint8_t *r, size_t n) NOSYS()
static int n_pr(fz_power_t *o) NOSYS()

static const fz_hal_api_t g_hal = {
    sizeof(fz_hal_api_t), n_gr, n_hi, n_h, n_h, n_so, n_st, n_h, n_io, n_ix, n_h,
    n_uo, n_ur, n_uw, n_h, n_da, n_db, n_v, n_iw, n_ue, n_uh, n_v, n_pr,
};
static const fz_host_api_t g_host = {
    FZ_ABI_MAJOR, FZ_ABI_MINOR, sizeof(fz_host_api_t),
    m_log, m_progress, m_hb, m_should_stop, m_path, m_cfg, &g_hal,
};

static void *runner(void *a) { g_rc = g_d->run(g_ctx); atomic_store(&g_done, 1); return NULL; }

int fz_test_run(int timeout_ms, int stop_after_ms)
{
    atomic_store(&g_stop, 0);
    atomic_store(&g_done, 0);
    g_d = fz_module_get();
    if (!g_d || g_d->abi_major != FZ_ABI_MAJOR) { fprintf(stderr, "bad descriptor\n"); return 1; }
    int rc = g_d->init(&g_host, &g_ctx);
    if (rc) { fprintf(stderr, "init failed %d\n", rc); return 1; }
    pthread_t th;
    pthread_create(&th, NULL, runner, NULL);
    int waited = 0;
    while (!atomic_load(&g_done) && waited < timeout_ms) {
        usleep(50 * 1000);
        waited += 50;
        fz_status_t st = { .progress = -1 };
        g_d->status(g_ctx, &st);
        if (stop_after_ms > 0 && waited >= stop_after_ms && !atomic_load(&g_stop)) {
            atomic_store(&g_stop, 1);
            g_d->stop(g_ctx);
        }
    }
    if (!atomic_load(&g_done)) { fprintf(stderr, "timeout after %d ms\n", timeout_ms); return 1; }
    pthread_join(th, NULL);
    g_d->cleanup(g_ctx);
    int ok = g_rc == FZ_OK || (atomic_load(&g_stop) && g_rc == FZ_ERR_STOPPED);
    fprintf(stderr, "lifecycle rc=%d -> %s\n", g_rc, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
