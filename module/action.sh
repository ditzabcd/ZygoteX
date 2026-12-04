#!/system/bin/sh
MODPATH=${0%/*}
WORKDIR="/data/system/zygotex"

if [ ! -d "$WORKDIR/bin" ] && [ -f "$MODPATH/post-fs-data.sh" ]; then
    sh "$MODPATH/post-fs-data.sh"
    sleep 1
fi

CTL_BIN=""
if [ -x "$WORKDIR/bin/zygotex-ctl64" ]; then
    CTL_BIN="$WORKDIR/bin/zygotex-ctl64"
elif [ -x "$WORKDIR/bin/zygotex-ctl32" ]; then
    CTL_BIN="$WORKDIR/bin/zygotex-ctl32"
fi

echo "=== ZygoteX Provider Status ==="
if [ -n "$CTL_BIN" ]; then
    "$CTL_BIN" refresh --workdir "$WORKDIR" >/dev/null 2>&1 || true
    "$CTL_BIN" status --workdir "$WORKDIR"
else
    echo "Error: zygotex-ctl binary not deployed in $WORKDIR/bin"
fi
