/* Host-side test: run `./build.sh --test hello-stub` (no Pi needed). */
#include <stdio.h>
#include "vp_test.h"

int main(void)
{
    /* full run: must finish OK within 8 s */
    if (vp_test_run(8000, 0) != 0) return 1;
    /* stop path: stop after 1.2 s, must return promptly */
    if (vp_test_run(3000, 1200) != 0) return 1;
    puts("hello-stub tests passed");
    return 0;
}
