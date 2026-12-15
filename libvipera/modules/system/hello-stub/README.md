# hello-stub

**Empty reference stub. Not a real module.**

It loads, shows `RUNNING` with progress 20% → 100% for about five seconds,
then exits `OK`. It touches no GPIO, SPI, I²C, UART or anything else.

It exists to prove the plugin path end to end (manifest → build → deploy →
Module Manager → runner → UI) and is the template `new-module.sh` copies.

| Field | Value |
|---|---|
| Category | system |
| Radio | none |
| Legal label | SAFE |
| Caps | none |

Test on your PC: `./build.sh --test hello-stub`
