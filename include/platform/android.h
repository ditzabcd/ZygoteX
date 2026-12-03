#ifndef ZYGOTEX_PLATFORM_ANDROID_H
#define ZYGOTEX_PLATFORM_ANDROID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "core/common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Detected root backend on device */
typedef enum {
    ZX_ROOT_NONE     = 0,
    ZX_ROOT_TOO_OLD  = 1,
    ZX_ROOT_MULTIPLE = 2,
    ZX_ROOT_APATCH   = 3,
    ZX_ROOT_KERNELSU = 4,
    ZX_ROOT_MAGISK   = 5
} zx_root_backend_t;

/* Injection mode for remote process tracing */
typedef enum {
    ZX_TRACE_SPAWN         = 0,
    ZX_TRACE_STANDALONE    = 1,
    ZX_TRACE_SYSTEM_SERVER = 2
} zx_trace_mode_t;

/* Exit codes for zygotex-ctl trace subcommand */
typedef enum {
    ZX_TRACE_RC_HOOKED      = 0,
    ZX_TRACE_RC_FAILED      = 1,
    ZX_TRACE_RC_MAPPED_ONLY = 2
} zx_trace_exit_code_t;

/* Process & /proc inspection helpers */
zx_status_t zx_proc_get_exe(pid_t pid, char *buf, size_t cap);
zx_status_t zx_proc_get_comm(pid_t pid, char *buf, size_t cap);
pid_t zx_proc_get_ppid(pid_t pid);
pid_t zx_proc_get_tracer_pid(pid_t pid);
char zx_proc_get_state(pid_t pid);
bool zx_proc_has_zygote_cmdline(pid_t pid);
bool zx_proc_has_library_mapped(pid_t pid, const char *lib_substr);
size_t zx_proc_find_zygotes(bool is_64bit, pid_t *out_pids, size_t max_pids);

/* Root backend integration */
zx_root_backend_t zx_root_detect(void);
const char *zx_root_backend_name(zx_root_backend_t backend);
bool zx_root_uid_granted_root(zx_root_backend_t backend, uid_t uid);
bool zx_root_uid_should_umount(zx_root_backend_t backend, uid_t uid);
bool zx_root_uid_is_manager(zx_root_backend_t backend, uid_t uid);

/* Remote ptrace library injection */
bool zx_ptrace_inject(pid_t pid, const char *lib_path, const char *workdir,
                      zx_trace_mode_t mode, bool *out_hooked);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_PLATFORM_ANDROID_H */
