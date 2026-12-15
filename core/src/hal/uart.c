/* UART HAL - STUB.
 * Implement with open(dev, O_RDWR|O_NOCTTY), termios cfmakeraw + cfsetspeed,
 * poll() for the read timeout. /dev/serial0 is the GPIO14/15 UART. */
#include "hal_internal.h"
int hal_uart_open(const char *dev, uint32_t baud, vp_handle_t *out) { (void)dev; (void)baud; (void)out; return -ENOSYS; }
int hal_uart_read(vp_handle_t h, uint8_t *buf, size_t len, int timeout_ms) { (void)h; (void)buf; (void)len; (void)timeout_ms; return -ENOSYS; }
int hal_uart_write(vp_handle_t h, const uint8_t *buf, size_t len) { (void)h; (void)buf; (void)len; return -ENOSYS; }
int hal_uart_close(vp_handle_t h) { (void)h; return -ENOSYS; }
