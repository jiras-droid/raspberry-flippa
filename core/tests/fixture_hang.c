/* TEST FIXTURE: never heartbeats and ignores stop. Proves the watchdog. */
#include <unistd.h>
#include "vipera/module.h"
static int i_(const vp_host_api_t *h, void **c) { *c = NULL; return VP_OK; }
static int r_(void *c) { for (;;) sleep(1); return VP_OK; }
static int s_(void *c) { return VP_OK; }
static int st_(void *c, vp_status_t *o) { return VP_OK; }
static void cl_(void *c) {}
VP_MODULE_DEFINE("hang", "0.0.1", i_, r_, s_, st_, cl_)
