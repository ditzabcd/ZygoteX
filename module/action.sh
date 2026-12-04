#!/system/bin/sh
MODPATH=${0%/*}
WORKDIR="/data/system/zygotex"
ABI=$(getprop ro.product.cpu.abi)
ABI_BIN="$MODPATH/bin/$ABI/zygotexd"

echo "=== ZygoteX Status ==="
echo "ABI: $ABI"

PID=$(pidof zygotexd 2>/dev/null)
if [ -n "$PID" ]; then
    echo "Daemon: Running (PID $PID)"
else
    echo "Daemon: Stopped, starting zygotexd..."
    mkdir -p "$WORKDIR"
    if [ -x "$ABI_BIN" ]; then
        "$ABI_BIN" --workdir "$WORKDIR" &
        sleep 1
        NEW_PID=$(pidof zygotexd 2>/dev/null)
        if [ -n "$NEW_PID" ]; then
            echo "Daemon: Started (PID $NEW_PID)"
        else
            echo "Daemon: Failed to start"
        fi
    else
        echo "Error: Binary not found for $ABI"
    fi
fi
