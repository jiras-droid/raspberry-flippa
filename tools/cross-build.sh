#!/usr/bin/env bash
# cross-build.sh - build the core + all libfz modules for the Pi 4 (aarch64).
#
#   tools/cross-build.sh            build inside Docker (debian:trixie, same glibc as the device)
#   tools/cross-build.sh --host     use the aarch64-linux-gnu-gcc installed on this machine
#
# Results:
#   core/build-arm64/flippa-core-<ver>-aarch64.tar.gz   core binaries
#   core/build-arm64/dist/                              install tree
#   libfz/out/<module>/                                 module bundles
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
if [ "${1:-}" != "--host" ] && [ -z "${FLIPPA_IN_DOCKER:-}" ]; then
  command -v docker >/dev/null || { echo "docker not found (or use --host)" >&2; exit 1; }
  docker build -q -t flippa-cross -f "$ROOT/tools/Dockerfile.cross" "$ROOT/tools" >/dev/null
  exec docker run --rm -e FLIPPA_IN_DOCKER=1 -u "$(id -u):$(id -g)" \
    -v "$ROOT":/src -w /src flippa-cross tools/cross-build.sh --host
fi
cd "$ROOT"
make -C core -s CROSS=aarch64-linux-gnu- BUILD=build-arm64 dist
(cd libfz && CROSS=aarch64-linux-gnu- ./build.sh)
echo "cross-build OK"
