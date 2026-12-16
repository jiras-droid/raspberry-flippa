#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
if [ "${1:-}" != "--host" ] && [ -z "${VIPERA_IN_DOCKER:-}" ]; then
  command -v docker >/dev/null || { echo "docker not found (or use --host)" >&2; exit 1; }
  docker build -q -t vipera-cross -f "$ROOT/tools/Dockerfile.cross" "$ROOT/tools" >/dev/null
  exec docker run --rm -e VIPERA_IN_DOCKER=1 -u "$(id -u):$(id -g)" \
    -v "$ROOT":/src -w /src vipera-cross tools/cross-build.sh --host
fi
cd "$ROOT"
make -C core -s CROSS=aarch64-linux-gnu- BUILD=build-arm64 dist
(cd libvipera && CROSS=aarch64-linux-gnu- ./build.sh)
echo "cross-build OK"
