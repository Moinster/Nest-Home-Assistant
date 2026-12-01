#!/usr/bin/env bash
# Build nest-ha for the host and run the unit tests, inside the toolchain Docker image
# (the PC has no native C compiler). Usage: scripts/test.sh
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE=nest-ha-toolchain

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  docker build -t "$IMAGE" "$ROOT/toolchain"
fi

# Copy into the container's filesystem first (see build-arm.sh for why).
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT/app:/work:ro" "$IMAGE" bash -c '
  set -e
  mkdir -p /tmp/app && cp -r /work/src /work/tests /work/Makefile /tmp/app/
  cd /tmp/app
  W="-O2 -Werror -std=gnu99 -Wall -Wextra -Wno-unused-parameter"
  make CFLAGS="$W" >/dev/null
  make test CFLAGS="$W"
'
