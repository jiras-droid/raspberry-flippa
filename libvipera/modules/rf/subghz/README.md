# subghz

CC1101 Sub-GHz capture / frequency scan / replay on SPI0.

## Wiring (BCM)
| CC1101 | Pi |
|---|---|
| VCC | 3.3 V |
| GND | GND |
| SCK | GPIO11 (SPI0 SCLK) |
| MISO | GPIO9 |
| MOSI | GPIO10 |
| CSN | GPIO8 (CE0) |
| GDO0 | GPIO25 |

## Commands (phone -> module, channel `cmd`)
- `scan` - stream RSSI (`rssi`) and any raw frames (`raw`)
- send bytes on channel `tx`, then `replay` - transmit them

## Gate
This module is **gated**: it can transmit, so the device asks you to confirm
(a second OK on the screen, or the confirm dialog in the phone app) before it
starts. Transmit only on frequencies and devices you are allowed to use.

## HAL gap
`spi_open/transfer/close` need real spidev (`/dev/spidev0.0`, ~80 lines in
`core/src/hal/spi.c`). Optional: a GDO0 edge IRQ for precise frame timing.

## Deploy
`./deploy.sh subghz`, then `viperactl rescan`.
