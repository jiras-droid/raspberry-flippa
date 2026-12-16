#ifndef VP_TEST_H
#define VP_TEST_H
#include "vipera/module.h"

const vp_module_desc_t *vp_module_get(void);

int vp_test_run(int timeout_ms, int stop_after_ms);

void vp_test_push_input(const char *ch, const void *data, size_t len);
int  vp_test_published(const char *ch, const void *data, size_t len);
void vp_test_reset_channels(void);

#define VP_CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "CHECK FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)
#endif
