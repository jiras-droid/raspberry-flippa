/*
 * hello-stub - empty reference module (template for every future module).
 *
 * Does nothing except exercise the contract:
 *   module_init    -> allocate context
 *   module_run     -> 5 x 1 s steps: progress + heartbeat, honour stop
 *   module_stop    -> set a flag (called from another thread)
 *   module_status  -> report step / progress (called from another thread)
 *   module_cleanup -> free context
 * No GPIO, SPI, I2C, UART or any other hardware.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "flippa/module.h"

#define STEPS 5

typedef struct {
    atomic_int stop;
    atomic_int step;
} ctx_t;

static int module_init(const fz_host_api_t *host, void **out)
{
    ctx_t *c = calloc(1, sizeof *c);
    if (!c) return FZ_ERR_NOMEM;
    *out = c;
    FZ_LOGI("hello-stub init (core ABI %u.%u)", host->abi_major, host->abi_minor);
    return FZ_OK;
}

static int module_run(void *ctx)
{
    ctx_t *c = ctx;
    for (int i = 1; i <= STEPS; i++) {
        for (int t = 0; t < 10; t++) {           /* 1 s in 100 ms slices */
            if (atomic_load(&c->stop) || FZ_SHOULD_STOP()) {
                FZ_LOGI("stop requested at step %d", i);
                return FZ_ERR_STOPPED;
            }
            usleep(100 * 1000);
        }
        atomic_store(&c->step, i);
        char msg[32];
        snprintf(msg, sizeof msg, "step %d/%d", i, STEPS);
        FZ_PROGRESS(i * 100 / STEPS, msg);        /* also counts as heartbeat */
    }
    FZ_LOGI("hello-stub done");
    return FZ_OK;
}

static int module_stop(void *ctx)
{
    atomic_store(&((ctx_t *)ctx)->stop, 1);
    return FZ_OK;
}

static int module_status(void *ctx, fz_status_t *out)
{
    int s = atomic_load(&((ctx_t *)ctx)->step);
    out->progress = s * 100 / STEPS;
    snprintf(out->text, sizeof out->text, "hello %d/%d", s, STEPS);
    return FZ_OK;
}

static void module_cleanup(void *ctx)
{
    free(ctx);
}

FZ_MODULE_DEFINE("hello-stub", "0.1.0",
                 module_init, module_run, module_stop, module_status, module_cleanup)
