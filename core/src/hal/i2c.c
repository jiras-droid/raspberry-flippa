/* I2C HAL - Linux i2c-dev. Device is /dev/i2c-<bus>. Needs dtparam=i2c_arm=on.
 * One combined write-then-read (repeated START) per xfer, matching most
 * register-based sensors. 3.3 V logic. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include "hal_internal.h"

int hal_i2c_open(unsigned bus, vp_handle_t *out)
{
    if (!out) return -EINVAL;
    char path[32];
    snprintf(path, sizeof path, "/dev/i2c-%u", bus);
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -errno;
    *out = fd;
    return 0;
}

int hal_i2c_xfer(vp_handle_t h, uint16_t addr,
                 const uint8_t *w, size_t wlen, uint8_t *r, size_t rlen)
{
    if (h < 0) return -EINVAL;
    struct i2c_msg msg[2];
    struct i2c_rdwr_ioctl_data io = { .msgs = msg, .nmsgs = 0 };

    if (wlen) {
        msg[io.nmsgs].addr = addr;
        msg[io.nmsgs].flags = 0;
        msg[io.nmsgs].len = (uint16_t)wlen;
        msg[io.nmsgs].buf = (uint8_t *)w;
        io.nmsgs++;
    }
    if (rlen) {
        msg[io.nmsgs].addr = addr;
        msg[io.nmsgs].flags = I2C_M_RD;
        msg[io.nmsgs].len = (uint16_t)rlen;
        msg[io.nmsgs].buf = r;
        io.nmsgs++;
    }
    if (io.nmsgs == 0) return -EINVAL;

    int rc = ioctl(h, I2C_RDWR, &io);
    return rc < 0 ? -errno : 0;
}

int hal_i2c_close(vp_handle_t h)
{
    if (h < 0) return -EINVAL;
    return close(h) < 0 ? -errno : 0;
}
