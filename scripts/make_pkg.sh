#!/bin/bash
# Build the Qt Android package source dir: manifest (with launcher icon), icons, and help assets.
# Usage: make_pkg.sh QT_KIT_DIR UPSTREAM_DIR OUT_DIR
set -e
KIT=$1; UP=$2; OUT=$3
mkdir -p "$OUT/res" "$OUT/assets/ai/patchy-control/references" "$OUT/assets/ai/patchy-control/scripts"
T=$(find "$KIT" -path '*templates/AndroidManifest.xml' | head -1)
echo "manifest template: $T"
if [ -n "$T" ]; then
cp "$T" "$OUT/AndroidManifest.xml"
if ! grep -q 'android:icon' "$OUT/AndroidManifest.xml"; then
  sed -i '0,/<application/s/<application/<application android:icon="@mipmap\/ic_launcher"/' "$OUT/AndroidManifest.xml"
fi
sed -i 's/android:label="[^"]*"/android:label="Patchy"/' "$OUT/AndroidManifest.xml"
grep -n 'android:icon\|android:label' "$OUT/AndroidManifest.xml" | head
else
  echo "WARNING: no manifest template found; building without launcher icon"
fi
python3 "$(dirname "$0")/make_icon.py" "$OUT/res"
rm -f "$OUT/res/icon-512.png"
cp "$UP"/agent-kit/patchy-control/SKILL.md "$OUT/assets/ai/patchy-control/"
cp "$UP"/agent-kit/patchy-control/references/*.md "$OUT/assets/ai/patchy-control/references/"
cp "$UP"/agent-kit/patchy-control/scripts/*.js "$OUT/assets/ai/patchy-control/scripts/"
cp "$UP"/scripts/bundled/patchy.d.ts "$UP"/scripts/bundled/scripting-guide.md "$OUT/assets/ai/patchy-control/references/"
find "$OUT" -type f | sort
