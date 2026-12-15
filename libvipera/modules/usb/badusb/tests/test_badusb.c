/* Host-side test for badusb: ./build.sh --test badusb (no Pi). */
#include <stdio.h>
#include "vp_test.h"
int main(void)
{
    vp_test_push_input("cmd", "status", 6);
    if (vp_test_run(3000, 600) != 0) return 1;
    puts("badusb tests passed");
    return 0;
}
