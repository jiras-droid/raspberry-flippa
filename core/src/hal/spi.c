/* SPI HAL - Linux spidev. Device is /dev/spidev<bus>.<cs>.
 * Needs dtparam=spi=on (and the chip-select wired to CE0/CE1). 3.3 V logic.
 * The handle is the spidev fd; the open speed is stored as the default so
 * transfers run at the requested clock. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>
#include "hal_internal.h"

int hal_spi_open(unsigned bus, unsigned cs, unsigned mode, uint32_t hz, vp_handle_t *out)
{
    if (!out) return -EINVAL;
    char path[32];
    snprintf(path, sizeof path, "/dev/spidev%u.%u", bus, cs);
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -errno;

    uint8_t m = (uint8_t)(mode & 3), bits = 8;
    if (hz == 0) hz = 1000000u;
    if (ioctl(fd, SPI_IOC_WR_MODE, &m) < 0 ||
        ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
        ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }
    *out = fd;
    return 0;
}

int hal_spi_transfer(vp_handle_t h, const uint8_t *tx, uint8_t *rx, size_t len)
{
    if (h < 0 || len == 0) return -EINVAL;
    struct spi_ioc_transfer tr;
    memset(&tr, 0, sizeof tr);
    tr.tx_buf = (uint64_t)(uintptr_t)tx;
    tr.rx_buf = (uint64_t)(uintptr_t)rx;
    tr.len = (uint32_t)len;
    tr.bits_per_word = 8;
    /* speed_hz = 0 -> use the per-device max set at open */
    int rc = ioctl(h, SPI_IOC_MESSAGE(1), &tr);
    return rc < 0 ? -errno : rc;
}

int hal_spi_close(vp_handle_t h)
{
    if (h < 0) return -EINVAL;
    return close(h) < 0 ? -errno : 0;
}
