/* modmgr.h - Module Manager: discovers modules under /data/modules, starts
 * each in an isolated vipera-runner process, tracks state, and enforces the
 * watchdog/timeouts and "one active module" policy. */
#ifndef VIPERA_MODMGR_H
#define VIPERA_MODMGR_H
#include <poll.h>
#include <sys/types.h>
#include "vipera/module.h"

#define MM_LOG_LINES 8

typedef struct {
    /* from manifest.toml */
    char name[64], version[32], category[32], description[128];
    char legal[32], radio[32], caps[256], buses[256], gpio[128], hw[256];
    int  abi, ram_mb, timeout_s, heartbeat_s;
    char dir[384], so_path[512];
    int  valid;                 /* manifest parsed and module.so exists */
    char invalid_reason[96];

    /* from index.toml */
    int  enabled, order;
    int  gated;                 /* can transmit/emulate: start needs confirmation */

    /* runtime */
    vp_state_t state;
    int  progress;
    char status_text[64];
    pid_t pid;
    int  fd;                    /* status pipe from the runner (fd 3 there) */
    int  in_fd;                 /* data pipe to the runner (fd 4 there)     */
    char *rbuf;                 /* line buffer, allocated while running     */
    size_t rlen;
    int  has_ui;                /* <dir>/web/ui.js exists (phone-side code) */
    double t_start, t_last_hb, t_stop_req;
    int  kill_reason;           /* 0 none, 1 watchdog, 2 stop-grace */
    int  exit_rc, crashes;
    char log[MM_LOG_LINES][128];
    int  log_head, log_n;
} module_t;

void        mm_init(void);
int         mm_rescan(void);            /* returns module count */
int         mm_count(void);
module_t   *mm_at(int i);
module_t   *mm_find(const char *name);
int         mm_active_count(void);
int         mm_start(const char *name, int confirmed, char *err, size_t errlen);
int         mm_stop(const char *name);  /* NULL = all */
void        mm_stop_all_blocking(int grace_s);
int         mm_set_enabled(const char *name, int enabled);
int         mm_fill_pollfds(struct pollfd *p, int max);
void        mm_handle_fd(int fd);
void        mm_reap(void);
void        mm_tick(void);              /* watchdog, call every ~250 ms */
int         mm_take_changed(void);      /* UI redraw flag */
int         mm_take_changed_ev(void);   /* same, separate flag for the phone event stream */
/* send one message to a running module's VP_RECV queue.
 * 0, -ENOENT, -ESRCH (not running), -EINVAL (channel), -EMSGSIZE, -EAGAIN (queue full) */
int         mm_send(const char *name, const char *channel, const void *data, size_t len);
/* called for every VP_PUBLISH: payload stays base64 (passed straight to SSE) */
typedef void (*mm_publish_hook_t)(const char *module, const char *channel, const char *b64);
void        mm_set_publish_hook(mm_publish_hook_t fn);
const char *mm_state_name(vp_state_t s);
const char *mm_state_short(vp_state_t s);
#endif
