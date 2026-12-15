/*
 * hello-stub - empty reference module (template for every future module).
 *
 * Does nothing except exercise the contract:
 *   module_init    -> allocate context
 *   module_run     -> 5 x 1 s steps: progress + heartbeat, honour stop
 *                     + data channel demo: publishes "hello" text each step
 *                     and answers every "ping" from the phone with "pong"
 *   module_stop    -> set a flag (called from another thread)
 *   module_status  -> report step / progress (called from another thread)
 *   module_cleanup -> free context
 * No GPIO, SPI, I2C, UART or any other hardware.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "vipera/module.h"

#define STEPS 5

typedef struct {
    atomic_int stop;
    atomic_int step;
} ctx_t;

static int module_init(const vp_host_api_t *host, void **out)
{
    ctx_t *c = calloc(1, sizeof *c);
    if (!c) return VP_ERR_NOMEM;
    *out = c;
    VP_LOGI("hello-stub init (core ABI %u.%u)", host->abi_major, host->abi_minor);
    return VP_OK;
}

static int module_run(void *ctx)
{
    ctx_t *c = ctx;
    for (int i = 1; i <= STEPS; i++) {
        for (int t = 0; t < 10; t++) {           /* 1 s in 100 ms slices */
            if (atomic_load(&c->stop) || VP_SHOULD_STOP()) {
                VP_LOGI("stop requested at step %d", i);
                return VP_ERR_STOPPED;
            }
            /* wait up to 100 ms for a message from the phone */
            char ch[VP_CHANNEL_MAX], buf[256];
            int n = VP_RECV(ch, buf, sizeof buf, 100);
            if (n >= 0 && !strcmp(ch, "ping")) {
                VP_LOGI("ping from phone (%d bytes)", n);
                VP_PUBLISH("pong", buf, (size_t)n);  /* echo the payload back */
            } else if (n == -ENOSYS) {
                usleep(100 * 1000);                  /* older core: no channel */
            }
        }
        atomic_store(&c->step, i);
        char msg[32];
        snprintf(msg, sizeof msg, "step %d/%d", i, STEPS);
        VP_PROGRESS(i * 100 / STEPS, msg);        /* also counts as heartbeat */
        VP_PUBLISH_STR("hello", msg);             /* shows up live on the phone */
    }
    VP_LOGI("hello-stub done");
    return VP_OK;
}

static int module_stop(void *ctx)
{
    atomic_store(&((ctx_t *)ctx)->stop, 1);
    return VP_OK;
}

static int module_status(void *ctx, vp_status_t *out)
{
    int s = atomic_load(&((ctx_t *)ctx)->step);
    out->progress = s * 100 / STEPS;
    snprintf(out->text, sizeof out->text, "hello %d/%d", s, STEPS);
    return VP_OK;
}

static void module_cleanup(void *ctx)
{
    free(ctx);
}

VP_MODULE_DEFINE("hello-stub", "0.1.0",
                 module_init, module_run, module_stop, module_status, module_cleanup)
