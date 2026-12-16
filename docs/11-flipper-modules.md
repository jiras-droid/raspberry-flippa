# 11. Flipper-style module set

vipera modules that cover a stock Flipper Zero's apps. Each is a normal vipera
module (manifest + the five entry points + host tests) under
`libvipera/modules/`, built by `libvipera/build.sh`, shipped in the image, and
picked up by a rescan with no reflash. They follow the
[Pi/phone split](10-pi-phone-split.md): the C module on the Pi owns the
hardware and timing; decoding, display and storage go to the phone.

| Module | Category | Hardware | Bus | Gated? |
|---|---|---|---|---|
| `gpio` | hardware | LED / wire | gpio | no |
| `ir` | ir | IR receiver + IR LED | gpio / LIRC | no (IR is unlicensed) |
| `subghz` | rf | CC1101 | spi | **yes** (can transmit) |
| `nfc` | rfid | MFRC522 | spi | **yes** (can emulate) |
| `badusb` | usb | USB-C OTG cable | usb_gadget | **yes** (injects keystrokes) |

Each module's folder has a README with its wiring, commands and the HAL calls it
uses. Parts and bring-up are in [section 12](12-hardware-and-bringup.md).

![the module menu in the phone app](img/modules-list.png)

## The confirm gate (enforced on the Pi)

A module that can **transmit, emulate or inject** is marked *gated* — vipera
sets this automatically from `radio.mode = "transmit-capable"` or a `[legal]
label` of `TX-LICENSED`, `LAB-ONLY` or `OWN-DEVICES-ONLY`. A gated module will
not start until it is confirmed, and this is checked in the core (`mm_start`),
not in the phone UI:

- **On the device screen:** press OK once to arm ("OK again to confirm"), OK
  again within 5 s to start. A physical press is the consent.
- **In the phone app:** the START button shows a confirmation dialog first, then
  sends `start/<name>/confirm`. Gated modules carry a **TX** tag.
- **`viperactl` / HTTP:** `start <name>` is refused with `ERR confirm: ...`;
  `start <name> confirm` (or `POST /api/start/<name>/confirm`) runs it.
- **Autostart** configured by the owner counts as confirmed.

Only use transmit / emulate / inject modules on hardware and computers you own
or are explicitly authorized to test, within your local radio regulations
(see the legal notes in [section 1](01-hardware-bom.md)).

## Writing more

To add your own module see [section 7](07-new-module-checklist.md) and
[`docs/MODULE-PROMPT.md`](MODULE-PROMPT.md). Each hardware module reaches its bus
through the HAL (`core/src/hal/*.c`); the module READMEs name the HAL calls they
need.
