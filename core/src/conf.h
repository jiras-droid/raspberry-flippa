/* conf.h - tiny TOML-subset reader used for vipera.conf, manifest.toml and
 * index.toml. Supported: [section], [a.b] sections, key = "string",
 * key = 123, key = true/false, key = ["a", "b"] (single line), # comments.
 * Values are stored as strings; arrays become "a,b". Keys are flattened to
 * "section.key". Later duplicates override earlier ones (used for the
 * /etc defaults -> /data override layering). */
#ifndef VIPERA_CONF_H
#define VIPERA_CONF_H
#include <stddef.h>

typedef struct conf conf_t;

conf_t     *conf_new(void);
int         conf_load_file(conf_t *c, const char *path); /* 0, or -errno */
void        conf_free(conf_t *c);
const char *conf_get(const conf_t *c, const char *key, const char *def);
long        conf_get_int(const conf_t *c, const char *key, long def);
int         conf_get_bool(const conf_t *c, const char *key, int def);
void        conf_set(conf_t *c, const char *key, const char *val);
size_t      conf_count(const conf_t *c);
int         conf_entry(const conf_t *c, size_t i, const char **key, const char **val);
#endif
