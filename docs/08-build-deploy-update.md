# 8. Build, deploy, and update flow

Windows is the main path below. Linux users skip the WSL bits.

## 0. One-time setup on Windows

1. **WSL2 + Ubuntu**: PowerShell as admin → `wsl --install -d Ubuntu` → reboot → create your Linux user.
2. In the Ubuntu terminal:
   ```bash
   sudo apt update && sudo apt install -y git make gcc gcc-aarch64-linux-gnu curl shellcheck
   git clone https://github.com/jiras-droid/raspberry-flippa ~/raspberry-flippa
   cd ~/raspberry-flippa && make -C core test     # should end with "ALL TESTS PASSED"
   ```
   (Private repo: use `gh auth login` or a personal access token when git asks.)
3. **Docker Desktop** (only to build the OS image locally): install it, enable WSL integration for Ubuntu, then once: `docker run --privileged --rm tonistiigi/binfmt --install arm64`.
4. **Flashing tool**: [Raspberry Pi Imager](https://www.raspberrypi.com/software/) or [balenaEtcher](https://etcher.balena.io/).
5. Windows has `ssh`/`scp` built in (Windows 10 1809+). Check with `ssh -V` in PowerShell.

## 1. Build the OS image

Edit `image/vipera-image.conf` (password, SSH key, Wi-Fi, country, timezone), then either:

- **Locally**: `./image/build-image.sh` in WSL → `image/out/vipera-YYYYMMDD.img` (30–60 min the first time).
- **On GitHub**: add the `VIPERA_IMAGE_PASSWORD` secret, Actions → **image** → *Run workflow*, and download the artifact (`.img.xz`). Private repos have a monthly Actions minutes quota; one build uses about 60–90 minutes.

## 2. Flash the microSD

**Raspberry Pi Imager**: *Choose Device* → Raspberry Pi 4 → *Choose OS* → **Use Custom** → pick the `.img` or `.img.xz` → *Choose Storage* → your SD card → Next → when asked about OS customisation choose **No** (the image is already configured, and customisation would add cloud-init files we don't use) → Yes to erase.

**balenaEtcher**: *Flash from file* → image → *Select target* → SD card → *Flash!*

Windows may offer to "format" the new partitions it can't read (ext4). **Click Cancel.** Only the small FAT boot drive is readable on Windows, which is expected.

## 3. First boot and checks

1. Insert the SD card, attach the LCD HAT or HDMI, and power on. First boot takes ~1 minute because it grows `/data` to fill the card and saves the device's SSH keys.
2. The screen shows the vipera menu with `hello-stub IDLE`. No login prompt.
3. From Windows PowerShell:
   ```powershell
   ssh vipera@vipera.local
   ```
   (If `vipera.local` doesn't resolve, find the IP in your router and use that.)
4. On the device:
   ```bash
   systemctl status vipera          # active (running), "vipera running"
   viperactl version                # vipera 0.1.0 abi 1.0
   viperactl list                   # hello-stub  IDLE ... SAFE
   viperactl start hello-stub       # UI: RUN, progress climbs
   sleep 6; viperactl status hello-stub   # state: EXITED_OK
   findmnt /                        # overlayroot -> root is read-only
   df -h /data                      # whole card minus OS
   journalctl -u vipera -b          # core log
   ```
5. Optional browser check: `ssh -L 8080:localhost:8080 vipera@vipera.local`, then open http://localhost:8080 on Windows.

## 4. Add a module without reflashing

In WSL:

```bash
cd ~/raspberry-flippa/libvipera
./new-module.sh tools my-first-module
./build.sh --test my-first-module       # on the PC
./build.sh my-first-module              # cross-compile -> out/my-first-module/
VIPERA_HOST=vipera.local ./deploy.sh my-first-module
```

or from PowerShell after building in WSL (`\\wsl$\Ubuntu\home\<you>\raspberry-flippa\libvipera`):

```powershell
cd \\wsl$\Ubuntu\home\<you>\raspberry-flippa\libvipera
.\deploy.ps1 my-first-module
```

The output ends with `viperactl list` showing `my-first-module IDLE`. It is also in the device menu right away (the deploy triggers a rescan). Start it from the buttons or with `viperactl start my-first-module`.

## 5. Update the core without reflashing

```bash
make -C core CROSS=aarch64-linux-gnu- BUILD=build-arm64 dist
scp core/build-arm64/vipera-core-*-aarch64.tar.gz vipera@vipera.local:/tmp/
ssh vipera@vipera.local 'sudo vipera-recovery core-update /tmp/vipera-core-*-aarch64.tar.gz && sudo reboot'
```

The old core is saved to `/recovery/core-prev.tar.gz` first. Rebuilding and reflashing the image is the other way, and it also updates the OS.

## Rollback

Work down this list. Each step is more drastic than the one before.

| Problem | Fix |
|---|---|
| New module version misbehaves | `./deploy.sh --rollback <name>` (previous bundle from `/data/modules/.backup/`) |
| Module crashes repeatedly | Nothing to do: after 3 crashes it is auto-disabled (`OFF`). Fix it, redeploy, then `viperactl enable <name>` |
| Module set as `autostart` breaks boot | Safe mode (below), then remove `autostart` from `/data/config/vipera.conf` |
| All modules messed up | `sudo vipera-recovery modules-reset` (old ones kept in `/data/modules.broken-<time>`) |
| New core is broken | `sudo vipera-recovery core-rollback && sudo reboot`, or `core-factory` for the image's original core |
| Can't SSH in / core crash-loops | **Safe mode from Windows**: put the SD card in your PC, create an empty file `vipera-safe.txt` on the boot drive, boot. The core starts without autostart. Remove the file afterwards (`sudo vipera-recovery safe-mode off`). The core also enters safe mode by itself after 3 restarts in a row without 60 s of uptime. |
| OS-level change went wrong (made via `vipera-recovery shell-rw`) | On the PC, delete `overlayroot=tmpfs:recurse=0` from `cmdline.txt` to boot read-write and fix it. Or reflash. |
| Anything else | Back up data first (`scp -r vipera@vipera.local:/data ./vipera-backup`), then reflash the image. Reflashing erases `/data`. Copy your modules/captures back afterwards. |

Because the root filesystem is read-only, a bad module or a power cut cannot damage the OS itself. The worst case for `/data` is a reflash.
