# 4. Plugin ABI / module contract

The contract is defined in two headers: [`core/include/vipera/module.h`](../core/include/vipera/module.h) and [`core/include/vipera/hal.h`](../core/include/vipera/hal.h). This page explains the rules. It contains no module implementation.

## Entry points

A module is `module.so` exporting **exactly one symbol**, `vp_module_get()`, which returns a static descriptor:

```c
typedef struct vp_module_desc {
    uint32_t abi_major, abi_minor, struct_size;
    const char *name, *version;
    int  (*init)(const vp_host_api_t *host, void **ctx);   // module_init
    int  (*run)(void *ctx);                                 // module_run
    int  (*stop)(void *ctx);                                // module_stop
    int  (*status)(void *ctx, vp_status_t *out);            // module_status
    void (*cleanup)(void *ctx);                             // module_cleanup
} vp_module_desc_t;

VP_MODULE_DEFINE("my-module", "0.1.0",
                 module_init, module_run, module_stop, module_status, module_cleanup)
```

| Entry | Thread | Must |
|---|---|---|
| `module_init` | main | allocate state, open/claim hardware, validate config. Return within `start_timeout_s` (10 s). Non-zero → `FAILED`, `cleanup` is not called. |
| `module_run` | worker | do the work. Return `VP_OK` when done, `VP_ERR_STOPPED` after a stop, or a negative error. Long loops must poll `VP_SHOULD_STOP()` and call `VP_HEARTBEAT()`/`VP_PROGRESS()` at least every `heartbeat_s`. |
| `module_stop` | main (concurrent with run) | only *request* a stop (set an atomic flag, write to an eventfd). Never block, never free. |
| `module_status` | main (concurrent with run, ~4×/s) | fill `progress` (0–100 or -1) and a ≤63-char `text`. Thread-safe, non-blocking. |
| `module_cleanup` | main, after run returned | release everything `init` acquired. |

Why one symbol rather than five `dlsym` lookups: the descriptor carries `abi_major`/`struct_size`, so the loader can reject an incompatible module *before* calling any of its code.

## Manifest schema (`manifest.toml`)

```toml
[module]
name = "hello-stub"        # required, [a-z][a-z0-9-]*, equals folder name and descriptor name
version = "0.1.0"          # required, semver
abi = 1                    # required, VP_ABI_MAJOR it was built against
category = "system"        # folder under libvipera/modules/
description = "..."        # one line, shown in the UI and index
entry = "module.so"        # file to dlopen (default module.so)
author = ""

[hardware]
required = []              # physical parts that must be attached, e.g. ["cc1101"]
buses = []                 # exclusive while running: "spi0.1", "i2c1", "uart0", "usb-gadget"
gpio = []                  # exclusive while running: "gpio17"

[radio]
mode = "none"              # none | receive-only | transmit-capable

[resources]
ram_mb = 8                 # estimated peak RSS (informational, plus optional RLIMIT_AS)
timeout_s = 0              # max run time; 0 = until stopped
heartbeat_s = 5            # watchdog; 0 = off (only for short, finite modules)

[legal]
label = "SAFE"             # SAFE | RX-ONLY | TX-LICENSED | LAB-ONLY | OWN-DEVICES-ONLY
notes = ""                 # jurisdiction / licence notes shown in details

[deps]
modules = []               # other modules this one expects to be installed
packages = []              # Debian packages needed in the image (add to 00-packages)
min_core = "0.1.0"

[permissions]
caps = []                  # gpio, spi, i2c, uart, display, input, usb_gadget, power
```

The Module Manager refuses to start a module whose `abi` differs from the core's major, whose `entry` file is missing, or that is disabled in `index.toml`.

## Resource ownership

1. **Declare** every bus and GPIO line in `[hardware]` and the matching cap in `[permissions].caps`.
2. The core refuses to start a module if any declared bus/GPIO is held by a running module (`ERR spi0.1 is owned by …`). This holds even when `max_active > 1`.
3. The HAL returns `VP_ERR_PERM` for a bus whose cap you did not declare.
4. Handles belong to the module process and are released when it exits, but close them in `module_cleanup` anyway.
5. Write files only under `host->path(VP_PATH_CAPTURES)` (`/data/captures/<name>/`). Read config with `host->config_get()`.
6. `spi0.0` is normally the LCD. Put module devices on `spi0.1` or `spi1.x`.
7. The display and input belong to the core UI unless a module acquires them via the HAL (`display` / `input` caps). The UI is then paused (to be implemented with the display HAL).

## Error codes

`0` is success. Errors are **negative errno values**, so Linux call results pass straight through:

| Macro | Value | Meaning |
|---|---|---|
| `VP_OK` | 0 | success |
| `VP_ERR_GENERIC` | `-EIO` | unspecified failure |
| `VP_ERR_NOSYS` | `-ENOSYS` | HAL feature not implemented yet |
| `VP_ERR_PERM` | `-EPERM` | cap not declared in manifest |
| `VP_ERR_BUSY` | `-EBUSY` | resource owned by someone else |
| `VP_ERR_NODEV` | `-ENODEV` | hardware not attached |
| `VP_ERR_INVAL` | `-EINVAL` | bad argument/config |
| `VP_ERR_TIMEOUT` | `-ETIMEDOUT` | device timeout |
| `VP_ERR_NOMEM` | `-ENOMEM` | out of memory |
| `VP_ERR_STOPPED` | `-ECANCELED` | `run` returned because of a stop (counted as success) |

UI states: `IDLE → STARTING → RUNNING → STOPPING → EXITED_OK | FAILED | CRASHED | TIMEOUT`, plus `DISABLED`.

## Logging and progress

```c
VP_LOGD/I/W/E("fmt %d", x);     // -> /data/logs/modules/<name>.log + UI detail view
VP_PROGRESS(40, "scanning");     // percent (or -1) + short text; also a heartbeat
VP_HEARTBEAT();                  // "still alive" only
if (VP_SHOULD_STOP()) ...        // poll in every loop
```

Under the hood the runner sends one line per event over a pipe (`LOG`, `PROG`, `STAT`, `HB`, `STATE`, `EXIT`, `PUB`; see `core/src/ipc.h`). The core turns those into UI state. Keep log lines short (they are truncated to ~400 chars) and don't log in tight loops.

## Data channel to the phone

ABI 1.1 adds a binary-safe message channel between a running module and the phone app. The Pi stays the receiver/outputter, and the phone does the heavy processing. See [section 10](10-pi-phone-split.md) for what belongs where.

```c
VP_PUBLISH("raw", buf, len);          // <= VP_PUBLISH_MAX (32 KB); never blocks; dropped if nobody listens
VP_PUBLISH_STR("status", "{\"rssi\":-61}");
char ch[VP_CHANNEL_MAX]; uint8_t in[512];
int n = VP_RECV(ch, in, sizeof in, 100);   // wait up to 100 ms; n = bytes, -EAGAIN = nothing,
                                            // -EMSGSIZE = too big for buf (dropped), -ENOSYS = core < 1.1
```

- Channel names: `[a-z0-9._-]`, 1–31 characters. Anything else returns `VP_ERR_INVAL`.
- Both calls are thread-safe. `VP_RECV` wakes early when a stop is requested, so a `VP_RECV(..., 100)` loop can replace `usleep(100000)` without slowing down stop.
- Wire format: the runner writes `PUB <ch> <base64>` up the status pipe (fd 3). The core writes `IN <ch> <base64>` down a second pipe (fd 4, `VIPERA_INPUT_FD`). The core passes the base64 straight through to `GET /api/events` (Server-Sent Events). The phone sends with `POST /api/send/<module>/<channel>` (raw body), which returns `409` if the module isn't running and `503` if its queue is full.
- Phone side: put `web/ui.js` in the module folder. The phone app loads it into the module's sheet (`GET /m/<module>/ui.js`) and calls `mount(api)` with `api.on(ch, fn)`, `api.send(ch, data)`, `api.el` and more (see the hello-stub's `ui.js`).
- Tests: `vp_test_push_input("ping", "hi", 2)` feeds `VP_RECV`; `vp_test_published("pong", "hi", 2)` checks what was published.

## Loader strategy

**Default: isolated child process** (`vipera-runner` per module, `dlopen` inside it). Already implemented.

| | In-process `dlopen` | Child process + `dlopen` (default) |
|---|---|---|
| Crash isolation | a segfault kills the core and UI | only the module dies |
| Hang recovery | can't kill a thread safely | `SIGKILL` the process group |
| Leaks / fd leaks | accumulate in the core forever | freed on exit |
| Start latency | ~1 ms | ~5–10 ms |
| RAM | 0 extra | ~1 MB per running module |
| Shared state with core | direct | via pipe / HAL |

When to switch: in-process only makes sense for tiny, trusted, latency-critical "service" modules that must share core memory, such as a display driver. Even then, keep the descriptor identical, so the same `.so` works both ways. Out-of-process with a non-C module (e.g. a Python script) would need a different runner (`entry = "run.py"`, `runner = "python"`) that speaks the same pipe protocol. That is a natural ABI-minor extension.

## ABI versioning rules

1. `VP_ABI_MAJOR` (currently **1**) changes only for breaking changes: reordering/removing fields, changing signatures or semantics. The core refuses modules with a different major; rebuild them.
2. `VP_ABI_MINOR` (currently **1**: 1.1 added `publish`/`recv`) increments when fields are **appended** to the end of `vp_host_api_t` or `vp_hal_api_t`. Old modules never read the new fields, so they keep working.
3. A module that wants a newer field checks first: `if (host->abi_minor >= 2) host->new_thing();` (or compare `struct_size`). The runner warns when a module was built against a newer minor than the core.
4. Never reorder, remove, or change the type of an existing field within a major.
5. Manifests may gain new optional keys at any time. Unknown keys are ignored, so old manifests stay valid.
6. Each module is built against the headers in `core/include`. The core version is in `vipera --version`, and `min_core` in the manifest documents the oldest core a module needs.
