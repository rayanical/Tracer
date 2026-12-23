#!/usr/bin/env sh
# Package Tracer as a standalone Linux tarball (executable + libduckdb.so + assets + .desktop entry).
set -eu

VERSION="${TRACER_VERSION:-1.0.0}"
ARCH="$(uname -m)"
ROOT="$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)"
DIST="$ROOT/dist"
STAGE="$DIST/tracer-${VERSION}-linux-${ARCH}"
BIN="$DIST/tracer"
DUCKDB_LIB="$ROOT/pkg/duckdb/vendor/libduckdb.so"

if [ ! -x "$BIN" ]; then
  (cd "$ROOT" && blood build tracer.main --opt 3 -o "$BIN")
fi

if [ ! -f "$DUCKDB_LIB" ]; then
  sh "$ROOT/scripts/fetch-duckdb.sh"
fi

rm -rf "$STAGE"
mkdir -p "$STAGE/bin" "$STAGE/lib" "$STAGE/assets/datasets"
cp "$BIN" "$STAGE/bin/tracer"
chmod +x "$STAGE/bin/tracer"
cp "$DUCKDB_LIB" "$STAGE/lib/libduckdb.so"
cp "$ROOT/assets/datasets/gapminder.csv" "$STAGE/assets/datasets/gapminder.csv"
cp "$ROOT/assets/tracer-logo.svg" "$STAGE/assets/tracer-logo.svg"

if command -v patchelf >/dev/null 2>&1; then
  patchelf --set-rpath '$ORIGIN/../lib' "$STAGE/bin/tracer"
fi

cat > "$STAGE/tracer.desktop" <<EOF
[Desktop Entry]
Name=Tracer
Comment=Local-First AI-Native Analytics Studio
Exec=bin/tracer
Icon=assets/tracer-logo.svg
Terminal=false
Type=Application
Categories=Office;Science;DataVisualization;
EOF

ARCHIVE="$DIST/Tracer-${VERSION}-linux-${ARCH}.tar.gz"
tar -czf "$ARCHIVE" -C "$DIST" "$(basename "$STAGE")"
rm -rf "$STAGE"
echo "Built Linux release archive: $ARCHIVE"
ls -lh "$ARCHIVE"
