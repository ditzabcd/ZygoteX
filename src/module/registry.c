#include "internal/module_internal.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void zx_registry_init(zx_module_registry_t *reg, const char *workdir, bool is_64bit) {
    if (reg == NULL) {
        return;
    }
    memset(reg, 0, sizeof(*reg));
    reg->is_64bit = is_64bit;
    for (size_t i = 0; i < ZX_MAX_MODULES; i++) {
        reg->modules[i].memfd = -1;
    }
    for (size_t i = 0; i < ZX_MAX_EXEMPT_FDS; i++) {
        reg->exempt_fds[i] = -1;
    }
    if (workdir != NULL) {
        snprintf(reg->workdir, sizeof(reg->workdir), "%s", workdir);
    }
}

zx_status_t zx_registry_add_from_fd(zx_module_registry_t *reg, const char *name, int memfd) {
    if (reg == NULL || name == NULL || name[0] == '\0' || memfd < 0) {
        if (memfd >= 0) {
            close(memfd);
        }
        return ZX_ERR_INVALID_ARG;
    }

    if (reg->count >= ZX_MAX_MODULES) {
        close(memfd);
        return ZX_ERR_NO_MEMORY;
    }

    char fd_path[64];
    snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%d", memfd);

    void *handle = dlopen(fd_path, RTLD_NOW | RTLD_LOCAL);
    if (handle == NULL) {
        LOGE("dlopen failed for module '%s': %s", name, dlerror());
        close(memfd);
        return ZX_ERR_IO;
    }

    void *entry_sym = dlsym(handle, "zygisk_module_entry");
    if (entry_sym == NULL) {
        LOGE("module '%s' missing zygisk_module_entry symbol", name);
        dlclose(handle);
        close(memfd);
        return ZX_ERR_PROTOCOL;
    }

    size_t idx = reg->count;
    zx_loaded_module_t *mod = &reg->modules[idx];
    memset(mod, 0, sizeof(*mod));
    mod->index = idx;
    snprintf(mod->name, sizeof(mod->name), "%s", name);
    mod->memfd = memfd;
    mod->dl_handle = handle;

    zx_api_bridge_bind_module(reg, mod);

    zygisk_module_entry_fn entry_fn = NULL;
    memcpy(&entry_fn, &entry_sym, sizeof(entry_fn));
    entry_fn(&mod->abi, &mod->api_v4);

    if (!mod->registered || !mod->compat.is_valid) {
        LOGW("module '%s' did not complete registration cleanly", name);
        dlclose(handle);
        close(memfd);
        memset(mod, 0, sizeof(*mod));
        mod->memfd = -1;
        return ZX_ERR_PROTOCOL;
    }

    reg->count++;
    LOGI("registered module [%zu] '%s' (API v%ld)", idx, mod->name,
         mod->compat.negotiated_api_version);
    return ZX_OK;
}

void zx_registry_unload_all(zx_module_registry_t *reg) {
    if (reg == NULL) {
        return;
    }
    for (size_t i = 0; i < reg->count; i++) {
        zx_loaded_module_t *mod = &reg->modules[i];
        if (mod->dl_handle != NULL) {
            dlclose(mod->dl_handle);
            mod->dl_handle = NULL;
        }
        zx_close_fd(&mod->memfd);
        mod->active = false;
        mod->registered = false;
    }
    reg->count = 0;
}

void zx_registry_on_pre_app_specialize(zx_module_registry_t *reg, zx_canonical_app_args_t *args) {
    if (reg == NULL || args == NULL) {
        return;
    }
    for (size_t i = 0; i < reg->count; i++) {
        zx_loaded_module_t *mod = &reg->modules[i];
        if (!mod->active || mod->compat.faulted || mod->abi.preAppSpecialize == NULL) {
            continue;
        }
        zx_compat_app_args_view_t view;
        zx_compat_bind_app_args(mod->compat.negotiated_api_version, args, &view);
        mod->abi.preAppSpecialize(mod->abi.impl, &view);
    }
}

void zx_registry_on_post_app_specialize(zx_module_registry_t *reg,
                                        const zx_canonical_app_args_t *args) {
    if (reg == NULL || args == NULL) {
        return;
    }
    for (size_t i = reg->count; i > 0; i--) {
        zx_loaded_module_t *mod = &reg->modules[i - 1];
        if (!mod->active || mod->compat.faulted || mod->abi.postAppSpecialize == NULL) {
            continue;
        }
        zx_canonical_app_args_t copy = *args;
        zx_compat_app_args_view_t view;
        zx_compat_bind_app_args(mod->compat.negotiated_api_version, &copy, &view);
        mod->abi.postAppSpecialize(mod->abi.impl, &view);
    }
}

void zx_registry_on_pre_server_specialize(zx_module_registry_t *reg,
                                          zx_canonical_server_args_t *args) {
    if (reg == NULL || args == NULL) {
        return;
    }
    for (size_t i = 0; i < reg->count; i++) {
        zx_loaded_module_t *mod = &reg->modules[i];
        if (!mod->active || mod->compat.faulted || mod->abi.preServerSpecialize == NULL) {
            continue;
        }
        zx_server_specialize_args_t view;
        zx_compat_bind_server_args(args, &view);
        mod->abi.preServerSpecialize(mod->abi.impl, &view);
    }
}

void zx_registry_on_post_server_specialize(zx_module_registry_t *reg,
                                           const zx_canonical_server_args_t *args) {
    if (reg == NULL || args == NULL) {
        return;
    }
    for (size_t i = reg->count; i > 0; i--) {
        zx_loaded_module_t *mod = &reg->modules[i - 1];
        if (!mod->active || mod->compat.faulted || mod->abi.postServerSpecialize == NULL) {
            continue;
        }
        zx_canonical_server_args_t copy = *args;
        zx_server_specialize_args_t view;
        zx_compat_bind_server_args(&copy, &view);
        mod->abi.postServerSpecialize(mod->abi.impl, &view);
    }
}
