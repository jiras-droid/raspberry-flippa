/* TEST FIXTURE: runs until stopped, heartbeating. Proves stop + one-active. */
#include <unistd.h>
#include "flippa/module.h"
static int i_(const fz_host_api_t *h, void **c) { *c = NULL; return FZ_OK; }
static int r_(void *c) { while (!FZ_SHOULD_STOP()) { FZ_HEARTBEAT(); usleep(100000); } return FZ_ERR_STOPPED; }
static int s_(void *c) { return FZ_OK; }
static int st_(void *c, fz_status_t *o) { o->progress = -1; return FZ_OK; }
static void cl_(void *c) {}
FZ_MODULE_DEFINE("ok", "0.0.1", i_, r_, s_, st_, cl_)
