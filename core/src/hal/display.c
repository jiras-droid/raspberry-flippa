/* Display HAL - STUB.
 * The core UI draws text on a tty (HDMI or an fbtft LCD mapped with fbcon).
 * For modules that need pixels, implement this on /dev/fb1 (mmap) or a DRM
 * dumb buffer, and pause the core UI while the module holds it. */
#include "hal_internal.h"
int hal_display_acquire(fz_display_info_t *info) { (void)info; return -ENOSYS; }
int hal_display_blit(int x, int y, int w, int h, const void *pixels) { (void)x; (void)y; (void)w; (void)h; (void)pixels; return -ENOSYS; }
int hal_display_release(void) { return -ENOSYS; }
