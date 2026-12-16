/* Display HAL - Linux framebuffer. Works for HDMI (/dev/fb0) and for the
 * Waveshare SPI LCD when exposed as a framebuffer via the fbtft overlay
 * (then it is usually /dev/fb1). Set VP_FBDEV to choose the device.
 * blit() expects packed pixels in the framebuffer's own bpp, w*bpp per row. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include "hal_internal.h"

static struct {
    int      fd;
    uint8_t *mem;
    size_t   size;
    int      w, h, bpp, stride;
} g_fb = { .fd = -1 };

int hal_display_acquire(vp_display_info_t *info)
{
    if (g_fb.fd >= 0) return -EBUSY;
    const char *dev = getenv("VP_FBDEV");
    if (!dev || !*dev) dev = "/dev/fb0";

    int fd = open(dev, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -errno;

    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) < 0 ||
        ioctl(fd, FBIOGET_FSCREENINFO, &finfo) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }

    size_t size = finfo.smem_len ? finfo.smem_len
                                 : (size_t)finfo.line_length * vinfo.yres;
    void *mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) {
        int e = errno;
        close(fd);
        return -e;
    }

    g_fb.fd = fd;
    g_fb.mem = mem;
    g_fb.size = size;
    g_fb.w = (int)vinfo.xres;
    g_fb.h = (int)vinfo.yres;
    g_fb.bpp = (int)vinfo.bits_per_pixel;
    g_fb.stride = (int)finfo.line_length;

    if (info) {
        info->width = g_fb.w;
        info->height = g_fb.h;
        info->bpp = g_fb.bpp;
    }
    return 0;
}

int hal_display_blit(int x, int y, int w, int h, const void *pixels)
{
    if (g_fb.fd < 0) return -EPERM;
    if (!pixels || w <= 0 || h <= 0) return -EINVAL;
    if (x < 0 || y < 0 || x + w > g_fb.w || y + h > g_fb.h) return -EINVAL;

    int px = g_fb.bpp / 8;
    if (px <= 0) return -EINVAL;
    const uint8_t *src = pixels;
    size_t srow = (size_t)w * px;

    for (int row = 0; row < h; row++) {
        uint8_t *dst = g_fb.mem + (size_t)(y + row) * g_fb.stride + (size_t)x * px;
        memcpy(dst, src + (size_t)row * srow, srow);
    }
    return 0;
}

int hal_display_release(void)
{
    if (g_fb.fd < 0) return -EPERM;
    if (g_fb.mem && g_fb.mem != MAP_FAILED) munmap(g_fb.mem, g_fb.size);
    close(g_fb.fd);
    g_fb.fd = -1;
    g_fb.mem = NULL;
    return 0;
}
