#!/usr/bin/env bash
set -e

MOD_DIR="module"
echo "=== Verifying ZygoteX Module Integrity ==="

if [ ! -d "$MOD_DIR" ]; then
    echo "ERROR: Module directory '$MOD_DIR' not found."
    exit 1
fi

cd "$MOD_DIR"
find . -name "*.sha256" | while read -r sha_file; do
    target="${sha_file%.sha256}"
    if [ ! -f "$target" ]; then
        echo "ERROR: Missing target file for checksum: $target"
        exit 1
    fi
    expected=$(cat "$sha_file")
    actual=$(sha256sum "$target" | cut -d' ' -f1)
    if [ "$expected" != "$actual" ]; then
        echo "ERROR: Checksum mismatch for $target"
        exit 1
    fi
done
cd - > /dev/null

echo "[VERIFY OK] All module file checksums verified successfully."
