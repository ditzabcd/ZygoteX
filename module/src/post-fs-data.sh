#!/system/bin/sh

set -e

MODDIR=${0%/*}
if [ "$ZYGISK_ENABLED" ]; then
  exit 0
fi

cd "$MODDIR"

if command -v magisk >/dev/null 2>&1; then
  for file in ../*; do
    if [ -d "$file" ] && [ -d "$file/zygisk" ] && [ ! -f "$file/disable" ]; then
      if [ -f "$file/post-fs-data.sh" ]; then
        cd "$file"
        log -p i -t "zygisk-sh" "Manually trigger post-fs-data.sh for $file"

        set +e
        sh "$(realpath ./post-fs-data.sh)"
        set -e

        cd "$MODDIR"
      fi
    fi
  done
fi

create_sys_perm() {
  mkdir -p "$1"
  chmod 0555 "$1"
  chcon u:object_r:system_file:s0 "$1"
}

export TMP_PATH=/data/adb/zygotex
rm -rf "$TMP_PATH"

create_sys_perm "$TMP_PATH"

cp "$MODDIR/module.prop.bak" "$MODDIR/module.prop"

CPU_ABIS_PROP1=$(getprop ro.system.product.cpu.abilist)
CPU_ABIS_PROP2=$(getprop ro.product.cpu.abilist)

if [ "${#CPU_ABIS_PROP2}" -gt "${#CPU_ABIS_PROP1}" ]; then
  CPU_ABIS="$CPU_ABIS_PROP2"
else
  CPU_ABIS="$CPU_ABIS_PROP1"
fi

case "$CPU_ABIS" in
  *arm64-v8a*|*x86_64*)
    ./bin/zygisk-ptrace64 monitor &
    ;;
  *)
    ./bin/zygisk-ptrace32 monitor &
    ;;
esac

exit 0
