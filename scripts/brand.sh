#!/usr/bin/env bash
# Render the integration's brand images (icon and logo in HA's integration lists and device
# pages) from docs/brand/*.svg into custom_components/nest_ha_hub/brand/: HA 2026.x serves a
# custom integration's own brand/ folder. Runs in Docker (librsvg + ImageMagick).
#   scripts/brand.sh
# Also writes docs/brand/preview/all.png (every variant on light and dark, for review).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE=nest-ha-brand
if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  docker build -t "$IMAGE" - <<'D'
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends librsvg2-bin imagemagick fonts-dejavu-core python3 && rm -rf /var/lib/apt/lists/*
D
fi
MSYS_NO_PATHCONV=1 docker run --rm -v "$ROOT:/src" "$IMAGE" bash -c "$(cat <<'IN'
set -e
cd /tmp
# The logos embed their icon (librsvg does not follow <image href="icon.svg">).
cat > /tmp/embed.py <<'P'
import re
def body(name, prefix):
    s = open("/src/docs/brand/" + name).read()
    s = re.sub(r"(?s)^.*?<svg[^>]*>|</svg>\s*$", "", s)
    return s.replace('id="ring"', 'id="%sring"' % prefix).replace("url(#ring)", "url(#%sring)" % prefix)
for name in ("logo", "dark_logo"):
    s = open("/src/docs/brand/%s.svg" % name).read()
    icon = re.search(r'<image href="([^"]+)"', s).group(1)
    s = re.sub(r"<image[^>]*/>", "<g>" + body(icon, name) + "</g>", s)
    open("/tmp/%s.svg" % name, "w").write(s)
P
python3 /tmp/embed.py
out=/src/custom_components/nest_ha_hub/brand
rm -rf $out && mkdir -p $out
# Icons: square, transparent corners, 256 and 512.
for n in icon dark_icon; do
  rsvg-convert -w 256 -h 256 /src/docs/brand/$n.svg -o $out/$n.png
  rsvg-convert -w 512 -h 512 /src/docs/brand/$n.svg -o $out/$n@2x.png
done
# Logos: trimmed, 128 and 256 high.
for n in logo dark_logo; do
  rsvg-convert -h 1024 /tmp/$n.svg -o /tmp/$n-big.png
  convert /tmp/$n-big.png -trim +repage /tmp/$n-big.png
  convert /tmp/$n-big.png -resize x128 $out/$n.png
  convert /tmp/$n-big.png -resize x256 $out/$n@2x.png
done
for f in $out/*.png; do identify -format "%f %wx%h %[channels]\n" $f; done
# Preview: icon and logo on a light row, the dark variants on a dark row.
mkdir -p /src/docs/brand/preview
row() {   # background, icon, logo, output
  convert -background "$1" \( $out/$2@2x.png -resize 160x160 \) \( -size 48x160 "xc:$1" \) \
      \( $out/$3@2x.png -resize x160 \) +append -bordercolor "$1" -border 36 "$4"
}
row white icon logo /tmp/light.png
row "#111418" dark_icon dark_logo /tmp/dark.png
convert /tmp/light.png /tmp/dark.png -background white -gravity west -append /src/docs/brand/preview/all.png
identify -format "preview %wx%h\n" /src/docs/brand/preview/all.png
IN
)"
