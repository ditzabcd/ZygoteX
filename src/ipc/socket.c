#include "ipc/protocol.h"
#include "core/config.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

zx_status_t zx_ipc_read_full(int fd, void *buf, size_t len) {
    if (fd < 0 || (buf == NULL && len > 0)) {
        return ZX_ERR_INVALID_ARG;
    }
    uint8_t *ptr = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = read(fd, ptr + done, len - done);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ZX_ERR_IO;
        }
        if (n == 0) {
            return ZX_ERR_IO;
        }
        done += (size_t)n;
    }
    return ZX_OK;
}

zx_status_t zx_ipc_write_full(int fd, const void *buf, size_t len) {
    if (fd < 0 || (buf == NULL && len > 0)) {
        return ZX_ERR_INVALID_ARG;
    }
    const uint8_t *ptr = (const uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, ptr + done, len - done);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ZX_ERR_IO;
        }
        if (n == 0) {
            return ZX_ERR_IO;
        }
        done += (size_t)n;
    }
    return ZX_OK;
}

zx_status_t zx_ipc_read_u8(int fd, uint8_t *out) {
    if (out == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    return zx_ipc_read_full(fd, out, sizeof(*out));
}

zx_status_t zx_ipc_write_u8(int fd, uint8_t val) {
    return zx_ipc_write_full(fd, &val, sizeof(val));
}

zx_status_t zx_ipc_read_u32(int fd, uint32_t *out) {
    if (out == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    return zx_ipc_read_full(fd, out, sizeof(*out));
}

zx_status_t zx_ipc_write_u32(int fd, uint32_t val) {
    return zx_ipc_write_full(fd, &val, sizeof(val));
}

zx_status_t zx_ipc_read_size(int fd, size_t *out) {
    if (out == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    return zx_ipc_read_full(fd, out, sizeof(*out));
}

zx_status_t zx_ipc_write_size(int fd, size_t val) {
    return zx_ipc_write_full(fd, &val, sizeof(val));
}

zx_status_t zx_ipc_read_string(int fd, char *buf, size_t buf_cap, size_t *out_len) {
    if (buf == NULL || buf_cap == 0) {
        return ZX_ERR_INVALID_ARG;
    }
    size_t len = 0;
    zx_status_t st = zx_ipc_read_size(fd, &len);
    if (st != ZX_OK) {
        return st;
    }
    if (len >= buf_cap || len > ZX_IPC_MAX_STRING) {
        return ZX_ERR_PROTOCOL;
    }
    st = zx_ipc_read_full(fd, buf, len);
    if (st != ZX_OK) {
        return st;
    }
    buf[len] = '\0';
    if (out_len != NULL) {
        *out_len = len;
    }
    return ZX_OK;
}

zx_status_t zx_ipc_write_string(int fd, const char *str) {
    if (str == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    size_t len = strlen(str);
    if (len > ZX_IPC_MAX_STRING) {
        return ZX_ERR_INVALID_ARG;
    }
    zx_status_t st = zx_ipc_write_size(fd, len);
    if (st != ZX_OK) {
        return st;
    }
    return zx_ipc_write_full(fd, str, len);
}

zx_status_t zx_ipc_send_fd(int sock_fd, int fd_to_send) {
    if (sock_fd < 0 || fd_to_send < 0) {
        return ZX_ERR_INVALID_ARG;
    }

    char dummy = 0;
    struct iovec iov = {
        .iov_base = &dummy,
        .iov_len = sizeof(dummy)
    };

    union {
        char buf[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } cmsg_u;
    memset(&cmsg_u, 0, sizeof(cmsg_u));

    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cmsg_u.buf;
    msg.msg_controllen = sizeof(cmsg_u.buf);

    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cmsg), &fd_to_send, sizeof(int));

    for (;;) {
        ssize_t n = sendmsg(sock_fd, &msg, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ZX_ERR_IO;
        }
        return (n == 1) ? ZX_OK : ZX_ERR_IO;
    }
}

zx_status_t zx_ipc_recv_fd(int sock_fd, int *out_fd) {
    if (sock_fd < 0 || out_fd == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    *out_fd = -1;

    char dummy = 0;
    struct iovec iov = {
        .iov_base = &dummy,
        .iov_len = sizeof(dummy)
    };

    union {
        char buf[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } cmsg_u;
    memset(&cmsg_u, 0, sizeof(cmsg_u));

    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cmsg_u.buf;
    msg.msg_controllen = sizeof(cmsg_u.buf);

    int flags = 0;
#ifdef MSG_CMSG_CLOEXEC
    flags |= MSG_CMSG_CLOEXEC;
#endif

    for (;;) {
        ssize_t n = recvmsg(sock_fd, &msg, flags);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ZX_ERR_IO;
        }
        if (n == 0) {
            return ZX_ERR_IO;
        }
        break;
    }

    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    if (cmsg == NULL || cmsg->cmsg_level != SOL_SOCKET ||
        cmsg->cmsg_type != SCM_RIGHTS || cmsg->cmsg_len != CMSG_LEN(sizeof(int))) {
        return ZX_ERR_PROTOCOL;
    }

    int received_fd = -1;
    memcpy(&received_fd, CMSG_DATA(cmsg), sizeof(int));
    if (received_fd < 0) {
        return ZX_ERR_PROTOCOL;
    }

#ifndef MSG_CMSG_CLOEXEC
    fcntl(received_fd, F_SETFD, FD_CLOEXEC);
#endif

    *out_fd = received_fd;
    return ZX_OK;
}

int zx_ipc_connect_daemon(const char *workdir, bool is_64bit) {
    if (workdir == NULL || workdir[0] == '\0') {
        return -1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    int written = snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s",
                           workdir, is_64bit ? ZX_SOCK_DAEMON_64 : ZX_SOCK_DAEMON_32);
    if (written < 0 || (size_t)written >= sizeof(addr.sun_path)) {
        return -1;
    }

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }

    if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int zx_ipc_create_server_socket(const char *sock_path, uid_t owner_uid,
                                gid_t owner_gid, mode_t mode) {
    if (sock_path == NULL || sock_path[0] == '\0') {
        return -1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(addr.sun_path)) {
        return -1;
    }
    strcpy(addr.sun_path, sock_path);

    unlink(sock_path);

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }

    if (bind(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }

    if (listen(fd, 16) != 0) {
        close(fd);
        unlink(sock_path);
        return -1;
    }

    if (chown(sock_path, owner_uid, owner_gid) != 0) {
        /* Non-fatal in unprivileged test environments */
        LOGD("chown on %s skipped: %s", sock_path, strerror(errno));
    }
    chmod(sock_path, mode);

    return fd;
}

zx_status_t zx_ipc_get_peer_cred(int sock_fd, zx_peer_cred_t *out_cred) {
    if (sock_fd < 0 || out_cred == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    struct ucred cred;
    socklen_t len = sizeof(cred);
    if (getsockopt(sock_fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 || len != sizeof(cred)) {
        return ZX_ERR_IO;
    }
    out_cred->pid = cred.pid;
    out_cred->uid = cred.uid;
    out_cred->gid = cred.gid;
    return ZX_OK;
}

bool zx_ipc_is_peer_trusted(const zx_peer_cred_t *cred) {
    if (cred == NULL) {
        return false;
    }
    /* Only root (UID 0: zygote / ctl) and system (UID 1000: system_server) are permitted */
    return (cred->uid == 0u || cred->uid == 1000u);
}
