#include "zygisk/compatibility.h"

#include <string.h>

bool zx_compat_is_api_supported(long api_version) {
    return (api_version >= ZYGISK_API_VERSION_1 && api_version <= ZYGISK_API_VERSION_5);
}

zx_status_t zx_compat_validate_module_abi(const zx_module_abi_t *abi,
                                          zx_compat_module_state_t *out_state) {
    if (abi == NULL || out_state == NULL) {
        return ZX_ERR_INVALID_ARG;
    }

    memset(out_state, 0, sizeof(*out_state));

    if (!zx_compat_is_api_supported(abi->api_version)) {
        return ZX_ERR_UNSUPPORTED;
    }

    if (abi->impl == NULL) {
        return ZX_ERR_INVALID_ARG;
    }

    bool has_any_callback = (abi->preAppSpecialize != NULL) ||
                            (abi->postAppSpecialize != NULL) ||
                            (abi->preServerSpecialize != NULL) ||
                            (abi->postServerSpecialize != NULL);
    if (!has_any_callback) {
        return ZX_ERR_INVALID_ARG;
    }

    out_state->negotiated_api_version = abi->api_version;
    out_state->is_valid = true;
    out_state->faulted = false;
    out_state->options_mask = 0;
    return ZX_OK;
}

void zx_compat_bind_app_args(long api_version,
                             zx_canonical_app_args_t *canonical,
                             zx_compat_app_args_view_t *out_view) {
    if (canonical == NULL || out_view == NULL) {
        return;
    }

    memset(out_view, 0, sizeof(*out_view));

    if (api_version <= ZYGISK_API_VERSION_1) {
        out_view->v1.uid = &canonical->uid;
        out_view->v1.gid = &canonical->gid;
        out_view->v1.gids = &canonical->gids;
        out_view->v1.runtime_flags = &canonical->runtime_flags;
        out_view->v1.rlimits = &canonical->rlimits;
        out_view->v1.mount_external = &canonical->mount_external;
        out_view->v1.se_info = &canonical->se_info;
        out_view->v1.nice_name = &canonical->nice_name;
        out_view->v1.instruction_set = &canonical->instruction_set;
        out_view->v1.app_data_dir = &canonical->app_data_dir;
        return;
    }

    /* API v2..v4 expose 17 pointer fields */
    out_view->v2.uid = &canonical->uid;
    out_view->v2.gid = &canonical->gid;
    out_view->v2.gids = &canonical->gids;
    out_view->v2.runtime_flags = &canonical->runtime_flags;
    out_view->v2.rlimits = &canonical->rlimits;
    out_view->v2.mount_external = &canonical->mount_external;
    out_view->v2.se_info = &canonical->se_info;
    out_view->v2.nice_name = &canonical->nice_name;
    out_view->v2.instruction_set = &canonical->instruction_set;
    out_view->v2.app_data_dir = &canonical->app_data_dir;
    out_view->v2.fds_to_ignore = &canonical->fds_to_ignore;
    out_view->v2.is_child_zygote = &canonical->is_child_zygote;
    out_view->v2.is_top_app = &canonical->is_top_app;
    out_view->v2.pkg_data_info_list = &canonical->pkg_data_info_list;
    out_view->v2.whitelisted_data_info_list = &canonical->whitelisted_data_info_list;
    out_view->v2.mount_data_dirs = &canonical->mount_data_dirs;
    out_view->v2.mount_storage_dirs = &canonical->mount_storage_dirs;

    /* API v5 adds mount_sysprop_overrides at offset 17 */
    if (api_version >= ZYGISK_API_VERSION_5) {
        out_view->v5.mount_sysprop_overrides = &canonical->mount_sysprop_overrides;
    }
}

void zx_compat_bind_server_args(zx_canonical_server_args_t *canonical,
                                zx_server_specialize_args_t *out_view) {
    if (canonical == NULL || out_view == NULL) {
        return;
    }
    out_view->uid = &canonical->uid;
    out_view->gid = &canonical->gid;
    out_view->gids = &canonical->gids;
    out_view->runtime_flags = &canonical->runtime_flags;
    out_view->permitted_capabilities = &canonical->permitted_capabilities;
    out_view->effective_capabilities = &canonical->effective_capabilities;
}
