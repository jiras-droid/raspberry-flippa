/* GPIO HAL - Linux GPIO character device (v2), /dev/gpiochip0 by default.
 * No libgpiod dependency: talks to the kernel UAPI directly.
 * Pi 4 GPIO is 3.3 V only. Never drive a line wired to 5 V.
 * The returned handle is the per-line request fd; it stays valid after the
 * chip fd is closed. Set VP_GPIOCHIP to override the chip (Pi 4 = gpiochip0). */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/gpio.h>
#include "hal_internal.h"

static const char *chip_path(void)
{
    const char *p = getenv("VP_GPIOCHIP");
    return (p && *p) ? p : "/dev/gpiochip0";
}

int hal_gpio_request(unsigned line, vp_gpio_dir_t dir, vp_handle_t *out)
{
    if (!out) return -EINVAL;
    int chip = open(chip_path(), O_RDWR | O_CLOEXEC);
    if (chip < 0) return -errno;

    struct gpio_v2_line_request req;
    memset(&req, 0, sizeof req);
    req.offsets[0] = line;
    req.num_lines = 1;
    req.config.flags = (dir == VP_GPIO_OUT) ? GPIO_V2_LINE_FLAG_OUTPUT
                                            : GPIO_V2_LINE_FLAG_INPUT;
    snprintf(req.consumer, sizeof req.consumer, "vipera");

    int rc = ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &req);
    int e = errno;
    close(chip);
    if (rc < 0) return -e;
    if (req.fd < 0) return -EIO;

    *out = req.fd;
    return 0;
}

int hal_gpio_set(vp_handle_t h, int value)
{
    if (h < 0) return -EINVAL;
    struct gpio_v2_line_values v;
    v.mask = 1;
    v.bits = value ? 1 : 0;
    return ioctl(h, GPIO_V2_LINE_SET_VALUES_IOCTL, &v) < 0 ? -errno : 0;
}

int hal_gpio_get(vp_handle_t h)
{
    if (h < 0) return -EINVAL;
    struct gpio_v2_line_values v;
    v.mask = 1;
    v.bits = 0;
    if (ioctl(h, GPIO_V2_LINE_GET_VALUES_IOCTL, &v) < 0) return -errno;
    return (int)(v.bits & 1);
}

int hal_gpio_release(vp_handle_t h)
{
    if (h < 0) return -EINVAL;
    return close(h) < 0 ? -errno : 0;
}
