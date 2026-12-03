SKIPUNZIP=1

ui_print "- Extracting ZygoteX package files"
unzip -o "$ZIPFILE" '*' -x 'META-INF/*' -d "$MODPATH" >&2

ui_print "- Setting correct file permissions"
set_perm_recursive "$MODPATH" 0 0 0755 0644
if [ -d "$MODPATH/bin" ]; then
    set_perm_recursive "$MODPATH/bin" 0 0 0755 0755
fi

ui_print "- Verifying file integrity via SHA256"
if [ -f "$MODPATH/verify.sh" ]; then
    sh "$MODPATH/verify.sh" || abort "! Module integrity check failed!"
fi

ui_print "- ZygoteX installation completed successfully."
