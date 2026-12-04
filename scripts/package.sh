#!/usr/bin/env bash
set -euo pipefail

VER_NAME="${1:-v1.0.0}"
VER_CODE="${2:-100}"
OUT_DIR="build/out"
DIST_DIR="build/dist"
MOD_DIR="module"

mkdir -p "$DIST_DIR"

echo "=== Packaging ZygoteX Provider $VER_NAME ($VER_CODE) ==="

# ZygoteX is a standalone Zygisk provider, never a client module inside module/zygisk
rm -rf "$MOD_DIR/zygisk" "$MOD_DIR/lib" "$MOD_DIR/bin"
find "$MOD_DIR" -type f -name "*.sha256" -delete

for abi in arm64-v8a armeabi-v7a x86 x86_64; do
    if [ -f "$OUT_DIR/$abi/libzygotex.so" ]; then
        mkdir -p "$MOD_DIR/lib/$abi"
        cp "$OUT_DIR/$abi/libzygotex.so" "$MOD_DIR/lib/$abi/libzygotex.so"
        chmod 644 "$MOD_DIR/lib/$abi/libzygotex.so"
    fi

    if [ -f "$OUT_DIR/$abi/zygotexd" ]; then
        mkdir -p "$MOD_DIR/bin/$abi"
        cp "$OUT_DIR/$abi/zygotexd" "$MOD_DIR/bin/$abi/zygotexd"
        chmod 755 "$MOD_DIR/bin/$abi/zygotexd"
    fi

    if [ -f "$OUT_DIR/$abi/zygotex-ctl" ]; then
        mkdir -p "$MOD_DIR/bin/$abi"
        cp "$OUT_DIR/$abi/zygotex-ctl" "$MOD_DIR/bin/$abi/zygotex-ctl"
        chmod 755 "$MOD_DIR/bin/$abi/zygotex-ctl"
    fi
done

cat << PROP > "$MOD_DIR/module.prop"
id=zygotex
name=ZygoteX Zygisk Provider
version=$VER_NAME
versionCode=$VER_CODE
author=ditzz/karr
description=Standalone C11 Zygisk provider supporting Zygisk API v1-v5 on Magisk, KernelSU, and APatch.
PROP

(
    cd "$MOD_DIR"
    find . -type f ! -name "*.sha256" ! -name "verify.sh" ! -path "./META-INF/*" | sort | while IFS= read -r file; do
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
