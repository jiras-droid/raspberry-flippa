/* Host-side test for ir: ./build.sh --test ir (no Pi).
 * HAL is -ENOSYS in the mock, so this checks it loads, takes a phone
 * command, reports status and stops cleanly. */
#include <stdio.h>
#include "vp_test.h"
int main(void)
{
    vp_test_push_input("cmd", "status", 6);
    if (vp_test_run(3000, 600) != 0) return 1;
    puts("ir tests passed");
    return 0;
}
