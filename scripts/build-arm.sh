#!/usr/bin/env bash
# Cross-compile nest-ha for the Nest inside the toolchain Docker image.
# Output: app/build-arm/nest-ha
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE=nest-ha-toolchain

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  docker build -t "$IMAGE" "$ROOT/toolchain"
fi

# The 2008 toolchain is 32-bit and fails with "Value too large for defined data type"
# when stat()ing files on Docker Desktop's Windows bind mounts (64-bit inode numbers).
# So copy the sources into the container's own filesystem, build there, copy back.
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT/app:/work" "$IMAGE" bash -c '
  set -e
  mkdir -p /tmp/app && cp -r /work/src /work/third_party /work/Makefile /tmp/app/
  cd /tmp/app
  make CROSS=arm-none-linux-gnueabi- BUILD=build-arm '"$*"'
  mkdir -p /work/build-arm && cp build-arm/nest-ha /work/build-arm/
  file build-arm/nest-ha
'
