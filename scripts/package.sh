#!/usr/bin/env bash
set -euo pipefail

VER_NAME="${1:-v1.0.0}"
VER_CODE="${2:-100}"
OUT_DIR="build/out"
DIST_DIR="build/dist"
MOD_DIR="module"

mkdir -p "$DIST_DIR"

echo "=== Packaging ZygoteX $VER_NAME ($VER_CODE) ==="

for abi in arm64-v8a armeabi-v7a x86 x86_64; do
    mkdir -p "$MOD_DIR/zygisk"
    if [ -f "$OUT_DIR/$abi/libzygotex.so" ]; then
        cp "$OUT_DIR/$abi/libzygotex.so" "$MOD_DIR/zygisk/$abi.so"
    fi

    mkdir -p "$MOD_DIR/bin/$abi"
    if [ -f "$OUT_DIR/$abi/zygotexd" ]; then
        cp "$OUT_DIR/$abi/zygotexd" "$MOD_DIR/bin/$abi/zygotexd"
        chmod 755 "$MOD_DIR/bin/$abi/zygotexd"
    fi
    if [ -f "$OUT_DIR/$abi/zygotex-ctl" ]; then
        cp "$OUT_DIR/$abi/zygotex-ctl" "$MOD_DIR/bin/$abi/zygotex-ctl"
        chmod 755 "$MOD_DIR/bin/$abi/zygotex-ctl"
    fi
done

cat << PROP > "$MOD_DIR/module.prop"
id=zygotex
name=ZygoteX Zygisk Framework
version=$VER_NAME
versionCode=$VER_CODE
author=ZygoteX Contributors
description=Lightweight, stable, and highly compatible C11 Zygisk implementation.
PROP

(
    cd "$MOD_DIR"
    find . -type f ! -name "*.sha256" ! -name "verify.sh" | while IFS= read -r file; do
        file="${file#./}"
        sha256sum "$file" | cut -d' ' -f1 > "$file.sha256"
    done
)

ZIP_NAME="$DIST_DIR/ZygoteX-$VER_NAME-$VER_CODE-release.zip"
rm -f "$ZIP_NAME"

(
    cd "$MOD_DIR"
    zip -r9 "../$ZIP_NAME" . -x "*.DS_Store"
)

echo "[PACKAGE OK] Created $ZIP_NAME"
