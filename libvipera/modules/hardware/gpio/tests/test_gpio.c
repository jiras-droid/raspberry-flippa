#include <stdio.h>
#include <string.h>
#include "vp_test.h"

int main(void)
{

    vp_test_push_input("cmd", "status", 6);
    if (vp_test_run(3000, 600) != 0) return 1;
    puts("gpio tests passed");
    return 0;
}
