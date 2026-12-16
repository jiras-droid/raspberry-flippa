# ble — Bluetooth LE scanner + GATT client

Uses the Pi's **onboard Bluetooth** (hci0). No extra hardware.

| Field | Value |
|---|---|
| Category | ble |
| Radio | transmit-capable (active scan + connections send packets) |
| Legal label | OWN-DEVICES-ONLY |
| Caps | none (opens HCI/L2CAP sockets directly) |

## What it does

- **Scan** — active or passive LE scan, streaming each advertisement (address,
  RSSI, name, 16-bit service UUIDs, manufacturer data with Apple/MS/Samsung/
  Google tagged) on channel `adv`.
- **GATT client** — connect to a device, discover primary services and
  characteristics, read/write values, and listen for notifications/indications.
- **Advertiser** — broadcast *this* device as one named, connectable peripheral
  (like any beacon), so another phone can see and connect to it. Handy for
  testing the scanner end to end.

It is a recon + own-device interaction tool. The advertiser emits one
well-formed advert for *your* device; it deliberately does **not** do
advertisement spam/flooding (that forces pairing popups on every phone in
range, not just your test device).

## Needs the radio to itself

On the first `scan` or `advertise` the module takes hci0 on an **HCI User
Channel** — exclusive access that detaches the adapter from the kernel's
management layer. That is required because the mgmt layer owns LE advertising
and refuses direct HCI adv commands on the shared channel (status `0x0C`), even
as root. On GATT `connect` it releases the channel and brings the adapter back
up so the kernel's managed L2CAP works.

Requirements:
- **Run vipera as root** (User Channel + bringing the adapter up/down needs it).
- **bluetoothd must not be holding the adapter**, or the exclusive bind fails
  with `EBUSY`:

```bash
sudo systemctl mask --now bluetooth   # stop it and keep it from restarting
```

The appliance image should disable `bluetooth.service` so vipera owns the radio.
When the module stops it brings hci0 back up, so normal Bluetooth returns once
you unmask and restart `bluetooth`.

## Commands (channel `cmd`)

```
scan [passive]                   start scanning (active default)
scan stop
connect <AA:BB:CC:DD:EE:FF> [random|public]
services                         discover primary services   -> svc
chars                            discover characteristics     -> chr
read  <handle-hex>               ATT read                     -> val
write <handle-hex> <data-hex>    ATT write request
writecmd <handle-hex> <data-hex> ATT write command (no response)
notify <seconds>                 listen for notifications     -> val
disconnect
status
```

Set `hci_dev` in config to use a different adapter (default 0 = hci0).

```bash
./build.sh --native --test ble
./build.sh ble
./deploy.sh ble
```
