# vipera

My own firmware for a DIY Flipper-style multi-tool on a **Raspberry Pi 4 Model B (1 GB)**.

This repo is the **foundation only**: a minimal read-only Linux image, a core daemon written in C with a module manager, a HAL of stubs, a button/LCD menu with an optional HTTP mirror, a stable plugin ABI, a module library skeleton (`libvipera`) and the build/deploy pipeline. **It contains no functional modules**: no RF, RFID, Wi-Fi, BadUSB or network tools. One empty `hello-stub` proves the plugin path end to end. Real modules get dropped in later without touching the core.

The software is not based on RaspyJack, FlipperPi, CapibaraZero or any other Flipper clone.

```
┌──────────────── Raspberry Pi 4 ────────────────┐
│ /boot/firmware   config.txt: SPI, I²C, UART, OTG │
│ / (read-only, overlayroot)                       │
│   systemd ─► vipera (core, C)                    │
│               ├ Module Manager ─ scans /data/modules
│               ├ UI on tty1 (LCD/HDMI): snake boot anim, menu, Snake game
│               ├ phone web app on :80 over the Pi's own hotspot
│               ├ ctl socket (viperactl) + HTTP    │
│               └ watchdog ─► vipera-runner ─► module.so (isolated process)
│                                  └ HAL (stubs: GPIO SPI I²C UART display input USB power)
│ /data (rw)   modules/ captures/ config/ logs/    │
│ /recovery    factory core, previous core, factory modules
└─────────────────────────────────────────────────┘
```

## The guide

| # | Section | |
|---|---|---|
| 1 | [Core hardware BOM](docs/01-hardware-bom.md) | what to buy now, future module hardware, 3.3 V and OTG notes |
| 2 | [Base OS image](docs/02-base-os-image.md) | why pi-gen, partitions, read-only root, building the `.img` |
| 3 | [Core firmware daemon](docs/03-core-daemon.md) | why C, process model, HAL, UI, HTTP, watchdog/failure handling |
| 4 | [Plugin ABI / module contract](docs/04-plugin-abi.md) | entry points, manifest schema, ownership, errors, loader, versioning |
| 5 | [Module library skeleton](docs/05-module-library.md) | `libvipera/` layout, `build.sh`, `index.toml`, `deploy.sh`, `new-module.sh` |
| 6 | [Empty reference stub](docs/06-stub-module.md) | `hello-stub` |
| 7 | [New-module checklist](docs/07-new-module-checklist.md) | the 10-step workflow for every module |
| 8 | [Build, deploy, update, rollback](docs/08-build-deploy-update.md) | step by step, Windows-first |
| 9 | [Backpack mode: phone control](docs/09-phone-backpack.md) | Pi hotspot, phone web app, ASCII snake boot, Snake game |
| 10 | [Pi vs phone: who does what](docs/10-pi-phone-split.md) | data link (`VP_PUBLISH`/`VP_RECV`), phone-side `ui.js`, IR / Sub-GHz / SDR / NFC / CAN placement |
| 11 | [Flipper-style module set](docs/11-flipper-modules.md) | gpio, ir, subghz, nfc, badusb, the on-Pi confirm gate, HAL gaps |
| 12 | [Hardware list + bring-up](docs/12-hardware-and-bringup.md) | what to buy, flash, wire and enable each module, step by step |

**The Pi is the receiver/outputter, the phone is the brain.** Modules on the Pi handle the hardware and timing, then stream data to the phone with `VP_PUBLISH`. The phone decodes, displays and stores it (a module's `web/ui.js`), and sends commands back with `VP_RECV` ([section 10](docs/10-pi-phone-split.md)).

**Backpack mode**: no screen needed. The Pi starts a WPA2 hotspot, and your phone opens `http://10.42.0.1` to get the module picker, live status/logs and a Snake game ([section 9](docs/09-phone-backpack.md)).

## Quick start (Windows + WSL2)

```bash
# in Ubuntu (WSL2)
sudo apt install -y git make gcc gcc-aarch64-linux-gnu
git clone https://github.com/jiras-droid/raspberry-flippa ~/raspberry-flippa && cd ~/raspberry-flippa
make -C core test                      # build + integration tests on the PC
nano image/vipera-image.conf           # set FIRST_USER_PASS and AP_PSK (+ SSH key, Wi-Fi)
./image/build-image.sh                 # needs Docker Desktop; or use the "image" GitHub Action
```

Flash `image/out/vipera-*.img` with Raspberry Pi Imager ("Use custom"), boot, then either join the `vipera` Wi-Fi with your phone and open the link the build printed, or `ssh vipera@vipera.local` → `viperactl start hello-stub`.

Try it on your PC first, no Pi needed:
```bash
make -C core && (cd libvipera && ./build.sh --native)
mkdir -p ~/fz/modules && cp -r libvipera/out/hello-stub ~/fz/modules/
core/build/vipera --dev ~/fz          # terminal UI; phone/web app at http://localhost:8080
```

## Repo layout

```
core/            C daemon: vipera, vipera-runner, viperactl, HAL stubs, ABI headers, tests
  include/vipera/  module.h + hal.h  <- the plugin ABI
libvipera/           module library: modules/<category>/<name>/, build.sh, deploy.sh(.ps1), new-module.sh, index.toml
image/           pi-gen stage, image config, build-image.sh, finalize-image.sh
tools/           cross-build.sh + Dockerfile (Debian trixie aarch64 toolchain)
docs/            the guide
.github/         ci.yml (tests + cross-compile on every push), image.yml (manual image build)
```

## Status

| Piece | State |
|---|---|
| Core daemon, runner, watchdog, module manager, UI, HTTP, viperactl | working; tested on x86 by CI and cross-compiled for aarch64 |
| Phone web app, snake boot animation, Snake game | working in `--dev` mode and a phone-sized browser |
| Pi hotspot (NetworkManager AP + fallback) | scripted; needs a first test on real hardware |
| HAL | interfaces only, every call returns `-ENOSYS` |
| hello-stub | working |
| OS image build | scripted; first real build + boot on hardware still to be confirmed |
