# 11. Flipper-style module set

These are vipera modules that cover a stock Flipper Zero's apps. Each is a real
vipera module (manifest + the five entry points + host tests), built by
`libvipera/build.sh`, shipped in the image, and rescanned with no reflash. They
follow the [Pi/phone split](10-pi-phone-split.md): the C module on the Pi owns
the hardware and timing; decoding, display and storage go to the phone.

**Hardware isn't attached yet, and the HAL buses are still stubs** (they return
`-ENOSYS`). So today each module loads, shows in the menu, passes its tests, and
reports "no hardware" instead of failing. Fill the HAL gaps (below) and attach
the part, and the same module does real work.

| Module | Category | Extra hardware | HAL used | Gated? |
|---|---|---|---|---|
| `gpio` | hardware | none | gpio | no |
| `ir` | ir | IR receiver + IR LED (~$2) | gpio / LIRC | no (IR is unlicensed) |
| `subghz` | rf | CC1101 (~$5) | spi | **yes** (can transmit) |
| `nfc` | rfid | MFRC522 (~$3) | spi | **yes** (can emulate) |
| `badusb` | usb | USB-C OTG cable | usb_gadget | **yes** (injects keystrokes) |

Each module's folder has a README with wiring, commands and its own HAL gaps.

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
(see the legal notes in [section 1](01-hardware-bom.md) and on "legal transmit
limits" in the thread).

## HAL gaps to fill (makes the modules do real work)

The HAL (`core/src/hal/*.c`) is where "touches real hardware" lives; it's
deliberately stubbed so the rest of the system is testable. Suggested order —
each unblocks the modules above it:

| HAL | Modules | Real implementation |
|---|---|---|
| `gpio_*` | gpio, ir, (CS for subghz/nfc) | libgpiod v2 on `/dev/gpiochip0`, ~80 lines |
| `spi_*` | subghz, nfc | spidev `/dev/spidev0.0`, ~80 lines |
| PWM + gpio edge IRQ | ir, gpio | `/sys/class/pwm` + libgpiod edge events (new HAL calls) |
| `usb_hid_*` | badusb | configfs HID gadget → `/dev/hidg0`, dwc2 peripheral mode, ~150 lines |

## Next batch (not built yet)

Deferred by the plan: 125 kHz RFID, iButton/1-Wire, Proxmark3, CAN bus,
SDR / rtl_433, BLE scanner, U2F. The offensive-only items from the earlier
catalog (Wi-Fi deauth/evil-twin, BLE spam, network MITM/poisoning/relay, C2,
exfiltration, DoS) aren't on a stock Flipper and aren't planned as ready-to-run
modules — the framework and passive primitives (BLE scan, packet capture) are
available for authorized testing. Use [`docs/MODULE-PROMPT.md`](MODULE-PROMPT.md)
to add any of them.
