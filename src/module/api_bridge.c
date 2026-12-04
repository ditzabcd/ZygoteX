#include "internal/module_internal.h"
#include "internal/core_internal.h"
#include "ipc/protocol.h"

#include <string.h>
#include <unistd.h>

static int g_exempt_fds[ZX_MAX_EXEMPT_FDS];
static size_t g_exempt_fd_count = 0;

static void record_exempt_fd(zx_module_registry_t *reg, int fd) {
    if (fd < 0) {
        return;
    }

    if (reg != NULL) {
        for (size_t i = 0; i < ZX_MAX_EXEMPT_FDS; i++) {
            if (reg->exempt_fds[i] == fd) {
                break;
            }
            if (reg->exempt_fds[i] < 0) {
                reg->exempt_fds[i] = fd;
                break;
            }
        }
    }

    for (size_t i = 0; i < g_exempt_fd_count; i++) {
        if (g_exempt_fds[i] == fd) {
            return;
        }
    }
    if (g_exempt_fd_count < ZX_MAX_EXEMPT_FDS) {
        g_exempt_fds[g_exempt_fd_count++] = fd;
    } else {
        LOGW("exemptFd: table full (max %d), ignoring fd %d", ZX_MAX_EXEMPT_FDS, fd);
    }
}

static bool bridge_register_module(void *impl, zx_module_abi_t *module_abi) {
    zx_loaded_module_t *mod = (zx_loaded_module_t *)impl;
    if (mod == NULL || module_abi == NULL) {
        return false;
    }

    zx_compat_module_state_t state;
    if (zx_compat_validate_module_abi(module_abi, &state) != ZX_OK) {
        LOGE("module '%s' rejected: invalid or unsupported ABI (version %ld)",
             mod->name, module_abi->api_version);
        return false;
    }

    mod->abi = *module_abi;
    mod->compat = state;
    mod->registered = true;
    mod->active = true;

    /*
     * Switch the live API table buffer (&mod->api_v4 passed to zygisk_module_entry)
     * to match the negotiated API version so any post-registration API calls inside
     * zygisk_module_entry use the exact v1..v3 or v4..v5 function signatures.
     */
    if (state.negotiated_api_version <= ZYGISK_API_VERSION_3) {
        zx_api_table_v1_t adapted_v1 = mod->api_v1;
        if (state.negotiated_api_version == ZYGISK_API_VERSION_1) {
            adapted_v1.getModuleDir = NULL;
            adapted_v1.getFlags = NULL;
        }
        memcpy(&mod->api_v4, &adapted_v1, sizeof(adapted_v1));
    }

    return true;
}

static void bridge_hook_jni_methods(JNIEnv *env, const char *class_name,
                                    JNINativeMethod *methods, int num_methods) {
    if (env == NULL || class_name == NULL || class_name[0] == '\0' ||
        methods == NULL || num_methods <= 0) {
        LOGW("hookJniNativeMethods: invalid arguments");
        return;
    }

    for (int i = 0; i < num_methods; i++) {
        if (methods[i].name == NULL || methods[i].signature == NULL || methods[i].fnPtr == NULL) {
            LOGW("hookJniNativeMethods: null entry at index %d for %s", i, class_name);
            return;
        }
    }

#ifdef ZX_HAS_JNI_H
    jclass cls = (*env)->FindClass(env, class_name);
    if (cls == NULL) {
        (*env)->ExceptionClear(env);
        LOGW("hookJniNativeMethods: class not found: %s", class_name);
        return;
    }
    if ((*env)->RegisterNatives(env, cls, methods, num_methods) != 0) {
        (*env)->ExceptionClear(env);
        LOGW("hookJniNativeMethods: RegisterNatives failed for %s", class_name);
    }
    (*env)->DeleteLocalRef(env, cls);
#else
    (void)env;
    (void)class_name;
    (void)methods;
    (void)num_methods;
#endif
}

static void bridge_plt_hook_register_v1(const char *regex, const char *symbol,
                                        void *new_func, void **old_func) {
    if (regex == NULL || symbol == NULL || new_func == NULL) {
        LOGW("pltHookRegister(v1..v3): invalid arguments");
        return;
    }
    zx_plt_hook_register_regex(regex, symbol, new_func, old_func);
}

static void bridge_plt_hook_exclude_v1(const char *regex, const char *symbol) {
    if (regex == NULL || symbol == NULL) {
        return;
    }
    zx_plt_hook_exclude_regex(regex, symbol);
}

static void bridge_plt_hook_register_v4(dev_t dev, ino_t inode, const char *symbol,
                                        void *new_func, void **old_func) {
    if (symbol == NULL || new_func == NULL) {
        LOGW("pltHookRegister(v4..v5): invalid arguments");
        return;
    }
    zx_plt_hook_register_inode(dev, inode, symbol, new_func, old_func);
}

static void bridge_exempt_fd_v4(int fd) {
    if (fd < 0) {
        LOGW("exemptFd: ignoring invalid fd %d", fd);
        return;
    }
    record_exempt_fd(NULL, fd);
}

static bool bridge_plt_hook_commit(void) {
    return zx_plt_hook_commit();
}

static int bridge_connect_companion(void *impl) {
    zx_loaded_module_t *mod = (zx_loaded_module_t *)impl;
    if (mod == NULL || mod->registry == NULL) {
        return -1;
    }

    int sock = zx_ipc_connect_daemon(mod->registry->workdir, mod->registry->is_64bit);
    if (sock < 0) {
        return -1;
    }

    if (zx_ipc_write_u8(sock, ZX_IPC_REQUEST_COMPANION) != ZX_OK ||
        zx_ipc_write_size(sock, mod->index) != ZX_OK) {
        close(sock);
        return -1;
    }

    uint8_t ok = 0;
    if (zx_ipc_read_u8(sock, &ok) != ZX_OK || ok == 0) {
        close(sock);
        return -1;
    }

    return sock;
}

static void bridge_set_option(void *impl, zx_option_t opt) {
    zx_loaded_module_t *mod = (zx_loaded_module_t *)impl;
    if (mod == NULL || mod->registry == NULL) {
        return;
    }

    mod->compat.options_mask |= (1u << (uint32_t)opt);
    if (opt == ZX_OPT_FORCE_DENYLIST_UNMOUNT) {
        mod->registry->force_denylist_unmount = true;
    } else if (opt == ZX_OPT_DLCLOSE_MODULE_LIBRARY) {
        mod->registry->dlclose_requested = true;
    }
}

static int bridge_get_module_dir(void *impl) {
    zx_loaded_module_t *mod = (zx_loaded_module_t *)impl;
    if (mod == NULL || mod->registry == NULL) {
        return -1;
    }

    int sock = zx_ipc_connect_daemon(mod->registry->workdir, mod->registry->is_64bit);
    if (sock < 0) {
        return -1;
    }

    if (zx_ipc_write_u8(sock, ZX_IPC_GET_MODULE_DIR) != ZX_OK ||
        zx_ipc_write_size(sock, mod->index) != ZX_OK) {
        close(sock);
        return -1;
    }

    int dir_fd = -1;
    if (zx_ipc_recv_fd(sock, &dir_fd) != ZX_OK) {
        close(sock);
        return -1;
    }

    close(sock);
    if (dir_fd >= 0) {
        record_exempt_fd(mod->registry, dir_fd);
    }
    return dir_fd;
}

static uint32_t bridge_get_flags(void *impl) {
    zx_loaded_module_t *mod = (zx_loaded_module_t *)impl;
    if (mod == NULL || mod->registry == NULL) {
        return 0;
    }

    int sock = zx_ipc_connect_daemon(mod->registry->workdir, mod->registry->is_64bit);
    if (sock < 0) {
        return mod->registry->process_flags;
    }

    uint32_t flags = mod->registry->process_flags;
    if (zx_ipc_write_u8(sock, ZX_IPC_GET_PROCESS_FLAGS) == ZX_OK &&
        zx_ipc_write_u32(sock, (uint32_t)getuid()) == ZX_OK) {
        zx_ipc_read_u32(sock, &flags);
        mod->registry->process_flags = flags;
    }

    close(sock);
    return flags;
}

void zx_api_bridge_bind_module(zx_module_registry_t *reg, zx_loaded_module_t *mod) {
    if (reg == NULL || mod == NULL) {
        return;
    }
    mod->registry = reg;

    memset(&mod->api_v1, 0, sizeof(mod->api_v1));
    mod->api_v1.impl = mod;
    mod->api_v1.registerModule = bridge_register_module;
    mod->api_v1.hookJniNativeMethods = bridge_hook_jni_methods;
    mod->api_v1.pltHookRegister = bridge_plt_hook_register_v1;
    mod->api_v1.pltHookExclude = bridge_plt_hook_exclude_v1;
    mod->api_v1.pltHookCommit = bridge_plt_hook_commit;
    mod->api_v1.connectCompanion = bridge_connect_companion;
    mod->api_v1.setOption = bridge_set_option;
    mod->api_v1.getModuleDir = bridge_get_module_dir;
    mod->api_v1.getFlags = bridge_get_flags;

    memset(&mod->api_v4, 0, sizeof(mod->api_v4));
    mod->api_v4.impl = mod;
    mod->api_v4.registerModule = bridge_register_module;
    mod->api_v4.hookJniNativeMethods = bridge_hook_jni_methods;
    mod->api_v4.pltHookRegister = bridge_plt_hook_register_v4;
    mod->api_v4.exemptFd = bridge_exempt_fd_v4;
    mod->api_v4.pltHookCommit = bridge_plt_hook_commit;
    mod->api_v4.connectCompanion = bridge_connect_companion;
    mod->api_v4.setOption = bridge_set_option;
    mod->api_v4.getModuleDir = bridge_get_module_dir;
    mod->api_v4.getFlags = bridge_get_flags;
}
