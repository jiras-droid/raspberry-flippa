#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "vp_test.h"

static atomic_int g_stop, g_done;
static int g_rc;
static const vp_module_desc_t *g_d;
static void *g_ctx;

static void m_log(vp_log_level_t l, const char *fmt, ...)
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
static const char *m_path(vp_path_t w) { return "/tmp/vp-test"; }
static const char *m_cfg(const char *k, const char *d) { return d; }

#define NOSYS(...) { return -ENOSYS; }
static int n_gr(unsigned a, vp_gpio_dir_t b, vp_handle_t *c) NOSYS()
static int n_h(vp_handle_t h) NOSYS()
static int n_hi(vp_handle_t h, int v) NOSYS()
static int n_so(unsigned a, unsigned b, unsigned c, uint32_t d, vp_handle_t *e) NOSYS()
static int n_st(vp_handle_t h, const uint8_t *t, uint8_t *r, size_t n) NOSYS()
static int n_io(unsigned b, vp_handle_t *o) NOSYS()
static int n_ix(vp_handle_t h, uint16_t a, const uint8_t *w, size_t wl, uint8_t *r, size_t rl) NOSYS()
static int n_uo(const char *d, uint32_t b, vp_handle_t *o) NOSYS()
static int n_ur(vp_handle_t h, uint8_t *b, size_t n, int t) NOSYS()
static int n_uw(vp_handle_t h, const uint8_t *b, size_t n) NOSYS()
static int n_da(vp_display_info_t *i) NOSYS()
static int n_db(int x, int y, int w, int h, const void *p) NOSYS()
static int n_v(void) NOSYS()
static int n_iw(vp_key_t *k, int t) NOSYS()
static int n_ue(const char *f) NOSYS()
static int n_uh(const uint8_t *r, size_t n) NOSYS()
static int n_pr(vp_power_t *o) NOSYS()

/* ---- data channel mock -------------------------------------------------
 * publish: printed and remembered (vp_test_published()).
 * recv: served from a FIFO you fill with vp_test_push_input(). */
#define MQ 32
typedef struct { char ch[VP_CHANNEL_MAX]; unsigned char d[512]; size_t n; } tmsg_t;
static tmsg_t g_in[MQ], g_out[MQ];
static int g_in_n, g_out_n;
static pthread_mutex_t g_mq = PTHREAD_MUTEX_INITIALIZER;

static int m_publish(const char *ch, const void *d, size_t n)
{
    if (!ch || !*ch || strlen(ch) >= VP_CHANNEL_MAX) return VP_ERR_INVAL;
    if (n > VP_PUBLISH_MAX) return -EMSGSIZE;
    fprintf(stderr, "[pub] %s %zu bytes: %.*s\n", ch, n, (int)(n > 60 ? 60 : n), (const char *)d);
    pthread_mutex_lock(&g_mq);
    if (g_out_n < MQ) {
        tmsg_t *m = &g_out[g_out_n++];
        snprintf(m->ch, sizeof m->ch, "%s", ch);
        m->n = n < sizeof m->d ? n : sizeof m->d;
        memcpy(m->d, d, m->n);
    }
    pthread_mutex_unlock(&g_mq);
    return VP_OK;
}

static int m_recv(char *ch, void *buf, size_t cap, int timeout_ms)
{
    for (int waited = 0;; waited += 10) {
        pthread_mutex_lock(&g_mq);
        if (g_in_n > 0) {
            tmsg_t m = g_in[0];
            memmove(g_in, g_in + 1, sizeof g_in[0] * (size_t)--g_in_n);
            pthread_mutex_unlock(&g_mq);
            snprintf(ch, VP_CHANNEL_MAX, "%s", m.ch);
            if (m.n > cap) return -EMSGSIZE;
            memcpy(buf, m.d, m.n);
            return (int)m.n;
        }
        pthread_mutex_unlock(&g_mq);
        if (waited >= timeout_ms || atomic_load(&g_stop)) return -EAGAIN;
        usleep(10 * 1000);
    }
}

void vp_test_push_input(const char *ch, const void *data, size_t len)
{
    pthread_mutex_lock(&g_mq);
    if (g_in_n < MQ) {
        tmsg_t *m = &g_in[g_in_n++];
        snprintf(m->ch, sizeof m->ch, "%s", ch);
        m->n = len < sizeof m->d ? len : sizeof m->d;
        memcpy(m->d, data, m->n);
    }
    pthread_mutex_unlock(&g_mq);
}

int vp_test_published(const char *ch, const void *data, size_t len)
{
    int found = 0;
    pthread_mutex_lock(&g_mq);
    for (int i = 0; i < g_out_n && !found; i++)
        found = !strcmp(g_out[i].ch, ch) && (!data || (g_out[i].n == len && !memcmp(g_out[i].d, data, len)));
    pthread_mutex_unlock(&g_mq);
    return found;
}

void vp_test_reset_channels(void)
{
    pthread_mutex_lock(&g_mq);
    g_in_n = g_out_n = 0;
    pthread_mutex_unlock(&g_mq);
}

static const vp_hal_api_t g_hal = {
    sizeof(vp_hal_api_t), n_gr, n_hi, n_h, n_h, n_so, n_st, n_h, n_io, n_ix, n_h,
    n_uo, n_ur, n_uw, n_h, n_da, n_db, n_v, n_iw, n_ue, n_uh, n_v, n_pr,
};
static const vp_host_api_t g_host = {
    VP_ABI_MAJOR, VP_ABI_MINOR, sizeof(vp_host_api_t),
    m_log, m_progress, m_hb, m_should_stop, m_path, m_cfg, &g_hal,
    m_publish, m_recv,
};

static void *runner(void *a) { g_rc = g_d->run(g_ctx); atomic_store(&g_done, 1); return NULL; }

int vp_test_run(int timeout_ms, int stop_after_ms)
{
    atomic_store(&g_stop, 0);
    atomic_store(&g_done, 0);
    g_d = vp_module_get();
    if (!g_d || g_d->abi_major != VP_ABI_MAJOR) { fprintf(stderr, "bad descriptor\n"); return 1; }
    int rc = g_d->init(&g_host, &g_ctx);
    if (rc) { fprintf(stderr, "init failed %d\n", rc); return 1; }
    pthread_t th;
    pthread_create(&th, NULL, runner, NULL);
    int waited = 0;
    while (!atomic_load(&g_done) && waited < timeout_ms) {
        usleep(50 * 1000);
        waited += 50;
        vp_status_t st = { .progress = -1 };
        g_d->status(g_ctx, &st);
        if (stop_after_ms > 0 && waited >= stop_after_ms && !atomic_load(&g_stop)) {
            atomic_store(&g_stop, 1);
            g_d->stop(g_ctx);
        }
    }
    if (!atomic_load(&g_done)) { fprintf(stderr, "timeout after %d ms\n", timeout_ms); return 1; }
    pthread_join(th, NULL);
    g_d->cleanup(g_ctx);
    int ok = g_rc == VP_OK || (atomic_load(&g_stop) && g_rc == VP_ERR_STOPPED);
    fprintf(stderr, "lifecycle rc=%d -> %s\n", g_rc, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
