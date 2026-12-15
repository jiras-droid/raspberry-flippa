# 7. Checklist for every new module

Follow it in order, every time. Nothing here touches the core.

1. **Generate**: `cd libvipera && ./new-module.sh <category> <name> [--radio none|receive-only|transmit-capable]`
2. **Fill the manifest** (`modules/<category>/<name>/manifest.toml`):
   - `description`, `version`
   - `[hardware] required / buses / gpio`: every bus and pin you will touch
   - `[permissions] caps`: matching caps (`spi`, `gpio`, …)
   - `[radio] mode`
   - `[resources] ram_mb / timeout_s / heartbeat_s`
   - `[deps] packages`: and add them to `image/stage-vipera/00-base/00-packages` (needs an image rebuild), or install via `sudo vipera-recovery shell-rw` → `apt install …`
3. **Implement the HAL pieces you need** in `core/src/hal/<bus>.c`, if they are still stubs. This is the only time you touch `core/`, and it happens once per bus, not per module.
4. **Implement the entry points** in `src/<name>.c`: `module_init` (claim) → `module_run` (loop with `VP_SHOULD_STOP()` + `VP_PROGRESS()`) → `module_stop` (flag only) → `module_status` (snapshot) → `module_cleanup` (release).
4b. **Split Pi vs phone** ([section 10](10-pi-phone-split.md)): keep hardware, timing and safety limits in C on the Pi, and `VP_PUBLISH` the raw-ish result. Put decoding, display and storage in `web/ui.js` (generated for you; delete `web/` if the module needs no phone UI).
5. **Test on the PC**: `./build.sh --test <name>`. Extend `tests/test_<name>.c` with checks.
6. **Build**: `./build.sh <name>`. Fix every warning, especially the legal-label one.
7. **Deploy**: `./deploy.sh <name>` (or `.\deploy.ps1 <name>`).
8. **Test on the device**: `viperactl start <name>` → `status` → `stop`. Then test with the buttons. Kill it mid-run (`viperactl stop`) and pull the hardware out to confirm it fails cleanly (`FAILED`, not a hang).
9. **Tag the legal label** in `[legal] label` + `notes` (`SAFE`, `RX-ONLY`, `TX-LICENSED`, `LAB-ONLY`, `OWN-DEVICES-ONLY`) and in the README. Only use transmit-capable or access-testing modules on equipment you own or have written permission to test, within your local radio regulations.
10. **Commit**: `git add libvipera/modules/<category>/<name> libvipera/index.toml && git commit`, push, and let CI cross-compile it.
