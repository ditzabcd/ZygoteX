#!/system/bin/sh
MODPATH=${0%/*}
WORKDIR="/data/system/zygotex"

if [ -x "$WORKDIR/bin/zygotex-ctl64" ]; then
    "$WORKDIR/bin/zygotex-ctl64" monitor --workdir "$WORKDIR" </dev/null >>"$WORKDIR/boot.log" 2>&1 &
elif [ -x "$WORKDIR/bin/zygotex-ctl32" ]; then
    "$WORKDIR/bin/zygotex-ctl32" monitor --workdir "$WORKDIR" </dev/null >>"$WORKDIR/boot.log" 2>&1 &
fi

n=0
while [ "$n" -lt 60 ]; do
    if [ "$(getprop sys.boot_completed)" = "1" ]; then
        rm -f "$WORKDIR/.booting"
        break
    fi
    sleep 2
    n=$((n + 1))
done
