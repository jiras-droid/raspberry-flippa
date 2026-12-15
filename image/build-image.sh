#!/usr/bin/env bash
# build-image.sh - build a flashable vipera .img (re-runnable).
#
#   ./image/build-image.sh              Docker build (Linux, or WSL2 + Docker Desktop on Windows)
#   ./image/build-image.sh --native     run pi-gen directly (Debian/Ubuntu host, needs sudo)
#   ./image/build-image.sh --xz         also write a compressed .img.xz
#
# Settings: image/vipera-image.conf (or VIPERA_IMAGE_CONF=/path/to/file).
# Output:   image/out/vipera-<date>.img (+ .sha256)
#
# Steps: 1) cross-compile core + modules  2) fetch pinned pi-gen
#        3) pi-gen stage0+stage1+stage-vipera  4) append recovery + data partitions
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMG=$ROOT/image
WORK=$IMG/work
OUT=$IMG/out
CONF=${VIPERA_IMAGE_CONF:-$IMG/vipera-image.conf}
NATIVE=0 XZ=0
for a in "$@"; do
  case "$a" in
    --native) NATIVE=1 ;;
    --xz) XZ=1 ;;
    -h|--help) sed -n '2,14p' "$0"; exit 0 ;;
    *) echo "unknown option $a" >&2; exit 2 ;;
  esac
done
# shellcheck source=vipera-image.conf
. "$CONF"
if [ -z "${FIRST_USER_PASS:-}" ] || [ "$FIRST_USER_PASS" = "CHANGE_ME" ]; then
  echo "Set FIRST_USER_PASS in $CONF first." >&2; exit 1
fi
if [ ${#AP_PSK} -lt 8 ] || [ "$AP_PSK" = "CHANGE_ME_TOO" ]; then
  echo "Set AP_PSK (8+ characters) in $CONF first - it protects the phone hotspot." >&2; exit 1
fi
[ -n "${WEB_TOKEN:-}" ] || WEB_TOKEN=$(head -c 12 /dev/urandom | od -An -tx1 | tr -d ' \n' | cut -c1-16)
case "$WORK" in /mnt/[a-z]/*) echo "WARNING: building on a Windows drive (NTFS) fails. Clone the repo inside WSL (~/)." >&2; exit 1;; esac

echo "== 1/4 cross-compile core + modules"
if [ $NATIVE = 1 ]; then "$ROOT/tools/cross-build.sh" --host; else "$ROOT/tools/cross-build.sh"; fi
CORE_TGZ=$(ls "$ROOT"/core/build-arm64/vipera-core-*-aarch64.tar.gz | head -n1)

echo "== 2/4 pi-gen $PIGEN_REF"
mkdir -p "$WORK" "$OUT"
if [ ! -d "$WORK/pi-gen/.git" ] || [ "$(cat "$WORK/pi-gen.ref" 2>/dev/null)" != "$PIGEN_REF" ]; then
  sudo_rm() { rm -rf "$1" 2>/dev/null || sudo rm -rf "$1"; }
  sudo_rm "$WORK/pi-gen"
  git clone -q --depth 1 --branch "$PIGEN_REF" https://github.com/RPi-Distro/pi-gen "$WORK/pi-gen"
  echo "$PIGEN_REF" > "$WORK/pi-gen.ref"
fi
PG=$WORK/pi-gen
rm -rf "$PG/stage-vipera" "$PG/deploy"
cp -a "$IMG/stage-vipera" "$PG/stage-vipera"
mkdir -p "$PG/stage-vipera/01-vipera/files/payload"
cp -a "$ROOT/core/build-arm64/dist/." "$PG/stage-vipera/01-vipera/files/payload/"

cat > "$PG/config" <<CFG
IMG_NAME="$IMG_NAME"
RELEASE="$RELEASE"
PI_GEN_RELEASE="vipera"
DEPLOY_COMPRESSION=none
TARGET_HOSTNAME="$TARGET_HOSTNAME"
FIRST_USER_NAME="$FIRST_USER_NAME"
FIRST_USER_PASS="$FIRST_USER_PASS"
DISABLE_FIRST_BOOT_USER_RENAME=1
ENABLE_SSH=1
PUBKEY_SSH_FIRST_USER="$PUBKEY_SSH_FIRST_USER"
PUBKEY_ONLY_SSH=$PUBKEY_ONLY_SSH
LOCALE_DEFAULT="$LOCALE_DEFAULT"
KEYBOARD_KEYMAP="$KEYBOARD_KEYMAP"
KEYBOARD_LAYOUT="$KEYBOARD_LAYOUT"
TIMEZONE_DEFAULT="$TIMEZONE_DEFAULT"
WPA_COUNTRY="$WPA_COUNTRY"
ENABLE_CLOUD_INIT=0
STAGE_LIST="stage0 stage1 stage-vipera"
CFG

echo "== 3/4 pi-gen build (20-60 min the first time)"
if [ $NATIVE = 1 ]; then
  (cd "$PG" && sudo ./build.sh)
  PGOUT=$PG/deploy
else
  docker rm -v pigen_vipera >/dev/null 2>&1 || true
  [ -e /proc/sys/fs/binfmt_misc/qemu-aarch64 ] || [ "$(uname -m)" = aarch64 ] || \
    echo "note: if the build fails with 'exec format error', run once:  docker run --privileged --rm tonistiigi/binfmt --install arm64" >&2
  (cd "$PG" && CONTAINER_NAME=pigen_vipera ./build-docker.sh)
  PGOUT=$PG/deploy
fi
SRC_IMG=$(ls -t "$PGOUT"/*.img | head -n1)

echo "== 4/4 add recovery + data partitions"
rm -rf "$WORK/data" "$WORK/recovery" 2>/dev/null || sudo rm -rf "$WORK/data" "$WORK/recovery"
D=$WORK/data R=$WORK/recovery
mkdir -p "$D"/{modules,captures,config/modules,config/system-connections,logs/modules} "$R"/{core,updates}
# ship every built module bundle (the stub + the Flipper-style set)
for mod in "$ROOT"/libvipera/out/*/; do
  [ -f "$mod/module.so" ] || continue
  cp -a "$mod" "$D/modules/"
done
cat > "$D/config/vipera.conf" <<C
# Persistent overrides for /etc/vipera/vipera.conf. Same format; only put the
# keys you want to change here. Restart: sudo systemctl restart vipera
#[core]
#autostart = "hello-stub"

# Phone control: reachable on every interface (hotspot, Wi-Fi, USB), port 80.
[http]
bind = "0.0.0.0"
port = 80
token = "$WEB_TOKEN"
C
cat > "$D/config/system-connections/vipera-hotspot.nmconnection" <<W
# Fallback hotspot for phone control: used when no preferred network is in range.
[connection]
id=vipera-hotspot
type=wifi
autoconnect=true
autoconnect-priority=-10

[wifi]
mode=ap
ssid=$AP_SSID
band=bg
channel=6

[wifi-security]
key-mgmt=wpa-psk
psk=$AP_PSK
proto=rsn
pairwise=ccmp
group=ccmp

[ipv4]
method=shared
address1=10.42.0.1/24

[ipv6]
method=ignore
W
if [ -n "${WIFI_SSID:-}" ]; then
  cat > "$D/config/system-connections/vipera-wifi.nmconnection" <<W
[connection]
id=$WIFI_SSID
type=wifi
autoconnect=true
autoconnect-priority=10

[wifi]
mode=infrastructure
ssid=$WIFI_SSID

[wifi-security]
key-mgmt=wpa-psk
psk=$WIFI_PSK

[ipv4]
method=auto

[ipv6]
method=auto
W
fi
cp "$CORE_TGZ" "$R/core/vipera-core.tar.gz"
tar -C "$D" -czf "$R/data-skel.tar.gz" ./modules ./config
cat > "$R/README.txt" <<'T'
vipera recovery partition (mounted read-only at /recovery)
  core/vipera-core.tar.gz   core shipped with this image   (vipera-recovery core-factory)
  core-prev.tar.gz          core before the last update     (vipera-recovery core-rollback)
  data-skel.tar.gz          factory /data/modules + config  (vipera-recovery modules-reset)
  updates/                  place for future update bundles
T
FINAL=$OUT/$IMG_NAME-$(date +%Y%m%d).img
# fin_cmd W S IN OUT -> shell command (paths as seen by whoever runs it)
fin_cmd() {
  echo "chown -R 1000:1000 $1/data/modules $1/data/captures $1/data/config/modules $1/data/logs" \
       "&& chown -R 0:0 $1/data/config/system-connections && chmod 700 $1/data/config/system-connections" \
       "&& { chmod 600 $1/data/config/system-connections/* 2>/dev/null || true; }" \
       "&& $2/finalize-image.sh $3/$(basename "$SRC_IMG") $4/$(basename "$FINAL") $1/data $1/recovery $RECOVERY_MB $DATA_MB" \
       "&& chown $(id -u):$(id -g) $4/$(basename "$FINAL")"
}
if [ $NATIVE = 1 ]; then
  sudo bash -c "$(fin_cmd "$WORK" "$IMG" "$PGOUT" "$OUT")"
else
  docker run --rm -v "$WORK":/w -v "$IMG":/s -v "$PGOUT":/in -v "$OUT":/out vipera-cross \
    bash -c "$(fin_cmd /w /s /in /out)"
fi
(cd "$OUT" && sha256sum "$(basename "$FINAL")" > "$(basename "$FINAL").sha256")
if [ $XZ = 1 ]; then xz -T0 -k -f "$FINAL"; fi
printf 'hotspot: %s\nhotspot password: %s\nphone app: http://10.42.0.1/?token=%s\n' "$AP_SSID" "$AP_PSK" "$WEB_TOKEN" > "$FINAL.phone.txt"
echo
echo "DONE: $FINAL"
echo "Phone: join Wi-Fi '$AP_SSID', open  http://10.42.0.1/?token=$WEB_TOKEN   (also saved in $(basename "$FINAL").phone.txt)"
echo "Flash it with Raspberry Pi Imager (Use custom) or balenaEtcher."
