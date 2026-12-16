#ifndef VIPERA_MODMGR_H
#define VIPERA_MODMGR_H
#include <poll.h>
#include <sys/types.h>
#include "vipera/module.h"

#define MM_LOG_LINES 8

typedef struct {

    char name[64], version[32], category[32], description[128];
    char legal[32], radio[32], caps[256], buses[256], gpio[128], hw[256];
    int  abi, ram_mb, timeout_s, heartbeat_s;
    char dir[384], so_path[512];
    int  valid;
    char invalid_reason[96];

    int  enabled, order;

    vp_state_t state;
    int  progress;
    char status_text[64];
    pid_t pid;
    int  fd;
    int  in_fd;
    char *rbuf;
    size_t rlen;
    int  has_ui;
    double t_start, t_last_hb, t_stop_req;
    int  kill_reason;
    int  exit_rc, crashes;
    char log[MM_LOG_LINES][128];
    int  log_head, log_n;
} module_t;

void        mm_init(void);
int         mm_rescan(void);
int         mm_count(void);
module_t   *mm_at(int i);
module_t   *mm_find(const char *name);
int         mm_active_count(void);
int         mm_start(const char *name, int confirmed, char *err, size_t errlen);
int         mm_stop(const char *name);
void        mm_stop_all_blocking(int grace_s);
int         mm_set_enabled(const char *name, int enabled);
int         mm_fill_pollfds(struct pollfd *p, int max);
void        mm_handle_fd(int fd);
void        mm_reap(void);
void        mm_tick(void);
int         mm_take_changed(void);
int         mm_take_changed_ev(void);

int         mm_send(const char *name, const char *channel, const void *data, size_t len);

typedef void (*mm_publish_hook_t)(const char *module, const char *channel, const char *b64);
void        mm_set_publish_hook(mm_publish_hook_t fn);
const char *mm_state_name(vp_state_t s);
const char *mm_state_short(vp_state_t s);
#endif
