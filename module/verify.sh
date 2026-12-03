#!/system/bin/sh
MODPATH=${0%/*}
cd "$MODPATH"
for sha in $(find . -name "*.sha256"); do
    target="${sha%.sha256}"
    if [ ! -f "$target" ]; then
        exit 1
    fi
    expected=$(cat "$sha")
    actual=$(sha256sum "$target" | cut -d' ' -f1)
    if [ "$expected" != "$actual" ]; then
        exit 1
    fi
done
exit 0
