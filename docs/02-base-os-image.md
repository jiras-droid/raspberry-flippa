# 2. Base OS image

## Chosen path: minimal Raspberry Pi OS (Debian 13 "trixie", 64-bit) built with pi-gen

| Option | Verdict |
|---|---|
| Buildroot | Smallest and fastest-booting, but you maintain every package, the Wi-Fi firmware, the kernel config and the toolchain yourself. Every new module dependency means a Buildroot package. Great later, heavy now. |
| Yocto | Most powerful, steepest learning curve, multi-hour builds, 50+ GB of disk. Overkill for one board. |
| **Raspberry Pi OS via pi-gen** ✅ | It is the official tool that builds Raspberry Pi OS, so kernel, firmware, Wi-Fi and overlays are exactly what Raspberry Pi tests. We use only `stage0` + `stage1` (bare bootable Debian) and our own `stage-flippa`, **skipping `stage2` "Lite"** so there are no compilers, Python, Bluetooth or extras. A module that needs a Debian package is one line in a package list. Builds are scripted and pinned to a pi-gen tag, so they are reproducible and re-runnable. |

Flashing stock Raspberry Pi OS Lite by hand and running `raspi-config` is simpler still, but it is not reproducible. pi-gen gives the same result from a script.

## What the image contains

```
SD card
├── p1  /boot/firmware  FAT32 512 MB   config.txt, cmdline.txt, kernel  (editable from Windows)
├── p2  /               ext4  ~1 GB    READ-ONLY (overlayroot, RAM upper layer)
├── p3  /recovery       ext4  256 MB   read-only: factory core, previous core, factory modules
└── p4  /data           ext4  rest     READ-WRITE: modules, captures, config, logs, Wi-Fi profiles
                                         (created at 256 MB, grown to fill the card on first boot)
```

- **Read-only root**: `overlayroot=tmpfs:recurse=0` on the kernel command line. This is the same mechanism as `raspi-config → Performance → Overlay File System`. Writes to `/` go to RAM and vanish at reboot, so power cuts cannot corrupt the OS. `/data`, `/recovery` and `/boot/firmware` are real mounts and are not overlaid.
- **Persistent `/data`**: everything you change at runtime lives here.
- **Recovery partition**: see [section 8](08-build-deploy-update.md#rollback).
- **Minimal packages** (on top of stage0/1): `ssh sudo less nano avahi-daemon network-manager wpasupplicant firmware-brcm80211 raspberrypi-net-mods rfkill raspberrypi-sys-mods raspi-utils rpi-eeprom initramfs-tools overlayroot cloud-guest-utils e2fsprogs dosfstools console-setup kbd gpiod i2c-tools ca-certificates curl`. Edit [`image/stage-flippa/00-base/00-packages`](../image/stage-flippa/00-base/00-packages).
- **Boots straight into flippa**: `getty@tty1` is masked, `flippa.service` owns tty1, kernel messages go to tty3, no login prompt, no desktop.

### Interfaces (`config.txt`)

Appended by [`01-flippa/files/config.txt.flippa`](../image/stage-flippa/01-flippa/files/config.txt.flippa), which is the scripted equivalent of `raspi-config → Interface Options`:

```ini
dtparam=spi=on            # /dev/spidev0.0, /dev/spidev0.1
dtparam=i2c_arm=on        # /dev/i2c-1
enable_uart=1             # /dev/serial0 on GPIO14/15 (serial console removed from cmdline)
gpu_mem=16
[pi4]
dtoverlay=dwc2,dr_mode=otg   # USB-C OTG gadget mode
```

On a running device you can also use `sudo raspi-config nonint do_spi 0`, `do_i2c 0` and `do_serial_hw 0`, but because `/boot/firmware` is a real partition those edits persist, while anything `raspi-config` writes under `/etc` does not (read-only root). Prefer editing `config.txt` here and rebuilding.

### Kernel command line (`cmdline.txt`)

The stage removes `resize` (the root partition must not grow, because p3/p4 follow it) and the serial console, moves the console to tty3, and adds `overlayroot=tmpfs:recurse=0 quiet loglevel=3 logo.nologo vt.global_cursor_default=0 consoleblank=0`.

To **temporarily get a writable root**, put the SD card in your PC, open `cmdline.txt` on the boot drive in Notepad, delete `overlayroot=tmpfs:recurse=0` (keep it on one line), and boot. Put it back afterwards.

## Building the image

All settings are in [`image/flippa-image.conf`](../image/flippa-image.conf). Set at least `FIRST_USER_PASS`. Pasting your SSH public key into `PUBKEY_SSH_FIRST_USER` is recommended, and you can set `WIFI_SSID`/`WIFI_PSK`.

```bash
./image/build-image.sh            # Docker (default)
./image/build-image.sh --native   # pi-gen directly on Debian/Ubuntu (sudo)
./image/build-image.sh --xz       # also write a compressed .img.xz
```

The script:

1. cross-compiles the core and all libfz modules in a `debian:trixie` container (same glibc as the device),
2. clones pi-gen at the pinned `PIGEN_REF` into `image/work/pi-gen`,
3. runs pi-gen with `STAGE_LIST="stage0 stage1 stage-flippa"`,
4. appends the recovery and data partitions with [`finalize-image.sh`](../image/finalize-image.sh), which needs no loop devices,
5. writes `image/out/raspberry-flippa-YYYYMMDD.img` and a `.sha256`.

It is re-runnable: every run starts from a clean pi-gen container and regenerates the payload. Change `PIGEN_REF` to move to a newer Raspberry Pi OS.

### On Windows

Pick one:

- **GitHub Actions (no Linux needed)**: add a repository secret `FLIPPA_IMAGE_PASSWORD` (Settings → Secrets and variables → Actions), optionally `FLIPPA_SSH_PUBKEY`. Then go to Actions → **image** → Run workflow, and download the `.img.xz` from the finished run (about 1 hour).
- **WSL2 + Docker Desktop**:
  1. PowerShell (admin): `wsl --install -d Ubuntu`, then reboot.
  2. Install Docker Desktop and enable *Settings → Resources → WSL integration → Ubuntu*.
  3. Once, in PowerShell: `docker run --privileged --rm tonistiigi/binfmt --install arm64`
  4. In the Ubuntu terminal, **clone inside the Linux filesystem** (`~/`, not `/mnt/c/...`, because pi-gen fails on NTFS):
     ```bash
     sudo apt update && sudo apt install -y git
     git clone https://github.com/jiras-droid/raspberry-flippa ~/raspberry-flippa
     cd ~/raspberry-flippa && nano image/flippa-image.conf
     ./image/build-image.sh
     ```
  5. The image is at `\\wsl$\Ubuntu\home\<you>\raspberry-flippa\image\out\` in Explorer.
