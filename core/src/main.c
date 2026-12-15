/* main.c - vipera core daemon.
 *
 *   vipera [-c extra.conf] [--dev DIR] [--no-ui] [--no-http]
 *
 * Config is layered: /etc/vipera/vipera.conf (read-only image defaults),
 * then /data/config/vipera.conf (your overrides), then any -c files.
 * --dev DIR runs everything under DIR (for testing on a PC): data in DIR,
 * UI on this terminal, runner next to this binary.
 *
 * Single-threaded poll() loop:
 *   signalfd  SIGCHLD -> reap modules, SIGTERM/INT -> shutdown, SIGHUP -> rescan
 *   timerfd   100 ms   -> module watchdog, UI animation/refresh, systemd watchdog ping
 *   module status pipes, UI input devices, control socket, HTTP
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <unistd.h>

#include "conf.h"
#include "core.h"
#include "log.h"
#include "modmgr.h"
#include "server.h"
#include "ui.h"

core_cfg_t g_cfg;

/* ---- systemd notify, without linking libsystemd ------------------------- */
static void sd_notify_msg(const char *msg)
{
    const char *path = getenv("NOTIFY_SOCKET");
    if (!path || !*path) return;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    struct sockaddr_un su = { .sun_family = AF_UNIX };
    size_t len = strlen(path);
    if (len >= sizeof su.sun_path) { close(fd); return; }
    memcpy(su.sun_path, path, len);
    if (su.sun_path[0] == '@') su.sun_path[0] = 0;   /* abstract namespace */
    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&su,
           (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len));
    close(fd);
}

static void cfg_defaults(void)
{
    memset(&g_cfg, 0, sizeof g_cfg);
    snprintf(g_cfg.data_dir, sizeof g_cfg.data_dir, "/data");
    snprintf(g_cfg.runner, sizeof g_cfg.runner, "/usr/lib/vipera/vipera-runner");
    snprintf(g_cfg.ctl_sock, sizeof g_cfg.ctl_sock, "/run/vipera/ctl.sock");
    g_cfg.max_active = 1;
    g_cfg.start_timeout_s = 10;
    g_cfg.stop_grace_s = 3;
    g_cfg.default_heartbeat_s = 0;
    g_cfg.quarantine_after = 3;
    snprintf(g_cfg.ui_tty, sizeof g_cfg.ui_tty, "/dev/tty1");
    snprintf(g_cfg.ui_input, sizeof g_cfg.ui_input, "auto");
    g_cfg.ui_cols = 16;
    g_cfg.ui_rows = 8;
    g_cfg.ui_enabled = 1;
    g_cfg.ui_color = 1;
    g_cfg.ui_splash = 1;
    snprintf(g_cfg.http_web_dir, sizeof g_cfg.http_web_dir, "/usr/share/vipera/web");
    g_cfg.http_enabled = 1;
    snprintf(g_cfg.http_bind, sizeof g_cfg.http_bind, "127.0.0.1");
    g_cfg.http_port = 8080;
}

#define S(field, key) do { const char *v_ = conf_get(c, key, NULL); \
        if (v_) snprintf(g_cfg.field, sizeof g_cfg.field, "%s", v_); } while (0)
#define I(field, key) g_cfg.field = (int)conf_get_int(c, key, g_cfg.field)
#define B(field, key) g_cfg.field = conf_get_bool(c, key, g_cfg.field)
static void cfg_apply(conf_t *c)
{
    S(data_dir, "core.data_dir");
    S(runner, "core.runner");
    S(ctl_sock, "core.ctl_socket");
    S(autostart, "core.autostart");
    I(max_active, "core.max_active");
    I(start_timeout_s, "watchdog.start_timeout_s");
    I(stop_grace_s, "watchdog.stop_grace_s");
    I(default_heartbeat_s, "watchdog.default_heartbeat_s");
    I(quarantine_after, "watchdog.quarantine_after");
    I(module_mem_mb, "watchdog.module_mem_mb");
    B(ui_enabled, "ui.enabled");
    S(ui_tty, "ui.tty");
    S(ui_input, "ui.input");
    B(ui_keyboard_tty, "ui.keyboard_tty");
    B(ui_color, "ui.color");
    B(ui_splash, "ui.splash");
    S(http_web_dir, "http.web_dir");
    I(ui_cols, "ui.cols");
    I(ui_rows, "ui.rows");
    B(http_enabled, "http.enabled");
    S(http_bind, "http.bind");
    I(http_port, "http.port");
    S(http_token, "http.token");
    if (g_cfg.max_active < 1) g_cfg.max_active = 1;
    if (g_cfg.ui_cols < 8) g_cfg.ui_cols = 8;
    if (g_cfg.ui_rows < 3) g_cfg.ui_rows = 3;
}

/* Safe mode: no autostart. Triggered by a flag file you can create from
 * Windows on the FAT boot partition, by /data/config/SAFE_MODE, or by the
 * core failing to stay up for 60 s on 3 boots in a row. */
static int g_bootcount_reset_done;
static char g_bootcount_path[400];

static void check_safe_mode(void)
{
    const char *flags[] = { "/boot/firmware/vipera-safe", "/boot/firmware/vipera-safe.txt", NULL };
    char p[400];
    for (int i = 0; flags[i]; i++)
        if (access(flags[i], F_OK) == 0) g_cfg.safe_mode = 1;
    snprintf(p, sizeof p, "%s/config/SAFE_MODE", g_cfg.data_dir);
    if (access(p, F_OK) == 0) g_cfg.safe_mode = 1;

    snprintf(g_bootcount_path, sizeof g_bootcount_path, "%s/config/.bootcount", g_cfg.data_dir);
    int count = 0;
    FILE *f = fopen(g_bootcount_path, "r");
    if (f) { if (fscanf(f, "%d", &count) != 1) count = 0; fclose(f); }
    count++;
    if ((f = fopen(g_bootcount_path, "w"))) { fprintf(f, "%d\n", count); fclose(f); }
    if (count > 3) {
        g_cfg.safe_mode = 1;
        LOGW("core restarted %d times without 60 s of uptime -> safe mode", count - 1);
    }
    if (g_cfg.safe_mode) LOGW("SAFE MODE: autostart disabled");
}

static void self_dir(char *out, size_t n)
{
    char exe[PATH_MAX];
    ssize_t r = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (r <= 0) { snprintf(out, n, "."); return; }
    exe[r] = 0;
    char *s = strrchr(exe, '/');
    if (s) *s = 0;
    snprintf(out, n, "%s", exe);
}

static void usage(const char *a)
{
    fprintf(stderr, "usage: %s [-c file.conf] [--dev DIR] [--no-ui] [--no-http] [--version]\n", a);
}

int main(int argc, char **argv)
{
    cfg_defaults();
    const char *extra[8];
    int nextra = 0, no_ui = 0, no_http = 0;
    const char *dev = NULL;
    static const struct option lo[] = {
        {"dev", required_argument, 0, 'd'}, {"no-ui", no_argument, 0, 'u'},
        {"no-http", no_argument, 0, 'h'}, {"version", no_argument, 0, 'v'}, {0, 0, 0, 0}
    };
    int o;
    while ((o = getopt_long(argc, argv, "c:", lo, NULL)) != -1) {
        if (o == 'c' && nextra < 8) extra[nextra++] = optarg;
        else if (o == 'd') dev = optarg;
        else if (o == 'u') no_ui = 1;
        else if (o == 'h') no_http = 1;
        else if (o == 'v') { printf("vipera %s (abi %d.%d)\n", VIPERA_VERSION, VP_ABI_MAJOR, VP_ABI_MINOR); return 0; }
        else { usage(argv[0]); return 2; }
    }

    conf_t *c = conf_new();
    if (dev) {
        char sd[PATH_MAX];
        self_dir(sd, sizeof sd);
        snprintf(g_cfg.data_dir, sizeof g_cfg.data_dir, "%s", dev);
        snprintf(g_cfg.runner, sizeof g_cfg.runner, "%s/vipera-runner", sd);
        snprintf(g_cfg.http_web_dir, sizeof g_cfg.http_web_dir, "%s/../web", sd);
        snprintf(g_cfg.ctl_sock, sizeof g_cfg.ctl_sock, "%s/run/ctl.sock", dev);
        snprintf(g_cfg.ui_tty, sizeof g_cfg.ui_tty, "-");
        snprintf(g_cfg.ui_input, sizeof g_cfg.ui_input, "none");
        g_cfg.ui_keyboard_tty = 1;
        g_cfg.ui_cols = 32;
        g_cfg.ui_rows = 12;
        char p[PATH_MAX];
        snprintf(p, sizeof p, "%s/config/vipera.conf", dev);
        conf_load_file(c, p);
    } else {
        conf_load_file(c, "/etc/vipera/vipera.conf");
        char p[PATH_MAX];
        conf_t *tmp = conf_new();
        conf_load_file(tmp, "/etc/vipera/vipera.conf");
        const char *dd = conf_get(tmp, "core.data_dir", "/data");
        snprintf(p, sizeof p, "%s/config/vipera.conf", dd);
        conf_free(tmp);
        conf_load_file(c, p);
    }
    for (int i = 0; i < nextra; i++)
        if (conf_load_file(c, extra[i]) != 0) fprintf(stderr, "warning: cannot read %s\n", extra[i]);
    cfg_apply(c);
    conf_free(c);
    if (no_ui || (!dev && !isatty(STDIN_FILENO) && !strcmp(g_cfg.ui_tty, "-"))) g_cfg.ui_enabled = 0;
    if (no_http) g_cfg.http_enabled = 0;

    snprintf(g_cfg.modules_dir, sizeof g_cfg.modules_dir, "%s/modules", g_cfg.data_dir);
    const char *sub[] = { "modules", "captures", "config", "config/modules", "logs", "logs/modules" };
    for (size_t i = 0; i < sizeof sub / sizeof sub[0]; i++) {
        char p[PATH_MAX];
        snprintf(p, sizeof p, "%s/%s", g_cfg.data_dir, sub[i]);
        mkdir_p(p);
    }
    char corelog[PATH_MAX];
    snprintf(corelog, sizeof corelog, "%s/logs/core.log", g_cfg.data_dir);
    log_init(corelog, 1024 * 1024, L_INFO);
    if (dev && g_cfg.ui_enabled && !freopen("/dev/null", "w", stderr)) return 1; /* keep the terminal for the UI */
    LOGI("vipera %s starting (abi %d.%d), data=%s", VIPERA_VERSION, VP_ABI_MAJOR, VP_ABI_MINOR, g_cfg.data_dir);
    check_safe_mode();

    /* signals via signalfd */
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGCHLD);
    sigaddset(&set, SIGTERM);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGHUP);
    sigprocmask(SIG_BLOCK, &set, NULL);
    signal(SIGPIPE, SIG_IGN);
    int sfd = signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK);
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    struct itimerspec its = { { 0, 100000000 }, { 0, 100000000 } };
    timerfd_settime(tfd, 0, &its, NULL);

    mm_init();
    server_init();
    ui_init();

    if (g_cfg.autostart[0] && !g_cfg.safe_mode) {
        char err[160];
        if (mm_start(g_cfg.autostart, 1, err, sizeof err) != 0)
            LOGW("autostart %s: %s", g_cfg.autostart, err);
    }

    sd_notify_msg("READY=1\nSTATUS=vipera running");
    const char *wd = getenv("WATCHDOG_USEC");
    double wd_interval = wd ? atof(wd) / 1e6 / 2 : 0, wd_last = 0;
    double started = now_s();

    int running = 1;
    while (running) {
        struct pollfd p[64];
        int n = 0;
        p[n].fd = sfd; p[n].events = POLLIN; n++;
        p[n].fd = tfd; p[n].events = POLLIN; n++;
        n += server_fill_pollfds(p + n, 64 - n);
        n += ui_fill_pollfds(p + n, 64 - n);
        n += mm_fill_pollfds(p + n, 64 - n);
        if (poll(p, (nfds_t)n, 1000) < 0 && errno != EINTR) { LOGE("poll: %s", strerror(errno)); break; }

        for (int i = 0; i < n; i++) {
            if (!p[i].revents) continue;
            int fd = p[i].fd;
            if (fd == sfd) {
                struct signalfd_siginfo si;
                while (read(sfd, &si, sizeof si) == sizeof si) {
                    if (si.ssi_signo == SIGCHLD) mm_reap();
                    else if (si.ssi_signo == SIGHUP) mm_rescan();
                    else running = 0;
                }
            } else if (fd == tfd) {
                uint64_t exp;
                ssize_t r = read(tfd, &exp, sizeof exp);
                (void)r;
                mm_tick();
                ui_tick();
                server_tick();
                double t = now_s();
                if (wd_interval > 0 && t - wd_last >= wd_interval) { sd_notify_msg("WATCHDOG=1"); wd_last = t; }
                if (!g_bootcount_reset_done && t - started > 60) {
                    FILE *f = fopen(g_bootcount_path, "w");
                    if (f) { fputs("0\n", f); fclose(f); }
                    g_bootcount_reset_done = 1;
                }
            } else if (server_handle_fd(fd)) {
                /* handled */
            } else if (!ui_handle_fd(fd)) {
                mm_handle_fd(fd);
            }
        }
    }

    LOGI("shutting down");
    sd_notify_msg("STOPPING=1");
    mm_stop_all_blocking(g_cfg.stop_grace_s);
    FILE *bc = fopen(g_bootcount_path, "w");   /* clean exit is not a boot failure */
    if (bc) { fputs("0\n", bc); fclose(bc); }
    ui_shutdown();
    server_shutdown();
    return 0;
}
