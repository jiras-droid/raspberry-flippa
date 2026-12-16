#!/usr/bin/env bash
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
HOST=${VIPERA_HOST:-vipera.local}
USER_=${VIPERA_USER:-vipera}
PORT=${VIPERA_PORT:-22}
SSH=(ssh -p "$PORT" -o ConnectTimeout=8 "$USER_@$HOST")
SCP=(scp -q -r -P "$PORT" -o ConnectTimeout=8)
REMOTE=/data/modules

usage() { sed -n '2,14p' "$0"; exit 2; }
[ $# -gt 0 ] || usage

deploy_one() {
  local name=$1 src="$HERE/out/$1"
  [ -f "$src/module.so" ] && [ -f "$src/manifest.toml" ] || { echo "not built: $src (run ./build.sh $name)" >&2; return 1; }
  echo "== deploy $name -> $USER_@$HOST:$REMOTE/$name"
  "${SSH[@]}" "rm -rf $REMOTE/.incoming-$name && mkdir -p $REMOTE/.incoming-$name $REMOTE/.backup"
  "${SCP[@]}" "$src"/* "$USER_@$HOST:$REMOTE/.incoming-$name/"
  "${SSH[@]}" "set -e
    viperactl stop $name >/dev/null 2>&1 || true
    sleep 1
    if [ -d $REMOTE/$name ]; then rm -rf $REMOTE/.backup/$name; mv $REMOTE/$name $REMOTE/.backup/$name; fi
    mv $REMOTE/.incoming-$name $REMOTE/$name"
}

case "$1" in
  --rollback)
    [ $# -eq 2 ] || usage
    "${SSH[@]}" "set -e; test -d $REMOTE/.backup/$2 || { echo 'no backup for $2'; exit 1; }
      viperactl stop $2 >/dev/null 2>&1 || true; sleep 1
      rm -rf $REMOTE/.broken-$2; [ -d $REMOTE/$2 ] && mv $REMOTE/$2 $REMOTE/.broken-$2 || true
      mv $REMOTE/.backup/$2 $REMOTE/$2; echo 'rolled back $2'" ;;
  --remove)
    [ $# -eq 2 ] || usage
    "${SSH[@]}" "viperactl stop $2 >/dev/null 2>&1 || true; sleep 1; rm -rf $REMOTE/$2 && echo 'removed $2'" ;;
  --all)
    for d in "$HERE"/out/*/; do n=$(basename "$d"); [[ $n == test-* ]] || deploy_one "$n"; done ;;
  -*) usage ;;
  *) for n in "$@"; do deploy_one "$n"; done ;;
esac
"${SSH[@]}" "viperactl rescan && viperactl list"
