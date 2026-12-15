/* Host-side test: run `./build.sh --test hello-stub` (no Pi needed). */
#include <stdio.h>
#include <string.h>
#include "vp_test.h"

int main(void)
{
    /* full run: must finish OK within 8 s; answers a ping from the "phone" */
    vp_test_push_input("ping", "hi", 2);
    if (vp_test_run(8000, 0) != 0) return 1;
    VP_CHECK(vp_test_published("pong", "hi", 2));
    VP_CHECK(vp_test_published("hello", "step 5/5", 8));
    vp_test_reset_channels();
    /* stop path: stop after 1.2 s, must return promptly */
    if (vp_test_run(3000, 1200) != 0) return 1;
    puts("hello-stub tests passed");
    return 0;
}
