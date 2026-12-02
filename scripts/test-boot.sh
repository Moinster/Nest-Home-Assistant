#!/usr/bin/env bash
# Test the boot install scripts on a fake Nest (Alpine container). No real Nest involved.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/src:ro" alpine:3.20 sh -c \
  'apk add -q --no-cache bash >/dev/null && sh /src/tests_boot/run.sh'
