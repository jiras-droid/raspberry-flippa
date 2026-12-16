#ifndef VIPERA_UI_H
#define VIPERA_UI_H
#include <poll.h>
#include "vipera/hal.h"

int  ui_init(void);
void ui_shutdown(void);
int  ui_fill_pollfds(struct pollfd *p, int max);
int  ui_handle_fd(int fd);
void ui_key(vp_key_t k);
void ui_render(int force);
void ui_tick(void);
vp_key_t ui_key_from_name(const char *s);
#endif
