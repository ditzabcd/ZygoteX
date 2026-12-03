#include "core/common.h"
#include "core/config.h"
#include "internal/platform_internal.h"
#include "ipc/protocol.h"
#include "platform/android.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void print_usage(void) {
    printf("Usage: zygotex-ctl <command> [options]\n"
           "Commands:\n"
           "  trace <pid> [--lib <path>] [--workdir <dir>] [--mode <spawn|standalone|system_server>]\n"
           "  monitor [--workdir <dir>]\n"
           "  cmd <start|stop|exit|rearm> [--workdir <dir>]\n"
           "  status [--workdir <dir>]\n"
           "  version\n");
}

static int cmd_trace(int argc, char **argv) {
    if (argc < 3) {
        print_usage();
        return ZX_TRACE_RC_FAILED;
    }

    pid_t pid = (pid_t)strtol(argv[2], NULL, 10);
    bool is_64bit = (sizeof(void *) == 8);
    const char *workdir = ZX_DEFAULT_WORKDIR;
    const char *lib_override = NULL;
    zx_trace_mode_t mode = ZX_TRACE_STANDALONE;

    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--workdir") == 0 && (i + 1) < argc) {
            workdir = argv[++i];
        } else if (strcmp(argv[i], "--lib") == 0 && (i + 1) < argc) {
            lib_override = argv[++i];
        } else if (strcmp(argv[i], "--mode") == 0 && (i + 1) < argc) {
            const char *m = argv[++i];
            if (strcmp(m, "spawn") == 0) {
                mode = ZX_TRACE_SPAWN;
            } else if (strcmp(m, "system_server") == 0) {
                mode = ZX_TRACE_SYSTEM_SERVER;
            } else {
                mode = ZX_TRACE_STANDALONE;
            }
        }
    }

    char lib_path[ZX_MAX_PATH];
    if (lib_override != NULL) {
        snprintf(lib_path, sizeof(lib_path), "%s", lib_override);
    } else {
        snprintf(lib_path, sizeof(lib_path), "%s/%s/%s",
                 workdir, is_64bit ? "lib64" : "lib", ZX_LIB_NAME);
    }

    bool hooked = false;
    if (!zx_ptrace_inject(pid, lib_path, workdir, mode, &hooked)) {
        return ZX_TRACE_RC_FAILED;
    }
    return hooked ? ZX_TRACE_RC_HOOKED : ZX_TRACE_RC_MAPPED_ONLY;
}

static int cmd_status(const char *workdir) {
    bool is_64bit = (sizeof(void *) == 8);
    zx_root_backend_t root = zx_root_detect();
    int sock = zx_ipc_connect_daemon(workdir, is_64bit);
    bool daemon_alive = false;
    if (sock >= 0) {
        if (zx_ipc_write_u8(sock, ZX_IPC_PING_HEARTBEAT) == ZX_OK) {
            daemon_alive = true;
        }
        close(sock);
    }

    pid_t zygotes[8];
    size_t zcount = zx_proc_find_zygotes(is_64bit, zygotes, ZX_ARRAY_LEN(zygotes));

    printf("Project : %s %s (%d)\n", ZX_PROJECT_NAME, ZX_VER_NAME, ZX_VER_CODE);
    printf("Arch    : %s\n", is_64bit ? "64-bit" : "32-bit");
    printf("Root    : %s\n", zx_root_backend_name(root));
    printf("Daemon  : %s\n", daemon_alive ? "running" : "stopped");
    printf("Zygotes : %zu active process(es)\n", zcount);
    return daemon_alive ? 0 : 1;
}

int main(int argc, char **argv) {
    zx_log_init("ZygoteX-Ctl");

    if (argc < 2) {
        print_usage();
        return 1;
    }

    const char *sub = argv[1];
    const char *workdir = ZX_DEFAULT_WORKDIR;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--workdir") == 0 && (i + 1) < argc) {
            workdir = argv[++i];
        }
    }

    if (strcmp(sub, "version") == 0) {
        printf("%s ctl %s (%d)\n", ZX_PROJECT_NAME, ZX_VER_NAME, ZX_VER_CODE);
        return 0;
    }
    if (strcmp(sub, "trace") == 0) {
        return cmd_trace(argc, argv);
    }
    if (strcmp(sub, "monitor") == 0) {
        return zx_monitor_run(workdir);
    }
    if (strcmp(sub, "cmd") == 0 && argc >= 3) {
        uint8_t op = ZX_CTL_CMD_START;
        if (strcmp(argv[2], "stop") == 0) op = ZX_CTL_CMD_STOP;
        else if (strcmp(argv[2], "exit") == 0) op = ZX_CTL_CMD_EXIT;
        else if (strcmp(argv[2], "rearm") == 0) op = ZX_CTL_CMD_REARM;
        return (zx_monitor_send_command(workdir, op) == ZX_OK) ? 0 : 1;
    }
    if (strcmp(sub, "status") == 0) {
        return cmd_status(workdir);
    }

    print_usage();
    return 1;
}
