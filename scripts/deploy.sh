#!/usr/bin/env bash
# Copy the ARM build to the Nest and run it in the foreground.
# Usage: NEST=192.168.1.50 scripts/deploy.sh [nest-ha args...]
# MQTT settings come from .env (copy .env.example) or NEST_HA_* in your shell.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[ -f "$ROOT/.env" ] && set -a && . "$ROOT/.env" && set +a   # MQTT settings (gitignored)
: "${NEST:?set NEST=<nest ip>}"
DEST="${DEST:-/tmp/nest-ha}"   # /tmp until we know which partition persists

scp "$ROOT/app/build-arm/nest-ha" "root@$NEST:$DEST"
ssh -t "root@$NEST" "chmod +x $DEST && \
  NEST_HA_HOST='${NEST_HA_HOST:-}' NEST_HA_PORT='${NEST_HA_PORT:-1883}' \
  NEST_HA_USER='${NEST_HA_USER:-}' NEST_HA_PASS='${NEST_HA_PASS:-}' \
  $DEST $*"
