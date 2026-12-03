#include "internal/daemon_internal.h"
#include "ipc/protocol.h"
#include "zygisk/api.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

static void track_companion_pid(zx_daemon_state_t *state, pid_t pid) {
    if (state->companion_count < ZX_MAX_COMPANION_PROCS) {
        state->companion_pids[state->companion_count++] = pid;
    }
}

void zx_companion_reap_children(zx_daemon_state_t *state) {
    if (state == NULL) {
        return;
    }
    for (;;) {
        int status = 0;
        pid_t pid = waitpid(-1, &status, WNOHANG);
        if (pid <= 0) {
            break;
        }
        for (size_t i = 0; i < state->companion_count; i++) {
            if (state->companion_pids[i] == pid) {
                state->companion_pids[i] = state->companion_pids[state->companion_count - 1];
                state->companion_count--;
                break;
            }
        }
        if (WIFSIGNALED(status)) {
            LOGW("companion process %d terminated by signal %d", pid, WTERMSIG(status));
        }
    }
}

zx_status_t zx_companion_spawn_and_handoff(zx_daemon_state_t *state,
                                           int client_fd, size_t mod_index) {
    if (state == NULL || client_fd < 0) {
        return ZX_ERR_INVALID_ARG;
    }

    if (mod_index >= state->module_count) {
        zx_ipc_write_u8(client_fd, 0);
        return ZX_ERR_NOT_FOUND;
    }

    const zx_cached_module_t *mod = &state->modules[mod_index];
    if (mod->memfd < 0) {
        zx_ipc_write_u8(client_fd, 0);
        return ZX_ERR_STATE;
    }

    /* Acknowledge handshake before transferring socket ownership to child */
    if (zx_ipc_write_u8(client_fd, 1) != ZX_OK) {
        return ZX_ERR_IO;
    }

    pid_t pid = fork();
    if (pid < 0) {
        PLOGE("fork failed for companion '%s'", mod->name);
        return ZX_ERR_IO;
    }

    if (pid == 0) {
        /* Isolated companion child process */
        zx_close_fd(&state->server_fd);
        zx_close_fd(&state->epoll_fd);
        zx_close_fd(&state->signal_fd);
        zx_close_fd(&state->mnt_ns_root_fd);
        zx_close_fd(&state->mnt_ns_clean_fd);

        int target_mfd = mod->memfd;
        for (size_t i = 0; i < state->module_count; i++) {
            if (i != mod_index) {
                zx_close_fd(&state->modules[i].memfd);
            }
        }

        /* Ensure client_fd remains open across any child operations */
        int fd_flags = fcntl(client_fd, F_GETFD);
        if (fd_flags >= 0) {
            fcntl(client_fd, F_SETFD, fd_flags & ~FD_CLOEXEC);
        }

        char proc_title[16];
        snprintf(proc_title, sizeof(proc_title), "zx-cp:%.8s", mod->name);
        prctl(PR_SET_NAME, proc_title, 0, 0, 0);

        char fd_path[64];
        snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%d", target_mfd);

        void *handle = dlopen(fd_path, RTLD_NOW | RTLD_LOCAL);
        close(target_mfd);
        if (handle == NULL) {
            LOGE("companion dlopen failed for '%s': %s", mod->name, dlerror());
            close(client_fd);
            _exit(1);
        }

        void *sym = dlsym(handle, "zygisk_companion_entry");
        if (sym == NULL) {
            LOGW("module '%s' has no zygisk_companion_entry", mod->name);
            dlclose(handle);
            close(client_fd);
            _exit(0);
        }

        zygisk_companion_entry_fn entry_fn = NULL;
        memcpy(&entry_fn, &sym, sizeof(entry_fn));
        entry_fn(client_fd);

        dlclose(handle);
        close(client_fd);
        _exit(0);
    }

    /* Parent daemon: track child and hand off client_fd ownership */
    track_companion_pid(state, pid);
    return ZX_OK;
}
