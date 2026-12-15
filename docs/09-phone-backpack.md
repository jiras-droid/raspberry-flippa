# 9. Backpack mode: control vipera from your phone

The device can live in a backpack with no screen or buttons. Your phone becomes the UI.

```
 ┌──────── backpack ────────┐            ┌──── phone ────┐
 │  Pi 4 + power bank       │  Wi-Fi     │  browser /    │
 │  hotspot "vipera"  ◄─────┼────────────┤  home-screen  │
 │  10.42.0.1 :80           │  WPA2      │  web app      │
 │  vipera core ─ HTTP API  │            │  modules/snake│
 └──────────────────────────┘            └───────────────┘
```

## How the connection works

The image ships two Wi-Fi profiles in `/data/config/system-connections/`:

| Profile | When | Phone opens |
|---|---|---|
| `WIFI_SSID` (optional: home Wi-Fi **or your phone's own hotspot**) | preferred whenever it is in range | `http://<pi-ip>` (see the device's *about / wifi* screen, or your phone's hotspot client list) |
| `vipera-hotspot` (always) | fallback when no preferred network is found at boot | `http://10.42.0.1` or `http://vipera.lan` |

So in a backpack, away from home, the Pi boots, finds nothing it knows, and starts its own hotspot. When it's at home on your Wi-Fi, you reach it at its LAN IP (or `vipera.local` from Windows/iPhone).

> **Tip:** if you put your phone's hotspot name/password in `WIFI_SSID`/`WIFI_PSK`, the Pi joins your phone instead, and the phone keeps mobile internet. The Pi's IP then shows in the phone's hotspot settings.

## Setup (once)

1. In `image/vipera-image.conf` set:
   ```bash
   AP_SSID="vipera"
   AP_PSK="a-long-wifi-password"      # 8+ chars, required
   WEB_TOKEN=""                        # empty = random, printed after the build
   WPA_COUNTRY="CZ"                    # required for Wi-Fi to turn on
   ```
2. Build and flash the image. The build ends with:
   ```
   Phone: join Wi-Fi 'vipera', open  http://10.42.0.1/?token=3f9c...
   ```
   (also saved as `image/out/<image>.img.phone.txt`).
3. On the phone: join the **vipera** Wi-Fi. When Android says *"no internet"*, choose **stay connected**. Open the link above once: the token is saved in the browser, so later just `http://10.42.0.1` works.
4. **Add to home screen** (Chrome menu → *Add to Home screen*; Safari → Share → *Add to Home Screen*). It then opens full-screen like an app.

Already have a device on an older image? SSH in and add this to `/data/config/vipera.conf`, then `sudo systemctl restart vipera`:
```toml
[http]
bind = "0.0.0.0"
port = 80
token = "pick-a-secret"
```
and create the hotspot once: `sudo nmcli con add type wifi ifname wlan0 con-name vipera-hotspot autoconnect yes connection.autoconnect-priority -10 ssid vipera mode ap 802-11-wireless.band bg ipv4.method shared wifi-sec.key-mgmt wpa-psk wifi-sec.psk "a-long-wifi-password"` (the profile is stored on `/data`, so it survives reboots).

## The phone app

| Boot | Modules | Details | Snake | Device |
|---|---|---|---|---|
| ![](img/phone-boot.png) | ![](img/phone-modules.png) | ![](img/phone-details.png) | ![](img/phone-snake.png) | ![](img/phone-device.png) |

Served by the core itself from `/usr/share/vipera/web/` (source: [`core/web/`](../core/web/)). No app store, no cloud.

- **Boot**: ASCII snake slithers across and reveals the VIPERA logo while it connects.
- **MODULES**: modules grouped by category, with filter chips, a live state icon, an ASCII progress bar, legal/radio tags, and big START/STOP buttons. Tap a card for details: status, hardware, caps, the last log lines, enable/disable.
- **SNAKE**: full Snake game. Swipe on the board or use the d-pad. It speeds up as you eat, vibrates on eat/crash, and keeps your best score on the phone.
- **DEVICE**: uptime, CPU temp, RAM, IPs, firmware version, safe-mode flag, *rescan* / *stop all*, a **remote d-pad** that presses the device's own buttons (useful when it does have a screen), and the access token.

Every module's detail sheet also has a **DATA LINK** console: messages the module publishes appear live (as text, or hex for binary), and you can send text to the module on any channel. If the module ships phone-side code (`web/ui.js`), its own UI appears below the console. That is how the Pi stays a lean receiver/outputter while the phone does the processing. See [section 10](10-pi-phone-split.md).

![data link](img/phone-datalink.png)

The app polls `GET /api/state.json` once a second and keeps one `GET /api/events` stream open for live module data and instant state changes. Every action is one `POST /api/...` call, the same command set as `viperactl` (see [section 3](03-core-daemon.md#http-mirror-optional)).

## Security notes

- The hotspot is WPA2 protected, and every `/api/` call needs the token (`X-Vipera-Token` header, or `?token=` for the event stream, because browsers can't set headers on `EventSource`). The page itself, module `web/` files and `/api/ping` are public, so never put secrets in `ui.js`.
- HTTP is not encrypted. Anyone **on the same Wi-Fi** who can sniff traffic could read the token. On the Pi's own WPA2 hotspot that is only people who know the hotspot password. Avoid enabling `bind = "0.0.0.0"` on untrusted networks.
- Change the token: edit `/data/config/vipera.conf`, then `sudo systemctl restart vipera`, and open `http://10.42.0.1/?token=NEW` on the phone.

## Power for the backpack

A USB-C power bank that can deliver **5 V / 3 A** (15 W+) runs the Pi 4 for hours. Cheap banks that drop to 5 V / 2 A cause under-voltage resets, which look like random reboots. A UPS/battery HAT with a fuel gauge will later fill in the `power_read` HAL so the app can show the battery percentage (the DEVICE tab already has the slot).

## Device screen (optional)

If a screen is attached, it shows the same thing:

- an **ASCII snake boot animation** that reveals the logo while the core loads,
- a **colour module picker** grouped by category, with spinners for running modules and progress bars on wide screens,
- module **details** (state, progress bar, legal label, log),
- **apps**: `snake` (the game, playable with the joystick) and `about / wifi` (IP addresses, the hotspot URL, temp, RAM).

Turn the animation or colours off with `ui.splash = false` / `ui.color = false`.
