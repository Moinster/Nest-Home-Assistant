#!/usr/bin/env bash
# Cross-compile nest-ha for the Nest inside the toolchain Docker image.
# Output: app/build-arm/nest-ha
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE=nest-ha-toolchain

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  docker build -t "$IMAGE" "$ROOT/toolchain"
fi

MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT/app:/work" -w /work "$IMAGE" \
  make CROSS=arm-none-linux-gnueabi- BUILD=build-arm "$@"

file "$ROOT/app/build-arm/nest-ha" 2>/dev/null || ls -l "$ROOT/app/build-arm/nest-ha"
