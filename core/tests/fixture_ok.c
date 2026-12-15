/* TEST FIXTURE: runs until stopped, heartbeating. Proves stop + one-active. */
#include <unistd.h>
#include "vipera/module.h"
static int i_(const vp_host_api_t *h, void **c) { *c = NULL; return VP_OK; }
static int r_(void *c) { while (!VP_SHOULD_STOP()) { VP_HEARTBEAT(); usleep(100000); } return VP_ERR_STOPPED; }
static int s_(void *c) { return VP_OK; }
static int st_(void *c, vp_status_t *o) { o->progress = -1; return VP_OK; }
static void cl_(void *c) {}
VP_MODULE_DEFINE("ok", "0.0.1", i_, r_, s_, st_, cl_)
