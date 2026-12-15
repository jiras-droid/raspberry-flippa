/* gpio - read/write GPIO pins and simple PWM
 *
 * Ported to the vipera ABI. The Pi is the receiver/outputter: this C module
 * owns the hardware and drives/reads pins, then VP_PUBLISH()es results to the phone,
 * which decodes/displays/stores them (see web/ui.js and docs/10-pi-phone-split.md).
 *
 * HAL note: the HAL calls used here are still stubs on the current core
 * (they return -ENOSYS), so with no driver/hardware the module loads and
 * reports "hardware not available" instead of failing. Fill the HAL gaps
 * listed in README.md to make it do real work. No reflash needed afterwards.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <stdarg.h>
#include "vipera/module.h"

/* Commands from the phone on channel "cmd":
 *   set <line> <0|1>     drive an output
 *   get <line>           read an input
 *   pwm <line> <pct>     software PWM at ~1 kHz, duty 0..100 (HAL gap)
 *   stop                 stop PWM
 * Results go back on channel "result" as one text line. */

typedef struct {
    atomic_int stop;
    char st[48];
} ctx_t;

static const vp_hal_api_t *HAL;

static int module_init(const vp_host_api_t *host, void **out)
{
    ctx_t *c = calloc(1, sizeof *c);
    if (!c) return VP_ERR_NOMEM;
    HAL = host->hal;
    snprintf(c->st, sizeof c->st, "ready");
    *out = c;
    VP_LOGI("gpio: ready (lines via libgpiod chip 0)");
    return VP_OK;
}

static void reply(const char *fmt, ...)
{
    char b[96];
    va_list ap; va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    VP_PUBLISH_STR("result", b);
}

static void handle(ctx_t *c, const char *cmd)
{
    unsigned line; int val;
    if (sscanf(cmd, "set %u %d", &line, &val) == 2) {
        vp_handle_t h; int rc = HAL->gpio_request(line, VP_GPIO_OUT, &h);
        if (rc == 0) { HAL->gpio_set(h, !!val); HAL->gpio_release(h); reply("set gpio%u=%d ok", line, !!val); }
        else reply("gpio%u: %s", line, strerror(-rc));
        snprintf(c->st, sizeof c->st, "set gpio%u=%d", line, !!val);
    } else if (sscanf(cmd, "get %u", &line) == 1) {
        vp_handle_t h; int rc = HAL->gpio_request(line, VP_GPIO_IN, &h);
        if (rc == 0) { int v = HAL->gpio_get(h); HAL->gpio_release(h); reply("gpio%u=%d", line, v); }
        else reply("gpio%u: %s", line, strerror(-rc));
    } else if (!strncmp(cmd, "pwm", 3)) {
        reply("pwm: HAL gap (needs /sys/class/pwm)");
    } else if (!strncmp(cmd, "stop", 4)) {
        reply("pwm stopped");
    } else if (!strncmp(cmd, "status", 6)) {
        reply("gpio ready");
    } else {
        reply("unknown: %s", cmd);
    }
}

static int module_run(void *vc)
{
    ctx_t *c = vc;
    while (!atomic_load(&c->stop) && !VP_SHOULD_STOP()) {
        char ch[VP_CHANNEL_MAX], buf[128];
        int n = VP_RECV(ch, buf, sizeof buf - 1, 200);
        if (n >= 0 && !strcmp(ch, "cmd")) { buf[n] = 0; handle(c, buf); }
        VP_HEARTBEAT();
    }
    return VP_OK;
}

static int module_stop(void *vc) { atomic_store(&((ctx_t *)vc)->stop, 1); return VP_OK; }
static int module_status(void *vc, vp_status_t *o)
{ ctx_t *c = vc; o->progress = -1; snprintf(o->text, sizeof o->text, "%s", c->st); return VP_OK; }
static void module_cleanup(void *vc) { free(vc); }

VP_MODULE_DEFINE("gpio", "0.1.0", module_init, module_run, module_stop, module_status, module_cleanup)
