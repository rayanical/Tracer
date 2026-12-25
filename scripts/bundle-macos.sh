#!/usr/bin/env sh
# Package Tracer as a standalone, self-contained macOS .app bundle and DMG installer.
set -eu

VERSION="${TRACER_VERSION:-2.0.0}"
ROOT="$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)"
DIST="$ROOT/dist"
APP="$DIST/Tracer.app"
BIN="$DIST/tracer"
DUCKDB_LIB="$ROOT/pkg/duckdb/vendor/libduckdb.dylib"

if [ ! -x "$BIN" ]; then
  echo "Building release Tracer binary..."
  (cd "$ROOT" && blood build tracer.main --opt 3 -o "$BIN")
fi

if [ ! -f "$DUCKDB_LIB" ]; then
  sh "$ROOT/scripts/fetch-duckdb.sh"
fi

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources/assets/datasets"

cp "$BIN" "$APP/Contents/MacOS/tracer"
chmod +x "$APP/Contents/MacOS/tracer"

# Thin universal libduckdb.dylib to arm64 for minimal standalone app size (~55 MB instead of 112 MB)
if lipo -info "$DUCKDB_LIB" 2>/dev/null | grep -q "arm64"; then
  if lipo -info "$DUCKDB_LIB" 2>/dev/null | grep -q "x86_64"; then
    lipo -thin arm64 "$DUCKDB_LIB" -output "$APP/Contents/Frameworks/libduckdb.dylib"
  else
    cp "$DUCKDB_LIB" "$APP/Contents/Frameworks/libduckdb.dylib"
  fi
else
  cp "$DUCKDB_LIB" "$APP/Contents/Frameworks/libduckdb.dylib"
fi

# Rewrite dylib install name & binary reference to @executable_path/../Frameworks/libduckdb.dylib
OLD_ID="$(otool -D "$DUCKDB_LIB" | tail -n 1)"
install_name_tool -id "@executable_path/../Frameworks/libduckdb.dylib" "$APP/Contents/Frameworks/libduckdb.dylib"
install_name_tool -change "$OLD_ID" "@executable_path/../Frameworks/libduckdb.dylib" "$APP/Contents/MacOS/tracer"
install_name_tool -change "@rpath/libduckdb.dylib" "@executable_path/../Frameworks/libduckdb.dylib" "$APP/Contents/MacOS/tracer"

# Bundle demo dataset and SVG brand marks
cp "$ROOT/assets/datasets/gapminder.csv" "$APP/Contents/Resources/assets/datasets/gapminder.csv"
cp "$ROOT/assets/tracer-logo.svg" "$APP/Contents/Resources/assets/tracer-logo.svg"
cp "$ROOT/assets/tracer-wordmark.svg" "$APP/Contents/Resources/assets/tracer-wordmark.svg"

# Generate macOS AppIcon.icns from SVG when qlmanage/sips/iconutil are available
ICONSET="$DIST/Tracer.iconset"
rm -rf "$ICONSET"
if command -v qlmanage >/dev/null 2>&1 && command -v sips >/dev/null 2>&1 && command -v iconutil >/dev/null 2>&1; then
  mkdir -p "$ICONSET" "$DIST/icon-tmp"
  qlmanage -t -s 1024 -o "$DIST/icon-tmp" "$ROOT/assets/tracer-logo.svg" >/dev/null 2>&1 || true
  BASE_PNG="$DIST/icon-tmp/tracer-logo.svg.png"
  if [ -f "$BASE_PNG" ]; then
    for sz in 16 32 64 128 256 512; do
      sips -z "$sz" "$sz" "$BASE_PNG" --out "$ICONSET/icon_${sz}x${sz}.png" >/dev/null 2>&1 || true
      dbl=$((sz * 2))
      sips -z "$dbl" "$dbl" "$BASE_PNG" --out "$ICONSET/icon_${sz}x${sz}@2x.png" >/dev/null 2>&1 || true
    done
    iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/AppIcon.icns" >/dev/null 2>&1 || true
  fi
  rm -rf "$ICONSET" "$DIST/icon-tmp"
fi

cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleDevelopmentRegion</key>
  <string>en</string>
  <key>CFBundleExecutable</key>
  <string>tracer</string>
  <key>CFBundleIconFile</key>
  <string>AppIcon</string>
  <key>CFBundleIdentifier</key>
  <string>com.tracer.analytics</string>
  <key>CFBundleInfoDictionaryVersion</key>
  <string>6.0</string>
  <key>CFBundleName</key>
  <string>Tracer</string>
  <key>CFBundleDisplayName</key>
  <string>Tracer</string>
  <key>CFBundlePackageType</key>
  <string>APPL</string>
  <key>CFBundleShortVersionString</key>
  <string>${VERSION}</string>
  <key>CFBundleVersion</key>
  <string>${VERSION}</string>
  <key>LSMinimumSystemVersion</key>
  <string>15.0</string>
  <key>NSHighResolutionCapable</key>
  <true/>
  <key>NSSupportsAutomaticGraphicsSwitching</key>
  <true/>
  <key>CFBundleDocumentTypes</key>
  <array>
    <dict>
      <key>CFBundleTypeName</key>
      <string>Tabular Dataset</string>
      <key>CFBundleTypeRole</key>
      <string>Viewer</string>
      <key>LSHandlerRank</key>
      <string>Alternate</string>
      <key>CFBundleTypeExtensions</key>
      <array>
        <string>csv</string>
        <string>tsv</string>
        <string>xlsx</string>
        <string>json</string>
        <string>ndjson</string>
        <string>parquet</string>
      </array>
    </dict>
  </array>
</dict>
</plist>
EOF

# Ad-hoc sign frameworks then app bundle for Apple Silicon execution
codesign --force --sign - "$APP/Contents/Frameworks/libduckdb.dylib"
codesign --force --deep --sign - "$APP"

# Create compressed macOS DMG installer with Applications symlink
DMG_PATH="$DIST/Tracer-${VERSION}-macos-arm64.dmg"
DMG_STAGE="$DIST/dmg-stage"
rm -rf "$DMG_STAGE" "$DMG_PATH"
mkdir -p "$DMG_STAGE"
cp -R "$APP" "$DMG_STAGE/Tracer.app"
ln -s /Applications "$DMG_STAGE/Applications"
hdiutil create -volname "Tracer ${VERSION}" -srcfolder "$DMG_STAGE" -ov -format UDZO "$DMG_PATH" >/dev/null
rm -rf "$DMG_STAGE"

echo "Built standalone macOS app bundle: $APP"
echo "Built macOS DMG installer:         $DMG_PATH"
ls -lh "$DMG_PATH"
du -sh "$APP"
