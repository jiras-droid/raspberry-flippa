/* core.h - shared core configuration and small helpers. */
#ifndef FLIPPA_CORE_H
#define FLIPPA_CORE_H
#include <stddef.h>

#define FLIPPA_VERSION "0.1.0"

typedef struct {
    char data_dir[256];      /* /data                                  */
    char modules_dir[300];   /* /data/modules                          */
    char runner[300];        /* /usr/lib/flippa/flippa-runner          */
    char ctl_sock[300];      /* /run/flippa/ctl.sock                   */
    char autostart[64];      /* module started at boot, "" = none      */
    int  max_active;         /* "one active module at a time" = 1      */
    int  start_timeout_s;    /* init() must finish within this         */
    int  stop_grace_s;       /* SIGTERM -> SIGKILL delay               */
    int  default_heartbeat_s;/* used when manifest omits heartbeat_s   */
    int  quarantine_after;   /* crashes/timeouts before auto-disable   */
    int  module_mem_mb;      /* RLIMIT_AS per module, 0 = off          */
    int  safe_mode;          /* no autostart                           */

    char ui_tty[128];        /* /dev/tty1, or "-" for stdin/stdout     */
    char ui_input[128];      /* "auto" (scan evdev), "none", or a path */
    int  ui_keyboard_tty;    /* read arrow keys from the tty too       */
    int  ui_cols, ui_rows;   /* text grid; 16x8 for a 128x128 LCD      */
    int  ui_enabled;
    int  ui_color;           /* ANSI colours on the tty                */
    int  ui_splash;          /* boot animation                         */

    int  http_enabled;
    char http_bind[64];
    int  http_port;
    char http_token[128];    /* optional shared secret, "" = none      */
    char http_web_dir[256];  /* phone web app files                    */
} core_cfg_t;

extern core_cfg_t g_cfg;

double now_s(void);          /* CLOCK_MONOTONIC seconds */
void   mkdir_p(const char *path);

/* system info for the UI "about" screen and the phone app */
typedef struct {
    double temp_c;           /* -1 if unknown */
    long   uptime_s;
    long   mem_total_mb, mem_avail_mb;
    double load1;
    char   ips[160];         /* "wlan0 10.42.0.1, eth0 192.168.1.5" */
    char   hostname[64];
} sysinfo_t;
void sysinfo_read(sysinfo_t *s);

/* growable string for command replies */
typedef struct { char *buf; size_t len, cap; } sbuf_t;
void sb_printf(sbuf_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sb_free(sbuf_t *b);

/* cmd.c: one command line in, text reply out (shared by ctl socket + HTTP) */
int  cmd_exec(const char *line, sbuf_t *out);
#endif
