#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csoloader.h>
#include <plti.h>

#include "art_method.h"
#include "daemon.h"
#include "hook.h"
#include "logging.h"
#include "misc.h"

#define SELF_LIB_PATH "/data/adb/modules/zygotex/lib" LP_SELECT("", "64") "/libzygisk.so"
#define ENCODE_ID(idx) ((void *)(uintptr_t)(((idx) << 1) | 1U))
#define DECODE_ID(ptr) (((uintptr_t)(ptr)) >> 1)

extern void *start_addr;
extern size_t block_size;
extern dev_t self_dev;
extern ino_t self_ino;

typedef void (*zygisk_module_entry_t)(struct rezygisk_api *, JNIEnv *);

struct loaded_lib_entry {
  dev_t dev;
  ino_t inode;
  char *path;
};

struct plt_hook_item {
  dev_t dev;
  ino_t inode;
  char *lib_name;
  char *symbol;
  void *new_func;
  void **old_func;
};

static struct zygisk_module *g_modules = NULL;
static size_t g_modules_count = 0;
static bool g_modules_loaded = false;
static uint32_t g_process_flags = 0;
static bool g_force_denylist_unmount = false;

static struct loaded_lib_entry *g_loaded_libs = NULL;
static size_t g_loaded_libs_count = 0;

static struct plt_hook_item *g_register_list = NULL;
static size_t g_register_count = 0;

static struct plt_hook_item *g_exclude_list = NULL;
static size_t g_exclude_count = 0;

static int *g_exempted_fds = NULL;
static size_t g_exempted_fds_count = 0;

static int (*orig_pthread_attr_setstacksize)(pthread_attr_t *, size_t) = NULL;
static int (*orig_jniRegisterNativeMethods)(JNIEnv *, const char *, const JNINativeMethod *, int) = NULL;

static void free_loaded_libraries(void) {
  for (size_t i = 0; i < g_loaded_libs_count; i++) {
    free(g_loaded_libs[i].path);
  }
  free(g_loaded_libs);
  g_loaded_libs = NULL;
  g_loaded_libs_count = 0;
}

static int dl_iterate_cb(struct dl_phdr_info *info, size_t size, void *data) {
  (void)size;
  (void)data;
  if (info->dlpi_name == NULL || info->dlpi_name[0] == '\0') return 0;

  struct stat st;
  if (stat(info->dlpi_name, &st) != 0) return 0;

  struct loaded_lib_entry *tmp = realloc(g_loaded_libs, (g_loaded_libs_count + 1) * sizeof(*g_loaded_libs));
  if (tmp == NULL) return 0;

  g_loaded_libs = tmp;
  g_loaded_libs[g_loaded_libs_count].dev = st.st_dev;
  g_loaded_libs[g_loaded_libs_count].inode = st.st_ino;
  g_loaded_libs[g_loaded_libs_count].path = strdup(info->dlpi_name);
  if (g_loaded_libs[g_loaded_libs_count].path != NULL) {
    g_loaded_libs_count++;
  }
  return 0;
}

static void refresh_loaded_libraries(void) {
  free_loaded_libraries();
  dl_iterate_phdr(dl_iterate_cb, NULL);
}

static void free_plt_hook_lists(void) {
  for (size_t i = 0; i < g_register_count; i++) {
    free(g_register_list[i].lib_name);
    free(g_register_list[i].symbol);
  }
  free(g_register_list);
  g_register_list = NULL;
  g_register_count = 0;

  for (size_t i = 0; i < g_exclude_count; i++) {
    free(g_exclude_list[i].lib_name);
    free(g_exclude_list[i].symbol);
  }
  free(g_exclude_list);
  g_exclude_list = NULL;
  g_exclude_count = 0;
}

static bool api_register_module(struct rezygisk_api *api, struct rezygisk_abi *abi) {
  if (api == NULL || abi == NULL) return false;

  if (abi->api_version < 1 || abi->api_version > ZYGISK_API_VERSION) {
    LOGE("Rejecting module with unsupported API version: %ld", abi->api_version);
    return false;
  }

  size_t idx = DECODE_ID(api->impl);
  if (idx >= g_modules_count) return false;

  g_modules[idx].abi = *abi;
  return true;
}

static void api_hook_jni_native_methods(JNIEnv *env, const char *class_name, JNINativeMethod *methods, int num_methods) {
  if (orig_jniRegisterNativeMethods != NULL) {
    orig_jniRegisterNativeMethods(env, class_name, methods, num_methods);
    return;
  }

  jclass clazz = (*env)->FindClass(env, class_name);
  if (clazz != NULL) {
    (*env)->RegisterNatives(env, clazz, methods, num_methods);
    (*env)->DeleteLocalRef(env, clazz);
  } else {
    (*env)->ExceptionClear(env);
  }
}

static void api_plt_hook_register(const char *regex, const char *symbol, void *new_func, void **old_func) {
  if (regex == NULL || symbol == NULL || new_func == NULL) return;

  char *lib_copy = strdup(regex);
  char *sym_copy = strdup(symbol);
  if (lib_copy == NULL || sym_copy == NULL) {
    free(lib_copy);
    free(sym_copy);
    return;
  }

  struct plt_hook_item *tmp = realloc(g_register_list, (g_register_count + 1) * sizeof(*g_register_list));
  if (tmp == NULL) {
    free(lib_copy);
    free(sym_copy);
    return;
  }

  g_register_list = tmp;
  g_register_list[g_register_count++] = (struct plt_hook_item){
    .dev = 0,
    .inode = 0,
    .lib_name = lib_copy,
    .symbol = sym_copy,
    .new_func = new_func,
    .old_func = old_func
  };
}

static void api_plt_hook_register_v4(dev_t dev, ino_t inode, const char *symbol, void *new_func, void **old_func) {
  if (symbol == NULL || new_func == NULL) return;

  if (g_loaded_libs == NULL) {
    refresh_loaded_libraries();
  }

  char *sym_copy = strdup(symbol);
  if (sym_copy == NULL) return;

  struct plt_hook_item *tmp = realloc(g_register_list, (g_register_count + 1) * sizeof(*g_register_list));
  if (tmp == NULL) {
    free(sym_copy);
    return;
  }

  g_register_list = tmp;
  g_register_list[g_register_count++] = (struct plt_hook_item){
    .dev = dev,
    .inode = inode,
    .lib_name = NULL,
    .symbol = sym_copy,
    .new_func = new_func,
    .old_func = old_func
  };
}

static void api_plt_hook_exclude(const char *regex, const char *symbol) {
  if (regex == NULL || symbol == NULL) return;

  char *lib_copy = strdup(regex);
  char *sym_copy = strdup(symbol);
  if (lib_copy == NULL || sym_copy == NULL) {
    free(lib_copy);
    free(sym_copy);
    return;
  }

  struct plt_hook_item *tmp = realloc(g_exclude_list, (g_exclude_count + 1) * sizeof(*g_exclude_list));
  if (tmp == NULL) {
    free(lib_copy);
    free(sym_copy);
    return;
  }

  g_exclude_list = tmp;
  g_exclude_list[g_exclude_count++] = (struct plt_hook_item){
    .dev = 0,
    .inode = 0,
    .lib_name = lib_copy,
    .symbol = sym_copy,
    .new_func = NULL,
    .old_func = NULL
  };
}

static bool is_hook_excluded(const char *lib_path, const char *symbol) {
  for (size_t i = 0; i < g_exclude_count; i++) {
    if (strcmp(g_exclude_list[i].symbol, symbol) != 0) continue;
    if (g_exclude_list[i].lib_name != NULL && strstr(lib_path, g_exclude_list[i].lib_name) != NULL) {
      return true;
    }
  }
  return false;
}

static bool api_plt_hook_commit(void) {
  if (g_register_count == 0) {
    free_plt_hook_lists();
    return true;
  }

  if (g_loaded_libs == NULL) {
    refresh_loaded_libraries();
  }

  for (size_t i = 0; i < g_register_count; i++) {
    struct plt_hook_item *item = &g_register_list[i];

    for (size_t j = 0; j < g_loaded_libs_count; j++) {
      struct loaded_lib_entry *lib = &g_loaded_libs[j];
      if (lib->dev == self_dev && lib->inode == self_ino) continue;
      if (strstr(lib->path, SELF_LIB_PATH) != NULL) continue;

      bool matched = false;
      if (item->lib_name != NULL) {
        matched = (strstr(lib->path, item->lib_name) != NULL);
      } else {
        matched = (lib->dev == item->dev && lib->inode == item->inode);
      }

      if (!matched || is_hook_excluded(lib->path, item->symbol)) continue;

      plti_hook(lib->path, item->symbol, item->new_func, item->old_func);
    }
  }

  free_plt_hook_lists();
  return true;
}

static int api_connect_companion(void *impl) {
  size_t idx = DECODE_ID(impl);
  if (idx >= g_modules_count) return -1;
  return zygotexd_connect_companion(idx);
}

static void api_set_option(void *impl, enum rezygisk_options opt) {
  size_t idx = DECODE_ID(impl);
  if (idx >= g_modules_count) return;

  switch (opt) {
    case FORCE_DENYLIST_UNMOUNT:
      g_force_denylist_unmount = true;
      break;
    case DLCLOSE_MODULE_LIBRARY:
      g_modules[idx].unload = true;
      break;
    default:
      break;
  }
}

static int api_get_module_dir(void *impl) {
  size_t idx = DECODE_ID(impl);
  if (idx >= g_modules_count) return -1;
  return zygotexd_get_module_dir(idx);
}

static uint32_t api_get_flags(void *impl) {
  (void)impl;
  return g_process_flags;
}

static bool api_exempt_fd(int fd) {
  if (fd < 0) return false;

  int *tmp = realloc(g_exempted_fds, (g_exempted_fds_count + 1) * sizeof(int));
  if (tmp == NULL) return false;

  g_exempted_fds = tmp;
  g_exempted_fds[g_exempted_fds_count++] = fd;
  return true;
}

static void load_modules_only(JNIEnv *env) {
  if (g_modules_loaded) return;
  g_modules_loaded = true;

  struct zygisk_modules ms;
  if (!zygotexd_read_modules(&ms)) {
    LOGE("Failed to read modules list from zygotexd");
    return;
  }

  if (ms.modules_count == 0) {
    free_modules(&ms);
    return;
  }

  g_modules = calloc(ms.modules_count, sizeof(struct zygisk_module));
  if (g_modules == NULL) {
    PLOGE("calloc modules");
    free_modules(&ms);
    return;
  }

  size_t loaded_idx = 0;
  size_t removed_count = 0;

  for (size_t i = 0; i < ms.modules_count; i++) {
    const char *path = ms.modules[i];
    struct zygisk_module *m = &g_modules[loaded_idx];
    memset(m, 0, sizeof(*m));

    if (!csoloader_load(&m->lib, path)) {
      LOGE("Failed to load module %s", path);
      if (zygotexd_remove_module(i - removed_count)) {
        removed_count++;
      }
      continue;
    }

    zygisk_module_entry_t entry_fn = (zygisk_module_entry_t)csoloader_get_symbol(&m->lib, "zygisk_module_entry");
    if (entry_fn == NULL) {
      LOGE("Module %s missing zygisk_module_entry", path);
      csoloader_unload(&m->lib);
      if (zygotexd_remove_module(i - removed_count)) {
        removed_count++;
      }
      continue;
    }

    m->id = loaded_idx;
    m->api.impl = ENCODE_ID(loaded_idx);
    m->api.registerModule = api_register_module;
    m->api.hookJniNativeMethods = api_hook_jni_native_methods;
    m->api.pltHookRegister = api_plt_hook_register;
    m->api.pltHookExclude = api_plt_hook_exclude;
    m->api.pltHookCommit = api_plt_hook_commit;
    m->api.connectCompanion = api_connect_companion;
    m->api.setOption = api_set_option;
    m->api.getModuleDir = api_get_module_dir;
    m->api.getFlags = api_get_flags;
    m->api.exemptFd = api_exempt_fd;

    g_modules_count = loaded_idx + 1;
    entry_fn(&m->api, env);

    if (m->abi.api_version >= 4) {
      m->api.pltHookRegister_v4 = api_plt_hook_register_v4;
    }

    loaded_idx++;
  }

  free_modules(&ms);
}

static void update_mnt_ns(enum mount_namespace_state state) {
  char ns_path[PATH_MAX];
  if (!zygotexd_update_mns(state, ns_path, sizeof(ns_path))) {
    LOGE("Failed to query mount namespace from daemon");
    return;
  }

  int ns_fd = open(ns_path, O_RDONLY | O_CLOEXEC);
  if (ns_fd < 0) {
    PLOGE("open %s", ns_path);
    return;
  }

  if (setns(ns_fd, CLONE_NEWNS) != 0) {
    PLOGE("setns %s", ns_path);
  }

  close(ns_fd);
}

static bool should_unload_for_process(void) {
  if ((g_process_flags & PROCESS_ON_DENYLIST) != 0) return true;
  if ((g_process_flags & PROCESS_IS_MANAGER) != 0) return true;
  if (g_force_denylist_unmount && (g_process_flags & PROCESS_GRANTED_ROOT) == 0) return true;
  return false;
}

static void unload_modules(void) {
  for (size_t i = 0; i < g_modules_count; i++) {
    csoloader_unload(&g_modules[i].lib);
  }
  free(g_modules);
  g_modules = NULL;
  g_modules_count = 0;
}

#include "jni_hooks.h"

static int hook_jniRegisterNativeMethods(JNIEnv *env, const char *class_name, const JNINativeMethod *methods, int num_methods) {
  if (class_name != NULL && strcmp(class_name, "com/android/internal/os/Zygote") == 0) {
    zx_hook_zygote_jni(env, class_name, (JNINativeMethod *)methods, num_methods, orig_jniRegisterNativeMethods);
    return 0;
  }

  if (orig_jniRegisterNativeMethods != NULL) {
    return orig_jniRegisterNativeMethods(env, class_name, methods, num_methods);
  }
  return -1;
}

static int hook_pthread_attr_setstacksize(pthread_attr_t *attr, size_t stack_size) {
  int ret = orig_pthread_attr_setstacksize != NULL ? orig_pthread_attr_setstacksize(attr, stack_size) : 0;

  if (should_unload_for_process()) {
    zx_cleanup();
    if (start_addr != NULL && block_size > 0) {
      void *addr = start_addr;
      size_t len = block_size;
      start_addr = NULL;
      block_size = 0;
      munmap(addr, len);
    }
  }

  return ret;
}

void zx_install_hooks(void) {
  plti_hook("libandroid_runtime.so", "jniRegisterNativeMethods",
            (void *)hook_jniRegisterNativeMethods, (void **)&orig_jniRegisterNativeMethods);
  plti_hook("libandroid_runtime.so", "pthread_attr_setstacksize",
            (void *)hook_pthread_attr_setstacksize, (void **)&orig_pthread_attr_setstacksize);
}

void zx_pre_app_specialize(JNIEnv *env, jclass clazz, struct app_specialize_args_v5 *args) {
  (void)clazz;
  load_modules_only(env);

  char process_name[256] = { 0 };
  if (args->nice_name != NULL && *args->nice_name != NULL) {
    const char *utf = (*env)->GetStringUTFChars(env, *args->nice_name, NULL);
    if (utf != NULL) {
      snprintf(process_name, sizeof(process_name), "%s", utf);
      (*env)->ReleaseStringUTFChars(env, *args->nice_name, utf);
    }
  }

  uid_t uid = (args->uid != NULL) ? (uid_t)(*args->uid) : 0;
  g_process_flags = zygotexd_get_process_flags(uid, process_name);

  if (should_unload_for_process()) {
    update_mnt_ns(Clean);
  } else {
    update_mnt_ns(Mounted);
  }

  for (size_t i = 0; i < g_modules_count; i++) {
    zx_module_call_pre_app_specialize(&g_modules[i], args);
  }
}

void zx_post_app_specialize(JNIEnv *env, jclass clazz, const struct app_specialize_args_v5 *args) {
  (void)env;
  (void)clazz;

  for (size_t i = 0; i < g_modules_count; i++) {
    zx_module_call_post_app_specialize(&g_modules[i], args);
    if (g_modules[i].unload) {
      csoloader_unload(&g_modules[i].lib);
    }
  }

  free_loaded_libraries();
  free_plt_hook_lists();
}

void zx_pre_server_specialize(JNIEnv *env, jclass clazz, struct server_specialize_args_v1 *args) {
  (void)clazz;
  load_modules_only(env);

  uid_t uid = (args->uid != NULL) ? (uid_t)(*args->uid) : 1000;
  g_process_flags = zygotexd_get_process_flags(uid, "system_server");

  for (size_t i = 0; i < g_modules_count; i++) {
    zx_module_call_pre_server_specialize(&g_modules[i], args);
  }
}

void zx_post_server_specialize(JNIEnv *env, jclass clazz, const struct server_specialize_args_v1 *args) {
  (void)env;
  (void)clazz;

  for (size_t i = 0; i < g_modules_count; i++) {
    zx_module_call_post_server_specialize(&g_modules[i], args);
    if (g_modules[i].unload) {
      csoloader_unload(&g_modules[i].lib);
    }
  }

  free_loaded_libraries();
  free_plt_hook_lists();
}

void zx_cleanup(void) {
  unload_modules();
  free_loaded_libraries();
  free_plt_hook_lists();
  free(g_exempted_fds);
  g_exempted_fds = NULL;
  g_exempted_fds_count = 0;
}
