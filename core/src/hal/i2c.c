/* I2C HAL - STUB.
 * Implement with open("/dev/i2c-<bus>") + ioctl(I2C_RDWR, struct i2c_rdwr_ioctl_data). */
#include "hal_internal.h"
int hal_i2c_open(unsigned bus, vp_handle_t *out) { (void)bus; (void)out; return -ENOSYS; }
int hal_i2c_xfer(vp_handle_t h, uint16_t addr, const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen) { (void)h; (void)addr; (void)w; (void)wlen; (void)r; (void)rlen; return -ENOSYS; }
int hal_i2c_close(vp_handle_t h) { (void)h; return -ENOSYS; }
