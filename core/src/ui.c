/* ui.c - on-device text UI.
 *
 * Output: a character canvas rendered with ANSI codes to a tty. On the device
 * that is /dev/tty1 (HDMI, or an SPI LCD when fbcon=map:1 is set), so the
 * kernel draws the glyphs and we need no graphics code. Grid = ui.cols x
 * ui.rows (16x8 for a 128x128 LCD).
 *
 * Input: Linux evdev (gpio-key overlay for HAT buttons, USB keyboards) and
 * optionally the tty itself (dev mode / SSH). The phone app can also inject
 * keys through the HTTP API.
 *
 * Screens: SPLASH (ASCII snake boot animation) -> LIST (modules grouped by
 * category + built-in apps) -> DETAIL / SNAKE (game) / ABOUT (system info).
 *
 * Keys: UP/DOWN select, OK start/stop/open, RIGHT details, LEFT/BACK back,
 *       AUX1 rescan.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "core.h"
#include "log.h"
#include "modmgr.h"
#include "ui.h"

#define MAX_EVDEV 8
#define CW 80          /* canvas limits */
#define CH 40

/* ---- colours -------------------------------------------------------------- */
enum { C_DEF, C_HI, C_GRN, C_BGRN, C_YEL, C_RED, C_CYN, C_DIM, C_INV, C_BAR, C_MAG, C__N };
static const char *g_ansi[C__N] = {
    "\033[0m", "\033[0;1m", "\033[0;32m", "\033[0;1;32m", "\033[0;1;33m", "\033[0;1;31m",
    "\033[0;36m", "\033[0;37m", "\033[0;30;42m", "\033[0;30;47m", "\033[0;1;35m",
};

static char g_cell[CH][CW];
static unsigned char g_col[CH][CW];
static int g_w, g_h;

static void cv_clear(void)
{
    memset(g_cell, ' ', sizeof g_cell);
    memset(g_col, C_DEF, sizeof g_col);
}

static void put(int x, int y, int col, const char *s)
{
    if (y < 0 || y >= g_h) return;
    for (; *s && x < g_w; s++, x++)
        if (x >= 0) { g_cell[y][x] = *s; g_col[y][x] = (unsigned char)col; }
}

static void putf(int x, int y, int col, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void putf(int x, int y, int col, const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    put(x, y, col, b);
}

static void fill_row(int y, int col)
{
    if (y < 0 || y >= g_h) return;
    memset(g_cell[y], ' ', (size_t)g_w);
    memset(g_col[y], col, (size_t)g_w);
}

static void center(int y, int col, const char *s)
{
    int x = (g_w - (int)strlen(s)) / 2;
    put(x < 0 ? 0 : x, y, col, s);
}

/* [####----] style bar */
static void bar(int x, int y, int w, int pct, int col)
{
    if (w < 3) return;
    int inner = w - 2, fill = pct < 0 ? 0 : (pct > 100 ? inner : pct * inner / 100);
    put(x, y, C_DIM, "[");
    for (int i = 0; i < inner; i++) put(x + 1 + i, y, i < fill ? col : C_DIM, i < fill ? "#" : "-");
    put(x + w - 1, y, C_DIM, "]");
}

/* ---- io state --------------------------------------------------------------- */
static int g_out = -1, g_in = -1;
static int g_ev[MAX_EVDEV], g_nev;
static struct termios g_saved;
static int g_raw;

/* ---- screens ------------------------------------------------------------- */
enum { S_SPLASH, S_LIST, S_DETAIL, S_SNAKE, S_ABOUT };
static int g_screen = S_SPLASH;
static int g_frame;                   /* ticks since start of current screen */
static unsigned g_tick;
static char g_flash[64];
static double g_flash_until;
static int g_dirty = 1;

/* menu rows: headers, modules, apps */
enum { R_HDR, R_MOD, R_APP };
enum { APP_SNAKE, APP_ABOUT };
typedef struct { int type, idx; char label[40]; } row_t;
static row_t g_rows[160];
static int g_nrows, g_sel = -1, g_scroll;
static char g_sel_name[64];           /* keep selection stable across rescans */
static int g_detail_mod = -1;

/* ---- helpers ------------------------------------------------------------- */
vp_key_t ui_key_from_name(const char *s)
{
    static const struct { const char *n; vp_key_t k; } map[] = {
        {"up", VP_KEY_UP}, {"down", VP_KEY_DOWN}, {"left", VP_KEY_LEFT},
        {"right", VP_KEY_RIGHT}, {"ok", VP_KEY_OK}, {"enter", VP_KEY_OK},
        {"back", VP_KEY_BACK}, {"aux1", VP_KEY_AUX1}, {"aux2", VP_KEY_AUX2},
        {"aux3", VP_KEY_AUX3},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!strcasecmp(s, map[i].n)) return map[i].k;
    return VP_KEY_NONE;
}

static void flash(const char *msg)
{
    snprintf(g_flash, sizeof g_flash, "%s", msg);
    g_flash_until = now_s() + 3;
    g_dirty = 1;
}

static void go(int screen) { g_screen = screen; g_frame = 0; g_dirty = 1; }

static const char *state_icon(const module_t *m, int *col)
{
    static const char spin[] = "|/-\\";
    static char s[2];
    if (!m->valid) { *col = C_RED; return "?"; }
    switch (m->state) {
    case VP_STATE_RUNNING: case VP_STATE_STARTING: case VP_STATE_STOPPING:
        *col = C_BGRN; s[0] = spin[(g_tick / 2) % 4]; s[1] = 0; return s;
    case VP_STATE_EXITED_OK: *col = C_GRN; return "+";
    case VP_STATE_FAILED:    *col = C_RED; return "!";
    case VP_STATE_CRASHED:   *col = C_RED; return "x";
    case VP_STATE_TIMEOUT:   *col = C_YEL; return "!";
    case VP_STATE_DISABLED:  *col = C_DIM; return "#";
    default:                 *col = C_DIM; return "-";
    }
}

static int state_col(vp_state_t s)
{
    switch (s) {
    case VP_STATE_RUNNING: case VP_STATE_STARTING: case VP_STATE_STOPPING:
    case VP_STATE_EXITED_OK: return C_BGRN;
    case VP_STATE_FAILED: case VP_STATE_CRASHED: return C_RED;
    case VP_STATE_TIMEOUT: return C_YEL;
    default: return C_DIM;
    }
}

static void build_rows(void)
{
    g_nrows = 0;
    int n = mm_count();
    /* group by category, categories in first-seen order (modules are sorted) */
    char cats[32][40];
    int ncats = 0;
    for (int i = 0; i < n && ncats < 32; i++) {
        int seen = 0;
        for (int c = 0; c < ncats; c++) seen |= !strcmp(cats[c], mm_at(i)->category);
        if (!seen) snprintf(cats[ncats++], 40, "%s", mm_at(i)->category);
    }
    for (int c = 0; c < ncats; c++) {
        int first = 1;
        for (int i = 0; i < n && g_nrows < 150; i++) {
            module_t *m = mm_at(i);
            if (strcmp(m->category, cats[c]) != 0) continue;
            if (first) {
                row_t *r = &g_rows[g_nrows++];
                r->type = R_HDR; r->idx = -1;
                snprintf(r->label, sizeof r->label, "%s", cats[c]);
                first = 0;
            }
            row_t *r = &g_rows[g_nrows++];
            r->type = R_MOD; r->idx = i;
            snprintf(r->label, sizeof r->label, "%s", m->name);
        }
    }
    row_t *r = &g_rows[g_nrows++];
    r->type = R_HDR; r->idx = -1; snprintf(r->label, sizeof r->label, "apps");
    r = &g_rows[g_nrows++];
    r->type = R_APP; r->idx = APP_SNAKE; snprintf(r->label, sizeof r->label, "snake");
    r = &g_rows[g_nrows++];
    r->type = R_APP; r->idx = APP_ABOUT; snprintf(r->label, sizeof r->label, "about / wifi");

    /* restore selection by name */
    g_sel = -1;
    for (int i = 0; i < g_nrows; i++)
        if (g_rows[i].type != R_HDR && !strcmp(g_rows[i].label, g_sel_name)) { g_sel = i; break; }
    if (g_sel < 0)
        for (int i = 0; i < g_nrows; i++) if (g_rows[i].type != R_HDR) { g_sel = i; break; }
    if (g_sel >= 0) snprintf(g_sel_name, sizeof g_sel_name, "%s", g_rows[g_sel].label);
}

static void move_sel(int d)
{
    if (g_sel < 0) return;
    int i = g_sel;
    for (int k = 0; k < g_nrows; k++) {
        i = (i + d + g_nrows) % g_nrows;
        if (g_rows[i].type != R_HDR) { g_sel = i; break; }
    }
    snprintf(g_sel_name, sizeof g_sel_name, "%s", g_rows[g_sel].label);
}

/* ======================= SPLASH: ASCII snake boot ======================= */
static const char *LOGO_BIG[] = {
    "__   _____ ___ ___ ___    _   ",
    "\\ \\ / /_ _| _ \\ __| _ \\  /_\\  ",
    " \\ V / | ||  _/ _||   / / _ \\ ",
    "  \\_/ |___|_| |___|_|_\\/_/ \\_\\",
};
#define SPLASH_FRAMES 34

static int snake_y(int x, int base) { return base + (int)lround(sin(x * 0.7)); }

static void draw_splash(void)
{
    int big = g_w >= 30 && g_h >= 10;
    int logo_w = big ? (int)strlen(LOGO_BIG[0]) : 10;
    int logo_x = (g_w - logo_w) / 2, logo_y = big ? 1 : g_h / 2 - 2;
    int lane = big ? logo_y + 6 : logo_y + 2;          /* snake row */
    int len = big ? 8 : 5;
    int head = g_frame * (g_w + len + 2) / (SPLASH_FRAMES - 6) - 2; /* sweeps across */

    /* logo is revealed behind the snake's head */
    if (big) {
        for (int r = 0; r < 4; r++)
            for (int c = 0; LOGO_BIG[r][c]; c++)
                if (logo_x + c < head) {
                    char ch[2] = { LOGO_BIG[r][c], 0 };
                    put(logo_x + c, logo_y + r, C_BGRN, ch);
                }
    } else {
        const char *t = "~ VIPERA ~";
        for (int c = 0; t[c]; c++)
            if (logo_x + c < head) { char ch[2] = { t[c], 0 }; put(logo_x + c, logo_y, C_BGRN, ch); }
    }
    /* food the snake is heading for */
    if (head < g_w - 2) put(g_w - 2, snake_y(g_w - 2, lane), C_RED, "*");
    /* snake body */
    for (int i = len; i >= 0; i--) {
        int x = head - i;
        if (x < 0 || x >= g_w) continue;
        const char *c = i == 0 ? "@" : (i == len ? "." : ((x & 1) ? "o" : "O"));
        put(x, snake_y(x, lane), i == 0 ? C_YEL : C_GRN, c);
    }
    /* boot status under the animation */
    static const char *steps[] = { "mounting /data", "loading core", "scanning modules",
                                   "starting http", "ready" };
    int st = g_frame * 5 / SPLASH_FRAMES;
    if (st > 4) st = 4;
    char msg[64];
    if (st == 2) snprintf(msg, sizeof msg, "modules: %d", mm_count());
    else snprintf(msg, sizeof msg, "%s", steps[st]);
    center(g_h - 2, C_DIM, msg);
    bar(1, g_h - 1, g_w - 2, g_frame * 100 / SPLASH_FRAMES, C_GRN);
    if (big) center(lane + 2, C_DIM, "custom firmware v" VIPERA_VERSION);
}

/* ============================ SNAKE game =============================== */
#define SN_MAX 512
static struct { int x, y; } g_sn[SN_MAX];
static int g_sn_len, g_dx, g_dy, g_ndx, g_ndy, g_fx, g_fy, g_score, g_hi, g_dead, g_paused;

static void hi_path(char *p, size_t n) { snprintf(p, n, "%s/config/snake.hi", g_cfg.data_dir); }
static void hi_load(void)
{
    char p[400];
    hi_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (f) { if (fscanf(f, "%d", &g_hi) != 1) g_hi = 0; fclose(f); }
}
static void hi_save(void)
{
    char p[400];
    hi_path(p, sizeof p);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%d\n", g_hi); fclose(f); }
}

static int sn_on(int x, int y)
{
    for (int i = 0; i < g_sn_len; i++) if (g_sn[i].x == x && g_sn[i].y == y) return 1;
    return 0;
}

static void sn_food(void)
{
    for (int tries = 0; tries < 1000; tries++) {
        int x = rand() % g_w, y = 1 + rand() % (g_h - 1);
        if (!sn_on(x, y)) { g_fx = x; g_fy = y; return; }
    }
}

static void sn_reset(void)
{
    g_w = g_cfg.ui_cols > CW ? CW : g_cfg.ui_cols;
    g_h = g_cfg.ui_rows > CH ? CH : g_cfg.ui_rows;
    g_sn_len = 3;
    int y = g_h / 2;
    for (int i = 0; i < g_sn_len; i++) { g_sn[i].x = 3 - i; g_sn[i].y = y; }
    g_dx = g_ndx = 1; g_dy = g_ndy = 0;
    g_score = 0; g_dead = 0; g_paused = 0;
    sn_food();
}

static void sn_step(void)
{
    if (g_dead || g_paused) return;
    g_dx = g_ndx; g_dy = g_ndy;
    int nx = g_sn[0].x + g_dx, ny = g_sn[0].y + g_dy;
    int grow = (nx == g_fx && ny == g_fy);
    /* moving onto the tail cell is fine unless we grow (tail moves away) */
    int hit = 0;
    for (int i = 0; i < g_sn_len - (grow ? 0 : 1); i++)
        if (g_sn[i].x == nx && g_sn[i].y == ny) hit = 1;
    if (nx < 0 || nx >= g_w || ny < 1 || ny >= g_h || hit) {
        g_dead = 1;
        if (g_score > g_hi) { g_hi = g_score; hi_save(); }
        return;
    }
    if (grow && g_sn_len < SN_MAX) g_sn_len++;
    memmove(&g_sn[1], &g_sn[0], sizeof g_sn[0] * (size_t)(g_sn_len - 1));
    g_sn[0].x = nx; g_sn[0].y = ny;
    if (grow) { g_score++; sn_food(); }
}

static void draw_snake(void)
{
    fill_row(0, C_INV);
    putf(0, 0, C_INV, " SNAKE %d", g_score);
    char hi[16];
    snprintf(hi, sizeof hi, "HI %d ", g_hi);
    put(g_w - (int)strlen(hi), 0, C_INV, hi);
    for (int y = 1; y < g_h; y++)        /* dotted floor so the board is visible */
        for (int x = (y & 1) * 2; x < g_w; x += 4) put(x, y, C_DIM, ".");
    put(g_fx, g_fy, C_RED, "*");
    for (int i = g_sn_len - 1; i >= 0; i--)
        put(g_sn[i].x, g_sn[i].y, i == 0 ? C_YEL : C_BGRN, i == 0 ? "@" : "o");
    if (g_dead) {
        center(g_h / 2 - 1, C_RED, " GAME OVER ");
        center(g_h / 2, C_HI, g_w >= 20 ? " OK:again  <:exit " : " OK  /  < ");
    } else if (g_paused) {
        center(g_h / 2, C_YEL, " PAUSED ");
    }
}

/* ============================== LIST ==================================== */
static void header(const char *left)
{
    fill_row(0, C_INV);
    put(0, 0, C_INV, left);
    char r[32];
    if (g_cfg.safe_mode) snprintf(r, sizeof r, "SAFE ");
    else snprintf(r, sizeof r, "%d/%d ", mm_active_count(), mm_count());
    put(g_w - (int)strlen(r), 0, C_INV, r);
}

static void footer(const char *hint)
{
    int y = g_h - 1;
    if (now_s() < g_flash_until) { fill_row(y, C_BAR); put(0, y, C_BAR, g_flash); }
    else put(0, y, C_DIM, hint);
}

static void draw_list(void)
{
    header(g_w >= 24 ? " VIPERA " VIPERA_VERSION : " VIPERA");
    int body = g_h - 2;
    if (g_sel < g_scroll) g_scroll = g_sel;
    if (g_sel >= g_scroll + body) g_scroll = g_sel - body + 1;
    /* show the category header above the selection when it fits */
    if (g_scroll > 0 && g_rows[g_scroll - 1].type == R_HDR && g_sel - (g_scroll - 1) < body) g_scroll--;
    if (g_scroll < 0) g_scroll = 0;
    for (int r = 0; r < body && g_scroll + r < g_nrows; r++) {
        row_t *row = &g_rows[g_scroll + r];
        int y = 1 + r, sel = (g_scroll + r == g_sel);
        if (row->type == R_HDR) {
            char h[64];
            snprintf(h, sizeof h, "-[%s]", row->label);
            put(0, y, C_CYN, h);
            for (int x = (int)strlen(h); x < g_w; x++) put(x, y, C_CYN, "-");
            continue;
        }
        if (sel) fill_row(y, C_INV);
        int base = sel ? C_INV : C_HI;
        if (row->type == R_MOD) {
            module_t *m = mm_at(row->idx);
            if (!m) continue;
            int ic;
            const char *icon = state_icon(m, &ic);
            put(0, y, sel ? C_INV : ic, icon);
            int right = g_w >= 28 ? 10 : 0;
            int namew = g_w - 2 - right;
            char nm[64];
            snprintf(nm, sizeof nm, "%-*.*s", namew, namew, m->name);
            put(2, y, m->enabled ? base : (sel ? C_INV : C_DIM), nm);
            if (right) {
                int active = m->state == VP_STATE_RUNNING && m->progress >= 0;
                if (active) bar(g_w - right, y, right, m->progress, sel ? C_INV : C_GRN);
                else put(g_w - right + 1, y, sel ? C_INV : state_col(m->state),
                         m->valid ? mm_state_short(m->state) : "BAD");
            }
        } else {
            put(0, y, sel ? C_INV : C_MAG, row->idx == APP_SNAKE ? "~" : "i");
            put(2, y, base, row->label);
        }
    }
    footer(g_w >= 24 ? "OK:run >:info KEY1:scan" : "OK:run >:info");
}

/* ============================= DETAIL =================================== */
static void draw_detail(void)
{
    module_t *m = mm_at(g_detail_mod);
    if (!m) { g_screen = S_LIST; draw_list(); return; }
    char h[96];
    snprintf(h, sizeof h, " %s %s", m->name, m->version);
    header(h);
    int y = 1;
    put(0, y, C_DIM, "state ");
    put(6, y++, state_col(m->state), m->valid ? mm_state_name(m->state) : "INVALID");
    bar(0, y++, g_w, m->progress < 0 ? 0 : m->progress, C_BGRN);
    if (m->status_text[0]) put(0, y++, C_HI, m->status_text);
    if (!m->valid) put(0, y++, C_RED, m->invalid_reason);
    put(0, y, C_DIM, "legal ");
    put(6, y, !strcmp(m->legal, "SAFE") ? C_GRN : C_YEL, m->legal);
    if (g_w >= 24) { put(16, y, C_DIM, "radio "); put(22, y, C_HI, m->radio); }
    y++;
    int room = g_h - 1 - y;
    int start = m->log_n > room ? m->log_n - room : 0;
    for (int i = start; i < m->log_n && y < g_h - 1; i++) {
        int idx = (m->log_head - m->log_n + i + MM_LOG_LINES) % MM_LOG_LINES;
        char lv = m->log[idx][0];
        put(0, y++, lv == 'E' ? C_RED : lv == 'W' ? C_YEL : C_DIM, m->log[idx]);
    }
    int running = m->state == VP_STATE_RUNNING || m->state == VP_STATE_STARTING;
    footer(running ? "OK:stop <:back" : "OK:start <:back");
}

/* ============================== ABOUT =================================== */
static void draw_about(void)
{
    header(" ABOUT");
    sysinfo_t s;
    sysinfo_read(&s);
    int y = 1;
    putf(0, y++, C_HI, "%s v%s", s.hostname, VIPERA_VERSION);
    putf(0, y++, C_DIM, "up %ldh%02ldm %.0fC", s.uptime_s / 3600, (s.uptime_s / 60) % 60, s.temp_c);
    putf(0, y++, C_DIM, "ram %ld/%ldMB", s.mem_total_mb - s.mem_avail_mb, s.mem_total_mb);
    /* one IP per line: what the phone needs */
    char ips[160];
    snprintf(ips, sizeof ips, "%s", s.ips[0] ? s.ips : "no network");
    for (char *save, *t = strtok_r(ips, ",", &save); t && y < g_h - 2; t = strtok_r(NULL, ",", &save)) {
        while (*t == ' ') t++;
        put(0, y++, C_GRN, t);
    }
    if (g_cfg.http_enabled && y < g_h - 1)
        putf(0, y++, C_CYN, "web :%d %s", g_cfg.http_port, strcmp(g_cfg.http_bind, "127.0.0.1") ? "on" : "local");
    footer("<:back");
}

/* ============================== render ================================== */
static void render(void)
{
    if (!g_cfg.ui_enabled || g_out < 0) return;
    g_w = g_cfg.ui_cols > CW ? CW : g_cfg.ui_cols;
    g_h = g_cfg.ui_rows > CH ? CH : g_cfg.ui_rows;
    cv_clear();
    switch (g_screen) {
    case S_SPLASH: draw_splash(); break;
    case S_LIST:   draw_list(); break;
    case S_DETAIL: draw_detail(); break;
    case S_SNAKE:  draw_snake(); break;
    case S_ABOUT:  draw_about(); break;
    }
    sbuf_t b = { 0 };
    for (int y = 0; y < g_h; y++) {
        int cur = -1;
        sb_printf(&b, "\033[%d;1H", y + 1);
        for (int x = 0; x < g_w; x++) {
            int c = g_col[y][x];
            if (!g_cfg.ui_color) c = (c == C_INV || c == C_BAR) ? C_INV : C_DEF;
            if (c != cur) {
                sb_printf(&b, "%s", (!g_cfg.ui_color && c == C_INV) ? "\033[0;7m" : g_ansi[c]);
                cur = c;
            }
            sb_printf(&b, "%c", g_cell[y][x]);
        }
        sb_printf(&b, "\033[0m");
    }
    ssize_t w = write(g_out, b.buf, b.len);
    (void)w;
    sb_free(&b);
    g_dirty = 0;
}

void ui_render(int force)
{
    if (force) g_dirty = 1;
    if (g_dirty) render();
}

/* called every 100 ms from the main loop */
void ui_tick(void)
{
    static double last_full;
    if (mm_take_changed()) { build_rows(); g_dirty = 1; }
    if (!g_cfg.ui_enabled) return;
    g_tick++;
    g_frame++;
    if (g_screen == S_SPLASH) {
        if (g_frame >= SPLASH_FRAMES) go(S_LIST);
        g_dirty = 1;
    } else if (g_screen == S_SNAKE) {
        int every = g_score >= 10 ? 1 : 2;          /* speeds up after 10 points */
        if (g_frame % every == 0) { sn_step(); g_dirty = 1; }
    } else if (g_screen == S_LIST && mm_active_count() > 0 && (g_tick & 1)) {
        g_dirty = 1;                                /* spinner */
    }
    double t = now_s();
    if (t - last_full >= 1.0) { last_full = t; g_dirty = 1; }
    if (g_dirty) render();
}

/* ============================== input =================================== */
/* gated (transmit/emulate) modules need a deliberate second OK on the device,
 * like Flipper's "are you sure". A physical double-press is the consent. */
static int g_confirm_idx = -1;
static double g_confirm_t;

static void try_start(module_t *m, int idx)
{
    char err[200];
    if (m->gated && !(g_confirm_idx == idx && now_s() - g_confirm_t < 5.0)) {
        g_confirm_idx = idx; g_confirm_t = now_s();
        flash("TX/emulate - OK again to confirm");
        return;
    }
    g_confirm_idx = -1;
    if (mm_start(m->name, m->gated ? 1 : 0, err, sizeof err) != 0) flash(err);
    else { flash("started"); g_detail_mod = idx; go(S_DETAIL); }
}

static void open_action(void)
{
    if (g_sel < 0) return;
    row_t *r = &g_rows[g_sel];
    if (r->type == R_APP) {
        if (r->idx == APP_SNAKE) { sn_reset(); go(S_SNAKE); }
        else go(S_ABOUT);
        return;
    }
    module_t *m = mm_at(r->idx);
    if (!m) return;
    if (m->state == VP_STATE_RUNNING || m->state == VP_STATE_STARTING) {
        mm_stop(m->name); flash("stopping");
    } else if (m->state == VP_STATE_DISABLED) {
        mm_set_enabled(m->name, 1); flash("enabled");
    } else {
        try_start(m, r->idx);
    }
}

void ui_key(vp_key_t k)
{
    if (k == VP_KEY_NONE) return;
    g_dirty = 1;
    switch (g_screen) {
    case S_SPLASH:
        go(S_LIST);
        break;
    case S_LIST:
        if (k == VP_KEY_UP) move_sel(-1);
        else if (k == VP_KEY_DOWN) move_sel(1);
        else if (k == VP_KEY_OK) open_action();
        else if (k == VP_KEY_RIGHT && g_sel >= 0) {
            if (g_rows[g_sel].type == R_MOD) { g_detail_mod = g_rows[g_sel].idx; go(S_DETAIL); }
            else open_action();
        } else if (k == VP_KEY_AUX1) { mm_rescan(); build_rows(); flash("rescanned"); }
        break;
    case S_DETAIL:
        if (k == VP_KEY_LEFT || k == VP_KEY_BACK) go(S_LIST);
        else if (k == VP_KEY_OK) {
            module_t *m = mm_at(g_detail_mod);
            if (!m) break;
            if (m->state == VP_STATE_RUNNING || m->state == VP_STATE_STARTING) { mm_stop(m->name); flash("stopping"); }
            else try_start(m, g_detail_mod);
        }
        break;
    case S_SNAKE:
        if (g_dead) {
            if (k == VP_KEY_OK) sn_reset();
            else if (k == VP_KEY_LEFT || k == VP_KEY_BACK) go(S_LIST);
            break;
        }
        if (k == VP_KEY_BACK) { go(S_LIST); break; }
        if (k == VP_KEY_OK) { g_paused = !g_paused; break; }
        if (k == VP_KEY_UP && g_dy != 1) { g_ndx = 0; g_ndy = -1; }
        else if (k == VP_KEY_DOWN && g_dy != -1) { g_ndx = 0; g_ndy = 1; }
        else if (k == VP_KEY_LEFT && g_dx != 1) { g_ndx = -1; g_ndy = 0; }
        else if (k == VP_KEY_RIGHT && g_dx != -1) { g_ndx = 1; g_ndy = 0; }
        break;
    case S_ABOUT:
        if (k == VP_KEY_LEFT || k == VP_KEY_BACK || k == VP_KEY_OK) go(S_LIST);
        break;
    }
    render();
}

static vp_key_t map_evdev(int code)
{
    switch (code) {
    case KEY_UP: return VP_KEY_UP;
    case KEY_DOWN: return VP_KEY_DOWN;
    case KEY_LEFT: return VP_KEY_LEFT;
    case KEY_RIGHT: return VP_KEY_RIGHT;
    case KEY_ENTER: case KEY_KPENTER: case KEY_SELECT: case KEY_OK: case KEY_SPACE: return VP_KEY_OK;
    case KEY_ESC: case KEY_BACKSPACE: case KEY_BACK: return VP_KEY_BACK;
    case KEY_F1: case KEY_1: return VP_KEY_AUX1;
    case KEY_F2: case KEY_2: return VP_KEY_AUX2;
    case KEY_F3: case KEY_3: return VP_KEY_AUX3;
    default: return VP_KEY_NONE;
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
    if (!g_nev) LOGI("ui: no evdev key devices (buttons not configured yet?) - phone/HTTP still works");
}

int ui_init(void)
{
    srand((unsigned)time(NULL));
    hi_load();
    build_rows();
    if (!g_cfg.ui_enabled) return 0;
    if (!strcmp(g_cfg.ui_tty, "-")) {
        g_out = STDOUT_FILENO;
        g_in = STDIN_FILENO;
    } else {
        g_out = g_in = open(g_cfg.ui_tty, O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (g_out < 0) {
            LOGW("ui: cannot open %s: %s (screen UI off, phone/HTTP still works)", g_cfg.ui_tty, strerror(errno));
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
    ssize_t w = write(g_out, "\033[?25l\033[2J", 10);   /* hide cursor, clear */
    (void)w;
    open_evdev();
    if (!g_cfg.ui_splash) g_screen = S_LIST;
    render();
    return 0;
}

void ui_shutdown(void)
{
    if (g_out < 0) return;
    ssize_t w = write(g_out, "\033[0m\033[?25h\033[2J\033[H", 17);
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
        char b[32];
        ssize_t r = read(g_in, b, sizeof b);
        for (ssize_t i = 0; i < r; i++) {
            if (b[i] == 27 && i + 2 < r && (b[i + 1] == '[' || b[i + 1] == 'O')) {
                char c = b[i + 2];
                i += 2;
                ui_key(c == 'A' ? VP_KEY_UP : c == 'B' ? VP_KEY_DOWN :
                       c == 'C' ? VP_KEY_RIGHT : c == 'D' ? VP_KEY_LEFT : VP_KEY_NONE);
            } else if (b[i] == '\n' || b[i] == '\r' || b[i] == ' ') ui_key(VP_KEY_OK);
            else if (b[i] == 127 || b[i] == 8 || b[i] == 'q' || b[i] == 27) ui_key(VP_KEY_BACK);
            else if (b[i] == 'r') ui_key(VP_KEY_AUX1);
            else if (b[i] == 'k' || b[i] == 'w') ui_key(VP_KEY_UP);
            else if (b[i] == 'j' || b[i] == 's') ui_key(VP_KEY_DOWN);
            else if (b[i] == 'h' || b[i] == 'a') ui_key(VP_KEY_LEFT);
            else if (b[i] == 'l' || b[i] == 'd') ui_key(VP_KEY_RIGHT);
        }
        return 1;
    }
    struct input_event ev[16];
    ssize_t r = read(fd, ev, sizeof ev);
    if (r < 0 && errno != EAGAIN) {
        for (int i = 0; i < g_nev; i++)
            if (g_ev[i] == fd) { close(fd); g_ev[i] = g_ev[--g_nev]; break; }
        return 1;
    }
    for (ssize_t i = 0; i < r / (ssize_t)sizeof ev[0]; i++) {
        if (ev[i].type != EV_KEY) continue;
        vp_key_t k = map_evdev(ev[i].code);
        if (ev[i].value == 1 || (ev[i].value == 2 && (k == VP_KEY_UP || k == VP_KEY_DOWN) && g_screen != S_SNAKE))
            ui_key(k);
    }
    return 1;
}
