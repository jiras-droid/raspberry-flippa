/*
 * vipera/module.h - Plugin ABI (module contract) for vipera.
 *
 * Every module is a shared object (module.so) that exports exactly ONE
 * symbol: `vp_module_get`, which returns a pointer to a static
 * `vp_module_desc_t`. The descriptor carries the five entry points:
 *
 *     init    -> module_init     allocate state, claim resources
 *     run     -> module_run      do the work; return when done or asked to stop
 *     stop    -> module_stop     ask run() to return soon (called from another thread)
 *     status  -> module_status   fill a status snapshot (called from another thread)
 *     cleanup -> module_cleanup  release everything init() acquired
 *
 * The module runs inside its own child process (vipera-runner), never inside
 * the core daemon. A crash or hang only kills that child.
 *
 * ABI rules (see docs/04-plugin-abi.md):
 *   - VP_ABI_MAJOR changes only on breaking changes. The core refuses a
 *     module whose major differs from its own.
 *   - VP_ABI_MINOR grows when fields are APPENDED to vp_host_api_t or
 *     vp_hal_api_t. Old modules keep working because they never touch the
 *     new fields. Modules check `host->abi_minor` (or struct_size) before
 *     using a newer field.
 *   - Fields are never reordered or removed within a major version.
 */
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
#define VP_ABI_MINOR 1   /* 1: publish/recv data channel */

/* Name of the single symbol every module.so must export. */
#define VP_MODULE_SYMBOL "vp_module_get"

/* ---- Error codes ---------------------------------------------------------
 * 0 is success. Errors are NEGATIVE errno values so they map onto Linux
 * calls directly. Use these aliases in module code for readability. */
#define VP_OK            0
#define VP_ERR_GENERIC  (-EIO)
#define VP_ERR_NOSYS    (-ENOSYS)    /* HAL feature not implemented yet   */
#define VP_ERR_PERM     (-EPERM)     /* capability not in manifest        */
#define VP_ERR_BUSY     (-EBUSY)     /* resource owned by another module  */
#define VP_ERR_NODEV    (-ENODEV)    /* hardware not present              */
#define VP_ERR_INVAL    (-EINVAL)    /* bad argument / bad config         */
#define VP_ERR_TIMEOUT  (-ETIMEDOUT)
#define VP_ERR_NOMEM    (-ENOMEM)
#define VP_ERR_STOPPED  (-ECANCELED) /* run() returned because stop asked */

/* ---- Log levels ---------------------------------------------------------- */
typedef enum {
    VP_LOG_DEBUG = 0,
    VP_LOG_INFO  = 1,
    VP_LOG_WARN  = 2,
    VP_LOG_ERROR = 3,
} vp_log_level_t;

/* ---- Module state as seen by the UI -------------------------------------- */
typedef enum {
    VP_STATE_IDLE = 0,
    VP_STATE_STARTING,
    VP_STATE_RUNNING,
    VP_STATE_STOPPING,
    VP_STATE_EXITED_OK,
    VP_STATE_FAILED,     /* returned an error                       */
    VP_STATE_CRASHED,    /* killed by a signal (segfault etc.)      */
    VP_STATE_TIMEOUT,    /* killed by the core watchdog             */
    VP_STATE_DISABLED,   /* quarantined or disabled in index.toml   */
} vp_state_t;

/* Snapshot a module fills in module_status(). Keep it small and POD. */
typedef struct {
    int32_t progress;     /* 0..100, or -1 for "indeterminate"      */
    char    text[64];     /* one short line shown under the name    */
} vp_status_t;

/* Well-known storage paths. Modules must only write under these. */
typedef enum {
    VP_PATH_MODULE_DIR = 0, /* /data/modules/<name>   (read-only for module) */
    VP_PATH_CAPTURES,       /* /data/captures/<name>  (module's output)      */
    VP_PATH_CONFIG,         /* /data/config/modules/<name>                   */
    VP_PATH_LOGS,           /* /data/logs/modules                            */
} vp_path_t;

/* ---- Services the core gives to a module (ABI v1.0) ---------------------- */
typedef struct vp_host_api {
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t struct_size;            /* sizeof(vp_host_api_t) of the core */

    /* Logging: goes to /data/logs/modules/<name>.log and the UI log pane. */
    void (*log)(vp_log_level_t level, const char *fmt, ...)
        __attribute__((format(printf, 2, 3)));

    /* Progress to the UI. percent: 0..100 or -1. msg may be NULL.
     * Every call also counts as a heartbeat. */
    void (*progress)(int percent, const char *msg);

    /* "I am alive". Call at least every heartbeat_s seconds (manifest)
     * from a long-running run() or the watchdog kills the module. */
    void (*heartbeat)(void);

    /* Non-zero once the core has asked the module to stop. Poll it in
     * every loop of run(). */
    int (*should_stop)(void);

    /* Storage path for this module (no trailing slash). */
    const char *(*path)(vp_path_t which);

    /* Read a key from /data/config/modules/<name>.conf. Returns def if
     * missing. String lives until the module process exits. */
    const char *(*config_get)(const char *key, const char *def);

    /* Hardware abstraction layer. Every call is checked against the
     * manifest's [permissions].caps; missing cap -> VP_ERR_PERM. */
    const vp_hal_api_t *hal;

    /* ---- Data channel to the phone (and any other subscriber) ----------
     * The Pi is the receiver/outputter; the phone can do the heavy
     * processing, display and storage. A "channel" is a short name you pick,
     * [a-z0-9._-], max 31 chars, e.g. "raw", "decoded", "spectrum".
     *
     * publish: send one binary-safe message (max VP_PUBLISH_MAX bytes) to
     *   everyone subscribed (phone app via GET /api/events). Non-blocking;
     *   if nobody listens it is simply dropped. Returns 0 or -EMSGSIZE/-EINVAL.
     * recv: take one message the phone sent to this module
     *   (POST /api/send/<module>/<channel>). Waits up to timeout_ms
     *   (0 = just check). Fills channel (>= 32 bytes) and buf; returns the
     *   payload length, -EAGAIN if nothing arrived, -EMSGSIZE if buf is too
     *   small (that message is dropped). Safe to call from any thread. */
    int (*publish)(const char *channel, const void *data, size_t len);
    int (*recv)(char *channel, void *buf, size_t buflen, int timeout_ms);

    /* --- append new fields below this line, bump VP_ABI_MINOR --- */
} vp_host_api_t;

#define VP_PUBLISH_MAX  (32 * 1024)
#define VP_CHANNEL_MAX  32

/* ---- What a module gives to the core -------------------------------------- */
typedef struct vp_module_desc {
    uint32_t abi_major;              /* = VP_ABI_MAJOR at build time */
    uint32_t abi_minor;              /* = VP_ABI_MINOR at build time */
    uint32_t struct_size;            /* = sizeof(vp_module_desc_t)   */
    const char *name;                /* must equal manifest [module].name */
    const char *version;             /* must equal manifest version       */

    int  (*init)(const vp_host_api_t *host, void **ctx);
    int  (*run)(void *ctx);
    int  (*stop)(void *ctx);
    int  (*status)(void *ctx, vp_status_t *out);
    void (*cleanup)(void *ctx);
} vp_module_desc_t;

typedef const vp_module_desc_t *(*vp_module_get_fn)(void);

/* ---- Helpers for module authors ------------------------------------------ */

/* Each module .so gets its own copy of this pointer (static in header). */
static const vp_host_api_t *vp_host __attribute__((unused));

#define VP_LOGD(...) do { if (vp_host) vp_host->log(VP_LOG_DEBUG, __VA_ARGS__); } while (0)
#define VP_LOGI(...) do { if (vp_host) vp_host->log(VP_LOG_INFO,  __VA_ARGS__); } while (0)
#define VP_LOGW(...) do { if (vp_host) vp_host->log(VP_LOG_WARN,  __VA_ARGS__); } while (0)
#define VP_LOGE(...) do { if (vp_host) vp_host->log(VP_LOG_ERROR, __VA_ARGS__); } while (0)
#define VP_PROGRESS(pct, msg) do { if (vp_host) vp_host->progress((pct), (msg)); } while (0)
#define VP_HEARTBEAT()        do { if (vp_host) vp_host->heartbeat(); } while (0)
#define VP_SHOULD_STOP()      (vp_host ? vp_host->should_stop() : 0)
#define VP_HAL()              (vp_host ? vp_host->hal : (const vp_hal_api_t *)0)
/* data channel (ABI minor >= 1); -ENOSYS on an older core */
#define VP_HAS_DATA_CHANNEL() \
    (vp_host && vp_host->struct_size >= offsetof(vp_host_api_t, recv) + sizeof(void *) && vp_host->recv)
#define VP_PUBLISH(ch, data, len) (VP_HAS_DATA_CHANNEL() ? vp_host->publish((ch), (data), (len)) : -ENOSYS)
#define VP_PUBLISH_STR(ch, str)   VP_PUBLISH((ch), (str), __builtin_strlen(str))
#define VP_RECV(ch, buf, len, ms) (VP_HAS_DATA_CHANNEL() ? vp_host->recv((ch), (buf), (len), (ms)) : -ENOSYS)

/*
 * VP_MODULE_DEFINE(name, version, init, run, stop, status, cleanup)
 *
 * Generates the exported vp_module_get() and stores the host pointer in
 * `vp_host` before your init() runs, so the VP_LOG* macros work everywhere.
 */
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
#endif /* VIPERA_MODULE_H */
