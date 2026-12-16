/* UART HAL - termios on a serial device (e.g. /dev/serial0 on the Pi, with
 * the serial console freed). Raw 8N1. Reads honour a millisecond timeout. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include "hal_internal.h"

static speed_t baud_to_speed(uint32_t baud)
{
    switch (baud) {
    case 1200:    return B1200;
    case 2400:    return B2400;
    case 4800:    return B4800;
    case 9600:    return B9600;
    case 19200:   return B19200;
    case 38400:   return B38400;
    case 57600:   return B57600;
    case 115200:  return B115200;
    case 230400:  return B230400;
    case 460800:  return B460800;
    case 921600:  return B921600;
    default:      return B115200;
    }
}

int hal_uart_open(const char *dev, uint32_t baud, vp_handle_t *out)
{
    if (!dev || !out) return -EINVAL;
    int fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -errno;

    struct termios t;
    if (tcgetattr(fd, &t) < 0) { int e = errno; close(fd); return -e; }
    cfmakeraw(&t);
    speed_t sp = baud_to_speed(baud);
    cfsetispeed(&t, sp);
    cfsetospeed(&t, sp);
    t.c_cflag |= CLOCAL | CREAD;
    t.c_cflag &= ~(PARENB | CSTOPB);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(fd, TCSANOW, &t) < 0) { int e = errno; close(fd); return -e; }
    tcflush(fd, TCIOFLUSH);

    *out = fd;
    return 0;
}

int hal_uart_read(vp_handle_t h, uint8_t *buf, size_t len, int timeout_ms)
{
    if (h < 0 || !buf || len == 0) return -EINVAL;
    struct pollfd p = { .fd = h, .events = POLLIN };
    int pr = poll(&p, 1, timeout_ms);
    if (pr < 0) return -errno;
    if (pr == 0) return 0;              /* timeout, no data */
    ssize_t n = read(h, buf, len);
    if (n < 0) return (errno == EAGAIN) ? 0 : -errno;
    return (int)n;
}

int hal_uart_write(vp_handle_t h, const uint8_t *buf, size_t len)
{
    if (h < 0 || !buf) return -EINVAL;
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(h, buf + off, len - off);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            return -errno;
        }
        off += (size_t)n;
    }
    return (int)off;
}

int hal_uart_close(vp_handle_t h)
{
    if (h < 0) return -EINVAL;
    return close(h) < 0 ? -errno : 0;
}
