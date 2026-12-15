/* TEST FIXTURE: never heartbeats and ignores stop. Proves the watchdog. */
#include <unistd.h>
#include "flippa/module.h"
static int i_(const fz_host_api_t *h, void **c) { *c = NULL; return FZ_OK; }
static int r_(void *c) { for (;;) sleep(1); return FZ_OK; }
static int s_(void *c) { return FZ_OK; }
static int st_(void *c, fz_status_t *o) { return FZ_OK; }
static void cl_(void *c) {}
FZ_MODULE_DEFINE("hang", "0.0.1", i_, r_, s_, st_, cl_)
