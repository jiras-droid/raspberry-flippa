/* fz_test.h - host-side test harness for modules (runs on your PC / WSL2 /
 * CI, no Pi needed). Provides a mock fz_host_api_t with every HAL call
 * returning -ENOSYS, and a driver that runs the full lifecycle. */
#ifndef FZ_TEST_H
#define FZ_TEST_H
#include "flippa/module.h"

const fz_module_desc_t *fz_module_get(void);

/* Runs init -> run (thread) -> status polling -> cleanup.
 * stop_after_ms > 0 calls module_stop after that many ms (tests stop path).
 * Returns 0 if the lifecycle completed with FZ_OK (or FZ_ERR_STOPPED when
 * stopped), non-zero otherwise. */
int fz_test_run(int timeout_ms, int stop_after_ms);

#define FZ_CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "CHECK FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)
#endif
