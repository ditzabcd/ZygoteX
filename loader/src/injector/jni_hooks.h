#ifndef JNI_HOOKS_H
#define JNI_HOOKS_H

#include <jni.h>
#include <string.h>
#include "hook.h"

static void *orig_nativeForkAndSpecialize = NULL;
static void *orig_nativeSpecializeAppProcess = NULL;
static void *orig_nativeForkSystemServer = NULL;

/* Android 10-14 standard signature */
static jint hook_nativeForkAndSpecialize_r(
  JNIEnv *env, jclass clazz, jint uid, jint gid, jintArray gids, jint runtime_flags,
  jobjectArray rlimits, jint mount_external, jstring se_info, jstring nice_name,
  jintArray fds_to_close, jintArray fds_to_ignore, jboolean is_child_zygote,
  jstring instruction_set, jstring app_data_dir, jboolean is_top_app,
  jobjectArray pkg_data_info_list, jobjectArray whitelisted_data_info_list,
  jboolean mount_data_dirs, jboolean mount_storage_dirs
) {
  struct app_specialize_args_v5 args = {
    .uid = &uid,
    .gid = &gid,
    .gids = &gids,
    .runtime_flags = &runtime_flags,
    .rlimits = &rlimits,
    .mount_external = &mount_external,
    .se_info = &se_info,
    .nice_name = &nice_name,
    .instruction_set = &instruction_set,
    .app_data_dir = &app_data_dir,
    .fds_to_close = &fds_to_close,
    .fds_to_ignore = &fds_to_ignore,
    .is_child_zygote = &is_child_zygote,
    .is_top_app = &is_top_app,
    .pkg_data_info_list = &pkg_data_info_list,
    .whitelisted_data_info_list = &whitelisted_data_info_list,
    .mount_data_dirs = &mount_data_dirs,
    .mount_storage_dirs = &mount_storage_dirs,
    .allow_listed_app_data_isol_enabled = NULL
  };

  zx_pre_app_specialize(env, clazz, &args);

  typedef jint (*fn_t)(
    JNIEnv *, jclass, jint, jint, jintArray, jint, jobjectArray, jint,
    jstring, jstring, jintArray, jintArray, jboolean, jstring, jstring,
    jboolean, jobjectArray, jobjectArray, jboolean, jboolean
  );
  jint pid = ((fn_t)orig_nativeForkAndSpecialize)(
    env, clazz, uid, gid, gids, runtime_flags, rlimits, mount_external,
    se_info, nice_name, fds_to_close, fds_to_ignore, is_child_zygote,
    instruction_set, app_data_dir, is_top_app, pkg_data_info_list,
    whitelisted_data_info_list, mount_data_dirs, mount_storage_dirs
  );

  if (pid == 0) {
    zx_post_app_specialize(env, clazz, &args);
  }
  return pid;
}

/* Android 15-17+ signature with allow_listed_app_data_isol_enabled */
static jint hook_nativeForkAndSpecialize_v(
  JNIEnv *env, jclass clazz, jint uid, jint gid, jintArray gids, jint runtime_flags,
  jobjectArray rlimits, jint mount_external, jstring se_info, jstring nice_name,
  jintArray fds_to_close, jintArray fds_to_ignore, jboolean is_child_zygote,
  jstring instruction_set, jstring app_data_dir, jboolean is_top_app,
  jobjectArray pkg_data_info_list, jobjectArray whitelisted_data_info_list,
  jboolean mount_data_dirs, jboolean mount_storage_dirs,
  jboolean allow_listed_app_data_isol_enabled
) {
  struct app_specialize_args_v5 args = {
    .uid = &uid,
    .gid = &gid,
    .gids = &gids,
    .runtime_flags = &runtime_flags,
    .rlimits = &rlimits,
    .mount_external = &mount_external,
    .se_info = &se_info,
    .nice_name = &nice_name,
    .instruction_set = &instruction_set,
    .app_data_dir = &app_data_dir,
    .fds_to_close = &fds_to_close,
    .fds_to_ignore = &fds_to_ignore,
    .is_child_zygote = &is_child_zygote,
    .is_top_app = &is_top_app,
    .pkg_data_info_list = &pkg_data_info_list,
    .whitelisted_data_info_list = &whitelisted_data_info_list,
    .mount_data_dirs = &mount_data_dirs,
    .mount_storage_dirs = &mount_storage_dirs,
    .allow_listed_app_data_isol_enabled = &allow_listed_app_data_isol_enabled
  };

  zx_pre_app_specialize(env, clazz, &args);

  typedef jint (*fn_t)(
    JNIEnv *, jclass, jint, jint, jintArray, jint, jobjectArray, jint,
    jstring, jstring, jintArray, jintArray, jboolean, jstring, jstring,
    jboolean, jobjectArray, jobjectArray, jboolean, jboolean, jboolean
  );
  jint pid = ((fn_t)orig_nativeForkAndSpecialize)(
    env, clazz, uid, gid, gids, runtime_flags, rlimits, mount_external,
    se_info, nice_name, fds_to_close, fds_to_ignore, is_child_zygote,
    instruction_set, app_data_dir, is_top_app, pkg_data_info_list,
    whitelisted_data_info_list, mount_data_dirs, mount_storage_dirs,
    allow_listed_app_data_isol_enabled
  );

  if (pid == 0) {
    zx_post_app_specialize(env, clazz, &args);
  }
  return pid;
}

static void hook_nativeSpecializeAppProcess_r(
  JNIEnv *env, jclass clazz, jint uid, jint gid, jintArray gids, jint runtime_flags,
  jobjectArray rlimits, jint mount_external, jstring se_info, jstring nice_name,
  jboolean is_child_zygote, jstring instruction_set, jstring app_data_dir,
  jboolean is_top_app, jobjectArray pkg_data_info_list,
  jobjectArray whitelisted_data_info_list, jboolean mount_data_dirs,
  jboolean mount_storage_dirs
) {
  struct app_specialize_args_v5 args = {
    .uid = &uid,
    .gid = &gid,
    .gids = &gids,
    .runtime_flags = &runtime_flags,
    .rlimits = &rlimits,
    .mount_external = &mount_external,
    .se_info = &se_info,
    .nice_name = &nice_name,
    .instruction_set = &instruction_set,
    .app_data_dir = &app_data_dir,
    .fds_to_close = NULL,
    .fds_to_ignore = NULL,
    .is_child_zygote = &is_child_zygote,
    .is_top_app = &is_top_app,
    .pkg_data_info_list = &pkg_data_info_list,
    .whitelisted_data_info_list = &whitelisted_data_info_list,
    .mount_data_dirs = &mount_data_dirs,
    .mount_storage_dirs = &mount_storage_dirs,
    .allow_listed_app_data_isol_enabled = NULL
  };

  zx_pre_app_specialize(env, clazz, &args);

  typedef void (*fn_t)(
    JNIEnv *, jclass, jint, jint, jintArray, jint, jobjectArray, jint,
    jstring, jstring, jboolean, jstring, jstring, jboolean,
    jobjectArray, jobjectArray, jboolean, jboolean
  );
  ((fn_t)orig_nativeSpecializeAppProcess)(
    env, clazz, uid, gid, gids, runtime_flags, rlimits, mount_external,
    se_info, nice_name, is_child_zygote, instruction_set, app_data_dir,
    is_top_app, pkg_data_info_list, whitelisted_data_info_list,
    mount_data_dirs, mount_storage_dirs
  );

  zx_post_app_specialize(env, clazz, &args);
}

static void hook_nativeSpecializeAppProcess_v(
  JNIEnv *env, jclass clazz, jint uid, jint gid, jintArray gids, jint runtime_flags,
  jobjectArray rlimits, jint mount_external, jstring se_info, jstring nice_name,
  jboolean is_child_zygote, jstring instruction_set, jstring app_data_dir,
  jboolean is_top_app, jobjectArray pkg_data_info_list,
  jobjectArray whitelisted_data_info_list, jboolean mount_data_dirs,
  jboolean mount_storage_dirs, jboolean allow_listed_app_data_isol_enabled
) {
  struct app_specialize_args_v5 args = {
    .uid = &uid,
    .gid = &gid,
    .gids = &gids,
    .runtime_flags = &runtime_flags,
    .rlimits = &rlimits,
    .mount_external = &mount_external,
    .se_info = &se_info,
    .nice_name = &nice_name,
    .instruction_set = &instruction_set,
    .app_data_dir = &app_data_dir,
    .fds_to_close = NULL,
    .fds_to_ignore = NULL,
    .is_child_zygote = &is_child_zygote,
    .is_top_app = &is_top_app,
    .pkg_data_info_list = &pkg_data_info_list,
    .whitelisted_data_info_list = &whitelisted_data_info_list,
    .mount_data_dirs = &mount_data_dirs,
    .mount_storage_dirs = &mount_storage_dirs,
    .allow_listed_app_data_isol_enabled = &allow_listed_app_data_isol_enabled
  };

  zx_pre_app_specialize(env, clazz, &args);

  typedef void (*fn_t)(
    JNIEnv *, jclass, jint, jint, jintArray, jint, jobjectArray, jint,
    jstring, jstring, jboolean, jstring, jstring, jboolean,
    jobjectArray, jobjectArray, jboolean, jboolean, jboolean
  );
  ((fn_t)orig_nativeSpecializeAppProcess)(
    env, clazz, uid, gid, gids, runtime_flags, rlimits, mount_external,
    se_info, nice_name, is_child_zygote, instruction_set, app_data_dir,
    is_top_app, pkg_data_info_list, whitelisted_data_info_list,
    mount_data_dirs, mount_storage_dirs, allow_listed_app_data_isol_enabled
  );

  zx_post_app_specialize(env, clazz, &args);
}

static jint hook_nativeForkSystemServer(
  JNIEnv *env, jclass clazz, jint uid, jint gid, jintArray gids,
  jint runtime_flags, jobjectArray rlimits,
  jlong permitted_capabilities, jlong effective_capabilities
) {
  struct server_specialize_args_v1 args = {
    .uid = &uid,
    .gid = &gid,
    .gids = &gids,
    .runtime_flags = &runtime_flags,
    .permitted_capabilities = &permitted_capabilities,
    .effective_capabilities = &effective_capabilities
  };

  zx_pre_server_specialize(env, clazz, &args);

  typedef jint (*fn_t)(JNIEnv *, jclass, jint, jint, jintArray, jint, jobjectArray, jlong, jlong);
  jint pid = ((fn_t)orig_nativeForkSystemServer)(
    env, clazz, uid, gid, gids, runtime_flags, rlimits,
    permitted_capabilities, effective_capabilities
  );

  if (pid == 0) {
    zx_post_server_specialize(env, clazz, &args);
  }
  return pid;
}

static inline void zx_hook_zygote_jni(
  JNIEnv *env, const char *class_name, JNINativeMethod *methods, int num_methods,
  int (*register_fn)(JNIEnv *, const char *, const JNINativeMethod *, int)
) {
  for (int i = 0; i < num_methods; i++) {
    if (strcmp(methods[i].name, "nativeForkAndSpecialize") == 0) {
      orig_nativeForkAndSpecialize = methods[i].fnPtr;
      if (strstr(methods[i].signature, "ZZZ)I") != NULL) {
        methods[i].fnPtr = (void *)hook_nativeForkAndSpecialize_v;
      } else {
        methods[i].fnPtr = (void *)hook_nativeForkAndSpecialize_r;
      }
    } else if (strcmp(methods[i].name, "nativeSpecializeAppProcess") == 0) {
      orig_nativeSpecializeAppProcess = methods[i].fnPtr;
      if (strstr(methods[i].signature, "ZZZ)V") != NULL) {
        methods[i].fnPtr = (void *)hook_nativeSpecializeAppProcess_v;
      } else {
        methods[i].fnPtr = (void *)hook_nativeSpecializeAppProcess_r;
      }
    } else if (strcmp(methods[i].name, "nativeForkSystemServer") == 0) {
      orig_nativeForkSystemServer = methods[i].fnPtr;
      methods[i].fnPtr = (void *)hook_nativeForkSystemServer;
    }
  }

  if (register_fn != NULL) {
    register_fn(env, class_name, methods, num_methods);
  } else {
    jclass clazz = (*env)->FindClass(env, class_name);
    if (clazz != NULL) {
      (*env)->RegisterNatives(env, clazz, methods, num_methods);
      (*env)->DeleteLocalRef(env, clazz);
    } else {
      (*env)->ExceptionClear(env);
    }
  }
}

#endif /* JNI_HOOKS_H */
