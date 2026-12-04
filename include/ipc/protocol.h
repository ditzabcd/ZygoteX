#ifndef ZYGOTEX_IPC_PROTOCOL_H
#define ZYGOTEX_IPC_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "core/common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Stream opcodes sent to zygotexd over Unix domain stream socket */
typedef enum {
    ZX_IPC_PING_HEARTBEAT          = 0,
    ZX_IPC_GET_PROCESS_FLAGS       = 1,
    ZX_IPC_CACHE_MOUNT_NAMESPACE   = 2,
    ZX_IPC_UPDATE_MOUNT_NAMESPACE  = 3,
    ZX_IPC_READ_MODULES            = 4,
    ZX_IPC_REQUEST_COMPANION       = 5,
    ZX_IPC_GET_MODULE_DIR          = 6,
    ZX_IPC_ZYGOTE_RESTART          = 7,
    ZX_IPC_SYSTEM_SERVER_STARTED   = 8,
    ZX_IPC_REFRESH_MODULES         = 9,
    ZX_IPC_GET_MODULE_REPORT       = 10,
    ZX_IPC_GET_PROVIDER_STATUS     = 11
} zx_ipc_action_t;

/* Datagram event codes sent from zygotexd to zygotex-ctl monitor */
typedef enum {
    ZX_MON_EVENT_ZYGOTE_INJECTED       = 4,
    ZX_MON_EVENT_DAEMON_INFO           = 5,
    ZX_MON_EVENT_DAEMON_ERROR          = 6,
    ZX_MON_EVENT_SYSTEM_SERVER_STARTED = 7
} zx_monitor_event_t;

/* Control commands sent to zygotex-ctl monitor */
typedef enum {
    ZX_CTL_CMD_START   = 1,
    ZX_CTL_CMD_STOP    = 2,
    ZX_CTL_CMD_EXIT    = 3,
    ZX_CTL_CMD_REARM   = 4
} zx_ctl_command_t;

/* Peer credential info verified via SO_PEERCRED */
typedef struct {
    pid_t pid;
    uid_t uid;
    gid_t gid;
} zx_peer_cred_t;

/* Low-level reliable stream I/O */
zx_status_t zx_ipc_read_full(int fd, void *buf, size_t len);
zx_status_t zx_ipc_write_full(int fd, const void *buf, size_t len);

zx_status_t zx_ipc_read_u8(int fd, uint8_t *out);
zx_status_t zx_ipc_write_u8(int fd, uint8_t val);

zx_status_t zx_ipc_read_u32(int fd, uint32_t *out);
zx_status_t zx_ipc_write_u32(int fd, uint32_t val);

zx_status_t zx_ipc_read_size(int fd, size_t *out);
zx_status_t zx_ipc_write_size(int fd, size_t val);

zx_status_t zx_ipc_read_string(int fd, char *buf, size_t buf_cap, size_t *out_len);
zx_status_t zx_ipc_write_string(int fd, const char *str);

/* SCM_RIGHTS file descriptor passing */
zx_status_t zx_ipc_send_fd(int sock_fd, int fd_to_send);
zx_status_t zx_ipc_recv_fd(int sock_fd, int *out_fd);

/* Socket setup & peer authentication */
int zx_ipc_connect_daemon(const char *workdir, bool is_64bit);
int zx_ipc_create_server_socket(const char *sock_path, uid_t owner_uid, gid_t owner_gid, mode_t mode);
zx_status_t zx_ipc_get_peer_cred(int sock_fd, zx_peer_cred_t *out_cred);
bool zx_ipc_is_peer_trusted(const zx_peer_cred_t *cred);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_IPC_PROTOCOL_H */
