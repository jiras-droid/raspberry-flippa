# 6. Empty reference stub: `hello-stub`

Location: [`libvipera/modules/system/hello-stub/`](../libvipera/modules/system/hello-stub/)

**It is not a real module.** It proves the whole chain works (manifest → build → deploy → scan → runner → UI) and it is the template `new-module.sh` copies.

What it does:

1. `module_init`: allocates a tiny context, logs `hello-stub init (core ABI 1.0)`.
2. `module_run`: 5 steps of 1 s. After each step `VP_PROGRESS(20..100, "step i/5")`. Every 100 ms it checks for a stop request.
3. `module_status`: reports `hello i/5` and the percentage.
4. `module_stop`: sets an atomic flag. `run` returns `VP_ERR_STOPPED` within 100 ms.
5. `module_cleanup`: frees the context.
6. Exit → UI shows `OK` (`EXITED_OK`).

Manifest highlights: `radio.mode = "none"`, `legal.label = "SAFE"`, `caps = []`, `buses = []`, `gpio = []`, `heartbeat_s = 3`, `timeout_s = 30`. **No GPIO, SPI, I²C, UART, display, USB or anything else.**

## Check it

On your PC (WSL2/Linux):

```bash
cd libvipera && ./build.sh --test hello-stub
#   [prog] 20 step 1/5 ... lifecycle rc=0 -> PASS ... hello-stub tests passed
```

On the device (it ships in the image at `/data/modules/hello-stub`):

```bash
ssh vipera@vipera.local
viperactl list                  # hello-stub  IDLE ... SAFE
viperactl start hello-stub
viperactl status hello-stub     # state: RUNNING, progress 40, status: hello 2/5
sleep 6; viperactl status hello-stub   # state: EXITED_OK, last log: "I exited OK"
```

On the LCD/HDMI: select `hello-stub`, press **OK**. It shows `RUN`, → for details (progress 20…100 %), then `OK`.
