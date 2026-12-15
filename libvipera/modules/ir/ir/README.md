# ir

Infrared capture and replay. RX = GPIO17, TX = GPIO18 (BCM).

## Commands (phone -> module, channel `cmd`)
- `capture <ms>` - record pulses, publish on `capture.hdr` + `capture.raw`
- `replay` - transmit the loaded pulses
- send raw uint32 timings on channel `pulses` to load a saved signal for TX

## Wiring
- RX: TSOP38238 OUT -> GPIO17, VCC 3.3 V, GND.
- TX: IR LED via a transistor + resistor on GPIO18 (don't drive an LED straight from a pin).
- In `config.txt`: `dtoverlay=gpio-ir,gpio_pin=17` and `dtoverlay=gpio-ir-tx,gpio_pin=18`.

## HAL gap
IR needs microsecond pulse timing. This module uses the kernel LIRC device
`/dev/lirc0`; the vipera HAL has no IR primitive yet. Decoding (NEC/RC5/Sony)
and the remote library live on the phone (`web/ui.js`).

## Deploy
`./deploy.sh ir`, then `viperactl rescan`.
