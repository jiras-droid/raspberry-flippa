# 3. Core firmware daemon

## Language: C (C11)

The core is written in C rather than Rust for these reasons:

- **Footprint on a 1 GB Pi**: the core is ~1–2 MB RSS with no runtime and no allocator surprises. The runner process per module costs ~1 MB plus whatever the module uses.
- **The plugin ABI is a C ABI anyway.** `dlopen` with a struct of function pointers is native C. Rust would need `extern "C"` + `#[repr(C)]` + `unsafe` at exactly the boundary that has to be stable for years.
- **Every Linux hardware API we wrap is C**: libgpiod, spidev, i2c-dev, termios, configfs, evdev.
- **Toolchain**: one `apt install gcc-aarch64-linux-gnu`, works in WSL2/Docker/CI, builds in seconds.
- Modules can still be written in Rust, C++ or Zig later: anything that exports `vp_module_get` with the C layout works.

Rust would be the better pick if the core grew large network-facing parsers. The isolation design (modules in separate processes) already limits the blast radius of C bugs in modules.

## Process model

```
systemd ──► vipera (core, PID ~300, Type=notify, WatchdogSec=20)
              │  poll() loop: signalfd, timerfd 250 ms, UI input, ctl socket, HTTP, module pipes
              │
              ├── fork+exec ──► vipera-runner /data/modules/hello-stub/module.so
              │                   dlopen → ABI check → module_init → module_run (thread)
              │                   main thread: SIGTERM → module_stop, polls module_status
              │                   ──status pipe (fd 3, line protocol)──► core
              └── (max_active = 1 by default)
```

A module **never runs inside the core**. A segfault, `abort()`, infinite loop or memory leak only kills its runner process.

## Source layout

| File | Role |
|---|---|
| `core/src/main.c` | config layering, safe mode, signals, poll loop, sd_notify watchdog |
| `core/src/modmgr.c` | Module Manager: scan, manifest parse, `index.toml`, start/stop, ownership checks, watchdog, quarantine |
| `core/src/runner.c` | `vipera-runner`: loads one module, implements the host API |
| `core/src/hal/*.c` | HAL stubs (GPIO, SPI, I²C, UART, display, input, USB gadget, power), all `-ENOSYS`; `hal.c` enforces manifest caps |
| `core/src/ui.c` | button/LCD menu on a tty, evdev input |
| `core/src/server.c` | control socket `/run/vipera/ctl.sock` + optional HTTP |
| `core/src/cmd.c` | the one command interpreter both of those use |
| `core/src/conf.c` | TOML-subset parser (config, manifests, index) |
| `core/src/viperactl.c` | CLI client |
| `core/systemd/vipera.service` | unit |
| `core/config/vipera.conf` | defaults → `/etc/vipera/vipera.conf` |

## Boot

`vipera.service` is `WantedBy=multi-user.target`, `Conflicts=getty@tty1.service` (and getty@tty1 is masked in the image), `RequiresMountsFor=/data`. It is `Type=notify` and pings the systemd watchdog every half `WatchdogSec`. If the core hangs, systemd kills and restarts it (`Restart=always`). The core runs with `OOMScoreAdjust=-500`, so under memory pressure the kernel kills a module first.

## HAL

[`core/include/vipera/hal.h`](../core/include/vipera/hal.h) is the interface modules see. Every function currently returns `-ENOSYS`. Implementation notes are at the top of each stub file. The HAL lives in the **runner** (module process), so hardware handles die with the module. Each call first checks the module's `[permissions].caps` and returns `-EPERM` if the cap is missing.

| HAL group | Linux API to implement with | Stub file |
|---|---|---|
| GPIO | libgpiod v2, `/dev/gpiochip0` | `hal/gpio.c` |
| SPI | spidev `/dev/spidevB.C` | `hal/spi.c` |
| I²C | `/dev/i2c-N` + `I2C_RDWR` | `hal/i2c.c` |
| UART | termios on `/dev/serial0` etc. | `hal/uart.c` |
| Display | `/dev/fb1` mmap or DRM dumb buffer | `hal/display.c` |
| Input | keys forwarded from the core's evdev | `hal/input.c` |
| USB OTG / HID gadget | configfs `/sys/kernel/config/usb_gadget` | `hal/usb_gadget.c` |
| Power / battery | thermal sysfs, `vcgencmd get_throttled`, I²C fuel gauge | `hal/power.c` |

## Storage, config, logs

| Path | What |
|---|---|
| `/data/modules/<name>/` | deployed module bundles (`module.so`, `manifest.toml`, README) |
| `/data/modules/index.toml` | device index: `enabled` / `order` per module, rewritten on each rescan |
| `/data/captures/<name>/` | the only place a module should write output |
| `/data/config/vipera.conf` | your overrides of `/etc/vipera/vipera.conf` |
| `/data/config/modules/<name>.conf` | per-module settings, read with `host->config_get()` |
| `/data/logs/core.log` | core log (rotates at 1 MB → `.1`); also in `journalctl -u vipera` |
| `/data/logs/modules/<name>.log` | module log lines; `<name>.stdout` for raw stdout/stderr |

Config format is a small TOML subset (`[section]`, `key = "str" | 123 | true | ["a","b"]`). All keys are documented in [`core/config/vipera.conf`](../core/config/vipera.conf).

## UI

- **Screen**: plain text on `/dev/tty1`. On HDMI it just works. On an SPI LCD the kernel's `fbtft` driver creates `/dev/fb1`, and `fbcon=map:1` in `cmdline.txt` puts tty1 on it, so the kernel draws the text and we need no graphics code. Set `ui.cols` / `ui.rows` to the grid (128×128 with the 8×16 font is 16×8).
- **Buttons**: any evdev device with arrow/enter keys. HAT joysticks become evdev devices through the `gpio-key` overlay (examples in `config.txt`). USB keyboards work too.
- **Screens**: ASCII snake **boot animation** (reveals the logo, shows boot steps, any key skips) → **module picker** (grouped by category, coloured state icons, spinner while running, progress bars on wide screens) → **details** (state, progress bar, status text, legal label, last log lines). Built-in apps under `-[apps]`: **snake** (playable with the joystick, high score kept in `/data/config/snake.hi`) and **about / wifi** (IPs, web URL, temp, RAM).
- **Keys**: ↑/↓ select · **OK** start/stop/open · → details · ←/Back return · **KEY1** rescan. In Snake: arrows steer, OK pauses, Back exits. Dev mode also takes WASD / hjkl, `r` and `q`.
- `ui.color` and `ui.splash` switch colours and the animation off.
- **Phone app**: see [section 9](09-phone-backpack.md).

### HTTP mirror (optional)

On by default at `127.0.0.1:8080`, so it is only reachable from the device (`ssh -L 8080:localhost:8080 vipera@vipera.local`, then open http://localhost:8080). To reach it over Wi-Fi, set in `/data/config/vipera.conf`:

```toml
[http]
bind = "0.0.0.0"
token = "something-secret"   # then open http://vipera.local:8080/?token=something-secret
```

| Method | Path | Same as |
|---|---|---|
| GET | `/` | phone web app (`http.web_dir`), or a minimal built-in page if not installed |
| GET | `/api/state.json` | everything the app shows, as JSON |
| GET | `/api/list`, `/api/status`, `/api/status/<name>`, `/api/logs/<name>`, `/api/version` | `viperactl list`… |
| POST | `/api/start/<name>`, `/api/stop[/<name>]`, `/api/rescan`, `/api/enable/<name>`, `/api/disable/<name>`, `/api/key/<up\|down\|ok\|…>` | `viperactl start`… |

`viperactl` (over the Unix socket) supports the same commands, plus `help`.

## Failure handling

| Failure | Detection | Action |
|---|---|---|
| module segfaults / aborts | `SIGCHLD`, `WIFSIGNALED` | state `CRASHED`, process group killed, logged |
| `module_init` hangs | not `RUNNING` within `start_timeout_s` (10 s) | `SIGKILL` → `TIMEOUT` |
| `module_run` hangs | no heartbeat/progress/log for `heartbeat_s` (manifest) | `SIGKILL` → `TIMEOUT` |
| runs too long | `timeout_s` (manifest) | graceful stop |
| ignores stop | still alive `stop_grace_s` (3 s) after SIGTERM | `SIGKILL` → `TIMEOUT` |
| keeps crashing | `quarantine_after` (3) crashes/timeouts in a row | auto-disabled in `index.toml` (`viperactl enable <name>` to retry) |
| module leaks memory | optional `module_mem_mb` RLIMIT_AS; kernel OOM prefers modules | process dies → `CRASHED` |
| core dies | runner has `PR_SET_PDEATHSIG` | all modules die with it; systemd restarts the core |
| core hangs | systemd `WatchdogSec=20` | systemd restarts the core |
| core crash-loops | boot counter: 3 starts without 60 s uptime | **safe mode** (no autostart) |
| module forks helpers | module runs in its own process group | whole group killed on exit |

`core/tests/run-tests.sh` (run by `make -C core test` and CI) exercises all of these with test fixtures.

## Run it on your PC (WSL2 / Linux)

```bash
make -C core && make -C core test          # build + integration tests
cd libvipera && ./build.sh --native && cd ..
mkdir -p /tmp/fz/modules && cp -r libvipera/out/hello-stub /tmp/fz/modules/
core/build/vipera --dev /tmp/fz            # UI in this terminal: arrows, Enter, Ctrl-C to quit
VIPERA_CTL=/tmp/fz/run/ctl.sock core/build/viperactl list    # from another terminal
```
