#ifndef VIPERA_CORE_H
#define VIPERA_CORE_H
#include <stddef.h>

#define VIPERA_VERSION "0.1.0"

typedef struct {
    char data_dir[256];
    char modules_dir[300];
    char runner[300];
    char ctl_sock[300];
    char autostart[64];
    int  max_active;
    int  start_timeout_s;
    int  stop_grace_s;
    int  default_heartbeat_s;
    int  quarantine_after;
    int  module_mem_mb;
    int  safe_mode;

    char ui_tty[128];
    char ui_input[128];
    int  ui_keyboard_tty;
    int  ui_cols, ui_rows;
    int  ui_enabled;
    int  ui_color;
    int  ui_splash;

    int  http_enabled;
    char http_bind[64];
    int  http_port;
    char http_token[128];
    char http_web_dir[256];
} core_cfg_t;

extern core_cfg_t g_cfg;

double now_s(void);
void   mkdir_p(const char *path);

typedef struct {
    double temp_c;
    long   uptime_s;
    long   mem_total_mb, mem_avail_mb;
    double load1;
    char   ips[160];
    char   hostname[64];
} sysinfo_t;
void sysinfo_read(sysinfo_t *s);

typedef struct { char *buf; size_t len, cap; } sbuf_t;
void sb_printf(sbuf_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sb_free(sbuf_t *b);

int  cmd_exec(const char *line, sbuf_t *out);
#endif
