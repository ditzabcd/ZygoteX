MODPATH=${0%/*}
WORKDIR="/data/system/zygotex"
mkdir -p "$WORKDIR"

# Start clean background services if available
if [ -x "$MODPATH/bin/arm64-v8a/zygotexd" ]; then
    ABI_BIN="$MODPATH/bin/arm64-v8a/zygotexd"
elif [ -x "$MODPATH/bin/armeabi-v7a/zygotexd" ]; then
    ABI_BIN="$MODPATH/bin/armeabi-v7a/zygotexd"
else
    ABI_BIN=""
fi

if [ -n "$ABI_BIN" ]; then
    "$ABI_BIN" --workdir "$WORKDIR" &
fi
