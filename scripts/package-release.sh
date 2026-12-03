#!/usr/bin/env bash
# Package the HA integration with the Nest app build inside, for a GitHub release (HACS
# installs this zip; see hacs.json and docs/updates.md). Run by .github/workflows/release.yml.
#
#   scripts/package-release.sh [vX.Y.Z]
#
# Needs app/build-arm/nest-ha (scripts/build-arm.sh). Checks that the tag (if given),
# the integration's manifest and the app's version.h all name the same version, then
# writes custom_components/nest_ha_hub/firmware/{nest-ha,firmware.json} (gitignored) and
# dist/nest_ha_hub.zip (the integration's files at the top level, as HACS expects).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CC="$ROOT/custom_components/nest_ha_hub"
BIN="$ROOT/app/build-arm/nest-ha"
die() { echo "package-release: $*" >&2; exit 1; }

if command -v python3 >/dev/null && python3 -c '' 2>/dev/null; then PY=python3; else PY=python; fi
py() { "$PY" "$@"; }
manifest=$(py -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$CC/manifest.json")
app=$(sed -n 's/^#define NEST_HA_VERSION "\(.*\)"$/\1/p' "$ROOT/app/src/version.h")
[ -n "$manifest" ] && [ "$manifest" = "$app" ] || die "manifest.json says $manifest, app/src/version.h says $app"
if [ $# -gt 0 ]; then
    [ "$1" = "v$manifest" ] || die "tag $1 doesn't match version $manifest"
fi
[ -f "$BIN" ] || die "no $BIN: run scripts/build-arm.sh first"
head -c 4 "$BIN" | od -An -c | grep -q 'E   L   F' || die "$BIN isn't an ELF binary"

rm -rf "$CC/firmware" "$ROOT/dist"
mkdir -p "$CC/firmware" "$ROOT/dist"
cp "$BIN" "$CC/firmware/nest-ha"
sha=$(sha256sum "$CC/firmware/nest-ha" | cut -d' ' -f1)
size=$(wc -c < "$CC/firmware/nest-ha" | tr -d ' ')
printf '{"version": "%s", "sha256": "%s", "size": %s, "file": "nest-ha"}\n' "$manifest" "$sha" "$size" \
    > "$CC/firmware/firmware.json"
py - "$CC" "$ROOT/dist/nest_ha_hub.zip" <<'PY'
import os, sys, zipfile
src, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for d, dirs, files in os.walk(src):
        dirs[:] = sorted(x for x in dirs if x != "__pycache__")   # pruned before walking them
        for f in sorted(files):
            full = os.path.join(d, f)
            z.write(full, os.path.relpath(full, src).replace(os.sep, "/"))
PY
echo "nest-ha $manifest: $size bytes, sha256 $sha"
echo "dist/nest_ha_hub.zip:"
unzip -l "$ROOT/dist/nest_ha_hub.zip" | tail -n +4 | head -n -2
