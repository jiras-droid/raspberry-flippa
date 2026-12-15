# 10. Pi vs phone: who does what

Vipera is built as **two halves**:

- **The Pi (in the backpack) is the receiver/outputter.** It owns the radios,
  pins and buses. It does whatever has to happen *at the hardware, on time*:
  sampling, transmitting, exact timings, buffering, and saving raw captures to
  `/data/captures`.
- **The phone is the brain and the screen.** It does whatever is *heavy,
  visual or personal*: decoding, analysis, charts, your library of saved
  signals, exporting and sharing, and anything that needs the internet.

The two halves talk over the hotspot through the **data link**:

```
 module (C, on the Pi)                      phone app (browser)
 ─────────────────────                      ───────────────────
 VP_PUBLISH("raw", buf, n)  ──► SSE  GET /api/events ──►  api.on("raw", fn)
 VP_RECV(ch, buf, n, ms)    ◄── POST /api/send/<module>/<ch> ◄── api.send("tx", data)
```

- Messages are binary-safe (base64 on the wire), up to **32 KB** each
  (`VP_PUBLISH_MAX`), on named channels (`[a-z0-9._-]`, max 31 characters).
- Publishing never blocks the module. If no phone is listening, the message is
  dropped. A phone that falls too far behind (over 512 KB queued) is
  disconnected and reconnects on its own.
- Messages to the module wait in a queue of 64 (oldest dropped first). If the
  pipe is full, `POST /api/send` answers `503`, and the phone can retry.
- A module can ship **`web/ui.js`**: JavaScript that the phone app loads into
  the module's detail sheet. That is where the "phone half" of a module lives.
  See `libvipera/modules/system/hello-stub/web/ui.js` for the full API (about
  40 lines).

![data link in the phone app](img/phone-datalink.png)

## The placement rule

Ask these questions in order:

1. **Does it touch hardware, or need timing better than ~50 ms?** Put it on the
   Pi. Wi-Fi latency jumps around (5 to 200 ms), so the phone can never be
   in a timing loop.
2. **Must it keep working when the phone is away, asleep or out of range?** Put
   it on the Pi, and have the Pi save to `/data/captures/<module>/`. The phone
   can download the captures later.
3. **Is it a safety or legal limit** (for example: never transmit on this band,
   or stay receive-only)? Put it on the Pi, in C, and enforce it there. The phone
   UI is just a client. Never trust it to enforce a limit.
4. **Would the raw data flood Wi-Fi?** Reduce it on the Pi first (filter,
   decimate, FFT, detect edges), then send the smaller result.
5. **Everything else goes on the phone.** That covers decoding protocols, UI,
   charts, the library of saved signals, search, export, sharing, cloud lookups,
   and anything the phone already has better hardware for (GPS, camera, internet,
   a big battery, a real keyboard).

A useful habit: **send events, not streams.** "Burst of 212 pulses captured"
is cheap. A continuous firehose keeps the Wi-Fi radio busy and drains both
batteries.

Budget: the Pi 4 hotspot comfortably carries a few hundred KB/s to one phone.
Base64 adds a third on top of that. Keep any steady stream under ~100 KB/s.

## Worked examples (future modules)

| Module idea | Pi does (C module) | Phone does (`web/ui.js`) | Data on the link |
|---|---|---|---|
| **IR (infrared) remote** | RX: TSOP38238 on `dtoverlay=gpio-ir`, read raw mark/space timings from `/dev/lirc0`. TX: IR LED through a transistor on `dtoverlay=gpio-ir-tx` or `pwm-ir-tx`, send exact timings. | Decode NEC / RC5 / Sony / raw, name and store remotes, a "universal remote" grid, import/export. | `raw`: a small array of µs timings (about 0.2 to 1 KB per button press). `tx`: the phone sends timings back for the Pi to blast. |
| **Sub-GHz (CC1101)** | SPI setup, frequency and modulation, RX of OOK edge timings, exact TX. It enforces `radio.mode` and the allowed bands. | Protocol decoding, a waveform view, the signal library, labels. | Edge timings per burst (about 1 to 4 KB). Settings arrive as small JSON messages on `cmd`. |
| **SDR (RTL-SDR)** | Tuning, then FFT/decimation **on the Pi**. Raw IQ is about 4.8 MB/s at 2.4 MS/s, which is far too much for the hotspot. | Waterfall and spectrum display, markers, recording control. | Spectrum frames: 1024 bins × 1 byte × 10 fps ≈ 10 KB/s. |
| **NFC / RFID (PN532)** | Polling, anti-collision, reading the card (time-critical while the card is in range). | Show the UID and the dump, keep a history, compare cards. | One JSON or binary dump per card. |
| **CAN bus (MCP2515)** | Bus timing and hardware filters. Software filtering and aggregation (a busy bus can carry thousands of frames per second). | A live table of IDs, decoding with a DBC-like map, charts. | Batched frames every 100 ms, or changed-ID summaries only. |
| **GPIO / sensor logger** | Sampling at a fixed rate, writing to `/data/captures`. | Charts and CSV export. | 1 to 10 Hz summaries. Full-rate data stays on the Pi as a file. |
| **GPS** | Usually nothing: **the phone already has GPS.** The phone can tag captures with its own location. | `navigator.geolocation`, then attach the position to captures. | - |

### If you meant IRC (the chat protocol)

IRC needs the internet, a keyboard and a screen, and the phone already has all
three. Build it as a phone feature, or simply use an IRC app. Only put an IRC
piece on the Pi if the Pi itself must relay messages (for example over a future
LoRa module when there is no phone signal). Even then, the Pi relays bytes and
the phone does the chat UI.

## Suggested channel names

Use the same names across modules so the phone code stays predictable:

| Channel | Direction | Content |
|---|---|---|
| `raw` | Pi → phone | Captured data as close to the hardware as is cheap (timings, bytes, frames) |
| `decoded` | Pi → phone | Only when the Pi already decoded something itself |
| `status` | Pi → phone | Small JSON: `{"freq":433.92,"rssi":-61}` |
| `cmd` | phone → Pi | Small JSON settings: `{"freq":433.92}` |
| `tx` | phone → Pi | Data to transmit (the Pi still checks every limit) |
| `ping` / `pong` | both | Liveness and round-trip time (the hello-stub demo) |

## How it maps to code

- ABI: `publish` and `recv` in `vp_host_api_t` (ABI 1.1), macros `VP_PUBLISH`,
  `VP_PUBLISH_STR`, `VP_RECV` in [`module.h`](../core/include/vipera/module.h).
  On an older core they return `-ENOSYS`, so a module can fall back to plain
  sleep. See [section 4](04-plugin-abi.md#data-channel-to-the-phone).
- Runner: `PUB` lines go up the status pipe (fd 3). `IN` lines come down a
  second pipe (fd 4), where a reader thread feeds the queue for `VP_RECV`.
- Core: forwards `PUB` straight to Server-Sent Events subscribers (no decode),
  and turns `POST /api/send/...` into `IN` lines.
- Phone app: one `EventSource` for everything. Each module's sheet has a
  generic **DATA LINK** console (live messages shown as text or hex, plus a send
  box). If the module ships `web/ui.js`, it is loaded underneath the console.
- Tests: `vp_test_push_input()` / `vp_test_published()` in the SDK mock, and
  the ping → pong round trip over real HTTP in `core/tests/run-tests.sh`.
