/* Host-side test for gpio: ./build.sh --test gpio (no Pi).
 * The HAL is all -ENOSYS in the mock, so this checks the module loads,
 * reports status, handles a phone command and stops cleanly. */
#include <stdio.h>
#include <string.h>
#include "vp_test.h"

int main(void)
{
    /* a short run that stops after 600 ms (no hardware -> idle loop) */
    vp_test_push_input("cmd", "status", 6);
    if (vp_test_run(3000, 600) != 0) return 1;
    puts("gpio tests passed");
    return 0;
}
