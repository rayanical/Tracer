#!/usr/bin/env sh
# Fetch the DuckDB v1.5.6 native C library for the current platform into third_party/duckdb/.
set -eu

DUCKDB_VER="${DUCKDB_VERSION:-1.5.6}"
ROOT="$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)"
DEST="$ROOT/pkg/duckdb/vendor"

OS="$(uname -s)"
ARCH="$(uname -m)"

case "$OS:$ARCH" in
  Darwin:*)
    ASSET="libduckdb-osx-universal.zip"
    LIB_FILE="libduckdb.dylib"
    ;;
  Linux:x86_64)
    ASSET="libduckdb-linux-amd64.zip"
    LIB_FILE="libduckdb.so"
    ;;
  Linux:aarch64|Linux:arm64)
    ASSET="libduckdb-linux-arm64.zip"
    LIB_FILE="libduckdb.so"
    ;;
  *)
    echo "Unsupported platform for fetch-duckdb.sh: $OS:$ARCH" >&2
    exit 1
    ;;
esac

if [ -f "$DEST/$LIB_FILE" ] && [ -f "$DEST/duckdb.h" ]; then
  echo "DuckDB $DUCKDB_VER already present at $DEST/$LIB_FILE"
  exit 0
fi

mkdir -p "$DEST"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/tracer-duckdb.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

URL="https://github.com/duckdb/duckdb/releases/download/v$DUCKDB_VER/$ASSET"
echo "Downloading DuckDB v$DUCKDB_VER ($ASSET)..."
curl -fsSL --proto '=https' --tlsv1.2 -o "$TMP/$ASSET" "$URL"
unzip -o "$TMP/$ASSET" -d "$TMP/unpack" >/dev/null
cp "$TMP/unpack/$LIB_FILE" "$DEST/$LIB_FILE"
cp "$TMP/unpack/duckdb.h" "$DEST/duckdb.h"
if [ "$OS" = "Darwin" ]; then
  install_name_tool -id "$DEST/$LIB_FILE" "$DEST/$LIB_FILE"
  codesign --force --sign - "$DEST/$LIB_FILE"
fi
echo "Installed DuckDB v$DUCKDB_VER into $DEST"
