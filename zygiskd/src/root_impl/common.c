#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../utils.h"
#include "apatch.h"
#include "common.h"
#include "kernelsu.h"
#include "magisk.h"

static struct root_impl impl;

void root_impls_setup(void) {
  struct root_impl_state state_ksu = { .state = Inexistent, .variant = 0 };
  ksu_get_existence(&state_ksu);

  struct root_impl_state state_apatch = { .state = Inexistent, .variant = 0 };
  apatch_get_existence(&state_apatch);

  struct root_impl_state state_magisk = { .state = Inexistent, .variant = 0 };
  magisk_get_existence(&state_magisk);

  int supported_count = (state_ksu.state == Supported ? 1 : 0) +
                        (state_apatch.state == Supported ? 1 : 0) +
                        (state_magisk.state == Supported ? 1 : 0);

  if (supported_count >= 2) {
    impl.impl = Multiple;
  } else if (state_ksu.state == Supported) {
    impl.impl = KernelSU;
    impl.variant = state_ksu.variant;
  } else if (state_apatch.state == Supported) {
    impl.impl = APatch;
  } else if (state_magisk.state == Supported) {
    impl.impl = Magisk;
    impl.variant = state_magisk.variant;
  } else {
    impl.impl = None;
  }

  switch (impl.impl) {
    case None:
      LOGI("No supported root implementation found.");
      break;
    case Multiple:
      LOGW("Multiple root implementations found.");
      break;
    case KernelSU:
      LOGI("KernelSU root implementation detected.");
      break;
    case APatch:
      LOGI("APatch root implementation detected.");
      break;
    case Magisk:
      LOGI("Magisk root implementation detected.");
      break;
  }
}

void get_impl(struct root_impl *uimpl) {
  if (uimpl != NULL) {
    *uimpl = impl;
  }
}

bool uid_granted_root(uid_t uid) {
  switch (impl.impl) {
    case KernelSU:
      return ksu_uid_granted_root(uid);
    case APatch:
      return apatch_uid_granted_root(uid);
    case Magisk:
      return magisk_uid_granted_root(uid);
    default:
      return false;
  }
}

bool uid_should_umount(uid_t uid, const char *const process) {
  switch (impl.impl) {
    case KernelSU:
      return ksu_uid_should_umount(uid);
    case APatch:
      return apatch_uid_should_umount(uid, process);
    case Magisk:
      return magisk_uid_should_umount(process);
    default:
      return false;
  }
}

uid_t uid_from_pkg(const char *restrict pkg) {
  if (pkg == NULL || *pkg == '\0') return 0;

  DIR *dir = opendir("/data/user");
  if (dir == NULL) {
    LOGE("Failed to opendir /data/user: %s", strerror(errno));
    return 0;
  }

  uid_t found_uid = 0;
  struct dirent *entry;
  struct stat st;
  memset(&st, 0, sizeof(st));

  while ((entry = readdir(dir)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    char stat_path[PATH_MAX];
    snprintf(stat_path, sizeof(stat_path), "/data/user_de/%s/%s", entry->d_name, pkg);

    if (stat(stat_path, &st) == 0) {
      found_uid = APP_ID(st.st_uid);
      break;
    }

    if (errno != ENOENT) {
      LOGE("Failed to stat manager path %s: %s", stat_path, strerror(errno));
    }
  }

  closedir(dir);
  return found_uid;
}

bool uid_is_manager(uid_t uid) {
  switch (impl.impl) {
    case KernelSU:
      return ksu_uid_is_manager(uid);
    case APatch:
      return apatch_uid_is_manager(uid);
    case Magisk:
      return magisk_uid_is_manager(uid);
    default:
      return false;
  }
}

void root_impl_cleanup(void) {
  if (impl.impl == KernelSU) {
    ksu_cleanup();
  }
}
