# nfc

13.56 MHz NFC/RFID read & dump with an MFRC522 on SPI0.

## Wiring (BCM)
| MFRC522 | Pi |
|---|---|
| 3.3V | 3.3 V |
| GND | GND |
| SCK | GPIO11 | 
| MISO | GPIO9 |
| MOSI | GPIO10 |
| SDA/CS | GPIO8 (CE0) |
| RST | GPIO25 |

## Commands (phone -> module, channel `cmd`)
- `scan <seconds>` - poll for a card, publish its UID on `uid`

## Gate
Gated (OWN-DEVICES-ONLY): write/emulate is possible, so the device asks you to
confirm before starting. Read/dump only tags you own or are authorized to test.

## HAL gap
Same `spi_open/transfer/close` as subghz. No new gaps.

## Deploy
`./deploy.sh nfc`, then `viperactl rescan`.
