/* Host-side test for nfc: ./build.sh --test nfc (no Pi). */
#include <stdio.h>
#include "vp_test.h"
int main(void)
{
    vp_test_push_input("cmd", "scan", 4);
    if (vp_test_run(3000, 600) != 0) return 1;
    puts("nfc tests passed");
    return 0;
}
