#ifndef ZYGOTEX_CORE_COMMON_H
#define ZYGOTEX_CORE_COMMON_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Symbol visibility macros */
#define ZX_EXPORT __attribute__((visibility("default")))
#define ZX_HIDDEN __attribute__((visibility("hidden")))
#define ZX_UNUSED __attribute__((unused))
#define ZX_PRINTF(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))

/* Array length helper */
#define ZX_ARRAY_LEN(arr) (sizeof(arr) / sizeof((arr)[0]))

/* Unified status codes */
typedef enum {
    ZX_OK = 0,
    ZX_ERR_INVALID_ARG = -1,
    ZX_ERR_NO_MEMORY = -2,
    ZX_ERR_IO = -3,
    ZX_ERR_NOT_FOUND = -4,
    ZX_ERR_PERMISSION = -5,
    ZX_ERR_PROTOCOL = -6,
    ZX_ERR_UNSUPPORTED = -7,
    ZX_ERR_TIMEOUT = -8,
    ZX_ERR_STATE = -9
} zx_status_t;

/* Log severity levels */
typedef enum {
    ZX_LOG_DEBUG = 0,
    ZX_LOG_INFO  = 1,
    ZX_LOG_WARN  = 2,
    ZX_LOG_ERROR = 3
} zx_log_level_t;

void zx_log_init(const char *tag);
void zx_log_write(zx_log_level_t level, const char *fmt, ...) ZX_PRINTF(2, 3);

#ifdef ZX_DEBUG
#define LOGD(...) zx_log_write(ZX_LOG_DEBUG, __VA_ARGS__)
#else
#define LOGD(...) ((void)0)
#endif

#define LOGI(...) zx_log_write(ZX_LOG_INFO, __VA_ARGS__)
#define LOGW(...) zx_log_write(ZX_LOG_WARN, __VA_ARGS__)
#define LOGE(...) zx_log_write(ZX_LOG_ERROR, __VA_ARGS__)

#define PLOGE(...) do { \
    int _zx_saved_errno = errno; \
    char _zx_err_msg[768]; \
    snprintf(_zx_err_msg, sizeof(_zx_err_msg), __VA_ARGS__); \
    zx_log_write(ZX_LOG_ERROR, "%s: %s (%d)", _zx_err_msg, strerror(_zx_saved_errno), _zx_saved_errno); \
    errno = _zx_saved_errno; \
} while (0)

/* Safe file descriptor close helper */
static inline void zx_close_fd(int *fd) {
    if (fd != NULL && *fd >= 0) {
        int saved_errno = errno;
        close(*fd);
        *fd = -1;
        errno = saved_errno;
    }
}

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_CORE_COMMON_H */
