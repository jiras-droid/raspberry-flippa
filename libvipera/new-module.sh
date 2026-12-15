#!/usr/bin/env bash
# new-module.sh - create a new, empty module from the hello-stub template.
#
#   ./new-module.sh <category> <name> [--radio none|receive-only|transmit-capable]
#   e.g. ./new-module.sh tools my-first-module
#
# Creates modules/<category>/<name>/ with manifest.toml, src/<name>.c (the
# five entry points, doing nothing), tests/, README.md and build.mk, then
# refreshes index.toml. The module builds and runs immediately; it behaves
# like hello-stub until you replace module_run().
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
cd "$HERE"
TEMPLATE=modules/system/hello-stub

[ $# -ge 2 ] || { sed -n '2,11p' "$0"; exit 2; }
CAT=$1 NAME=$2; shift 2
RADIO=none
while [ $# -gt 0 ]; do
  case "$1" in
    --radio) RADIO=$2; shift 2 ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
[[ $NAME =~ ^[a-z][a-z0-9-]{1,40}$ ]] || { echo "name must be lowercase letters, digits, '-' (2-41 chars)" >&2; exit 1; }
[[ $CAT =~ ^[a-z][a-z0-9-]{1,30}$ ]] || { echo "category must be lowercase letters, digits, '-'" >&2; exit 1; }
[[ $RADIO =~ ^(none|receive-only|transmit-capable)$ ]] || { echo "bad --radio" >&2; exit 1; }
if find modules -mindepth 2 -maxdepth 2 -name "$NAME" | grep -q .; then echo "module $NAME already exists" >&2; exit 1; fi

DST=modules/$CAT/$NAME
IDENT=${NAME//-/_}
mkdir -p "$DST/src" "$DST/tests"

# source: the stub's entry points with names swapped
sed -e "s/hello-stub/$NAME/g" -e "s/hello_stub/$IDENT/g" -e "s/hello %d/$NAME %d/" \
    -e "s/^ \* $NAME - empty reference module (template for every future module)\./ * $NAME - TODO: one-line description./" \
    "$TEMPLATE/src/hello_stub.c" > "$DST/src/$IDENT.c"
sed -e "s/hello-stub/$NAME/g" -e "s/hello_stub/$IDENT/g" \
    "$TEMPLATE/tests/test_hello_stub.c" > "$DST/tests/test_$IDENT.c"
cp "$TEMPLATE/build.mk" "$DST/build.mk"
# phone-side code (runs in the phone browser); delete web/ if you don't need it
mkdir -p "$DST/web"
sed -e "s/hello-stub/$NAME/g" -e "s/HELLO-STUB/$(echo "$NAME" | tr a-z A-Z)/g" \
    "$TEMPLATE/web/ui.js" > "$DST/web/ui.js"

cat > "$DST/manifest.toml" <<M
# $NAME - module manifest. See docs/04-plugin-abi.md for every field.

[module]
name = "$NAME"
version = "0.1.0"
abi = 1
category = "$CAT"
description = "TODO: what this module does"
entry = "module.so"
author = ""

[hardware]
required = []               # physical parts, e.g. ["cc1101"]
buses = []                  # exclusive while running, e.g. ["spi0.1"]
gpio = []                   # exclusive while running, e.g. ["gpio17"]

[radio]
mode = "$RADIO"             # none | receive-only | transmit-capable

[resources]
ram_mb = 8
timeout_s = 0               # 0 = runs until stopped
heartbeat_s = 5             # call VP_HEARTBEAT()/VP_PROGRESS() at least this often

[legal]
label = "TODO"              # SAFE | RX-ONLY | TX-LICENSED | LAB-ONLY | OWN-DEVICES-ONLY
notes = ""

[deps]
modules = []
packages = []
min_core = "0.1.0"

[permissions]
caps = []                   # gpio, spi, i2c, uart, display, input, usb_gadget, power
M

cat > "$DST/README.md" <<R
# $NAME

TODO: what it does, what hardware it needs, how to wire it.

| Field | Value |
|---|---|
| Category | $CAT |
| Radio | $RADIO |
| Legal label | TODO |
| Caps | (none yet) |

## Build / test / deploy

\`\`\`bash
./build.sh --test $NAME     # host-side lifecycle test
./build.sh $NAME            # cross-compile for the Pi
./deploy.sh $NAME           # copy to the device and rescan
\`\`\`
R

./build.sh --index >/dev/null
echo "created $DST"
echo "next: edit $DST/manifest.toml, implement $DST/src/$IDENT.c, then ./build.sh --test $NAME"
