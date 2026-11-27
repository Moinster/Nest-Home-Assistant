#!/usr/bin/env bash
# Run nest-ha with fake sensors on this PC (inside Docker) against the real HA broker.
# Reads MQTT settings from .env. Usage: scripts/sim-test.sh [seconds] (default 60)
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SECS="${1:-60}"
HOST="$(grep -E '^NEST_HA_HOST=' "$ROOT/.env" | cut -d= -f2 | tr -d '\r')"
# Containers can't resolve mDNS names like homeassistant.local, so resolve on the host.
IP="$(python -c "import socket,sys; print(socket.gethostbyname(sys.argv[1]))" "${HOST:-homeassistant.local}")"
MSYS_NO_PATHCONV=1 docker run --rm --env-file "$(cygpath -w "$ROOT/.env")" -e NEST_HA_HOST="$IP" \
  -v "$ROOT/app:/work" nest-ha-toolchain bash -c '
  set -e
  mkdir -p /tmp/app && cp -r /work/src /work/Makefile /tmp/app/ && cd /tmp/app && make >/dev/null
  timeout '"$SECS"' ./build/nest-ha --backend sim --node-id nest_sim --name "Nest (sim)" --interval 5 || true'
