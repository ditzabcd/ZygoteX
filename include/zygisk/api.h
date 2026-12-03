#ifndef ZYGOTEX_ZYGISK_API_H
#define ZYGOTEX_ZYGISK_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#if defined(__has_include)
#  if __has_include(<jni.h>)
#    include <jni.h>
#    define ZX_HAS_JNI_H 1
#  endif
#endif

#ifndef ZX_HAS_JNI_H
typedef int32_t jint;
typedef int64_t jlong;
typedef uint8_t jboolean;
typedef void *jobject;
typedef jobject jclass;
typedef jobject jstring;
typedef jobject jarray;
typedef jarray jintArray;
typedef jarray jobjectArray;
typedef struct JNIEnv_ JNIEnv;
typedef struct {
    const char *name;
    const char *signature;
    void *fnPtr;
} JNINativeMethod;
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Supported Zygisk API versions */
#define ZYGISK_API_VERSION_1 1
#define ZYGISK_API_VERSION_2 2
#define ZYGISK_API_VERSION_3 3
#define ZYGISK_API_VERSION_4 4
#define ZYGISK_API_VERSION_5 5
#define ZYGISK_API_VERSION   ZYGISK_API_VERSION_5

/* Process flags returned by getFlags() */
typedef enum {
    ZX_PROCESS_GRANTED_ROOT    = (1u << 0),
    ZX_PROCESS_ON_DENYLIST     = (1u << 1),
    ZX_PROCESS_IS_MANAGER      = (1u << 27),
    ZX_PROCESS_ROOT_IS_APATCH  = (1u << 28),
    ZX_PROCESS_ROOT_IS_KSU     = (1u << 29),
    ZX_PROCESS_ROOT_IS_MAGISK  = (1u << 30)
} zx_process_flag_t;

/* Options passed to setOption() */
typedef enum {
    /* Force denylist unmount behavior for this process */
    ZX_OPT_FORCE_DENYLIST_UNMOUNT = 0,
    /* Unload ZygoteX library after specialization if no hooks remain */
    ZX_OPT_DLCLOSE_MODULE_LIBRARY = 1
} zx_option_t;

/* AppSpecializeArgs ABI layout for API v1 */
typedef struct {
    jint *uid;
    jint *gid;
    jintArray *gids;
    jint *runtime_flags;
    jobjectArray *rlimits;
    jint *mount_external;
    jstring *se_info;
    jstring *nice_name;
    jstring *instruction_set;
    jstring *app_data_dir;
} zx_app_specialize_args_v1_t;

/* AppSpecializeArgs ABI layout for API v2, v3, v4 */
typedef struct {
    jint *uid;
    jint *gid;
    jintArray *gids;
    jint *runtime_flags;
    jobjectArray *rlimits;
    jint *mount_external;
    jstring *se_info;
    jstring *nice_name;
    jstring *instruction_set;
    jstring *app_data_dir;
    /* v2+ fields */
    jintArray *fds_to_ignore;
    jboolean *is_child_zygote;
    jboolean *is_top_app;
    jobjectArray *pkg_data_info_list;
    jobjectArray *whitelisted_data_info_list;
    jboolean *mount_data_dirs;
    jboolean *mount_storage_dirs;
} zx_app_specialize_args_v2_t;

/* AppSpecializeArgs ABI layout for API v5 */
typedef struct {
    jint *uid;
    jint *gid;
    jintArray *gids;
    jint *runtime_flags;
    jobjectArray *rlimits;
    jint *mount_external;
    jstring *se_info;
    jstring *nice_name;
    jstring *instruction_set;
    jstring *app_data_dir;
    /* v2+ fields */
    jintArray *fds_to_ignore;
    jboolean *is_child_zygote;
    jboolean *is_top_app;
    jobjectArray *pkg_data_info_list;
    jobjectArray *whitelisted_data_info_list;
    jboolean *mount_data_dirs;
    jboolean *mount_storage_dirs;
    /* v5+ fields */
    jboolean *mount_sysprop_overrides;
} zx_app_specialize_args_v5_t;

/* ServerSpecializeArgs ABI layout (identical across API v1..v5) */
typedef struct {
    jint *uid;
    jint *gid;
    jintArray *gids;
    jint *runtime_flags;
    jlong *permitted_capabilities;
    jlong *effective_capabilities;
} zx_server_specialize_args_t;

/* Module ABI structure populated by third-party modules */
typedef struct {
    long api_version;
    void *impl;
    void (*preAppSpecialize)(void *impl, void *args);
    void (*postAppSpecialize)(void *impl, const void *args);
    void (*preServerSpecialize)(void *impl, void *args);
    void (*postServerSpecialize)(void *impl, const void *args);
} zx_module_abi_t;

/* Host API table for API v1..v3 (regex-based PLT hook + pltHookExclude) */
typedef struct {
    void *impl;
    bool (*registerModule)(void *impl, zx_module_abi_t *module_abi);
    void (*hookJniNativeMethods)(JNIEnv *env, const char *className,
                                 JNINativeMethod *methods, int numMethods);
    void (*pltHookRegister)(const char *regex, const char *symbol,
                            void *newFunc, void **oldFunc);
    void (*pltHookExclude)(const char *regex, const char *symbol);
    bool (*pltHookCommit)(void);
    int (*connectCompanion)(void *impl);
    void (*setOption)(void *impl, zx_option_t opt);
    int (*getModuleDir)(void *impl);
    uint32_t (*getFlags)(void *impl);
} zx_api_table_v1_t;

/* Host API table for API v4..v5 (dev/inode PLT hook + exemptFd) */
typedef struct {
    void *impl;
    bool (*registerModule)(void *impl, zx_module_abi_t *module_abi);
    void (*hookJniNativeMethods)(JNIEnv *env, const char *className,
                                 JNINativeMethod *methods, int numMethods);
    void (*pltHookRegister)(dev_t dev, ino_t inode, const char *symbol,
                            void *newFunc, void **oldFunc);
    void (*exemptFd)(int fd);
    bool (*pltHookCommit)(void);
    int (*connectCompanion)(void *impl);
    void (*setOption)(void *impl, zx_option_t opt);
    int (*getModuleDir)(void *impl);
    uint32_t (*getFlags)(void *impl);
} zx_api_table_v4_t;

/* Standard entry point symbols exported by Zygisk modules */
typedef void (*zygisk_module_entry_fn)(void *module_abi, void *api_table);
typedef void (*zygisk_companion_entry_fn)(int client_fd);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_ZYGISK_API_H */
