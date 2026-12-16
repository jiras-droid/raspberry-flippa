/* Power HAL - CPU temperature from sysfs, under-voltage from vcgencmd.
 * There is no battery gauge on the bare Pi, so battery_* report -1 until a
 * fuel-gauge HAT module fills them. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include "hal_internal.h"

static int read_int_file(const char *path, long *out)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int ok = fscanf(f, "%ld", out) == 1;
    fclose(f);
    return ok ? 0 : -1;
}

int hal_power_read(vp_power_t *out)
{
    if (!out) return -EINVAL;
    out->battery_mv = -1;
    out->battery_pct = -1;
    out->charging = -1;
    out->cpu_temp_mc = -1;
    out->undervoltage = 0;

    long temp;
    if (read_int_file("/sys/class/thermal/thermal_zone0/temp", &temp) == 0)
        out->cpu_temp_mc = (int32_t)temp;   /* already in milli-degC */

    /* vcgencmd get_throttled -> throttled=0x... ; bit 0 = under-voltage now */
    FILE *p = popen("vcgencmd get_throttled 2>/dev/null", "r");
    if (p) {
        unsigned long v = 0;
        if (fscanf(p, "throttled=0x%lx", &v) == 1)
            out->undervoltage = (v & 0x1) ? 1 : 0;
        pclose(p);
    }
    return 0;
}
