/* Input HAL - Linux evdev. Scans /dev/input/event* once, then returns the
 * next key press (EV_KEY, value 1) within the timeout. The Waveshare LCD HAT
 * buttons/joystick appear here via the gpio-keys overlay; a USB keyboard too.
 * Set VP_INPUT_DEV to pin a single device. */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/input.h>
#include "hal_internal.h"

#define MAX_DEV 16
static int g_fds[MAX_DEV];
static int g_nfd = -1;

static void open_all(void)
{
    g_nfd = 0;
    const char *pin = getenv("VP_INPUT_DEV");
    if (pin && *pin) {
        int fd = open(pin, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) g_fds[g_nfd++] = fd;
        return;
    }
    DIR *d = opendir("/dev/input");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && g_nfd < MAX_DEV) {
        if (strncmp(e->d_name, "event", 5) != 0) continue;
        char path[300];
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) g_fds[g_nfd++] = fd;
    }
    closedir(d);
}

static vp_key_t map_code(int code)
{
    switch (code) {
    case KEY_UP:        return VP_KEY_UP;
    case KEY_DOWN:      return VP_KEY_DOWN;
    case KEY_LEFT:      return VP_KEY_LEFT;
    case KEY_RIGHT:     return VP_KEY_RIGHT;
    case KEY_ENTER:
    case KEY_KPENTER:
    case KEY_SPACE:     return VP_KEY_OK;
    case KEY_ESC:
    case KEY_BACKSPACE: return VP_KEY_BACK;
    case KEY_A:         return VP_KEY_AUX1;
    case KEY_B:         return VP_KEY_AUX2;
    case KEY_C:         return VP_KEY_AUX3;
    default:            return VP_KEY_NONE;
    }
}

int hal_input_wait(vp_key_t *key, int timeout_ms)
{
    if (!key) return -EINVAL;
    *key = VP_KEY_NONE;
    if (g_nfd < 0) open_all();
    if (g_nfd == 0) return -ENODEV;

    struct pollfd p[MAX_DEV];
    for (int i = 0; i < g_nfd; i++) { p[i].fd = g_fds[i]; p[i].events = POLLIN; }

    int pr = poll(p, (nfds_t)g_nfd, timeout_ms);
    if (pr < 0) return -errno;
    if (pr == 0) return 0;              /* timeout, VP_KEY_NONE */

    for (int i = 0; i < g_nfd; i++) {
        if (!(p[i].revents & POLLIN)) continue;
        struct input_event ev;
        ssize_t n;
        while ((n = read(p[i].fd, &ev, sizeof ev)) == (ssize_t)sizeof ev) {
            if (ev.type == EV_KEY && ev.value == 1) {
                vp_key_t k = map_code(ev.code);
                if (k != VP_KEY_NONE) { *key = k; return 0; }
            }
        }
    }
    return 0;
}
