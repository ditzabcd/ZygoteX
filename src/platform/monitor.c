#include <sys/un.h>
#include "internal/platform_internal.h"
#include "core/config.h"
#include "ipc/protocol.h"
#include "platform/android.h"

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <unistd.h>

static void inject_unhooked_zygotes(const char *workdir) {
    bool is_64bit = (sizeof(void *) == 8);
    char lib_path[ZX_MAX_PATH];
    snprintf(lib_path, sizeof(lib_path), "%s/%s/%s",
             workdir, is_64bit ? "lib64" : "lib", ZX_LIB_NAME);

    if (access(lib_path, R_OK) != 0) {
        return;
    }

    pid_t pids[16];
    size_t count = zx_proc_find_zygotes(is_64bit, pids, ZX_ARRAY_LEN(pids));
    for (size_t i = 0; i < count; i++) {
        pid_t pid = pids[i];
        if (zx_proc_has_library_mapped(pid, ZX_LIB_NAME)) {
            continue;
        }
        bool hooked = false;
        if (zx_ptrace_inject(pid, lib_path, workdir, ZX_TRACE_SPAWN, &hooked)) {
            LOGI("injected %s into zygote pid %d (hooked=%d)", ZX_LIB_NAME, pid, hooked ? 1 : 0);
        }
    }
}

int zx_monitor_run(const char *workdir) {
    const char *dir = (workdir != NULL && workdir[0] != '\0') ? workdir : ZX_DEFAULT_WORKDIR;
    char sock_path[ZX_MAX_PATH];
    snprintf(sock_path, sizeof(sock_path), "%s/%s", dir, ZX_SOCK_MONITOR);

    int srv_fd = zx_ipc_create_server_socket(sock_path, 0, 0, 0600);
    if (srv_fd < 0) {
        PLOGE("failed to create monitor socket %s", sock_path);
        return 1;
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigprocmask(SIG_BLOCK, &mask, NULL);

    int sig_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    int tmr_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    int ep_fd = epoll_create1(EPOLL_CLOEXEC);

    if (sig_fd < 0 || tmr_fd < 0 || ep_fd < 0) {
        zx_close_fd(&srv_fd);
        zx_close_fd(&sig_fd);
        zx_close_fd(&tmr_fd);
        zx_close_fd(&ep_fd);
        unlink(sock_path);
        return 1;
    }

    struct itimerspec its;
    memset(&its, 0, sizeof(its));
    its.it_interval.tv_sec = 2;
    its.it_value.tv_sec = 1;
    timerfd_settime(tmr_fd, 0, &its, NULL);

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.fd = srv_fd;
    epoll_ctl(ep_fd, EPOLL_CTL_ADD, srv_fd, &ev);

    ev.data.fd = sig_fd;
    epoll_ctl(ep_fd, EPOLL_CTL_ADD, sig_fd, &ev);

    ev.data.fd = tmr_fd;
    epoll_ctl(ep_fd, EPOLL_CTL_ADD, tmr_fd, &ev);

    bool running = true;
    bool active = true;
    LOGI("zygotex-ctl monitor active on %s", sock_path);

    struct epoll_event events[8];
    while (running) {
        int n = epoll_wait(ep_fd, events, (int)ZX_ARRAY_LEN(events), -1);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        for (int i = 0; i < n; i++) {
            int fd = events[i].data.fd;
            if (fd == sig_fd) {
                struct signalfd_siginfo info;
                while (read(sig_fd, &info, sizeof(info)) == (ssize_t)sizeof(info)) {
                    running = false;
                }
            } else if (fd == tmr_fd) {
                uint64_t expirations = 0;
                if (read(tmr_fd, &expirations, sizeof(expirations)) == (ssize_t)sizeof(expirations) && active) {
                    inject_unhooked_zygotes(dir);
                }
            } else if (fd == srv_fd) {
                int cfd = accept4(srv_fd, NULL, NULL, SOCK_CLOEXEC);
                if (cfd >= 0) {
                    zx_peer_cred_t cred;
                    uint8_t cmd = 0;
                    if (zx_ipc_get_peer_cred(cfd, &cred) == ZX_OK && cred.uid == 0 &&
                        zx_ipc_read_u8(cfd, &cmd) == ZX_OK) {
                        if (cmd == ZX_CTL_CMD_START || cmd == ZX_CTL_CMD_REARM) {
                            active = true;
                            inject_unhooked_zygotes(dir);
                        } else if (cmd == ZX_CTL_CMD_STOP) {
                            active = false;
                        } else if (cmd == ZX_CTL_CMD_EXIT) {
                            running = false;
                        }
                        zx_ipc_write_u8(cfd, 1);
                    }
                    close(cfd);
                }
            }
        }
    }

    zx_close_fd(&ep_fd);
    zx_close_fd(&tmr_fd);
    zx_close_fd(&sig_fd);
    zx_close_fd(&srv_fd);
    unlink(sock_path);
    return 0;
}

zx_status_t zx_monitor_send_command(const char *workdir, uint8_t cmd) {
    const char *dir = (workdir != NULL && workdir[0] != '\0') ? workdir : ZX_DEFAULT_WORKDIR;
    char sock_path[ZX_MAX_PATH];
    snprintf(sock_path, sizeof(sock_path), "%s/%s", dir, ZX_SOCK_MONITOR);

    /* Reuse socket connection helper pattern for monitor.sock */
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return ZX_ERR_IO;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(addr.sun_path)) {
        close(fd);
        return ZX_ERR_INVALID_ARG;
    }
    strcpy(addr.sun_path, sock_path);

    if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return ZX_ERR_IO;
    }

    zx_status_t st = zx_ipc_write_u8(fd, cmd);
    if (st == ZX_OK) {
        uint8_t ack = 0;
        st = zx_ipc_read_u8(fd, &ack);
    }
    close(fd);
    return st;
}
