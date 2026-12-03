#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../utils.h"
#include "apatch.h"
#include "common.h"

void apatch_get_existence(struct root_impl_state *state) {
  if (access("/data/adb/ap/bin/apd", F_OK) != 0) {
    state->state = Inexistent;
    return;
  }

  const char *path_env = getenv("PATH");
  if (path_env == NULL) {
    LOGE("Failed to get PATH environment variable");
    state->state = Inexistent;
    return;
  }

  if (strstr(path_env, "/data/adb/ap/bin") == NULL) {
    LOGE("APatch's APD binary is not in PATH");
    state->state = Inexistent;
    return;
  }

  char apatch_version[64] = { 0 };
  const char *const argv[] = { "apd", "-V", NULL };

  if (!exec_command(apatch_version, sizeof(apatch_version), "/data/adb/apd", argv)) {
    LOGE("Failed to execute apd binary: %s", strerror(errno));
    state->state = Inexistent;
    return;
  }

  if (strncmp(apatch_version, "apd ", 4) != 0) {
    LOGE("Unexpected apd version output: %s", apatch_version);
    state->state = Abnormal;
    return;
  }

  int version = atoi(apatch_version + 4);

  if (version <= 0) state->state = Abnormal;
  else if (version >= MIN_APATCH_VERSION && version <= 999999) state->state = Supported;
  else if (version >= 1 && version <= MIN_APATCH_VERSION - 1) state->state = TooOld;
  else state->state = Abnormal;
}

struct package_config {
  char *process;
  uid_t uid;
  bool root_granted;
  bool umount_needed;
};

struct packages_config {
  struct package_config *configs;
  size_t size;
};

static void apatch_free_package_config(struct packages_config *restrict config) {
  for (size_t i = 0; i < config->size; i++) {
    free(config->configs[i].process);
  }
  free(config->configs);
  config->configs = NULL;
  config->size = 0;
}

static bool apatch_get_package_config(struct packages_config *restrict config) {
  config->configs = NULL;
  config->size = 0;

  FILE *fp = fopen("/data/adb/ap/package_config", "r");
  if (fp == NULL) {
    LOGE("Failed to open APatch's package_config: %s", strerror(errno));
    return false;
  }

  char line[1024];
  if (fgets(line, sizeof(line), fp) == NULL) {
    LOGE("Failed to read APatch's package_config header: %s", strerror(errno));
    fclose(fp);
    return false;
  }

  while (fgets(line, sizeof(line), fp) != NULL) {
    char *save_ptr = NULL;
    const char *process_str = strtok_r(line, ",", &save_ptr);
    if (process_str == NULL) continue;

    const char *exclude_str = strtok_r(NULL, ",", &save_ptr);
    if (exclude_str == NULL) continue;

    const char *allow_str = strtok_r(NULL, ",", &save_ptr);
    if (allow_str == NULL) continue;

    const char *uid_str = strtok_r(NULL, ",", &save_ptr);
    if (uid_str == NULL) continue;

    struct package_config *tmp_configs = realloc(
      config->configs,
      (config->size + 1) * sizeof(struct package_config)
    );
    if (tmp_configs == NULL) {
      LOGE("Failed to realloc APatch config struct: %s", strerror(errno));
      apatch_free_package_config(config);
      fclose(fp);
      return false;
    }
    config->configs = tmp_configs;

    char *proc_dup = strdup(process_str);
    if (proc_dup == NULL) {
      LOGE("Failed to strdup for process \"%s\": %s", process_str, strerror(errno));
      apatch_free_package_config(config);
      fclose(fp);
      return false;
    }

    config->configs[config->size].process = proc_dup;
    config->configs[config->size].uid = (uid_t)strtoul(uid_str, NULL, 10);
    config->configs[config->size].root_granted = (strcmp(allow_str, "1") == 0);
    config->configs[config->size].umount_needed = (strcmp(exclude_str, "1") == 0);
    config->size++;
  }

  fclose(fp);
  return true;
}

bool apatch_uid_granted_root(uid_t uid) {
  struct packages_config config;
  if (!apatch_get_package_config(&config)) return false;

  for (size_t i = 0; i < config.size; i++) {
    if (config.configs[i].uid != APP_ID(uid)) continue;

    bool root_granted = config.configs[i].root_granted;
    apatch_free_package_config(&config);
    return root_granted;
  }

  apatch_free_package_config(&config);
  return false;
}

bool apatch_uid_should_umount(uid_t uid, const char *const process) {
  struct packages_config config;
  if (!apatch_get_package_config(&config)) return false;

  for (size_t i = 0; i < config.size; i++) {
    if (config.configs[i].uid != APP_ID(uid)) continue;

    bool umount_needed = config.configs[i].umount_needed;
    apatch_free_package_config(&config);
    return umount_needed;
  }

  if (IS_ISOLATED_SERVICE(uid) && process != NULL) {
    size_t targeted_len = strlen(process);

    for (size_t i = 0; i < config.size; i++) {
      size_t cfg_len = strlen(config.configs[i].process);
      size_t min_len = targeted_len < cfg_len ? targeted_len : cfg_len;
      if (min_len == 0) continue;

      if (strncmp(config.configs[i].process, process, min_len) != 0) continue;

      bool umount_needed = config.configs[i].umount_needed;
      apatch_free_package_config(&config);
      return umount_needed;
    }
  }

  apatch_free_package_config(&config);
  return false;
}

bool apatch_uid_is_manager(uid_t uid) {
  uid_t manager_uid = uid_from_pkg("me.bmax.apatch");
  if (manager_uid == 0) {
    LOGE("Failed to retrieve uid for me.bmax.apatch");
    return false;
  }

  return manager_uid == APP_ID(uid);
}
