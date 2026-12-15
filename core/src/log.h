/* log.h - core logging: stderr (-> journald) + /data/logs/core.log with
 * simple size-based rotation (core.log -> core.log.1). */
#ifndef VIPERA_LOG_H
#define VIPERA_LOG_H
#include <stddef.h>

enum { L_DEBUG = 0, L_INFO, L_WARN, L_ERROR };

void log_init(const char *file, size_t max_bytes, int min_level);
void log_msg(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* Append a line to an arbitrary log file with the same rotation rule. */
void log_append_file(const char *path, const char *line);

#define LOGD(...) log_msg(L_DEBUG, __VA_ARGS__)
#define LOGI(...) log_msg(L_INFO,  __VA_ARGS__)
#define LOGW(...) log_msg(L_WARN,  __VA_ARGS__)
#define LOGE(...) log_msg(L_ERROR, __VA_ARGS__)
#endif
