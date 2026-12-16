#ifndef VIPERA_MODULE_H
#define VIPERA_MODULE_H

#include <stddef.h>
#include <stdint.h>
#include <errno.h>

#include "vipera/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VP_ABI_MAJOR 1
#define VP_ABI_MINOR 1

#define VP_MODULE_SYMBOL "vp_module_get"

#define VP_OK            0
#define VP_ERR_GENERIC  (-EIO)
#define VP_ERR_NOSYS    (-ENOSYS)
#define VP_ERR_PERM     (-EPERM)
#define VP_ERR_BUSY     (-EBUSY)
#define VP_ERR_NODEV    (-ENODEV)
#define VP_ERR_INVAL    (-EINVAL)
#define VP_ERR_TIMEOUT  (-ETIMEDOUT)
#define VP_ERR_NOMEM    (-ENOMEM)
#define VP_ERR_STOPPED  (-ECANCELED)

typedef enum {
    VP_LOG_DEBUG = 0,
    VP_LOG_INFO  = 1,
    VP_LOG_WARN  = 2,
    VP_LOG_ERROR = 3,
} vp_log_level_t;

typedef enum {
    VP_STATE_IDLE = 0,
    VP_STATE_STARTING,
    VP_STATE_RUNNING,
    VP_STATE_STOPPING,
    VP_STATE_EXITED_OK,
    VP_STATE_FAILED,
    VP_STATE_CRASHED,
    VP_STATE_TIMEOUT,
    VP_STATE_DISABLED,
} vp_state_t;

typedef struct {
    int32_t progress;
    char    text[64];
} vp_status_t;

typedef enum {
    VP_PATH_MODULE_DIR = 0,
    VP_PATH_CAPTURES,
    VP_PATH_CONFIG,
    VP_PATH_LOGS,
} vp_path_t;

typedef struct vp_host_api {
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t struct_size;

    void (*log)(vp_log_level_t level, const char *fmt, ...)
        __attribute__((format(printf, 2, 3)));

    void (*progress)(int percent, const char *msg);

    void (*heartbeat)(void);

    int (*should_stop)(void);

    const char *(*path)(vp_path_t which);

    const char *(*config_get)(const char *key, const char *def);

    const vp_hal_api_t *hal;

    int (*publish)(const char *channel, const void *data, size_t len);
    int (*recv)(char *channel, void *buf, size_t buflen, int timeout_ms);

} vp_host_api_t;

#define VP_PUBLISH_MAX  (32 * 1024)
#define VP_CHANNEL_MAX  32

typedef struct vp_module_desc {
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t struct_size;
    const char *name;
    const char *version;

    int  (*init)(const vp_host_api_t *host, void **ctx);
    int  (*run)(void *ctx);
    int  (*stop)(void *ctx);
    int  (*status)(void *ctx, vp_status_t *out);
    void (*cleanup)(void *ctx);
} vp_module_desc_t;

typedef const vp_module_desc_t *(*vp_module_get_fn)(void);

static const vp_host_api_t *vp_host __attribute__((unused));

#define VP_LOGD(...) do { if (vp_host) vp_host->log(VP_LOG_DEBUG, __VA_ARGS__); } while (0)
#define VP_LOGI(...) do { if (vp_host) vp_host->log(VP_LOG_INFO,  __VA_ARGS__); } while (0)
#define VP_LOGW(...) do { if (vp_host) vp_host->log(VP_LOG_WARN,  __VA_ARGS__); } while (0)
#define VP_LOGE(...) do { if (vp_host) vp_host->log(VP_LOG_ERROR, __VA_ARGS__); } while (0)
#define VP_PROGRESS(pct, msg) do { if (vp_host) vp_host->progress((pct), (msg)); } while (0)
#define VP_HEARTBEAT()        do { if (vp_host) vp_host->heartbeat(); } while (0)
#define VP_SHOULD_STOP()      (vp_host ? vp_host->should_stop() : 0)
#define VP_HAL()              (vp_host ? vp_host->hal : (const vp_hal_api_t *)0)

#define VP_HAS_DATA_CHANNEL() \
    (vp_host && vp_host->struct_size >= offsetof(vp_host_api_t, recv) + sizeof(void *) && vp_host->recv)
#define VP_PUBLISH(ch, data, len) (VP_HAS_DATA_CHANNEL() ? vp_host->publish((ch), (data), (len)) : -ENOSYS)
#define VP_PUBLISH_STR(ch, str)   VP_PUBLISH((ch), (str), __builtin_strlen(str))
#define VP_RECV(ch, buf, len, ms) (VP_HAS_DATA_CHANNEL() ? vp_host->recv((ch), (buf), (len), (ms)) : -ENOSYS)

#define VP_MODULE_DEFINE(NAME, VERSION, INIT, RUN, STOP, STATUS, CLEANUP)      \
    static int vp__init_wrap(const vp_host_api_t *h, void **ctx) {             \
        vp_host = h;                                                           \
        return INIT(h, ctx);                                                   \
    }                                                                          \
    static const vp_module_desc_t vp__desc = {                                 \
        VP_ABI_MAJOR, VP_ABI_MINOR, (uint32_t)sizeof(vp_module_desc_t),        \
        NAME, VERSION,                                                         \
        vp__init_wrap, RUN, STOP, STATUS, CLEANUP                              \
    };                                                                         \
    __attribute__((visibility("default")))                                     \
    const vp_module_desc_t *vp_module_get(void) { return &vp__desc; }

#ifdef __cplusplus
}
#endif
#endif
