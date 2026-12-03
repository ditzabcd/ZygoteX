#ifndef ZYGOTEX_INTERNAL_PLATFORM_H
#define ZYGOTEX_INTERNAL_PLATFORM_H

#include <stdbool.h>
#include <sys/types.h>

#include "core/common.h"

#ifdef __cplusplus
extern "C" {
#endif

int zx_monitor_run(const char *workdir);
zx_status_t zx_monitor_send_command(const char *workdir, uint8_t cmd);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_INTERNAL_PLATFORM_H */
