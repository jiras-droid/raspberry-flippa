# badusb

Run a DuckyScript payload as a USB HID keyboard over the Pi 4 USB-C (OTG) port.

## Commands
- send the DuckyScript text on channel `payload` to run it
- supported lines: `STRING <text>`, `DELAY <ms>`, `ENTER`, `GUI r` / `WINDOWS r`, `#` comments

## Gate
Gated (OWN-DEVICES-ONLY): it injects keystrokes into whatever it is plugged
into, so the device asks you to confirm before starting. Only use it on
computers you own or are explicitly authorized to test.

## HAL gap (the biggest one)
`usb_gadget_enable/usb_hid_write/usb_gadget_disable` need a real configfs HID
gadget (~150 lines in `core/src/hal/usb.c`):
- `dtoverlay=dwc2` in `config.txt`, USB-C in peripheral mode
- kernel `CONFIG_USB_CONFIGFS_F_HID` (or `libcomposite` + `g_hid`)
- create `/sys/kernel/config/usb_gadget/vipera` with a keyboard HID descriptor,
  then write 8-byte reports to `/dev/hidg0`

## Deploy
`./deploy.sh badusb`, then `viperactl rescan`.
