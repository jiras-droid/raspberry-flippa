/*
 * flippa/module.h - Plugin ABI (module contract) for raspberry-flippa.
 *
 * Every module is a shared object (module.so) that exports exactly ONE
 * symbol: `fz_module_get`, which returns a pointer to a static
 * `fz_module_desc_t`. The descriptor carries the five entry points:
 *
 *     init    -> module_init     allocate state, claim resources
 *     run     -> module_run      do the work; return when done or asked to stop
 *     stop    -> module_stop     ask run() to return soon (called from another thread)
 *     status  -> module_status   fill a status snapshot (called from another thread)
 *     cleanup -> module_cleanup  release everything init() acquired
 *
 * The module runs inside its own child process (flippa-runner), never inside
 * the core daemon. A crash or hang only kills that child.
 *
 * ABI rules (see docs/04-plugin-abi.md):
 *   - FZ_ABI_MAJOR changes only on breaking changes. The core refuses a
 *     module whose major differs from its own.
 *   - FZ_ABI_MINOR grows when fields are APPENDED to fz_host_api_t or
 *     fz_hal_api_t. Old modules keep working because they never touch the
 *     new fields. Modules check `host->abi_minor` (or struct_size) before
 *     using a newer field.
 *   - Fields are never reordered or removed within a major version.
 */
#ifndef FLIPPA_MODULE_H
#define FLIPPA_MODULE_H

#include <stddef.h>
#include <stdint.h>
#include <errno.h>

#include "flippa/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FZ_ABI_MAJOR 1
#define FZ_ABI_MINOR 0

/* Name of the single symbol every module.so must export. */
#define FZ_MODULE_SYMBOL "fz_module_get"

/* ---- Error codes ---------------------------------------------------------
 * 0 is success. Errors are NEGATIVE errno values so they map onto Linux
 * calls directly. Use these aliases in module code for readability. */
#define FZ_OK            0
#define FZ_ERR_GENERIC  (-EIO)
#define FZ_ERR_NOSYS    (-ENOSYS)    /* HAL feature not implemented yet   */
#define FZ_ERR_PERM     (-EPERM)     /* capability not in manifest        */
#define FZ_ERR_BUSY     (-EBUSY)     /* resource owned by another module  */
#define FZ_ERR_NODEV    (-ENODEV)    /* hardware not present              */
#define FZ_ERR_INVAL    (-EINVAL)    /* bad argument / bad config         */
#define FZ_ERR_TIMEOUT  (-ETIMEDOUT)
#define FZ_ERR_NOMEM    (-ENOMEM)
#define FZ_ERR_STOPPED  (-ECANCELED) /* run() returned because stop asked */

/* ---- Log levels ---------------------------------------------------------- */
typedef enum {
    FZ_LOG_DEBUG = 0,
    FZ_LOG_INFO  = 1,
    FZ_LOG_WARN  = 2,
    FZ_LOG_ERROR = 3,
} fz_log_level_t;

/* ---- Module state as seen by the UI -------------------------------------- */
typedef enum {
    FZ_STATE_IDLE = 0,
    FZ_STATE_STARTING,
    FZ_STATE_RUNNING,
    FZ_STATE_STOPPING,
    FZ_STATE_EXITED_OK,
    FZ_STATE_FAILED,     /* returned an error                       */
    FZ_STATE_CRASHED,    /* killed by a signal (segfault etc.)      */
    FZ_STATE_TIMEOUT,    /* killed by the core watchdog             */
    FZ_STATE_DISABLED,   /* quarantined or disabled in index.toml   */
} fz_state_t;

/* Snapshot a module fills in module_status(). Keep it small and POD. */
typedef struct {
    int32_t progress;     /* 0..100, or -1 for "indeterminate"      */
    char    text[64];     /* one short line shown under the name    */
} fz_status_t;

/* Well-known storage paths. Modules must only write under these. */
typedef enum {
    FZ_PATH_MODULE_DIR = 0, /* /data/modules/<name>   (read-only for module) */
    FZ_PATH_CAPTURES,       /* /data/captures/<name>  (module's output)      */
    FZ_PATH_CONFIG,         /* /data/config/modules/<name>                   */
    FZ_PATH_LOGS,           /* /data/logs/modules                            */
} fz_path_t;

/* ---- Services the core gives to a module (ABI v1.0) ---------------------- */
typedef struct fz_host_api {
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t struct_size;            /* sizeof(fz_host_api_t) of the core */

    /* Logging: goes to /data/logs/modules/<name>.log and the UI log pane. */
    void (*log)(fz_log_level_t level, const char *fmt, ...)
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
    const char *(*path)(fz_path_t which);

    /* Read a key from /data/config/modules/<name>.conf. Returns def if
     * missing. String lives until the module process exits. */
    const char *(*config_get)(const char *key, const char *def);

    /* Hardware abstraction layer. Every call is checked against the
     * manifest's [permissions].caps; missing cap -> FZ_ERR_PERM. */
    const fz_hal_api_t *hal;

    /* --- append new fields below this line, bump FZ_ABI_MINOR --- */
} fz_host_api_t;

/* ---- What a module gives to the core -------------------------------------- */
typedef struct fz_module_desc {
    uint32_t abi_major;              /* = FZ_ABI_MAJOR at build time */
    uint32_t abi_minor;              /* = FZ_ABI_MINOR at build time */
    uint32_t struct_size;            /* = sizeof(fz_module_desc_t)   */
    const char *name;                /* must equal manifest [module].name */
    const char *version;             /* must equal manifest version       */

    int  (*init)(const fz_host_api_t *host, void **ctx);
    int  (*run)(void *ctx);
    int  (*stop)(void *ctx);
    int  (*status)(void *ctx, fz_status_t *out);
    void (*cleanup)(void *ctx);
} fz_module_desc_t;

typedef const fz_module_desc_t *(*fz_module_get_fn)(void);

/* ---- Helpers for module authors ------------------------------------------ */

/* Each module .so gets its own copy of this pointer (static in header). */
static const fz_host_api_t *fz_host __attribute__((unused));

#define FZ_LOGD(...) do { if (fz_host) fz_host->log(FZ_LOG_DEBUG, __VA_ARGS__); } while (0)
#define FZ_LOGI(...) do { if (fz_host) fz_host->log(FZ_LOG_INFO,  __VA_ARGS__); } while (0)
#define FZ_LOGW(...) do { if (fz_host) fz_host->log(FZ_LOG_WARN,  __VA_ARGS__); } while (0)
#define FZ_LOGE(...) do { if (fz_host) fz_host->log(FZ_LOG_ERROR, __VA_ARGS__); } while (0)
#define FZ_PROGRESS(pct, msg) do { if (fz_host) fz_host->progress((pct), (msg)); } while (0)
#define FZ_HEARTBEAT()        do { if (fz_host) fz_host->heartbeat(); } while (0)
#define FZ_SHOULD_STOP()      (fz_host ? fz_host->should_stop() : 0)
#define FZ_HAL()              (fz_host ? fz_host->hal : (const fz_hal_api_t *)0)

/*
 * FZ_MODULE_DEFINE(name, version, init, run, stop, status, cleanup)
 *
 * Generates the exported fz_module_get() and stores the host pointer in
 * `fz_host` before your init() runs, so the FZ_LOG* macros work everywhere.
 */
#define FZ_MODULE_DEFINE(NAME, VERSION, INIT, RUN, STOP, STATUS, CLEANUP)      \
    static int fz__init_wrap(const fz_host_api_t *h, void **ctx) {             \
        fz_host = h;                                                           \
        return INIT(h, ctx);                                                   \
    }                                                                          \
    static const fz_module_desc_t fz__desc = {                                 \
        FZ_ABI_MAJOR, FZ_ABI_MINOR, (uint32_t)sizeof(fz_module_desc_t),        \
        NAME, VERSION,                                                         \
        fz__init_wrap, RUN, STOP, STATUS, CLEANUP                              \
    };                                                                         \
    __attribute__((visibility("default")))                                     \
    const fz_module_desc_t *fz_module_get(void) { return &fz__desc; }

#ifdef __cplusplus
}
#endif
#endif /* FLIPPA_MODULE_H */
