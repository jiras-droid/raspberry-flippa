/* vp_test.h - host-side test harness for modules (runs on your PC / WSL2 /
 * CI, no Pi needed). Provides a mock vp_host_api_t with every HAL call
 * returning -ENOSYS, and a driver that runs the full lifecycle. */
#ifndef VP_TEST_H
#define VP_TEST_H
#include "vipera/module.h"

const vp_module_desc_t *vp_module_get(void);

/* Runs init -> run (thread) -> status polling -> cleanup.
 * stop_after_ms > 0 calls module_stop after that many ms (tests stop path).
 * Returns 0 if the lifecycle completed with VP_OK (or VP_ERR_STOPPED when
 * stopped), non-zero otherwise. */
int vp_test_run(int timeout_ms, int stop_after_ms);

/* Data channel (VP_PUBLISH / VP_RECV) mock:
 *   vp_test_push_input  - queue a message as if the phone sent it
 *   vp_test_published   - 1 if the module published on `ch` (and, if data
 *                         is non-NULL, with exactly these bytes)
 *   vp_test_reset_channels - clear both queues between test cases */
void vp_test_push_input(const char *ch, const void *data, size_t len);
int  vp_test_published(const char *ch, const void *data, size_t len);
void vp_test_reset_channels(void);

#define VP_CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "CHECK FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)
#endif
