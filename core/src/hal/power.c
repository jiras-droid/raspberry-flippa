/* Power / battery telemetry HAL - STUB.
 * Ideas: CPU temp from /sys/class/thermal/thermal_zone0/temp, under-voltage
 * from `vcgencmd get_throttled` (bit 0), battery from an I2C fuel gauge
 * (MAX17048 / INA219) on a UPS HAT. */
#include "hal_internal.h"
int hal_power_read(vp_power_t *out) { (void)out; return -ENOSYS; }
