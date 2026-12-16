#include <stdio.h>
#include "vp_test.h"

/* No Bluetooth adapter is assumed on the build host: the module must come up,
 * report status instead of crashing, and stop cleanly. */
int main(void)
{
    vp_test_push_input("cmd", "status", 6);
    if (vp_test_run(2000, 500) != 0) return 1;
    VP_CHECK(vp_test_published("status", NULL, 0));
    vp_test_reset_channels();

    vp_test_push_input("cmd", "scan", 4);
    if (vp_test_run(2000, 500) != 0) return 1;

    puts("ble tests passed");
    return 0;
}
