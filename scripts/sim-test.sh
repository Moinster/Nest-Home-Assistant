#!/usr/bin/env bash
# Run nest-ha with fake sensors on this PC (inside Docker) against the real HA broker.
# Reads MQTT settings from .env. Usage: scripts/sim-test.sh [seconds] (default 60)
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SECS="${1:-60}"
MSYS_NO_PATHCONV=1 docker run --rm --env-file "$ROOT/.env" -v "$ROOT/app:/work" nest-ha-toolchain bash -c '
  set -e
  mkdir -p /tmp/app && cp -r /work/src /work/Makefile /tmp/app/ && cd /tmp/app && make >/dev/null
  timeout '"$SECS"' ./build/nest-ha --backend sim --node-id nest_sim --name "Nest (sim)" --interval 5 || true'
