#include "internal/daemon_internal.h"
#include "internal/module_internal.h"
#include "ipc/protocol.h"
#include "zygisk/api.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static void close_cached_modules(zx_daemon_state_t *state) {
    for (size_t i = 0; i < state->module_count; i++) {
        zx_close_fd(&state->modules[i].memfd);
    }
    memset(state->modules, 0, sizeof(state->modules));
    state->module_count = 0;
}

static const char *target_abi_name(bool is_64bit) {
#if defined(__aarch64__) || defined(__arm__)
    return is_64bit ? "arm64-v8a" : "armeabi-v7a";
#elif defined(__x86_64__) || defined(__i386__)
    return is_64bit ? "x86_64" : "x86";
#else
    return is_64bit ? "arm64-v8a" : "armeabi-v7a";
#endif
}

zx_status_t zx_daemon_refresh_modules(zx_daemon_state_t *state) {
    if (state == NULL) {
        return ZX_ERR_INVALID_ARG;
    }

    close_cached_modules(state);
    memset(state->report_entries, 0, sizeof(state->report_entries));
    state->report_count = 0;

    const char *abi_name = target_abi_name(state->is_64bit);

    zx_status_t st = zx_discovery_scan_detailed(state->modules_dir, abi_name, false,
                                                state->report_entries, ZX_MAX_MODULES,
                                                &state->report_count);
    if (st != ZX_OK) {
        return st;
    }

    size_t loaded = 0;
    for (size_t i = 0; i < state->report_count; i++) {
        zx_module_report_entry_t *rep = &state->report_entries[i];
        if (rep->status != ZX_MOD_STATUS_READY) {
            if (rep->status != ZX_MOD_STATUS_NO_ZYGISK) {
                LOGI("module '%s' (%s): status=%s",
                     rep->name, abi_name, zx_module_status_name(rep->status));
            }
            continue;
        }

        int mfd = zx_discovery_create_sealed_memfd(rep->so_path, rep->name);
        if (mfd < 0) {
            rep->status = ZX_MOD_STATUS_LOAD_FAILED;
            LOGW("failed to cache sealed memfd for '%s'", rep->name);
            continue;
        }

        memcpy(state->modules[loaded].name, rep->name,
               sizeof(state->modules[loaded].name));
        state->modules[loaded].name[sizeof(state->modules[loaded].name) - 1] = '\0';

        memcpy(state->modules[loaded].so_path, rep->so_path,
               sizeof(state->modules[loaded].so_path));
        state->modules[loaded].so_path[sizeof(state->modules[loaded].so_path) - 1] = '\0';

        state->modules[loaded].memfd = mfd;
        loaded++;
    }

    state->module_count = loaded;
    LOGI("cached %zu ready module(s) (%s) from %s (scanned %zu)",
         loaded, abi_name, state->modules_dir, state->report_count);
    return ZX_OK;
}

zx_status_t zx_daemon_init(zx_daemon_state_t *state, const char *workdir,
                           const char *modules_dir, bool is_64bit) {
    if (state == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    memset(state, 0, sizeof(*state));
    state->is_64bit = is_64bit;
    state->server_fd = -1;
    state->epoll_fd = -1;
    state->signal_fd = -1;
    state->mnt_ns_root_fd = -1;
    state->mnt_ns_clean_fd = -1;
    for (size_t i = 0; i < ZX_MAX_MODULES; i++) {
        state->modules[i].memfd = -1;
    }

    snprintf(state->workdir, sizeof(state->workdir), "%s",
             (workdir != NULL && workdir[0] != '\0') ? workdir : ZX_DEFAULT_WORKDIR);
    snprintf(state->modules_dir, sizeof(state->modules_dir), "%s",
             (modules_dir != NULL && modules_dir[0] != '\0') ? modules_dir : ZX_MODULES_ROOT_DIR);

    state->root_backend = zx_root_detect();
    LOGI("detected root backend: %s", zx_root_backend_name(state->root_backend));

    return zx_daemon_refresh_modules(state);
}

void zx_daemon_cleanup(zx_daemon_state_t *state) {
    if (state == NULL) {
        return;
    }
    close_cached_modules(state);
    zx_close_fd(&state->server_fd);
    zx_close_fd(&state->epoll_fd);
    zx_close_fd(&state->signal_fd);
    zx_close_fd(&state->mnt_ns_root_fd);
    zx_close_fd(&state->mnt_ns_clean_fd);
}

static uint32_t compute_process_flags(const zx_daemon_state_t *state, uid_t uid) {
    uint32_t flags = 0;
    if (zx_root_uid_granted_root(state->root_backend, uid)) {
        flags |= ZX_PROCESS_GRANTED_ROOT;
    }
    if (zx_root_uid_should_umount(state->root_backend, uid)) {
        flags |= ZX_PROCESS_ON_DENYLIST;
    }
    if (zx_root_uid_is_manager(state->root_backend, uid)) {
        flags |= ZX_PROCESS_IS_MANAGER;
    }

    switch (state->root_backend) {
        case ZX_ROOT_MAGISK:
            flags |= ZX_PROCESS_ROOT_IS_MAGISK;
            break;
        case ZX_ROOT_KERNELSU:
            flags |= ZX_PROCESS_ROOT_IS_KSU;
            break;
        case ZX_ROOT_APATCH:
            flags |= ZX_PROCESS_ROOT_IS_APATCH;
            break;
        default:
            break;
    }
    return flags;
}

static void capture_peer_mnt_ns(pid_t peer_pid, int *target_fd) {
    char ns_path[64];
    snprintf(ns_path, sizeof(ns_path), "/proc/%d/ns/mnt", peer_pid);
    int fd = open(ns_path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        zx_close_fd(target_fd);
        *target_fd = fd;
    }
}

zx_status_t zx_daemon_handle_client(zx_daemon_state_t *state, int client_fd) {
    if (state == NULL || client_fd < 0) {
        return ZX_ERR_INVALID_ARG;
    }

    zx_peer_cred_t cred;
    if (zx_ipc_get_peer_cred(client_fd, &cred) != ZX_OK || !zx_ipc_is_peer_trusted(&cred)) {
        LOGW("rejected untrusted IPC peer (pid=%d uid=%u)", cred.pid, (unsigned)cred.uid);
        return ZX_ERR_PERMISSION;
    }

    uint8_t action = 0;
    zx_status_t st = zx_ipc_read_u8(client_fd, &action);
    if (st != ZX_OK) {
        return st;
    }

    switch ((zx_ipc_action_t)action) {
        case ZX_IPC_PING_HEARTBEAT:
            return ZX_OK;

        case ZX_IPC_GET_PROCESS_FLAGS: {
            uint32_t query_uid = 0;
            if (zx_ipc_read_u32(client_fd, &query_uid) != ZX_OK) {
                return ZX_ERR_PROTOCOL;
            }
            uint32_t flags = compute_process_flags(state, (uid_t)query_uid);
            return zx_ipc_write_u32(client_fd, flags);
        }

        case ZX_IPC_CACHE_MOUNT_NAMESPACE:
            capture_peer_mnt_ns(cred.pid, &state->mnt_ns_root_fd);
            return zx_ipc_write_u8(client_fd, 1);

        case ZX_IPC_UPDATE_MOUNT_NAMESPACE:
            capture_peer_mnt_ns(cred.pid, &state->mnt_ns_clean_fd);
            return zx_ipc_write_u8(client_fd, 1);

        case ZX_IPC_READ_MODULES: {
            if (zx_ipc_write_size(client_fd, state->module_count) != ZX_OK) {
                return ZX_ERR_IO;
            }
            for (size_t i = 0; i < state->module_count; i++) {
                if (zx_ipc_write_string(client_fd, state->modules[i].name) != ZX_OK) {
                    return ZX_ERR_IO;
                }
                if (zx_ipc_send_fd(client_fd, state->modules[i].memfd) != ZX_OK) {
                    return ZX_ERR_IO;
                }
            }
            return ZX_OK;
        }

        case ZX_IPC_REQUEST_COMPANION: {
            size_t mod_idx = 0;
            if (zx_ipc_read_size(client_fd, &mod_idx) != ZX_OK) {
                return ZX_ERR_PROTOCOL;
            }
            return zx_companion_spawn_and_handoff(state, client_fd, mod_idx);
        }

        case ZX_IPC_GET_MODULE_DIR: {
            size_t mod_idx = 0;
            if (zx_ipc_read_size(client_fd, &mod_idx) != ZX_OK ||
                mod_idx >= state->module_count) {
                return ZX_ERR_PROTOCOL;
            }
            char mod_dir[ZX_MAX_PATH + ZX_MAX_MODULE_NAME + 4];
            int n = snprintf(mod_dir, sizeof(mod_dir), "%s/%s",
                             state->modules_dir, state->modules[mod_idx].name);
            if (n < 0 || (size_t)n >= sizeof(mod_dir)) {
                return ZX_ERR_INVALID_ARG;
            }
            int dir_fd = open(mod_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (dir_fd < 0) {
                return ZX_ERR_IO;
            }
            zx_status_t send_st = zx_ipc_send_fd(client_fd, dir_fd);
            close(dir_fd);
            return send_st;
        }

        case ZX_IPC_ZYGOTE_RESTART:
            LOGI("zygote restart reported by pid %d; refreshing modules", cred.pid);
            zx_daemon_refresh_modules(state);
            return zx_ipc_write_u8(client_fd, 1);

        case ZX_IPC_SYSTEM_SERVER_STARTED:
            LOGI("system_server started (pid %d)", cred.pid);
            return zx_ipc_write_u8(client_fd, 1);

        case ZX_IPC_REFRESH_MODULES:
            zx_daemon_refresh_modules(state);
            return zx_ipc_write_u8(client_fd, 1);

        case ZX_IPC_GET_MODULE_REPORT: {
            if (zx_ipc_write_size(client_fd, state->report_count) != ZX_OK) {
                return ZX_ERR_IO;
            }
            for (size_t i = 0; i < state->report_count; i++) {
                const zx_module_report_entry_t *rep = &state->report_entries[i];
                if (zx_ipc_write_string(client_fd, rep->name) != ZX_OK ||
                    zx_ipc_write_u8(client_fd, (uint8_t)rep->status) != ZX_OK) {
                    return ZX_ERR_IO;
                }
            }
            return ZX_OK;
        }

        case ZX_IPC_GET_PROVIDER_STATUS: {
            uint32_t reg_count = 0;
            uint32_t cb_count = 0;
            uint32_t inj_count = 0;
            if (zx_ipc_read_u32(client_fd, &inj_count) == ZX_OK &&
                zx_ipc_read_u32(client_fd, &reg_count) == ZX_OK &&
                zx_ipc_read_u32(client_fd, &cb_count) == ZX_OK) {
                if (inj_count > 0) {
                    state->zygote_inject_count = inj_count;
                }
                if (reg_count > 0) {
                    state->registered_module_count = reg_count;
                }
                if (cb_count > 0) {
                    state->callback_exec_count = cb_count;
                }
            }
            if (zx_ipc_write_u32(client_fd, (uint32_t)state->root_backend) != ZX_OK ||
                zx_ipc_write_u32(client_fd, (uint32_t)state->report_count) != ZX_OK ||
                zx_ipc_write_u32(client_fd, (uint32_t)state->module_count) != ZX_OK ||
                zx_ipc_write_u32(client_fd, state->zygote_inject_count) != ZX_OK ||
                zx_ipc_write_u32(client_fd, state->registered_module_count) != ZX_OK ||
                zx_ipc_write_u32(client_fd, state->callback_exec_count) != ZX_OK) {
                return ZX_ERR_IO;
            }
            return ZX_OK;
        }

        default:
            LOGW("unknown IPC opcode %u from pid %d", action, cred.pid);
            return ZX_ERR_PROTOCOL;
    }
}

zx_status_t zx_daemon_run_event_loop(zx_daemon_state_t *state) {
    if (state == NULL) {
        return ZX_ERR_INVALID_ARG;
    }

    char sock_path[ZX_MAX_PATH + 32];
    int n = snprintf(sock_path, sizeof(sock_path), "%s/%s",
                     state->workdir, state->is_64bit ? ZX_SOCK_DAEMON_64 : ZX_SOCK_DAEMON_32);
    if (n < 0 || (size_t)n >= sizeof(sock_path)) {
        return ZX_ERR_INVALID_ARG;
    }

    state->server_fd = zx_ipc_create_server_socket(sock_path, 0, 1000, 0666);
    if (state->server_fd < 0) {
        PLOGE("failed to bind daemon socket %s", sock_path);
        return ZX_ERR_IO;
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGCHLD);
    sigprocmask(SIG_BLOCK, &mask, NULL);

    state->signal_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (state->signal_fd < 0) {
        PLOGE("signalfd failed");
        return ZX_ERR_IO;
    }

    state->epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (state->epoll_fd < 0) {
        PLOGE("epoll_create1 failed");
        return ZX_ERR_IO;
    }

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.fd = state->server_fd;
    epoll_ctl(state->epoll_fd, EPOLL_CTL_ADD, state->server_fd, &ev);

    ev.events = EPOLLIN;
    ev.data.fd = state->signal_fd;
    epoll_ctl(state->epoll_fd, EPOLL_CTL_ADD, state->signal_fd, &ev);

    state->running = true;
    LOGI("zygotexd listening on %s", sock_path);

    struct epoll_event events[16];
    while (state->running) {
        int nfds = epoll_wait(state->epoll_fd, events, (int)ZX_ARRAY_LEN(events), -1);
        if (nfds < 0) {
            if (errno == EINTR) {
                continue;
            }
            PLOGE("epoll_wait failed");
            break;
        }

        for (int i = 0; i < nfds; i++) {
            int fd = events[i].data.fd;
            if (fd == state->signal_fd) {
                struct signalfd_siginfo fdsi;
                while (read(state->signal_fd, &fdsi, sizeof(fdsi)) == (ssize_t)sizeof(fdsi)) {
                    if (fdsi.ssi_signo == SIGCHLD) {
                        zx_companion_reap_children(state);
                    } else if (fdsi.ssi_signo == SIGINT || fdsi.ssi_signo == SIGTERM) {
                        LOGI("received termination signal %u", fdsi.ssi_signo);
                        state->running = false;
                    }
                }
            } else if (fd == state->server_fd) {
                int client_fd = accept4(state->server_fd, NULL, NULL, SOCK_CLOEXEC);
                if (client_fd >= 0) {
                    zx_daemon_handle_client(state, client_fd);
                    close(client_fd);
                }
            }
        }
    }

    unlink(sock_path);
    return ZX_OK;
}
