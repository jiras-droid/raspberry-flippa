/* USB gadget HAL - HID keyboard over the Pi 4 USB-C (dwc2 peripheral mode).
 * Needs dtoverlay=dwc2,dr_mode=otg and libcomposite (the image loads both).
 *
 * enable("hid"): if /dev/hidg0 already exists (set up at boot) it is opened
 * directly; otherwise a boot-protocol keyboard gadget is created via configfs
 * and bound to the first available UDC. hid_write() sends 8-byte reports. */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "hal_internal.h"

#define GADGET "/sys/kernel/config/usb_gadget/vipera"

static int g_hidg = -1;

/* Standard 8-byte boot-protocol keyboard report descriptor (63 bytes). */
static const uint8_t KBD_DESC[] = {
    0x05,0x01, 0x09,0x06, 0xA1,0x01, 0x05,0x07, 0x19,0xE0, 0x29,0xE7,
    0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x08, 0x81,0x02, 0x95,0x01,
    0x75,0x08, 0x81,0x03, 0x95,0x05, 0x75,0x01, 0x05,0x08, 0x19,0x01,
    0x29,0x05, 0x91,0x02, 0x95,0x01, 0x75,0x03, 0x91,0x03, 0x95,0x06,
    0x75,0x08, 0x15,0x00, 0x25,0x65, 0x05,0x07, 0x19,0x00, 0x29,0x65,
    0x81,0x00, 0xC0
};

static int write_file(const char *path, const void *data, size_t len)
{
    int fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return -errno;
    ssize_t n = write(fd, data, len);
    int e = errno;
    close(fd);
    return (n == (ssize_t)len) ? 0 : -e;
}

static int write_str(const char *path, const char *s)
{
    return write_file(path, s, strlen(s));
}

static int first_udc(char *out, size_t outlen)
{
    DIR *d = opendir("/sys/class/udc");
    if (!d) return -errno;
    struct dirent *e;
    int found = -ENODEV;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(out, outlen, "%s", e->d_name);
        found = 0;
        break;
    }
    closedir(d);
    return found;
}

static int build_gadget(void)
{
    char p[256], udc[64];
    if (mkdir(GADGET, 0755) < 0 && errno != EEXIST) return -errno;

    write_str(GADGET "/idVendor",  "0x1d6b");   /* Linux Foundation */
    write_str(GADGET "/idProduct", "0x0104");   /* Multifunction composite */
    write_str(GADGET "/bcdDevice", "0x0100");
    write_str(GADGET "/bcdUSB",    "0x0200");

    mkdir(GADGET "/strings/0x409", 0755);
    write_str(GADGET "/strings/0x409/serialnumber", "vipera-0001");
    write_str(GADGET "/strings/0x409/manufacturer", "vipera");
    write_str(GADGET "/strings/0x409/product",      "vipera HID");

    if (mkdir(GADGET "/functions/hid.usb0", 0755) < 0 && errno != EEXIST) return -errno;
    write_str(GADGET "/functions/hid.usb0/protocol",     "1");  /* keyboard */
    write_str(GADGET "/functions/hid.usb0/subclass",     "1");  /* boot */
    write_str(GADGET "/functions/hid.usb0/report_length","8");
    if (write_file(GADGET "/functions/hid.usb0/report_desc",
                   KBD_DESC, sizeof KBD_DESC) != 0) return -EIO;

    mkdir(GADGET "/configs/c.1", 0755);
    mkdir(GADGET "/configs/c.1/strings/0x409", 0755);
    write_str(GADGET "/configs/c.1/strings/0x409/configuration", "HID");
    write_str(GADGET "/configs/c.1/MaxPower", "250");

    /* link the function into the config (ignore EEXIST on re-enable) */
    snprintf(p, sizeof p, "%s/configs/c.1/hid.usb0", GADGET);
    if (symlink(GADGET "/functions/hid.usb0", p) < 0 && errno != EEXIST)
        return -errno;

    if (first_udc(udc, sizeof udc) != 0) return -ENODEV;
    return write_str(GADGET "/UDC", udc);
}

int hal_usb_gadget_enable(const char *function)
{
    if (function && strcmp(function, "hid") != 0 && strcmp(function, "keyboard") != 0)
        return -ENOTSUP;

    if (access("/dev/hidg0", F_OK) != 0) {
        int rc = build_gadget();
        if (rc != 0) return rc;
        for (int i = 0; i < 50 && access("/dev/hidg0", F_OK) != 0; i++)
            usleep(20 * 1000);          /* wait up to ~1 s for the node */
    }

    int fd = open("/dev/hidg0", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -errno;
    g_hidg = fd;
    return 0;
}

int hal_usb_hid_write(const uint8_t *report, size_t len)
{
    if (g_hidg < 0) return -EPERM;
    if (!report || len == 0) return -EINVAL;
    for (int tries = 0; tries < 100; tries++) {
        ssize_t n = write(g_hidg, report, len);
        if (n == (ssize_t)len) return 0;
        if (n < 0 && errno == EAGAIN) { usleep(2 * 1000); continue; }
        if (n < 0 && errno == EINTR) continue;
        return n < 0 ? -errno : -EIO;
    }
    return -EAGAIN;
}

int hal_usb_gadget_disable(void)
{
    if (g_hidg >= 0) { close(g_hidg); g_hidg = -1; }
    return 0;
}
