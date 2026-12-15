#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>
#include "core.h"

double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

void mkdir_p(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    mkdir(tmp, 0755);
}

void sb_printf(sbuf_t *b, const char *fmt, ...)
{
    va_list ap;
    for (;;) {
        size_t room = b->cap - b->len;
        va_start(ap, fmt);
        int n = b->buf ? vsnprintf(b->buf + b->len, room, fmt, ap) : -1;
        va_end(ap);
        if (n >= 0 && (size_t)n < room) { b->len += (size_t)n; return; }
        size_t nc = b->cap ? b->cap * 2 : 1024;
        while (n >= 0 && nc - b->len <= (size_t)n) nc *= 2;
        char *nb = realloc(b->buf, nc);
        if (!nb) return;
        b->buf = nb; b->cap = nc;
    }
}

void sb_free(sbuf_t *b) { free(b->buf); b->buf = NULL; b->len = b->cap = 0; }

void sysinfo_read(sysinfo_t *s)
{
    memset(s, 0, sizeof *s);
    s->temp_c = -1;
    FILE *f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (f) { long mc; if (fscanf(f, "%ld", &mc) == 1) s->temp_c = mc / 1000.0; fclose(f); }
    if ((f = fopen("/proc/uptime", "r"))) { double up; if (fscanf(f, "%lf", &up) == 1) s->uptime_s = (long)up; fclose(f); }
    if ((f = fopen("/proc/loadavg", "r"))) { if (fscanf(f, "%lf", &s->load1) != 1) s->load1 = 0; fclose(f); }
    if ((f = fopen("/proc/meminfo", "r"))) {
        char k[64]; long v;
        while (fscanf(f, "%63s %ld kB\n", k, &v) == 2) {
            if (!strcmp(k, "MemTotal:")) s->mem_total_mb = v / 1024;
            else if (!strcmp(k, "MemAvailable:")) s->mem_avail_mb = v / 1024;
        }
        fclose(f);
    }
    gethostname(s->hostname, sizeof s->hostname - 1);
    struct ifaddrs *ifa, *i;
    if (getifaddrs(&ifa) == 0) {
        size_t o = 0;
        for (i = ifa; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK)) continue;
            char ip[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, ip, sizeof ip);
            int n = snprintf(s->ips + o, sizeof s->ips - o, "%s%s %s", o ? ", " : "", i->ifa_name, ip);
            if (n < 0 || (size_t)n >= sizeof s->ips - o) break;
            o += (size_t)n;
        }
        freeifaddrs(ifa);
    }
}
