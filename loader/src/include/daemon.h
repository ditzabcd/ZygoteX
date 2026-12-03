#ifndef DAEMON_H
#define DAEMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "misc.h"

#define TMP_PATH "/data/adb/zygotex"
#define PATH_CP_NAME TMP_PATH "/" LP_SELECT("cp32.sock", "cp64.sock")

enum daemon_socket_action {
  ZygoteInjected         = 0,
  GetProcessFlags        = 1,
  GetInfo                = 2,
  ReadModules            = 3,
  RequestCompanionSocket = 4,
  GetModuleDir           = 5,
  ZygoteRestart          = 6,
  UpdateMountNamespace   = 7,
  RemoveModule           = 8
};

enum mount_namespace_state {
  Clean,
  Mounted
};

struct zygisk_modules {
  char **modules;
  size_t modules_count;
};

struct zygotex_info {
  uint32_t flags;
  pid_t pid;
  char **modules;
  size_t modules_count;
};

bool zygotexd_zygote_injected(void);

uint32_t zygotexd_get_process_flags(uid_t uid, const char *process);

bool zygotexd_get_info(struct zygotex_info *info);

void free_zygotex_info(struct zygotex_info *info);

bool zygotexd_read_modules(struct zygisk_modules *modules);

void free_modules(struct zygisk_modules *modules);

int zygotexd_connect_companion(size_t index);

int zygotexd_get_module_dir(size_t index);

void zygotexd_zygote_restart(void);

bool zygotexd_update_mns(enum mount_namespace_state mns_state, char *ns_path, size_t ns_path_size);

bool zygotexd_remove_module(size_t index);

#endif /* DAEMON_H */
