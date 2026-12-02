#!/usr/bin/env bash
# Test the boot install scripts on a fake Nest (Alpine container). No real Nest involved.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# /media/data is noexec on the Nest: same here, so anything run from it fails like there.
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/src:ro" --tmpfs /media/data:rw,noexec --tmpfs /media/scratch:rw,exec   alpine:3.20 sh -c \
  'apk add -q --no-cache bash >/dev/null && sh /src/tests_boot/run.sh'
