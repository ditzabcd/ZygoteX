#!/system/bin/sh

set -e

# Deployed to /data/adb/service.d/zygotex.sh to reset module.prop when ZygoteX is disabled.

MODDIR=/data/adb/modules/zygotex

if [ ! -f "$MODDIR/disable" ]; then
  exit 0
fi

if [ -f "$MODDIR/module.prop.bak" ]; then
  cp "$MODDIR/module.prop.bak" "$MODDIR/module.prop"
fi

exit 0
