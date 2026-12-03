#ifndef MODULE_H
#define MODULE_H

#include <jni.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <csoloader.h>
#include "logging.h"

#define ZYGISK_API_VERSION 5

enum rezygisk_options {
  FORCE_DENYLIST_UNMOUNT = 0,
  DLCLOSE_MODULE_LIBRARY = 1
};

enum rezygiskd_flags {
  PROCESS_GRANTED_ROOT     = (1u << 0),
  PROCESS_ON_DENYLIST      = (1u << 1),
  PROCESS_IS_MANAGER       = (1u << 27),
  PROCESS_ROOT_IS_APATCH   = (1u << 28),
  PROCESS_ROOT_IS_KSU      = (1u << 29),
  PROCESS_ROOT_IS_MAGISK   = (1u << 30),
  PROCESS_IS_FIRST_STARTED = (1u << 31)
};

struct app_specialize_args_v1 {
  jint *uid;
  jint *gid;
  jintArray *gids;
  jint *runtime_flags;
  jobjectArray *rlimits;
  jint *mount_external;
  jstring *se_info;
  jstring *nice_name;
  jstring *instruction_set;
  jstring *app_data_dir;

  jboolean *is_child_zygote;
  jboolean *is_top_app;
  jobjectArray *pkg_data_info_list;
  jobjectArray *whitelisted_data_info_list;
  jboolean *mount_data_dirs;
  jboolean *mount_storage_dirs;
};

struct app_specialize_args_v4 {
  jint *uid;
  jint *gid;
  jintArray *gids;
  jint *runtime_flags;
  jobjectArray *rlimits;
  jint *mount_external;
  jstring *se_info;
  jstring *nice_name;
  jstring *instruction_set;
  jstring *app_data_dir;

  jintArray *fds_to_close;
  jintArray *fds_to_ignore;
  jboolean *is_child_zygote;
  jboolean *is_top_app;
  jobjectArray *pkg_data_info_list;
  jobjectArray *whitelisted_data_info_list;
  jboolean *mount_data_dirs;
  jboolean *mount_storage_dirs;
};

struct app_specialize_args_v5 {
  jint *uid;
  jint *gid;
  jintArray *gids;
  jint *runtime_flags;
  jobjectArray *rlimits;
  jint *mount_external;
  jstring *se_info;
  jstring *nice_name;
  jstring *instruction_set;
  jstring *app_data_dir;

  jintArray *fds_to_close;
  jintArray *fds_to_ignore;
  jboolean *is_child_zygote;
  jboolean *is_top_app;
  jobjectArray *pkg_data_info_list;
  jobjectArray *whitelisted_data_info_list;
  jboolean *mount_data_dirs;
  jboolean *mount_storage_dirs;
  jboolean *allow_listed_app_data_isol_enabled;
};

struct server_specialize_args_v1 {
  jint *uid;
  jint *gid;
  jintArray *gids;
  jint *runtime_flags;
  jlong *permitted_capabilities;
  jlong *effective_capabilities;
};

struct rezygisk_abi {
  long api_version;
  void *impl;
  void (*preAppSpecialize)(void *, void *);
  void (*postAppSpecialize)(void *, const void *);
  void (*preServerSpecialize)(void *, void *);
  void (*postServerSpecialize)(void *, const void *);
};

struct rezygisk_api {
  void *impl;
  bool (*registerModule)(struct rezygisk_api *, struct rezygisk_abi *);

  void (*hookJniNativeMethods)(JNIEnv *, const char *, JNINativeMethod *, int);
  union {
    void (*pltHookRegister)(const char *, const char *, void *, void **);
    void (*pltHookRegister_v4)(dev_t, ino_t, const char *, void *, void **);
  };
  void (*pltHookExclude)(const char *, const char *);
  bool (*pltHookCommit)(void);

  int (*connectCompanion)(void *);
  void (*setOption)(void *, enum rezygisk_options);
  int (*getModuleDir)(void *);
  uint32_t (*getFlags)(void *);
  bool (*exemptFd)(int);
};

struct zygisk_module {
  size_t id;
  struct csoloader lib;
  struct rezygisk_abi abi;
  struct rezygisk_api api;
  bool unload;
};

static inline void zx_fill_args_v1(struct app_specialize_args_v1 *dst, const struct app_specialize_args_v5 *src) {
  dst->uid = src->uid;
  dst->gid = src->gid;
  dst->gids = src->gids;
  dst->runtime_flags = src->runtime_flags;
  dst->rlimits = src->rlimits;
  dst->mount_external = src->mount_external;
  dst->se_info = src->se_info;
  dst->nice_name = src->nice_name;
  dst->instruction_set = src->instruction_set;
  dst->app_data_dir = src->app_data_dir;
  dst->is_child_zygote = src->is_child_zygote;
  dst->is_top_app = src->is_top_app;
  dst->pkg_data_info_list = src->pkg_data_info_list;
  dst->whitelisted_data_info_list = src->whitelisted_data_info_list;
  dst->mount_data_dirs = src->mount_data_dirs;
  dst->mount_storage_dirs = src->mount_storage_dirs;
}

static inline void zx_fill_args_v4(struct app_specialize_args_v4 *dst, const struct app_specialize_args_v5 *src) {
  dst->uid = src->uid;
  dst->gid = src->gid;
  dst->gids = src->gids;
  dst->runtime_flags = src->runtime_flags;
  dst->rlimits = src->rlimits;
  dst->mount_external = src->mount_external;
  dst->se_info = src->se_info;
  dst->nice_name = src->nice_name;
  dst->instruction_set = src->instruction_set;
  dst->app_data_dir = src->app_data_dir;
  dst->fds_to_close = src->fds_to_close;
  dst->fds_to_ignore = src->fds_to_ignore;
  dst->is_child_zygote = src->is_child_zygote;
  dst->is_top_app = src->is_top_app;
  dst->pkg_data_info_list = src->pkg_data_info_list;
  dst->whitelisted_data_info_list = src->whitelisted_data_info_list;
  dst->mount_data_dirs = src->mount_data_dirs;
  dst->mount_storage_dirs = src->mount_storage_dirs;
}

static inline void zx_module_call_pre_app_specialize(struct zygisk_module *m, struct app_specialize_args_v5 *args) {
  if (m->abi.preAppSpecialize == NULL) return;

  switch (m->abi.api_version) {
    case 1:
    case 2: {
      struct app_specialize_args_v1 v1;
      zx_fill_args_v1(&v1, args);
      m->abi.preAppSpecialize(m->abi.impl, &v1);
      break;
    }
    case 3:
    case 4: {
      struct app_specialize_args_v4 v4;
      zx_fill_args_v4(&v4, args);
      m->abi.preAppSpecialize(m->abi.impl, &v4);
      break;
    }
    case 5: {
      m->abi.preAppSpecialize(m->abi.impl, args);
      break;
    }
    default: {
      LOGW("Unsupported module API version %ld for preAppSpecialize", m->abi.api_version);
      break;
    }
  }
}

static inline void zx_module_call_post_app_specialize(struct zygisk_module *m, const struct app_specialize_args_v5 *args) {
  if (m->abi.postAppSpecialize == NULL) return;

  switch (m->abi.api_version) {
    case 1:
    case 2: {
      struct app_specialize_args_v1 v1;
      zx_fill_args_v1(&v1, args);
      m->abi.postAppSpecialize(m->abi.impl, &v1);
      break;
    }
    case 3:
    case 4: {
      struct app_specialize_args_v4 v4;
      zx_fill_args_v4(&v4, args);
      m->abi.postAppSpecialize(m->abi.impl, &v4);
      break;
    }
    case 5: {
      m->abi.postAppSpecialize(m->abi.impl, args);
      break;
    }
    default: {
      LOGW("Unsupported module API version %ld for postAppSpecialize", m->abi.api_version);
      break;
    }
  }
}

static inline void zx_module_call_pre_server_specialize(struct zygisk_module *m, struct server_specialize_args_v1 *args) {
  if (m->abi.preServerSpecialize != NULL) {
    m->abi.preServerSpecialize(m->abi.impl, args);
  }
}

static inline void zx_module_call_post_server_specialize(struct zygisk_module *m, const struct server_specialize_args_v1 *args) {
  if (m->abi.postServerSpecialize != NULL) {
    m->abi.postServerSpecialize(m->abi.impl, args);
  }
}

#endif /* MODULE_H */
