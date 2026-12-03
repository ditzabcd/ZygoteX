#include "core/common.h"
#include "core/config.h"
#include "internal/core_internal.h"
#include "internal/module_internal.h"
#include "ipc/protocol.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static zx_module_registry_t g_registry;
static bool g_initialized = false;

static bool connect_and_ping_daemon(const char *workdir, bool is_64bit) {
    for (int attempt = 0; attempt < ZX_HEARTBEAT_RETRIES; attempt++) {
        int sock = zx_ipc_connect_daemon(workdir, is_64bit);
        if (sock >= 0) {
            zx_status_t st = zx_ipc_write_u8(sock, ZX_IPC_PING_HEARTBEAT);
            close(sock);
            if (st == ZX_OK) {
                return true;
            }
        }
        usleep(ZX_HEARTBEAT_DELAY_US);
    }
    return false;
}

static zx_status_t fetch_and_load_modules(const char *workdir, bool is_64bit) {
    int sock = zx_ipc_connect_daemon(workdir, is_64bit);
    if (sock < 0) {
        return ZX_ERR_IO;
    }

    if (zx_ipc_write_u8(sock, ZX_IPC_READ_MODULES) != ZX_OK) {
        close(sock);
        return ZX_ERR_IO;
    }

    size_t count = 0;
    if (zx_ipc_read_size(sock, &count) != ZX_OK) {
        close(sock);
        return ZX_ERR_PROTOCOL;
    }

    if (count > ZX_MAX_MODULES) {
        LOGW("daemon reported %zu modules, clamping to %d", count, ZX_MAX_MODULES);
        count = ZX_MAX_MODULES;
    }

    for (size_t i = 0; i < count; i++) {
        char mod_name[ZX_MAX_MODULE_NAME];
        if (zx_ipc_read_string(sock, mod_name, sizeof(mod_name), NULL) != ZX_OK) {
            close(sock);
            return ZX_ERR_PROTOCOL;
        }

        int memfd = -1;
        if (zx_ipc_recv_fd(sock, &memfd) != ZX_OK || memfd < 0) {
            close(sock);
            return ZX_ERR_PROTOCOL;
        }

        zx_status_t add_st = zx_registry_add_from_fd(&g_registry, mod_name, memfd);
        if (add_st != ZX_OK) {
            LOGW("module '%s' skipped during load (status=%d)", mod_name, add_st);
        }
    }

    close(sock);
    return ZX_OK;
}

/* Public entry point invoked remotely by zygotex-ctl via dlopen/dlsym */
ZX_EXPORT int entry(void *addr ZX_UNUSED, size_t size ZX_UNUSED,
                    const char *workdir, int mode ZX_UNUSED) {
    zx_log_init("ZygoteX-Loader");

    if (g_initialized) {
        LOGW("loader entry called more than once in pid %d", getpid());
        return 1;
    }

    const char *dir = (workdir != NULL && workdir[0] != '\0') ? workdir : ZX_DEFAULT_WORKDIR;
    bool is_64bit = (sizeof(void *) == 8);

    zx_registry_init(&g_registry, dir, is_64bit);

    if (!connect_and_ping_daemon(dir, is_64bit)) {
        LOGE("zygotexd daemon unreachable from pid %d", getpid());
        return 0;
    }

    zx_status_t mod_st = fetch_and_load_modules(dir, is_64bit);
    if (mod_st != ZX_OK) {
        LOGW("failed to fetch module list from daemon (status=%d)", mod_st);
    }

    zx_plt_hook_commit();
    g_initialized = true;
    LOGI("ZygoteX initialized in pid %d (%zu active modules)", getpid(), g_registry.count);
    return 1;
}
