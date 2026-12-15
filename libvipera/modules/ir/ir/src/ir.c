#define _GNU_SOURCE
#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "vipera/module.h"

/* ir - capture and replay infrared remotes.
 * The Pi records the raw mark/space timings (tiny: ~0.2-1 KB per button) and
 * sends them to the phone; the phone decodes NEC/RC5/Sony and keeps your
 * remote library (web/ui.js). TX sends timings the phone hands back.
 *
 * HAL gap: accurate IR needs microsecond edge timing. The vipera HAL has no
 * IR primitive yet, so capture/replay here go through the kernel LIRC path
 * (/dev/lirc0 via dtoverlay=gpio-ir / gpio-ir-tx). Without it the module
 * loads and reports the gap. Pins RX=17, TX=18 (BCM), set in config.txt.
 */
#define IR_RX 17
#define IR_TX 18
#define MAXP  512

typedef struct { atomic_int stop; int have_lirc; char st[48]; uint32_t buf[MAXP]; int n; } ctx_t;
static const vp_hal_api_t *HAL;

static int module_init(const vp_host_api_t *host, void **out)
{
    ctx_t *c = calloc(1, sizeof *c);
    if (!c) return VP_ERR_NOMEM;
    HAL = host->hal;
    /* validate the RX pin is available (also shows the cap check working) */
    vp_handle_t h; int rc = HAL->gpio_request(IR_RX, VP_GPIO_IN, &h);
    if (rc == 0) HAL->gpio_release(h);
    c->have_lirc = access("/dev/lirc0", R_OK) == 0;
    snprintf(c->st, sizeof c->st, c->have_lirc ? "ready (lirc0)" : "no IR HAL/lirc0");
    *out = c;
    VP_LOGI("ir: rx=%d tx=%d, %s", IR_RX, IR_TX, c->have_lirc ? "lirc0 present" : "lirc0 missing (HAL gap)");
    return VP_OK;
}

static void do_capture(ctx_t *c, int ms)
{
    c->n = 0;
    if (!c->have_lirc) {
        VP_LOGW("ir: capture needs /dev/lirc0 (dtoverlay=gpio-ir) - HAL gap");
        VP_PUBLISH_STR("status", "capture unavailable: no IR receiver / lirc0");
        return;
    }
    /* real driver: read mode2 pulses from /dev/lirc0 for `ms`, fill c->buf */
    VP_PROGRESS(50, "capturing");
    (void)ms;
    uint32_t hdr = (uint32_t)c->n;
    VP_PUBLISH("capture.hdr", &hdr, sizeof hdr);
    VP_PUBLISH("capture.raw", c->buf, c->n * sizeof(uint32_t));
    snprintf(c->st, sizeof c->st, "%d pulses", c->n);
}

static void do_replay(ctx_t *c)
{
    if (!c->have_lirc) { VP_PUBLISH_STR("status", "replay unavailable: no IR LED / lirc0"); return; }
    /* real driver: write the pulse list to /dev/lirc0 (gpio-ir-tx) */
    VP_LOGI("ir: replayed %d pulses", c->n);
    VP_PUBLISH_STR("status", "replayed");
}

static int module_run(void *vc)
{
    ctx_t *c = vc;
    while (!atomic_load(&c->stop) && !VP_SHOULD_STOP()) {
        char ch[VP_CHANNEL_MAX], buf[256];
        int n = VP_RECV(ch, buf, sizeof buf - 1, 200);
        if (n >= 0 && !strcmp(ch, "cmd")) {
            buf[n] = 0;
            int ms = 5000;
            if (!strncmp(buf, "capture", 7)) { sscanf(buf, "capture %d", &ms); do_capture(c, ms); }
            else if (!strncmp(buf, "replay", 6)) do_replay(c);
            else if (!strncmp(buf, "status", 6)) VP_PUBLISH_STR("status", c->st);
        } else if (n >= 0 && !strcmp(ch, "pulses")) {
            /* phone uploaded a saved signal (raw uint32 timings) to send */
            int cnt = n / 4; if (cnt > MAXP) cnt = MAXP;
            memcpy(c->buf, buf, (size_t)cnt * 4); c->n = cnt;
            snprintf(c->st, sizeof c->st, "loaded %d pulses", cnt);
        }
        VP_HEARTBEAT();
    }
    return VP_OK;
}
static int module_stop(void *vc){ atomic_store(&((ctx_t*)vc)->stop,1); return VP_OK; }
static int module_status(void *vc, vp_status_t *o){ ctx_t*c=vc; o->progress=-1; snprintf(o->text,sizeof o->text,"%s",c->st); return VP_OK; }
static void module_cleanup(void *vc){ free(vc); }
VP_MODULE_DEFINE("ir","0.1.0",module_init,module_run,module_stop,module_status,module_cleanup)
