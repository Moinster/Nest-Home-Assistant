#!/usr/bin/env bash
# Build nest-ha for the host, run the unit tests and render the UI screenshots, inside
# the toolchain Docker image (the PC has no native C compiler). Usage: scripts/test.sh
# Screenshots land in app/build/screenshots/ (also copied to docs/screenshots/).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE=nest-ha-toolchain

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  docker build -t "$IMAGE" "$ROOT/toolchain"
fi

# Copy into the container's filesystem first (see build-arm.sh for why).
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT/app:/work" "$IMAGE" bash -c '
  set -e
  mkdir -p /tmp/app && cp -r /work/src /work/tests /work/third_party /work/Makefile /tmp/app/
  cd /tmp/app
  W="-O2 -Werror -std=gnu99 -Wall -Wextra -Wno-unused-parameter"
  make CFLAGS="$W" >/dev/null
  make test CFLAGS="$W"
  make screenshots CFLAGS="$W" >/dev/null
  mkdir -p /work/build/screenshots && cp build/screenshots/*.png /work/build/screenshots/
  ls build/screenshots
'
