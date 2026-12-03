#ifndef CONSTANTS_H
#define CONSTANTS_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <android/log.h>

#ifdef __LP64__
  #define LP_SELECT(a, b) b
#else
  #define LP_SELECT(a, b) a
#endif

#ifndef LOG_TAG
  #define LOG_TAG "ZygoteXd"
#endif

#ifdef DEBUG
  #define LOGV(...) __android_log_print(ANDROID_LOG_VERBOSE, LOG_TAG, __VA_ARGS__)
  #define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, LOG_TAG, __VA_ARGS__)
#else
  #define LOGV(...) ((void)0)
  #define LOGD(...) ((void)0)
#endif

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define PLOGE(fmt, args...) LOGE(fmt " failed with %d: %s", ##args, errno, strerror(errno))

#define APP_ID(uid) ((uid) % 100000U)
#define IS_ISOLATED_SERVICE(uid) (APP_ID(uid) >= 90000U)

#define PROCESS_NAME_MAX_LEN 256

#define TMP_PATH "/data/adb/zygotex"
#define PATH_CP_NAME TMP_PATH "/" LP_SELECT("cp32.sock", "cp64.sock")
#define MONITOR_SOCKET_PATH TMP_PATH "/init_monitor"
#define MODULES_DIR "/data/adb/modules"
#define ZYGISKD_PATH "/data/adb/modules/zygotex/bin/zygiskd" LP_SELECT("32", "64")
#define ARCH_LIB_NAME LP_SELECT("armeabi-v7a", "arm64-v8a")

#if defined(__x86_64__)
  #undef ARCH_LIB_NAME
  #define ARCH_LIB_NAME "x86_64"
#elif defined(__i386__)
  #undef ARCH_LIB_NAME
  #define ARCH_LIB_NAME "x86"
#endif

/* Must stay synchronized with enum daemon_socket_action in loader/src/include/daemon.h */
enum DaemonSocketAction {
  ZygoteInjected         = 0,
  GetProcessFlags        = 1,
  GetInfo                = 2,
  ReadModules            = 3,
  RequestCompanionSocket = 4,
  GetModuleDir           = 5,
  ZygoteRestart          = 6,
  UpdateMountNamespace   = 7,
  RemoveModule           = 8
};

enum MonitorCommand {
  MonitorZygoteInjected = 0
};

/* Must stay synchronized with enum rezygiskd_flags in loader/src/injector/module.h */
enum ProcessFlags {
  PROCESS_GRANTED_ROOT     = (1u << 0),
  PROCESS_ON_DENYLIST      = (1u << 1),
  PROCESS_IS_MANAGER       = (1u << 27),
  PROCESS_ROOT_IS_APATCH   = (1u << 28),
  PROCESS_ROOT_IS_KSU      = (1u << 29),
  PROCESS_ROOT_IS_MAGISK   = (1u << 30),
  PROCESS_IS_FIRST_STARTED = (1u << 31)
};

enum RootImplState {
  Inexistent,
  Supported,
  TooOld,
  Abnormal
};

enum MountNamespaceState {
  Clean,
  Mounted
};

#endif /* CONSTANTS_H */
