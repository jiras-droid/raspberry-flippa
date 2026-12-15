#ifndef VIPERA_SERVER_H
#define VIPERA_SERVER_H
#include <poll.h>
int  server_init(void);
void server_shutdown(void);
int  server_fill_pollfds(struct pollfd *p, int max);
int  server_handle_fd(int fd);   /* 1 if fd was ours */
void server_tick(void);         /* every 100 ms: event-stream hints + keepalive */
#endif
