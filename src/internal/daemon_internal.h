#ifndef ZYGOTEX_INTERNAL_DAEMON_H
#define ZYGOTEX_INTERNAL_DAEMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "core/common.h"
#include "core/config.h"
#include "internal/module_internal.h"
#include "platform/android.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZX_MAX_COMPANION_PROCS 128

typedef struct {
    char name[ZX_MAX_MODULE_NAME];
    char so_path[ZX_MAX_PATH];
    int memfd;
} zx_cached_module_t;

typedef struct {
    char workdir[ZX_MAX_PATH];
    char modules_dir[ZX_MAX_PATH];
    bool is_64bit;
    zx_root_backend_t root_backend;

    zx_cached_module_t modules[ZX_MAX_MODULES];
    size_t module_count;

    zx_module_report_entry_t report_entries[ZX_MAX_MODULES];
    size_t report_count;

    pid_t companion_pids[ZX_MAX_COMPANION_PROCS];
    size_t companion_count;

    uint32_t zygote_inject_count;
    uint32_t registered_module_count;
    uint32_t callback_exec_count;

    int server_fd;
    int epoll_fd;
    int signal_fd;
    int mnt_ns_root_fd;
    int mnt_ns_clean_fd;
    bool running;
} zx_daemon_state_t;

zx_status_t zx_daemon_init(zx_daemon_state_t *state, const char *workdir,
                           const char *modules_dir, bool is_64bit);
zx_status_t zx_daemon_refresh_modules(zx_daemon_state_t *state);
void zx_daemon_cleanup(zx_daemon_state_t *state);

zx_status_t zx_daemon_handle_client(zx_daemon_state_t *state, int client_fd);
zx_status_t zx_daemon_run_event_loop(zx_daemon_state_t *state);

zx_status_t zx_companion_spawn_and_handoff(zx_daemon_state_t *state,
                                           int client_fd, size_t mod_index);
void zx_companion_reap_children(zx_daemon_state_t *state);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_INTERNAL_DAEMON_H */
