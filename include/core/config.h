#ifndef ZYGOTEX_CORE_CONFIG_H
#define ZYGOTEX_CORE_CONFIG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ZX_VER_NAME
#define ZX_VER_NAME "v1.0.0"
#endif

#ifndef ZX_VER_CODE
#define ZX_VER_CODE 100
#endif

#define ZX_PROJECT_NAME        "ZygoteX"
#define ZX_MODULE_ID           "zygotex"
#define ZX_DEFAULT_WORKDIR     "/data/system/zygotex"
#define ZX_MODULES_ROOT_DIR    "/data/adb/modules"
#define ZX_ZYGISK_SUBDIR       "zygisk"

/* Runtime binary and socket names */
#define ZX_LIB_NAME            "libzygotex.so"
#define ZX_DAEMON_NAME_32      "zygotexd32"
#define ZX_DAEMON_NAME_64      "zygotexd64"
#define ZX_CTL_NAME_32         "zygotex-ctl32"
#define ZX_CTL_NAME_64         "zygotex-ctl64"

#define ZX_SOCK_DAEMON_32      "cp32.sock"
#define ZX_SOCK_DAEMON_64      "cp64.sock"
#define ZX_SOCK_MONITOR        "monitor.sock"

/* SELinux contexts */
#define ZX_SELINUX_FILE_CTX    "u:object_r:system_file:s0"
#define ZX_SELINUX_SOCK_CTX    "u:object_r:zygisk_file:s0"
#define ZX_SELINUX_ZYGOTE_CTX  "u:r:zygote:s0"

/* Resource boundaries */
#define ZX_MAX_MODULES         128
#define ZX_MAX_MODULE_NAME     128
#define ZX_MAX_PATH            512
#define ZX_IPC_MAX_STRING      4096
#define ZX_HEARTBEAT_RETRIES   25
#define ZX_HEARTBEAT_DELAY_US  200000

/* Minimum compatible root manager versions */
#define ZX_MIN_MAGISK_VERSION  26000
#define ZX_MIN_KSU_VERSION     10940
#define ZX_MIN_KSUD_VERSION    11425
#define ZX_MIN_APATCH_VERSION  10700

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_CORE_CONFIG_H */
