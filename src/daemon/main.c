#include "core/common.h"
#include "core/config.h"
#include "internal/daemon_internal.h"

#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

int main(int argc, char **argv) {
    bool is_64bit = (sizeof(void *) == 8);
    zx_log_init(is_64bit ? "ZygoteXd64" : "ZygoteXd32");

    const char *workdir = ZX_DEFAULT_WORKDIR;
    const char *modules_dir = ZX_MODULES_ROOT_DIR;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--workdir") == 0 && (i + 1) < argc) {
            workdir = argv[++i];
        } else if (strcmp(argv[i], "--modules-dir") == 0 && (i + 1) < argc) {
            modules_dir = argv[++i];
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("%s daemon %s (%d)\n", ZX_PROJECT_NAME, ZX_VER_NAME, ZX_VER_CODE);
            return 0;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    mkdir(workdir, 0755);

    zx_daemon_state_t state;
    if (zx_daemon_init(&state, workdir, modules_dir, is_64bit) != ZX_OK) {
        LOGE("failed to initialize daemon state");
        return 1;
    }

    zx_status_t rc = zx_daemon_run_event_loop(&state);
    zx_daemon_cleanup(&state);
    return (rc == ZX_OK) ? 0 : 1;
}
