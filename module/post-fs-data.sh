#!/system/bin/sh
MODPATH=${0%/*}
WORKDIR="/data/system/zygotex"
mkdir -p "$WORKDIR"
chmod 0755 "$WORKDIR"

ABI=$(getprop ro.product.cpu.abi)
ABI_BIN="$MODPATH/bin/$ABI/zygotexd"

if [ -x "$ABI_BIN" ] && ! pidof zygotexd >/dev/null 2>&1; then
    "$ABI_BIN" --workdir "$WORKDIR" &
fi
