#ifndef REMOTE_CSOLOADER_H
#define REMOTE_CSOLOADER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "utils.h"

struct remote_load_result {
  uintptr_t map_base;
  size_t map_size;
  uintptr_t entry_addr;
};

bool remote_csoloader_inject(pid_t pid, zx_regs_t *regs, const char *lib_path,
                             const char *entry_symbol, struct remote_load_result *result);

#endif /* REMOTE_CSOLOADER_H */
