#!/bin/sh
# Regenerates AppIcon.icns from AppIcon.svg (an original drawing for SiN Recomp:
# no SiN art). macOS only; needs ImageMagick (brew install imagemagick).
#   sh work/engine/icon/make_icon.sh
# Quick Look renders the SVG (gradients and shadows; ImageMagick's own SVG
# renderer drops them) but fills the background white, so it is rendered on
# white and on black and the transparency recovered from the difference.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/w" "$T/b" "$T/AppIcon.iconset"
cp "$HERE/AppIcon.svg" "$T/w/icon.svg"
sed 's#<defs>#<rect width="1024" height="1024" fill="\#000"/><defs>#' "$HERE/AppIcon.svg" > "$T/b/icon.svg"
qlmanage -t -s 1024 -o "$T/w" "$T/w/icon.svg" >/dev/null 2>&1
qlmanage -t -s 1024 -o "$T/b" "$T/b/icon.svg" >/dev/null 2>&1
magick "$T/w/icon.svg.png" -alpha off "$T/W.png"
magick "$T/b/icon.svg.png" -alpha off "$T/B.png"
# alpha = 1 - (white render - black render); colour = black render / alpha
magick "$T/W.png" "$T/B.png" -compose difference -composite -colorspace gray -negate "$T/A.png"
magick "$T/B.png" "$T/A.png" -fx 'v.r>0.001 ? u/v.r : 0' "$T/C.png"
magick "$T/C.png" "$T/A.png" -alpha off -compose copy_opacity -composite "$T/icon_1024.png"
for s in 16 32 128 256 512; do
	magick "$T/icon_1024.png" -filter Lanczos -resize ${s}x${s} "$T/AppIcon.iconset/icon_${s}x${s}.png"
	magick "$T/icon_1024.png" -filter Lanczos -resize $((s * 2))x$((s * 2)) "$T/AppIcon.iconset/icon_${s}x${s}@2x.png"
done
iconutil -c icns -o "$HERE/AppIcon.icns" "$T/AppIcon.iconset"
echo "Wrote $HERE/AppIcon.icns"
