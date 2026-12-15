/* cmd.c - text command interpreter shared by the control socket
 * (viperactl) and the HTTP endpoint. Keep commands one line. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "modmgr.h"
#include "ui.h"

static void print_module(sbuf_t *o, module_t *m, int detail)
{
    if (!detail) {
        sb_printf(o, "%-20s %-9s %4d%%  %-8s %-10s %-12s %s\n", m->name, mm_state_name(m->state),
                  m->progress < 0 ? 0 : m->progress, m->version, m->category, m->legal,
                  !m->valid ? m->invalid_reason : m->enabled ? "" : "disabled");
        return;
    }
    sb_printf(o, "name:        %s\nversion:     %s\ncategory:    %s\ndescription: %s\n"
                 "state:       %s\nprogress:    %d\nstatus:      %s\nlegal:       %s\n"
                 "radio:       %s\nhardware:    %s\nbuses:       %s\ngpio:        %s\n"
                 "caps:        %s\nram_mb:      %d\ntimeout_s:   %d\nheartbeat_s: %d\n"
                 "enabled:     %s\nvalid:       %s%s%s\ncrashes:     %d\npid:         %d\n"
                 "last log:\n",
              m->name, m->version, m->category, m->description, mm_state_name(m->state),
              m->progress, m->status_text, m->legal, m->radio, m->hw, m->buses, m->gpio,
              m->caps, m->ram_mb, m->timeout_s, m->heartbeat_s, m->enabled ? "yes" : "no",
              m->valid ? "yes" : "no", m->valid ? "" : " - ", m->valid ? "" : m->invalid_reason,
              m->crashes, (int)m->pid);
    for (int i = 0; i < m->log_n; i++) {
        int idx = (m->log_head - m->log_n + i + MM_LOG_LINES) % MM_LOG_LINES;
        sb_printf(o, "  %s\n", m->log[idx]);
    }
}

static void js(sbuf_t *o, const char *s)   /* JSON string */
{
    sb_printf(o, "\"");
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') sb_printf(o, "\\%c", ch);
        else if (ch < 0x20) sb_printf(o, "\\u%04x", ch);
        else sb_printf(o, "%c", ch);
    }
    sb_printf(o, "\"");
}

/* Whole device state for the phone app: GET /api/state.json */
static void cmd_json(sbuf_t *o)
{
    sysinfo_t s;
    sysinfo_read(&s);
    sb_printf(o, "{\"version\":");
    js(o, VIPERA_VERSION);
    sb_printf(o, ",\"abi\":\"%d.%d\",\"safe_mode\":%s,\"active\":%d,\"max_active\":%d,",
              VP_ABI_MAJOR, VP_ABI_MINOR, g_cfg.safe_mode ? "true" : "false",
              mm_active_count(), g_cfg.max_active);
    sb_printf(o, "\"sys\":{\"host\":");
    js(o, s.hostname);
    sb_printf(o, ",\"temp_c\":%.1f,\"uptime_s\":%ld,\"mem_total_mb\":%ld,\"mem_avail_mb\":%ld,"
                 "\"load1\":%.2f,\"ips\":", s.temp_c, s.uptime_s, s.mem_total_mb, s.mem_avail_mb, s.load1);
    js(o, s.ips);
    sb_printf(o, ",\"battery_pct\":null},\"modules\":[");
    for (int i = 0; i < mm_count(); i++) {
        module_t *m = mm_at(i);
        sb_printf(o, "%s{\"name\":", i ? "," : "");
        js(o, m->name);
        sb_printf(o, ",\"version\":"); js(o, m->version);
        sb_printf(o, ",\"category\":"); js(o, m->category);
        sb_printf(o, ",\"description\":"); js(o, m->description);
        sb_printf(o, ",\"state\":"); js(o, mm_state_name(m->state));
        sb_printf(o, ",\"progress\":%d,\"status\":", m->progress);
        js(o, m->status_text);
        sb_printf(o, ",\"legal\":"); js(o, m->legal);
        sb_printf(o, ",\"radio\":"); js(o, m->radio);
        sb_printf(o, ",\"hardware\":"); js(o, m->hw);
        sb_printf(o, ",\"caps\":"); js(o, m->caps);
        sb_printf(o, ",\"enabled\":%s,\"valid\":%s,\"reason\":", m->enabled ? "true" : "false",
                  m->valid ? "true" : "false");
        js(o, m->invalid_reason);
        sb_printf(o, ",\"ui\":%s,\"gated\":%s,\"crashes\":%d,\"log\":[", m->has_ui ? "true" : "false", m->gated ? "true" : "false", m->crashes);
        for (int k = 0; k < m->log_n; k++) {
            int idx = (m->log_head - m->log_n + k + MM_LOG_LINES) % MM_LOG_LINES;
            if (k) sb_printf(o, ",");
            js(o, m->log[idx]);
        }
        sb_printf(o, "]}");
    }
    sb_printf(o, "]}\n");
}

int cmd_exec(const char *line, sbuf_t *o)
{
    char buf[256], *argv[4] = { 0 };
    int argc = 0;
    snprintf(buf, sizeof buf, "%s", line);
    for (char *save, *t = strtok_r(buf, " \t\r\n", &save); t && argc < 4;
         t = strtok_r(NULL, " \t\r\n", &save))
        argv[argc++] = t;
    if (!argc || !strcmp(argv[0], "help")) {
        sb_printf(o, "commands: list | status [name] | start <name> | stop [name] | rescan |\n"
                     "          enable <name> | disable <name> | logs <name> | key <up|down|left|right|ok|back> |\n"
                     "          version | json\n");
        return 0;
    }
    const char *c = argv[0], *a = argv[1];
    if (!strcmp(c, "state.json") || !strcmp(c, "json")) {
        cmd_json(o);
    } else if (!strcmp(c, "version")) {
        sb_printf(o, "vipera %s abi %d.%d%s\n", VIPERA_VERSION, VP_ABI_MAJOR, VP_ABI_MINOR,
                  g_cfg.safe_mode ? " SAFE-MODE" : "");
    } else if (!strcmp(c, "list")) {
        for (int i = 0; i < mm_count(); i++) print_module(o, mm_at(i), 0);
        if (!mm_count()) sb_printf(o, "(no modules in %s)\n", g_cfg.modules_dir);
    } else if (!strcmp(c, "status")) {
        if (a) {
            module_t *m = mm_find(a);
            if (!m) { sb_printf(o, "ERR no such module\n"); return -1; }
            print_module(o, m, 1);
        } else {
            sb_printf(o, "vipera %s%s, %d module(s), %d active (max %d)\n", VIPERA_VERSION,
                      g_cfg.safe_mode ? " SAFE-MODE" : "", mm_count(), mm_active_count(),
                      g_cfg.max_active);
            for (int i = 0; i < mm_count(); i++) {
                module_t *m = mm_at(i);
                if (m->state != VP_STATE_IDLE && m->state != VP_STATE_DISABLED)
                    sb_printf(o, "  %s: %s %s\n", m->name, mm_state_name(m->state), m->status_text);
            }
        }
    } else if (!strcmp(c, "start") && a) {
        char err[200];
        int confirmed = argv[2] && !strcmp(argv[2], "confirm");
        if (mm_start(a, confirmed, err, sizeof err) != 0) { sb_printf(o, "ERR %s\n", err); return -1; }
        sb_printf(o, "OK starting %s\n", a);
    } else if (!strcmp(c, "stop")) {
        int n = mm_stop(a);
        if (n < 0) { sb_printf(o, "ERR not running\n"); return -1; }
        sb_printf(o, "OK stopping %d module(s)\n", n);
    } else if (!strcmp(c, "rescan")) {
        sb_printf(o, "OK %d module(s)\n", mm_rescan());
    } else if ((!strcmp(c, "enable") || !strcmp(c, "disable")) && a) {
        if (mm_set_enabled(a, c[0] == 'e') != 0) { sb_printf(o, "ERR no such module\n"); return -1; }
        sb_printf(o, "OK %sd %s\n", c, a);
    } else if (!strcmp(c, "logs") && a) {
        char path[512];
        snprintf(path, sizeof path, "%s/logs/modules/%s.log", g_cfg.data_dir, a);
        FILE *f = fopen(path, "r");
        if (!f) { sb_printf(o, "ERR no log for %s\n", a); return -1; }
        /* last ~40 lines */
        char lines[40][256];
        int n = 0;
        while (fgets(lines[n % 40], sizeof lines[0], f)) n++;
        fclose(f);
        for (int i = n > 40 ? n - 40 : 0; i < n; i++) sb_printf(o, "%s", lines[i % 40]);
    } else if (!strcmp(c, "key") && a) {
        vp_key_t k = ui_key_from_name(a);
        if (k == VP_KEY_NONE) { sb_printf(o, "ERR unknown key\n"); return -1; }
        ui_key(k);
        sb_printf(o, "OK\n");
    } else {
        sb_printf(o, "ERR unknown command (try 'help')\n");
        return -1;
    }
    return 0;
}
