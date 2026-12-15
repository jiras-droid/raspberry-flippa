/* GPIO HAL - STUB.
 * Implement with libgpiod v2 (apt: libgpiod-dev) on /dev/gpiochip0:
 *   gpiod_chip_open("/dev/gpiochip0"), gpiod_line_settings_set_direction(),
 *   gpiod_chip_request_lines(), gpiod_line_request_set_value(), ...
 * Pi 4 GPIO is 3.3 V only. Never drive a line that is wired to 5 V. */
#include "hal_internal.h"
int hal_gpio_request(unsigned line, vp_gpio_dir_t dir, vp_handle_t *out) { (void)line; (void)dir; (void)out; return -ENOSYS; }
int hal_gpio_set(vp_handle_t h, int value) { (void)h; (void)value; return -ENOSYS; }
int hal_gpio_get(vp_handle_t h) { (void)h; return -ENOSYS; }
int hal_gpio_release(vp_handle_t h) { (void)h; return -ENOSYS; }
