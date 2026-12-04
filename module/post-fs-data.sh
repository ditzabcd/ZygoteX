#!/system/bin/sh
MODPATH=${0%/*}
WORKDIR="/data/system/zygotex"

mkdir -p "$WORKDIR/bin" "$WORKDIR/lib" "$WORKDIR/lib64"
chmod 0755 "$WORKDIR" "$WORKDIR/bin" "$WORKDIR/lib" "$WORKDIR/lib64"

ABI64=$(getprop ro.product.cpu.abilist64 | cut -d',' -f1)
ABI32=$(getprop ro.product.cpu.abilist32 | cut -d',' -f1)
PRIMARY_ABI=$(getprop ro.product.cpu.abi)

deploy_64() {
    abi="$1"
    [ -z "$abi" ] && return 1
    if [ -f "$MODPATH/lib/$abi/libzygotex.so" ] && [ -f "$MODPATH/bin/$abi/zygotexd" ]; then
        cp -f "$MODPATH/lib/$abi/libzygotex.so" "$WORKDIR/lib64/libzygotex.so"
        cp -f "$MODPATH/bin/$abi/zygotexd" "$WORKDIR/bin/zygotexd64"
        cp -f "$MODPATH/bin/$abi/zygotex-ctl" "$WORKDIR/bin/zygotex-ctl64"
        chmod 0755 "$WORKDIR/lib64/libzygotex.so" "$WORKDIR/bin/zygotexd64" "$WORKDIR/bin/zygotex-ctl64"
        chcon u:object_r:system_file:s0 "$WORKDIR/lib64/libzygotex.so" "$WORKDIR/bin/zygotexd64" "$WORKDIR/bin/zygotex-ctl64" 2>/dev/null || true
        return 0
    fi
    return 1
}

deploy_32() {
    abi="$1"
    [ -z "$abi" ] && return 1
    if [ -f "$MODPATH/lib/$abi/libzygotex.so" ] && [ -f "$MODPATH/bin/$abi/zygotexd" ]; then
        cp -f "$MODPATH/lib/$abi/libzygotex.so" "$WORKDIR/lib/libzygotex.so"
        cp -f "$MODPATH/bin/$abi/zygotexd" "$WORKDIR/bin/zygotexd32"
        cp -f "$MODPATH/bin/$abi/zygotex-ctl" "$WORKDIR/bin/zygotex-ctl32"
        chmod 0755 "$WORKDIR/lib/libzygotex.so" "$WORKDIR/bin/zygotexd32" "$WORKDIR/bin/zygotex-ctl32"
        chcon u:object_r:system_file:s0 "$WORKDIR/lib/libzygotex.so" "$WORKDIR/bin/zygotexd32" "$WORKDIR/bin/zygotex-ctl32" 2>/dev/null || true
        return 0
    fi
    return 1
}

HAS_64=0
if deploy_64 "$ABI64" || deploy_64 "$PRIMARY_ABI"; then
    HAS_64=1
fi

HAS_32=0
if deploy_32 "$ABI32" || { [ "$HAS_64" -eq 0 ] && deploy_32 "$PRIMARY_ABI"; }; then
    HAS_32=1
fi

if [ "$HAS_64" -eq 1 ] && ! pidof zygotexd64 >/dev/null 2>&1; then
    "$WORKDIR/bin/zygotexd64" --workdir "$WORKDIR" &
fi

if [ "$HAS_32" -eq 1 ] && ! pidof zygotexd32 >/dev/null 2>&1; then
    "$WORKDIR/bin/zygotexd32" --workdir "$WORKDIR" &
fi

if [ "$HAS_64" -eq 1 ] && [ -x "$WORKDIR/bin/zygotex-ctl64" ]; then
    "$WORKDIR/bin/zygotex-ctl64" monitor --workdir "$WORKDIR" &
elif [ "$HAS_32" -eq 1 ] && [ -x "$WORKDIR/bin/zygotex-ctl32" ]; then
    "$WORKDIR/bin/zygotex-ctl32" monitor --workdir "$WORKDIR" &
fi
