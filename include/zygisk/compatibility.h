#ifndef ZYGOTEX_ZYGISK_COMPATIBILITY_H
#define ZYGOTEX_ZYGISK_COMPATIBILITY_H

#include <stdbool.h>
#include <stdint.h>

#include "core/common.h"
#include "zygisk/api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Canonical internal representation of AppSpecializeArgs across all Android versions */
typedef struct {
    jint uid;
    jint gid;
    jintArray gids;
    jint runtime_flags;
    jobjectArray rlimits;
    jint mount_external;
    jstring se_info;
    jstring nice_name;
    jstring instruction_set;
    jstring app_data_dir;
    jintArray fds_to_ignore;
    jboolean is_child_zygote;
    jboolean is_top_app;
    jobjectArray pkg_data_info_list;
    jobjectArray whitelisted_data_info_list;
    jboolean mount_data_dirs;
    jboolean mount_storage_dirs;
    jboolean mount_sysprop_overrides;
} zx_canonical_app_args_t;

/* Canonical internal representation of ServerSpecializeArgs */
typedef struct {
    jint uid;
    jint gid;
    jintArray gids;
    jint runtime_flags;
    jlong permitted_capabilities;
    jlong effective_capabilities;
} zx_canonical_server_args_t;

/* Version-adapted argument wrapper passed to module callbacks */
typedef union {
    zx_app_specialize_args_v1_t v1;
    zx_app_specialize_args_v2_t v2;
    zx_app_specialize_args_v5_t v5;
} zx_compat_app_args_view_t;

/* Module compatibility & health record */
typedef struct {
    long negotiated_api_version;
    bool is_valid;
    bool faulted;
    uint32_t options_mask;
} zx_compat_module_state_t;

bool zx_compat_is_api_supported(long api_version);

zx_status_t zx_compat_validate_module_abi(const zx_module_abi_t *abi,
                                          zx_compat_module_state_t *out_state);

void zx_compat_bind_app_args(long api_version,
                             zx_canonical_app_args_t *canonical,
                             zx_compat_app_args_view_t *out_view);

void zx_compat_bind_server_args(zx_canonical_server_args_t *canonical,
                                zx_server_specialize_args_t *out_view);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_ZYGISK_COMPATIBILITY_H */
