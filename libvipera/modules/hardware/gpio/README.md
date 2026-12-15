# gpio

Direct GPIO control and simple PWM, via the vipera HAL (libgpiod chip 0).

## Commands (phone -> module, channel `cmd`)
- `set <line> <0|1>` - drive an output line
- `get <line>` - read an input line
- `pwm <line> <pct>` - software PWM ~1 kHz (HAL gap)
- `stop` - stop PWM

Results come back on channel `result` as a text line.

## HAL used
`gpio_request`, `gpio_set`, `gpio_get`, `gpio_release` (real libgpiod, ~80 lines in `core/src/hal/gpio.c`).

## HAL gap
PWM needs `/sys/class/pwm/pwmchip0` support, not yet in the HAL contract.

## Deploy
`./deploy.sh gpio` (or `.\deploy.ps1 gpio`), then `viperactl rescan`.
