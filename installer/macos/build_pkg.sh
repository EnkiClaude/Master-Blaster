#!/bin/bash
# Builds "Master Blaster <version>.pkg": installs the AU and VST3 for all users into
# /Library/Audio/Plug-Ins/{Components,VST3}. Run on macOS after the CMake build.
# Usage: installer/macos/build_pkg.sh <version> <artefacts dir> <output dir>
set -euo pipefail
VERSION="$1"; ART="$2"; OUT="$3"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mktemp -d)"
ROOT="$WORK/root"
mkdir -p "$ROOT/Library/Audio/Plug-Ins/Components" "$ROOT/Library/Audio/Plug-Ins/VST3" "$OUT"
ditto "$ART/AU/Master Blaster.component" "$ROOT/Library/Audio/Plug-Ins/Components/Master Blaster.component"
ditto "$ART/VST3/Master Blaster.vst3" "$ROOT/Library/Audio/Plug-Ins/VST3/Master Blaster.vst3"

# Stop the installer from "relocating" the bundles to wherever an older copy was found.
pkgbuild --analyze --root "$ROOT" "$WORK/components.plist"
count=$(/usr/libexec/PlistBuddy -c "Print" "$WORK/components.plist" | grep -c "RootRelativeBundlePath" || true)
for ((i = 0; i < count; i++)); do
  # pkgbuild only writes this key for some bundle types (not for plugin bundles), so add it rather than set it.
  /usr/libexec/PlistBuddy -c "Delete :$i:BundleIsRelocatable" "$WORK/components.plist" 2>/dev/null || true
  /usr/libexec/PlistBuddy -c "Add :$i:BundleIsRelocatable bool false" "$WORK/components.plist"
done

echo "Component list:"; /usr/libexec/PlistBuddy -c "Print" "$WORK/components.plist"

pkgbuild --root "$ROOT" --component-plist "$WORK/components.plist" \
         --scripts "$HERE/scripts" \
         --identifier com.masterblaster.masterblaster.plugins --version "$VERSION" \
         --install-location / "$WORK/plugins.pkg"

sed "s/@VERSION@/$VERSION/g" "$HERE/distribution.xml" > "$WORK/distribution.xml"
productbuild --distribution "$WORK/distribution.xml" --package-path "$WORK" \
             --resources "$HERE/resources" "$OUT/Master Blaster $VERSION.pkg"
rm -rf "$WORK"
echo "Built: $OUT/Master Blaster $VERSION.pkg"
