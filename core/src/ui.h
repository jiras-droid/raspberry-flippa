/* ui.h - button/LCD menu. Renders text to a tty (HDMI console, or an SPI
 * LCD that fbcon is mapped to) and reads keys from evdev (gpio-key overlay,
 * USB keyboard) and optionally the tty itself. */
#ifndef FLIPPA_UI_H
#define FLIPPA_UI_H
#include <poll.h>
#include "flippa/hal.h"

int  ui_init(void);
void ui_shutdown(void);
int  ui_fill_pollfds(struct pollfd *p, int max);
int  ui_handle_fd(int fd);   /* 1 if fd was a UI input */
void ui_key(fz_key_t k);
void ui_render(int force);
void ui_tick(void);          /* every 100 ms: animations, game, refresh */
fz_key_t ui_key_from_name(const char *s);
#endif
