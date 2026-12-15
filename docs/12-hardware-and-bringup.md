# 12. Hardware shopping list + step-by-step bring-up

Everything you need to go from nothing to a working vipera device, and the
order to do it in. If you only want to try the software, you need **no extra
hardware** — skip to [testing on a PC](#appendix-test-on-a-pc-no-hardware).

> Reality check: the modules are written, but a few still need their **HAL
> driver** filled in before the chip actually does anything (see the status
> column below). `gpio` is the one that works end-to-end with the least effort.
> Ping me for whichever HAL you want next and I'll write it.

---

## Part A — What to buy

### 1. Core (required for any build)

| # | Part | ~Price | Notes |
|---|---|---|---|
| 1 | **Raspberry Pi 4 Model B (1 GB)** | — | you have this |
| 2 | **microSD card 16 GB+** (A1/A2, U3) | $6 | "High Endurance" lasts longer |
| 3 | **USB-C PSU 5 V / 3 A** (official 15.3 W) | $8 | weak supplies cause random resets |
| 4 | **Screen + input**, pick one: | | |
| 4a | Waveshare 1.44" LCD HAT (ST7735S, joystick + 3 keys) | $12 | plugs on the 40-pin header; feels like a Flipper |
| 4b | or any HDMI screen + USB keyboard | — | zero config, menu shows on the console |
| 5 | Heatsink / small fan | $5 | Pi 4 throttles at ~80 °C |

That alone boots the device, shows the menu, runs the stub + the software side
of every module.

### 2. Per-module hardware (add only what you want)

| Module | Part to buy | ~Price | Bus | HAL status |
|---|---|---|---|---|
| **gpio** | just an LED + 330 Ω resistor (or a jumper wire) | <$1 | GPIO | needs `hal_gpio` (~80 lines) — **easiest to finish** |
| **ir** | IR receiver **TSOP38238** + IR LED + 100 Ω resistor + NPN transistor (2N2222) | ~$2 | GPIO / LIRC | needs kernel `gpio-ir` overlays |
| **subghz** | **CC1101** 433 MHz SPI module (get the 433 version for EU) | ~$5 | SPI | needs `hal_spi` (~80 lines) |
| **nfc** | **MFRC522** 13.56 MHz SPI module (3.3 V) | ~$3 | SPI | needs `hal_spi` (same as subghz) |
| **badusb** | **USB-C male → USB-A female OTG cable** | ~$3 | USB gadget | needs `hal_usb_hid` (~150 lines, the big one) |

Buy once: a **breadboard + jumper wires** (~$6) and a **40-pin GPIO reference /
T-cobbler** make all the wiring far easier.

> **3.3 V only.** Pi GPIO is **not** 5 V tolerant. Power every module from the
> Pi's 3.3 V pin, not 5 V, and never feed a 5 V signal into a GPIO. See the
> warnings in [section 1](01-hardware-bom.md#electrical-warnings).

**Minimum interesting kit:** Pi + SD + PSU + an LED (gpio) + a CC1101 (subghz).
Under ~$25 on top of the Pi.

---

## Part B — Step by step

### Step 1 — Build and flash the image (on your Windows PC, in WSL)

```bash
# in Ubuntu (WSL2)
cd ~/raspberry-flippa && git pull
nano image/vipera-image.conf     # set FIRST_USER_PASS, AP_PSK, and your Wi-Fi (optional)
./image/build-image.sh           # needs Docker Desktop running; ~20-40 min
```

This produces `image/out/vipera-<date>.img`. Flash it with **Raspberry Pi
Imager** (choose "Use custom") onto the microSD.

No Docker? Use the **"image" GitHub Action** in the repo (Actions tab → run it →
download the `.img` artifact).

### Step 2 — First boot and connect

1. Put the SD in the Pi, connect your screen (or nothing, for headless), power on.
2. First boot grows the data partition and starts the `vipera` service. Give it ~60 s.
3. Connect to it one of two ways:
   - **Hotspot:** join the Wi-Fi called **`vipera`** (password = your `AP_PSK`), open `http://10.42.0.1` on your phone.
   - **SSH:** `ssh vipera@vipera.local` (user `vipera`, your `FIRST_USER_PASS`).
4. Check it's alive: `viperactl list` over SSH, or the menu on screen / phone.

At this point every module shows up and reports "no hardware" until you wire one
up. That's expected.

### Step 3 — Wire up a module and enable it

Power the Pi **off** before wiring anything. Pin numbers below are **BCM**
(the GPIO numbers), matching each module's README.

**gpio (LED blink — the easy win):**
- LED long leg → **GPIO17 (pin 11)** → 330 Ω resistor → **GND (pin 9)**.
- No overlay needed. Once `hal_gpio` is in: start `gpio`, then on the phone send channel `cmd` = `set 17 1` to light it.

**ir:**
- TSOP38238: OUT → **GPIO17**, VCC → **3.3 V**, GND → GND.
- IR LED: **GPIO18** → transistor base (via ~1 kΩ) → LED + 100 Ω → GND (don't drive the LED straight off a pin).
- Add to `/boot/firmware/config.txt`: `dtoverlay=gpio-ir,gpio_pin=17` and `dtoverlay=gpio-ir-tx,gpio_pin=18`. Reboot.

**subghz (CC1101) and nfc (MFRC522)** — both on SPI0:

| Module pin | Pi pin (BCM) |
|---|---|
| VCC / 3.3V | **3.3 V** |
| GND | GND |
| SCK | GPIO11 |
| MISO | GPIO9 |
| MOSI | GPIO10 |
| CS / CSN / SDA | GPIO8 (CE0) |
| GDO0 (CC1101) / RST (MFRC522) | GPIO25 |

- Enable SPI: `dtparam=spi=on` in `config.txt` (the image already does this). Reboot.
- Run one at a time (CS clash if both are on CE0; put the second on CE1/GPIO7 later).

**badusb:**
- Connect the Pi's **USB-C port** to the target computer with the OTG cable.
- The image already sets `dtoverlay=dwc2,dr_mode=otg`. Needs the USB-HID HAL before it types.
- Power: in gadget mode the Pi draws power from the target's USB, or power it via the 5 V GPIO pins.

### Step 4 — Confirm it works

```bash
viperactl rescan            # pick up any new module files
viperactl list              # the module should be there
viperactl start <name>      # gated ones (subghz/nfc/badusb): add 'confirm'
viperactl status <name>
```

Or just use the phone app: tap the module → START (confirm the TX ones), and
watch the live DATA LINK panel.

### Step 5 — Add more modules later (no reflash)

Build a module on your PC and push it straight to the device:

```bash
cd libvipera
./build.sh <name>                 # or .\deploy.ps1 on Windows PowerShell
./deploy.sh <name>                # scp to the Pi + viperactl rescan
```

See [section 8](08-build-deploy-update.md) for deploy/rollback details.

---

## What still needs me (the HAL)

Each module above works end-to-end once its HAL driver is written. In effort
order: **gpio → spi (unlocks subghz + nfc) → IR overlays → usb-hid (badusb)**.
Details and line estimates are in [section 11](11-flipper-modules.md#hal-gaps-to-fill-makes-the-modules-do-real-work).
Tell me which hardware you're buying and I'll fill that HAL path so your first
real module actually does something.

---

## Appendix — test on a PC (no hardware)

You don't need any of this to try the software. On your PC:

```bash
make -C core test
(cd libvipera && ./build.sh --native)
rm -rf ~/fz/modules && mkdir -p ~/fz/modules
cp -r libvipera/out/{gpio,ir,subghz,nfc,badusb,hello-stub} ~/fz/modules/
core/build/vipera --dev ~/fz        # menu in the terminal; phone app at http://localhost:8080
```

Everything runs and reports "no hardware" — you can still exercise the menu,
start/stop, the TX confirm gate, the phone data link, logs and Snake.
