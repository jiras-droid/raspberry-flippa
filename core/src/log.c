#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "log.h"

static char   g_file[512];
static size_t g_max = 1024 * 1024;
static int    g_min = L_INFO;
static const char *lvl[] = { "D", "I", "W", "E" };

void log_init(const char *file, size_t max_bytes, int min_level)
{
    snprintf(g_file, sizeof g_file, "%s", file ? file : "");
    if (max_bytes) g_max = max_bytes;
    g_min = min_level;
}

void log_append_file(const char *path, const char *line)
{
    if (!path || !*path) return;
    struct stat st;
    if (stat(path, &st) == 0 && (size_t)st.st_size > g_max) {
        char old[600];
        snprintf(old, sizeof old, "%s.1", path);
        rename(path, old);
    }
    FILE *f = fopen(path, "a");
    if (!f) return;
    fputs(line, f);
    if (!*line || line[strlen(line) - 1] != '\n') fputc('\n', f);
    fclose(f);
}

void log_msg(int level, const char *fmt, ...)
{
    if (level < g_min) return;
    char msg[1024], line[1100], ts[32];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm);
    /* journald adds its own timestamp; keep stderr short */
    fprintf(stderr, "<%d>%s %s\n", level == L_ERROR ? 3 : level == L_WARN ? 4 : 6, lvl[level], msg);
    snprintf(line, sizeof line, "%s %s %s", ts, lvl[level], msg);
    log_append_file(g_file, line);
}
