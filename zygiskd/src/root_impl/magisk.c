#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../utils.h"
#include "common.h"
#include "magisk.h"

#define SBIN_MAGISK LP_SELECT("/sbin/magisk32", "/sbin/magisk64")
#define BITLESS_SBIN_MAGISK "/sbin/magisk"
#define DEBUG_RAMDISK_MAGISK LP_SELECT("/debug_ramdisk/magisk32", "/debug_ramdisk/magisk64")
#define BITLESS_DEBUG_RAMDISK_MAGISK "/debug_ramdisk/magisk"

static char path_to_magisk[sizeof(DEBUG_RAMDISK_MAGISK)] = { 0 };

void magisk_get_existence(struct root_impl_state *state) {
  const char *magisk_files[] = {
    SBIN_MAGISK,
    BITLESS_SBIN_MAGISK,
    DEBUG_RAMDISK_MAGISK,
    BITLESS_DEBUG_RAMDISK_MAGISK
  };

  for (size_t i = 0; i < sizeof(magisk_files) / sizeof(magisk_files[0]); i++) {
    if (access(magisk_files[i], F_OK) != 0) continue;
    snprintf(path_to_magisk, sizeof(path_to_magisk), "%s", magisk_files[i]);
    break;
  }

  if (path_to_magisk[0] == '\0') {
    state->state = Inexistent;
    return;
  }

  const char *const argv[] = { "magisk", "-V", NULL };
  char magisk_version[32] = { 0 };

  if (!exec_command(magisk_version, sizeof(magisk_version), path_to_magisk, argv)) {
    LOGE("Failed to execute magisk binary: %s", strerror(errno));
    state->state = Abnormal;
    return;
  }

  if (atoi(magisk_version) >= MIN_MAGISK_VERSION) {
    state->state = Supported;
  } else {
    state->state = TooOld;
  }
}

bool magisk_uid_granted_root(uid_t uid) {
  char sqlite_cmd[128];
  snprintf(sqlite_cmd, sizeof(sqlite_cmd),
           "SELECT 1 FROM policies WHERE uid=%u AND policy=2 LIMIT 1", (unsigned int)uid);

  const char *const argv[] = { "magisk", "--sqlite", sqlite_cmd, NULL };
  char result[32] = { 0 };

  if (!exec_command(result, sizeof(result), path_to_magisk, argv)) {
    LOGE("Failed to execute magisk binary: %s", strerror(errno));
    return false;
  }

  return result[0] != '\0';
}

bool magisk_uid_should_umount(const char *const process) {
  if (process == NULL || *process == '\0') return false;

  char escaped[PROCESS_NAME_MAX_LEN * 2] = { 0 };
  size_t out_idx = 0;
  for (size_t i = 0; process[i] != '\0' && out_idx + 2 < sizeof(escaped); i++) {
    if (process[i] == '"') {
      escaped[out_idx++] = '"';
    }
    escaped[out_idx++] = process[i];
  }
  escaped[out_idx] = '\0';

  char sqlite_cmd[128 + sizeof(escaped)];
  snprintf(sqlite_cmd, sizeof(sqlite_cmd),
           "SELECT 1 FROM denylist WHERE \"%s\" LIKE process || '%%' LIMIT 1", escaped);

  const char *const argv[] = { "magisk", "--sqlite", sqlite_cmd, NULL };
  char result[32] = { 0 };

  if (!exec_command(result, sizeof(result), path_to_magisk, argv)) {
    LOGE("Failed to execute magisk binary: %s", strerror(errno));
    return false;
  }

  return result[0] != '\0';
}

bool magisk_uid_is_manager(uid_t uid) {
  const char *const argv[] = {
    "magisk", "--sqlite",
    "SELECT value FROM strings WHERE key=\"requester\" LIMIT 1",
    NULL
  };

  char output[128] = { 0 };
  if (!exec_command(output, sizeof(output), path_to_magisk, argv)) {
    LOGE("Failed to execute magisk binary: %s", strerror(errno));
    return false;
  }

  size_t out_len = strlen(output);
  while (out_len > 0 && (output[out_len - 1] == '\n' || output[out_len - 1] == '\r')) {
    output[--out_len] = '\0';
  }

  char pkg[NAME_MAX + 1] = "com.topjohnwu.magisk";
  if (strncmp(output, "value=", 6) == 0 && output[6] != '\0') {
    snprintf(pkg, sizeof(pkg), "%s", output + 6);
  }

  uid_t manager_uid = uid_from_pkg(pkg);
  if (manager_uid == 0) {
    LOGE("Failed to retrieve uid for %s", pkg);
    return false;
  }

  return manager_uid == APP_ID(uid);
}
