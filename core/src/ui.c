/* ui.c - text menu UI.
 *
 * Output: ANSI text on a tty. On the device that is /dev/tty1, which shows
 * on HDMI, or on an SPI LCD when fbcon is mapped to its framebuffer
 * (fbcon=map:1 in cmdline.txt). Grid size comes from ui.cols / ui.rows.
 *
 * Input: Linux evdev. HAT buttons become key events through the gpio-key
 * device-tree overlay, so the same code serves HAT joysticks and USB
 * keyboards. Optionally also arrow keys typed on the tty (dev mode / SSH).
 *
 * Keys: UP/DOWN select, OK start/stop, RIGHT details, LEFT/BACK back,
 *       AUX1 rescan.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <termios.h>
#include <unistd.h>

#include "core.h"
#include "log.h"
#include "modmgr.h"
#include "ui.h"

#define MAX_EVDEV 8

static int g_out = -1, g_in = -1;
static int g_ev[MAX_EVDEV], g_nev;
static struct termios g_saved;
static int g_raw;
static int g_sel;
static int g_view;           /* 0 = list, 1 = detail */
static char g_flash[64];     /* one-line message shown in footer */
static double g_flash_until, g_last_render;

fz_key_t ui_key_from_name(const char *s)
{
    static const struct { const char *n; fz_key_t k; } map[] = {
        {"up", FZ_KEY_UP}, {"down", FZ_KEY_DOWN}, {"left", FZ_KEY_LEFT},
        {"right", FZ_KEY_RIGHT}, {"ok", FZ_KEY_OK}, {"enter", FZ_KEY_OK},
        {"back", FZ_KEY_BACK}, {"aux1", FZ_KEY_AUX1}, {"aux2", FZ_KEY_AUX2},
        {"aux3", FZ_KEY_AUX3},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!strcasecmp(s, map[i].n)) return map[i].k;
    return FZ_KEY_NONE;
}

static fz_key_t map_evdev(int code)
{
    switch (code) {
    case KEY_UP: return FZ_KEY_UP;
    case KEY_DOWN: return FZ_KEY_DOWN;
    case KEY_LEFT: return FZ_KEY_LEFT;
    case KEY_RIGHT: return FZ_KEY_RIGHT;
    case KEY_ENTER: case KEY_KPENTER: case KEY_SELECT: case KEY_OK: return FZ_KEY_OK;
    case KEY_ESC: case KEY_BACKSPACE: case KEY_BACK: return FZ_KEY_BACK;
    case KEY_F1: case KEY_1: return FZ_KEY_AUX1;
    case KEY_F2: case KEY_2: return FZ_KEY_AUX2;
    case KEY_F3: case KEY_3: return FZ_KEY_AUX3;
    default: return FZ_KEY_NONE;
    }
}

#define BITS_PER_LONG (sizeof(long) * 8)
#define TEST_BIT(b, arr) ((arr[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1)

static void open_evdev(void)
{
    g_nev = 0;
    if (!strcmp(g_cfg.ui_input, "none")) return;
    if (strcmp(g_cfg.ui_input, "auto") != 0) {
        int fd = open(g_cfg.ui_input, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) g_ev[g_nev++] = fd;
        else LOGW("ui: cannot open %s: %s", g_cfg.ui_input, strerror(errno));
        return;
    }
    for (int i = 0; i < 32 && g_nev < MAX_EVDEV; i++) {
        char p[64];
        snprintf(p, sizeof p, "/dev/input/event%d", i);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long keys[KEY_MAX / BITS_PER_LONG + 1];
        memset(keys, 0, sizeof keys);
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) >= 0 &&
            (TEST_BIT(KEY_UP, keys) || TEST_BIT(KEY_ENTER, keys))) {
            char name[64] = "?";
            ioctl(fd, EVIOCGNAME(sizeof name), name);
            LOGI("ui: input %s (%s)", p, name);
            g_ev[g_nev++] = fd;
        } else {
            close(fd);
        }
    }
    if (!g_nev) LOGI("ui: no evdev key devices found (buttons not configured yet?)");
}

int ui_init(void)
{
    if (!g_cfg.ui_enabled) return 0;
    if (!strcmp(g_cfg.ui_tty, "-")) {
        g_out = STDOUT_FILENO;
        g_in = STDIN_FILENO;
    } else {
        g_out = g_in = open(g_cfg.ui_tty, O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (g_out < 0) {
            LOGW("ui: cannot open %s: %s (UI disabled)", g_cfg.ui_tty, strerror(errno));
            g_cfg.ui_enabled = 0;
            return -1;
        }
    }
    if (g_cfg.ui_keyboard_tty && isatty(g_in) && tcgetattr(g_in, &g_saved) == 0) {
        struct termios t = g_saved;
        t.c_lflag &= ~(ICANON | ECHO);
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        tcsetattr(g_in, TCSANOW, &t);
        g_raw = 1;
    }
    ssize_t w = write(g_out, "\033[?25l", 6);   /* hide cursor */
    (void)w;
    open_evdev();
    ui_render(1);
    return 0;
}

void ui_shutdown(void)
{
    if (g_out < 0) return;
    ssize_t w = write(g_out, "\033[?25h\033[2J\033[H", 13);
    (void)w;
    if (g_raw) tcsetattr(g_in, TCSANOW, &g_saved);
    for (int i = 0; i < g_nev; i++) close(g_ev[i]);
}

int ui_fill_pollfds(struct pollfd *p, int max)
{
    int n = 0;
    if (!g_cfg.ui_enabled) return 0;
    if (g_raw && n < max) { p[n].fd = g_in; p[n].events = POLLIN; n++; }
    for (int i = 0; i < g_nev && n < max; i++) { p[n].fd = g_ev[i]; p[n].events = POLLIN; n++; }
    return n;
}

int ui_handle_fd(int fd)
{
    int mine = (g_raw && fd == g_in);
    for (int i = 0; i < g_nev; i++) mine |= (g_ev[i] == fd);
    if (!mine) return 0;
    if (g_raw && fd == g_in) {
        char b[16];
        ssize_t r = read(g_in, b, sizeof b);
        for (ssize_t i = 0; i < r; i++) {
            if (b[i] == 27 && i + 2 < r && b[i + 1] == '[') {
                char c = b[i + 2];
                i += 2;
                ui_key(c == 'A' ? FZ_KEY_UP : c == 'B' ? FZ_KEY_DOWN :
                       c == 'C' ? FZ_KEY_RIGHT : c == 'D' ? FZ_KEY_LEFT : FZ_KEY_NONE);
            } else if (b[i] == '\n' || b[i] == '\r' || b[i] == ' ') ui_key(FZ_KEY_OK);
            else if (b[i] == 127 || b[i] == 8 || b[i] == 'q' || b[i] == 27) ui_key(FZ_KEY_BACK);
            else if (b[i] == 'r') ui_key(FZ_KEY_AUX1);
            else if (b[i] == 'k') ui_key(FZ_KEY_UP);
            else if (b[i] == 'j') ui_key(FZ_KEY_DOWN);
        }
        return 1;
    }
    struct input_event ev[16];
    ssize_t r = read(fd, ev, sizeof ev);
    if (r < 0 && errno != EAGAIN) {
        /* device unplugged: drop it */
        for (int i = 0; i < g_nev; i++)
            if (g_ev[i] == fd) { close(fd); g_ev[i] = g_ev[--g_nev]; break; }
        return 1;
    }
    for (ssize_t i = 0; i < r / (ssize_t)sizeof ev[0]; i++) {
        if (ev[i].type != EV_KEY) continue;
        fz_key_t k = map_evdev(ev[i].code);
        /* press, plus auto-repeat for scrolling */
        if (ev[i].value == 1 || (ev[i].value == 2 && (k == FZ_KEY_UP || k == FZ_KEY_DOWN)))
            ui_key(k);
    }
    return 1;
}

static void flash(const char *msg)
{
    snprintf(g_flash, sizeof g_flash, "%s", msg);
    g_flash_until = now_s() + 3;
}

void ui_key(fz_key_t k)
{
    int n = mm_count();
    module_t *m = mm_at(g_sel);
    char err[160];
    switch (k) {
    case FZ_KEY_UP:    if (g_view == 0 && n) g_sel = (g_sel + n - 1) % n; break;
    case FZ_KEY_DOWN:  if (g_view == 0 && n) g_sel = (g_sel + 1) % n; break;
    case FZ_KEY_RIGHT: if (m) g_view = 1; break;
    case FZ_KEY_LEFT:
    case FZ_KEY_BACK:  g_view = 0; break;
    case FZ_KEY_AUX1:  mm_rescan(); flash("rescanned"); break;
    case FZ_KEY_OK:
        if (!m) break;
        if (m->state == FZ_STATE_RUNNING || m->state == FZ_STATE_STARTING) {
            mm_stop(m->name);
            flash("stopping");
        } else if (m->state == FZ_STATE_DISABLED) {
            mm_set_enabled(m->name, 1);
            flash("enabled");
        } else if (mm_start(m->name, err, sizeof err) != 0) {
            flash(err);
        } else {
            flash("started");
        }
        break;
    default: return;
    }
    ui_render(1);
}

/* Write one line clipped to the grid width */
static void line(sbuf_t *b, int *row, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void line(sbuf_t *b, int *row, const char *fmt, ...)
{
    if (*row >= g_cfg.ui_rows) return;
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if ((int)strlen(tmp) > g_cfg.ui_cols) tmp[g_cfg.ui_cols] = 0;
    sb_printf(b, "\033[%d;1H%s\033[K", *row + 1, tmp);
    (*row)++;
}

void ui_render(int force)
{
    if (!g_cfg.ui_enabled || g_out < 0) return;
    double t = now_s();
    int ch = mm_take_changed();
    if (!force && !ch && t - g_last_render < 1.0) return;
    g_last_render = t;

    int n = mm_count();
    if (g_sel >= n) g_sel = n ? n - 1 : 0;
    sbuf_t b = { 0 };
    int row = 0;
    sb_printf(&b, "\033[H");
    const char *footer = (t < g_flash_until) ? g_flash : (g_view ? "OK:run <:back" : "OK:run >:info");

    if (g_view == 0 || !mm_at(g_sel)) {
        line(&b, &row, "FLIPPA %s%s %d/%d", FLIPPA_VERSION, g_cfg.safe_mode ? " SAFE" : "",
             mm_active_count(), n);
        int body = g_cfg.ui_rows - 2;
        int first = g_sel >= body ? g_sel - body + 1 : 0;
        if (!n) line(&b, &row, " (no modules)");
        for (int i = first; i < n && i < first + body; i++) {
            module_t *m = mm_at(i);
            int namew = g_cfg.ui_cols - 7;
            if (namew < 4) namew = 4;
            line(&b, &row, "%c%-*.*s %5s", i == g_sel ? '>' : ' ', namew, namew, m->name,
                 m->valid ? mm_state_short(m->state) : "BAD");
        }
    } else {
        module_t *m = mm_at(g_sel);
        line(&b, &row, "%s %s", m->name, m->version);
        if (m->progress >= 0) line(&b, &row, "%s %d%%", mm_state_name(m->state), m->progress);
        else line(&b, &row, "%s", mm_state_name(m->state));
        if (m->status_text[0]) line(&b, &row, "%s", m->status_text);
        line(&b, &row, "legal:%s", m->legal);
        if (!m->valid) line(&b, &row, "!%s", m->invalid_reason);
        int room = g_cfg.ui_rows - 1 - row;
        int start = m->log_n > room ? m->log_n - room : 0;
        for (int i = start; i < m->log_n; i++) {
            int idx = (m->log_head - m->log_n + i + MM_LOG_LINES) % MM_LOG_LINES;
            line(&b, &row, "%s", m->log[idx]);
        }
    }
    while (row < g_cfg.ui_rows - 1) line(&b, &row, "%s", "");
    line(&b, &row, "%s", footer);
    ssize_t w = write(g_out, b.buf, b.len);
    (void)w;
    sb_free(&b);
}
