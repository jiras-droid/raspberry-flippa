# 1. Core hardware BOM

Only what the scaffold needs to boot, show the menu, and run the stub module.

## Required for the scaffold

| # | Part | Notes |
|---|---|---|
| 1 | **Raspberry Pi 4 Model B, 1 GB** | 64-bit OS. 1 GB is enough: the core uses ~1–2 MB RSS, each module runs in its own process. |
| 2 | **microSD card, 16 GB+**, A1/A2, U3 | Endurance cards (e.g. "High Endurance") survive better. The root partition is read-only, so wear is low anyway. |
| 3 | **USB-C power supply 5 V / 3 A** | Official Raspberry Pi 15.3 W PSU recommended. Weak supplies cause under-voltage resets that look like firmware bugs. |
| 4 | **Display + input**, pick one: | |
| 4a | Small SPI LCD HAT with joystick/buttons, e.g. Waveshare 1.44" LCD HAT (ST7735S 128×128, 5-way joystick, 3 keys) | Plugs onto the 40-pin header. Uses SPI0 CE0 + a few GPIOs. Example `config.txt` lines are already in the image, commented out. |
| 4b | or an HDMI screen (+ USB keyboard) / HDMI touchscreen | Works with zero config: the menu appears on tty1, arrow keys + Enter drive it. Needs a micro-HDMI cable/adapter. |
| 5 | *(optional)* LED + 330 Ω resistor, or a test pad, on a free GPIO (e.g. GPIO17, pin 11 → LED → resistor → GND pin 9) | Only to prove GPIO later, when you implement the GPIO HAL. The stub module does **not** touch it. |
| 6 | *(recommended)* Heatsink or small case with fan | The Pi 4 throttles at 80–85 °C. |

### Electrical warnings

- **Pi GPIO is 3.3 V only and not 5 V tolerant.** Never connect a 5 V signal (many Arduino-style modules, 5 V UART adapters, RFID boards powered at 5 V) directly to a GPIO pin. Use a level shifter or power the module at 3.3 V.
- Pins 2 and 4 are 5 V **outputs** (straight from the USB-C input). Shorting them to a GPIO kills the SoC.
- Max ~16 mA per GPIO pin, ~50 mA total across all GPIO. Drive LEDs through a resistor, relays/motors through a transistor/MOSFET.
- Power the Pi from **one** source. If you feed 5 V into pins 2/4, do not also plug in USB-C power.

### USB-C OTG note

The Pi 4's USB-C port is wired to the SoC's DWC2 controller and supports **OTG / peripheral (gadget) mode**. The image already enables `dtoverlay=dwc2,dr_mode=otg` and loads `libcomposite`, so future modules can present the Pi as a USB HID, serial (ACM) or network (ECM/RNDIS) device. Catch: USB-C is also the power input. In gadget mode the Pi is powered by the host's USB port (often under 3 A, so keep peripherals light), or you power it through GPIO 5 V instead. The four USB-A ports stay in host mode either way.

## Future module hardware — NOT required for the scaffold

Listed for planning only. Nothing in this repo drives any of these; each one becomes a module later, with its own manifest, legal label and HAL work.

| Part | Typical bus | Voltage | Notes for later |
|---|---|---|---|
| CC1101 Sub-GHz transceiver | SPI (+2 GPIO for GDO0/GDO2) | 3.3 V | Put it on `spi0.1` or `spi1.x` if the LCD uses `spi0.0`. Transmit is regulated: label it `TX-LICENSED` or keep it receive-only. |
| MFRC522 13.56 MHz RFID/NFC | SPI or I²C | 3.3 V | Many boards are 3.3 V already; check before wiring. |
| PN532 NFC | I²C / SPI / UART | 3.3 V | |
| USB OTG adapter (USB-C male ↔ USB-A female) | USB | — | Only if you want to plug devices **into** the USB-C port; most work uses the USB-A ports. |
| Monitor-mode capable Wi-Fi adapter | USB | 5 V (USB) | The onboard Wi-Fi stays for management. Check driver support on the current Raspberry Pi kernel first. |
| RTL-SDR (or other SDR) dongle | USB | 5 V (USB) | Receive-only. Uses lots of USB bandwidth and CPU; mind the 1 GB RAM. |
| Proxmark3 | USB | 5 V (USB) | Has its own firmware; a module would wrap its client. |
| CAN transceiver (MCP2515 + TJA1050/SN65HVD230) | SPI + 1 GPIO IRQ | 3.3 V logic | Many MCP2515 boards are 5 V: use a 3.3 V variant or level-shift. |
| iButton / 1-Wire reader | 1 GPIO (w1-gpio overlay) | 3.3 V | Needs a 4.7 kΩ pull-up to 3.3 V. |
| IR receiver / LED | GPIO (gpio-ir overlays) | 3.3 V | |
| GPS module | UART (`/dev/serial0`) | 3.3 V | The image frees the UART (no serial console). |
| Battery / UPS HAT with fuel gauge (MAX17048, INA219) | I²C | — | Feeds the `power_read` HAL stub. |

Hardware idea sources you may look at for wiring and pinouts only: RaspyJack, FlipperPi, CapibaraZero. None of their software is used here.
