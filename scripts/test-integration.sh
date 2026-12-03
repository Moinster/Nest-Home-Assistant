#!/usr/bin/env bash
# Run the Home Assistant integration tests (custom_components/nest_ha_hub, tests_ha/) in
# Docker: Home Assistant does not run on Windows. The image is built on first use.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# The image name carries the Python version: HA 2026.10+ test packages need Python 3.14
# (on 3.13 pip silently stays on HA 2026.2, which still allowed shared devices).
IMAGE=nest-ha-hatest-py314
if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  docker build -t "$IMAGE" - <<'EOF'
FROM python:3.14-slim
RUN apt-get update && apt-get install -y --no-install-recommends gcc g++ libffi-dev && rm -rf /var/lib/apt/lists/*
RUN pip install --no-cache-dir pytest-homeassistant-custom-component
WORKDIR /work
EOF
fi
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/src:ro" "$IMAGE" sh -c \
  'cp -r /src/custom_components /src/tests_ha /work/ && cd /work && python -m pytest -q -p no:cacheprovider -o asyncio_mode=auto tests_ha "$@"' -- "$@"
