#!/system/bin/sh
MODPATH=${0%/*}
WORKDIR="/data/system/zygotex"

if [ -x "$WORKDIR/bin/zygotexd64" ] && ! pidof zygotexd64 >/dev/null 2>&1; then
    "$WORKDIR/bin/zygotexd64" --workdir "$WORKDIR" &
fi

if [ -x "$WORKDIR/bin/zygotexd32" ] && ! pidof zygotexd32 >/dev/null 2>&1; then
    "$WORKDIR/bin/zygotexd32" --workdir "$WORKDIR" &
fi

if [ -x "$WORKDIR/bin/zygotex-ctl64" ]; then
    "$WORKDIR/bin/zygotex-ctl64" cmd rearm --workdir "$WORKDIR" >/dev/null 2>&1 || \
        "$WORKDIR/bin/zygotex-ctl64" monitor --workdir "$WORKDIR" &
elif [ -x "$WORKDIR/bin/zygotex-ctl32" ]; then
    "$WORKDIR/bin/zygotex-ctl32" cmd rearm --workdir "$WORKDIR" >/dev/null 2>&1 || \
        "$WORKDIR/bin/zygotex-ctl32" monitor --workdir "$WORKDIR" &
fi
