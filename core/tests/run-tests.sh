#!/usr/bin/env bash
# Integration test for the core on a Linux PC (or WSL2):
# starts vipera in --dev mode with test fixtures + the hello-stub module and
# checks start, exit OK, crash isolation, watchdog, stop, one-active policy.
set -euo pipefail
BUILD=$(cd "${1:-build}" && pwd)
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
DEV=$(mktemp -d)
trap 'kill $PID 2>/dev/null || true; wait $PID 2>/dev/null || true; rm -rf "$DEV"' EXIT
export VIPERA_CTL="$DEV/run/ctl.sock"
ctl() { "$BUILD/viperactl" "$@"; }
fail() { echo "FAIL: $*"; echo "--- core.log"; cat "$DEV/logs/core.log" || true; exit 1; }

mkdir -p "$DEV/modules" "$DEV/config"
for f in crash hang ok; do
  mkdir -p "$DEV/modules/$f"
  cp "$BUILD/fixtures/$f/module.so" "$DEV/modules/$f/"
  hb=0; [ "$f" = hang ] && hb=1
  cat > "$DEV/modules/$f/manifest.toml" <<M
[module]
name = "$f"
version = "0.0.1"
abi = 1
[resources]
heartbeat_s = $hb
M
done
# the real stub module, built with the same compiler
mkdir -p "$DEV/modules/hello-stub"
${CC:-cc} -O2 -fPIC -shared -fvisibility=hidden -I"$ROOT/core/include" \
  -o "$DEV/modules/hello-stub/module.so" "$ROOT"/libvipera/modules/system/hello-stub/src/*.c
cp "$ROOT/libvipera/modules/system/hello-stub/manifest.toml" "$DEV/modules/hello-stub/"
cp -r "$ROOT/libvipera/modules/system/hello-stub/web" "$DEV/modules/hello-stub/"
printf '[http]\nenabled = true\nport = %d\n[watchdog]\nstop_grace_s = 1\n' $((20000 + RANDOM % 20000)) > "$DEV/config/vipera.conf"

"$BUILD/vipera" --dev "$DEV" --no-ui &
PID=$!
for _ in $(seq 50); do [ -S "$VIPERA_CTL" ] && break; sleep 0.1; done
state() { ctl status "$1" | awk '/^state:/{print $2}'; }
wait_state() { for _ in $(seq 100); do [ "$(state "$1")" = "$2" ] && return 0; sleep 0.1; done; fail "$1 never reached $2 (is $(state "$1"))"; }

echo "== list";            ctl list
echo "== hello-stub runs then exits OK"
ctl start hello-stub;      wait_state hello-stub RUNNING
ctl start ok && fail "second module started while one active"
echo "   one-active policy enforced"
wait_state hello-stub EXITED_OK
echo "== crash is isolated"
ctl start crash;           wait_state crash CRASHED
kill -0 $PID || fail "core died"
echo "== hang is killed by watchdog"
ctl start hang;            wait_state hang TIMEOUT
echo "== stop works"
ctl start ok;              wait_state ok RUNNING
ctl stop ok;               wait_state ok EXITED_OK
echo "== quarantine after 3 crashes"
ctl start crash; wait_state crash CRASHED
ctl start crash; wait_state crash DISABLED
ctl enable crash >/dev/null
echo "== http mirror"
PORT=$(awk -F' = ' '/port/{print $2}' "$DEV/config/vipera.conf")
if command -v curl >/dev/null; then
  curl -fsS "http://127.0.0.1:$PORT/api/list" | grep -q hello-stub || fail "http list"
  curl -fsS -X POST "http://127.0.0.1:$PORT/api/start/hello-stub" | grep -q OK || fail "http start"
  wait_state hello-stub RUNNING; ctl stop hello-stub >/dev/null; wait_state hello-stub EXITED_OK
fi
echo "== phone app + JSON state"
if command -v curl >/dev/null; then
  curl -fsS "http://127.0.0.1:$PORT/api/state.json" > "$DEV/state.json" || fail "state.json"
  if command -v python3 >/dev/null; then python3 -m json.tool "$DEV/state.json" >/dev/null || fail "state.json is not valid JSON"; fi
  grep -q '"name":"hello-stub"' "$DEV/state.json" || fail "state.json content"
  curl -fsS "http://127.0.0.1:$PORT/" | grep -q '<title>vipera</title>' || fail "web app not served"
  curl -fsS "http://127.0.0.1:$PORT/manifest.webmanifest" | grep -q standalone || fail "manifest"
  code=$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$PORT/../etc/passwd")
  [ "$code" = 404 ] || fail "path traversal not blocked ($code)"
  curl -fsS -X POST "http://127.0.0.1:$PORT/api/key/down" | grep -q OK || fail "key inject"
fi
echo "== data channel: Pi -> phone (SSE) and phone -> Pi (send)"
if command -v curl >/dev/null; then
  U="http://127.0.0.1:$PORT"
  curl -fsS "$U/m/hello-stub/ui.js" | grep -q 'export function mount' || fail "module ui.js not served"
  code=$(curl -s -o /dev/null -w '%{http_code}' "$U/m/hello-stub/..%2Fmanifest.toml")
  [ "$code" = 404 ] || fail "module file traversal not blocked ($code)"
  grep -q '"name":"hello-stub"[^}]*"ui":true' <(curl -fsS "$U/api/state.json") || fail "state.json ui flag"
  code=$(curl -s -o /dev/null -w '%{http_code}' -X POST --data-binary x "$U/api/send/hello-stub/ping")
  [ "$code" = 409 ] || fail "send to stopped module should be 409 ($code)"
  curl -sN --max-time 4 "$U/api/events" > "$DEV/events.txt" &
  CURL=$!
  sleep 0.3
  ctl start hello-stub >/dev/null; wait_state hello-stub RUNNING
  curl -fsS -X POST --data-binary 'abc' "$U/api/send/hello-stub/ping" | grep -q OK || fail "send"
  code=$(curl -s -o /dev/null -w '%{http_code}' -X POST --data-binary x "$U/api/send/hello-stub/BAD!")
  [ "$code" = 400 ] || fail "bad channel name accepted ($code)"
  wait $CURL || true
  grep -q '^event: hello' "$DEV/events.txt" || fail "no SSE hello"
  grep -q '"m":"hello-stub","ch":"pong".*"b64":"YWJj"' "$DEV/events.txt" || { cat "$DEV/events.txt"; fail "no pong echo"; }
  grep -q '"ch":"hello".*"b64":"c3RlcCAx' "$DEV/events.txt" || { cat "$DEV/events.txt"; fail "no hello step event"; }
  grep -q '^event: state' "$DEV/events.txt" || fail "no state event"
  echo "   ping -> pong round trip OK"
  ctl stop hello-stub >/dev/null; wait_state hello-stub EXITED_OK
fi
echo "== rescan picks up a new module without restart"
mkdir -p "$DEV/modules/late"; cp "$DEV/modules/ok/module.so" "$DEV/modules/late/"
printf '[module]\nname = "late"\nversion = "1.0.0"\nabi = 1\n' > "$DEV/modules/late/manifest.toml"
ctl rescan; ctl list | grep -q '^late' || fail "rescan"
echo "ALL TESTS PASSED"
