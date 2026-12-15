#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "conf.h"

struct kv { char *k, *v; };
struct conf { struct kv *e; size_t n, cap; };

conf_t *conf_new(void) { return calloc(1, sizeof(conf_t)); }

void conf_free(conf_t *c)
{
    if (!c) return;
    for (size_t i = 0; i < c->n; i++) { free(c->e[i].k); free(c->e[i].v); }
    free(c->e);
    free(c);
}

void conf_set(conf_t *c, const char *key, const char *val)
{
    for (size_t i = 0; i < c->n; i++)
        if (strcmp(c->e[i].k, key) == 0) {
            free(c->e[i].v);
            c->e[i].v = strdup(val);
            return;
        }
    if (c->n == c->cap) {
        size_t nc = c->cap ? c->cap * 2 : 32;
        struct kv *ne = realloc(c->e, nc * sizeof *ne);
        if (!ne) return;
        c->e = ne; c->cap = nc;
    }
    c->e[c->n].k = strdup(key);
    c->e[c->n].v = strdup(val);
    c->n++;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

/* Parse one quoted string starting at *p (pointing at '"'). Writes into out,
 * advances *p past the closing quote. */
static void parse_qstr(const char **p, char *out, size_t outsz)
{
    const char *s = *p + 1;
    size_t o = 0;
    while (*s && *s != '"') {
        char ch = *s++;
        if (ch == '\\' && *s) {
            ch = *s++;
            if (ch == 'n') ch = '\n';
            else if (ch == 't') ch = '\t';
        }
        if (o + 1 < outsz) out[o++] = ch;
    }
    out[o] = 0;
    *p = (*s == '"') ? s + 1 : s;
}

static void parse_value(const char *raw, char *out, size_t outsz)
{
    const char *p = raw;
    out[0] = 0;
    if (*p == '"') {
        parse_qstr(&p, out, outsz);
    } else if (*p == '[') {
        size_t o = 0;
        p++;
        while (*p && *p != ']') {
            while (*p == ' ' || *p == ',' || *p == '\t') p++;
            if (*p == ']' || !*p) break;
            char item[256];
            if (*p == '"') parse_qstr(&p, item, sizeof item);
            else {
                size_t n = strcspn(p, ",] \t");
                if (n >= sizeof item) n = sizeof item - 1;
                memcpy(item, p, n); item[n] = 0; p += n;
            }
            size_t il = strlen(item);
            if (o && o + 1 < outsz) out[o++] = ',';
            if (o + il < outsz) { memcpy(out + o, item, il); o += il; }
            out[o] = 0;
        }
    } else {
        /* bare value: number / bool, stop at comment */
        size_t n = strcspn(p, "#");
        if (n >= outsz) n = outsz - 1;
        memcpy(out, p, n); out[n] = 0;
        char *t = trim(out);
        memmove(out, t, strlen(t) + 1);
    }
}

int conf_load_file(conf_t *c, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -errno;
    char line[1024], section[256] = "";
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (!e) continue;
            *e = 0;
            snprintf(section, sizeof section, "%s", trim(s + 1));
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        /* strip surrounding quotes on keys like "my-key" = 1 */
        if (*k == '"') { k++; char *q = strchr(k, '"'); if (q) *q = 0; }
        char val[1024], full[512];
        parse_value(v, val, sizeof val);
        if (*section) snprintf(full, sizeof full, "%s.%s", section, k);
        else snprintf(full, sizeof full, "%s", k);
        conf_set(c, full, val);
    }
    fclose(f);
    return 0;
}

const char *conf_get(const conf_t *c, const char *key, const char *def)
{
    if (c)
        for (size_t i = 0; i < c->n; i++)
            if (strcmp(c->e[i].k, key) == 0) return c->e[i].v;
    return def;
}

long conf_get_int(const conf_t *c, const char *key, long def)
{
    const char *v = conf_get(c, key, NULL);
    if (!v || !*v) return def;
    char *end;
    long r = strtol(v, &end, 0);
    return (end == v) ? def : r;
}

int conf_get_bool(const conf_t *c, const char *key, int def)
{
    const char *v = conf_get(c, key, NULL);
    if (!v) return def;
    if (!strcasecmp(v, "true") || !strcmp(v, "1") || !strcasecmp(v, "yes")) return 1;
    if (!strcasecmp(v, "false") || !strcmp(v, "0") || !strcasecmp(v, "no")) return 0;
    return def;
}

size_t conf_count(const conf_t *c) { return c ? c->n : 0; }

int conf_entry(const conf_t *c, size_t i, const char **key, const char **val)
{
    if (!c || i >= c->n) return -1;
    *key = c->e[i].k; *val = c->e[i].v;
    return 0;
}
