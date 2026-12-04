#include "core/common.h"
#include "core/config.h"
#include "internal/core_internal.h"
#include "internal/module_internal.h"
#include "ipc/protocol.h"
#include "zygisk/api.h"
#include "zygisk/compatibility.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

static pthread_mutex_t g_loader_lock = PTHREAD_MUTEX_INITIALIZER;
static zx_module_registry_t g_registry;
static char g_workdir[ZX_MAX_PATH] = ZX_DEFAULT_WORKDIR;
static bool g_is_64bit = (sizeof(void *) == 8);
static bool g_loader_initialized = false;
static bool g_in_specialize = false;
static bool g_is_system_server = false;
static uint32_t g_callback_runs = 0;

/* Saved original JNI method pointers for com/android/internal/os/Zygote */
static void *g_orig_fork_and_specialize = NULL;
static void *g_orig_specialize_app_process = NULL;
static void *g_orig_fork_system_server = NULL;

/* Saved original PLT targets */
static int (*g_orig_jni_register_natives)(JNIEnv *env, const char *class_name,
                                          const JNINativeMethod *methods,
                                          int num_methods) = NULL;
static int (*g_orig_selinux_android_setcontext)(uid_t uid, int is_system_server,
                                                const char *seinfo,
                                                const char *pkgname) = NULL;
static pid_t (*g_orig_fork)(void) = NULL;

static void report_telemetry_to_daemon(uint32_t inject_inc, uint32_t reg_count, uint32_t cb_count) {
    int sock = zx_ipc_connect_daemon(g_workdir, g_is_64bit);
    if (sock < 0) {
        return;
    }
    if (zx_ipc_write_u8(sock, ZX_IPC_GET_PROVIDER_STATUS) == ZX_OK &&
        zx_ipc_write_u32(sock, inject_inc) == ZX_OK &&
        zx_ipc_write_u32(sock, reg_count) == ZX_OK &&
        zx_ipc_write_u32(sock, cb_count) == ZX_OK) {
        uint32_t dummy = 0;
        for (int i = 0; i < 6; i++) {
            if (zx_ipc_read_u32(sock, &dummy) != ZX_OK) {
                break;
            }
        }
    }
    close(sock);
}

static size_t fetch_and_load_modules_from_daemon(const char *workdir, bool is_64bit) {
    int sock = zx_ipc_connect_daemon(workdir, is_64bit);
    if (sock < 0) {
        LOGW("loader: daemon socket unavailable in %s", workdir);
        return 0;
    }

    if (zx_ipc_write_u8(sock, ZX_IPC_READ_MODULES) != ZX_OK) {
        close(sock);
        return 0;
    }

    size_t remote_count = 0;
    if (zx_ipc_read_size(sock, &remote_count) != ZX_OK) {
        close(sock);
        return 0;
    }

    if (remote_count > ZX_MAX_MODULES) {
        remote_count = ZX_MAX_MODULES;
    }

    size_t loaded = 0;
    for (size_t i = 0; i < remote_count; i++) {
        char mod_name[ZX_MAX_MODULE_NAME];
        if (zx_ipc_read_string(sock, mod_name, sizeof(mod_name), NULL) != ZX_OK) {
            break;
        }
        int memfd = -1;
        if (zx_ipc_recv_fd(sock, &memfd) != ZX_OK) {
            break;
        }
        if (zx_registry_add_from_fd(&g_registry, mod_name, memfd) == ZX_OK) {
            loaded++;
        }
    }

    close(sock);
    return loaded;
}

static void finalize_post_specialize(const zx_canonical_app_args_t *app_args,
                                     const zx_canonical_server_args_t *srv_args,
                                     bool is_server) {
    if (is_server) {
        zx_canonical_server_args_t fallback_srv;
        memset(&fallback_srv, 0, sizeof(fallback_srv));
        fallback_srv.uid = (jint)getuid();
        fallback_srv.gid = (jint)getgid();
        const zx_canonical_server_args_t *ptr = (srv_args != NULL) ? srv_args : &fallback_srv;
        zx_registry_on_post_server_specialize(&g_registry, ptr);
    } else {
        zx_canonical_app_args_t fallback_app;
        memset(&fallback_app, 0, sizeof(fallback_app));
        fallback_app.uid = (jint)getuid();
        fallback_app.gid = (jint)getgid();
        const zx_canonical_app_args_t *ptr = (app_args != NULL) ? app_args : &fallback_app;
        zx_registry_on_post_app_specialize(&g_registry, ptr);
    }

    g_callback_runs++;
    report_telemetry_to_daemon(0, (uint32_t)g_registry.count, g_callback_runs);

    if (g_registry.dlclose_requested) {
        LOGI("loader: unloading module libraries per ZX_OPT_DLCLOSE_MODULE_LIBRARY");
        zx_registry_unload_all(&g_registry);
    }
}

/* Wrapper for com.android.internal.os.Zygote.nativeSpecializeAppProcess */
static void hooked_native_specialize_app_process(
    JNIEnv *env, jclass clazz, jint uid, jint gid, jintArray gids, jint runtime_flags,
    jobjectArray rlimits, jint mount_external, jstring se_info, jstring nice_name,
    jboolean is_child_zygote, jstring instruction_set, jstring app_data_dir,
    jboolean is_top_app, jobjectArray pkg_data_info_list,
    jobjectArray whitelisted_data_info_list, jboolean mount_data_dirs,
    jboolean mount_storage_dirs, jboolean mount_sysprop_overrides) {
    zx_canonical_app_args_t args;
    memset(&args, 0, sizeof(args));
    args.uid = uid;
    args.gid = gid;
    args.gids = gids;
    args.runtime_flags = runtime_flags;
    args.rlimits = rlimits;
    args.mount_external = mount_external;
    args.se_info = se_info;
    args.nice_name = nice_name;
    args.instruction_set = instruction_set;
    args.app_data_dir = app_data_dir;
    args.is_child_zygote = is_child_zygote;
    args.is_top_app = is_top_app;
    args.pkg_data_info_list = pkg_data_info_list;
    args.whitelisted_data_info_list = whitelisted_data_info_list;
    args.mount_data_dirs = mount_data_dirs;
    args.mount_storage_dirs = mount_storage_dirs;
    args.mount_sysprop_overrides = mount_sysprop_overrides;

    g_in_specialize = true;
    g_is_system_server = false;
    zx_registry_on_pre_app_specialize(&g_registry, &args);

    if (g_orig_specialize_app_process != NULL) {
        typedef void (*orig_fn_t)(
            JNIEnv *, jclass, jint, jint, jintArray, jint, jobjectArray, jint,
            jstring, jstring, jboolean, jstring, jstring, jboolean,
            jobjectArray, jobjectArray, jboolean, jboolean, jboolean);
        orig_fn_t fn = NULL;
        memcpy(&fn, &g_orig_specialize_app_process, sizeof(fn));
        fn(env, clazz, args.uid, args.gid, args.gids, args.runtime_flags,
           args.rlimits, args.mount_external, args.se_info, args.nice_name,
           args.is_child_zygote, args.instruction_set, args.app_data_dir,
           args.is_top_app, args.pkg_data_info_list,
           args.whitelisted_data_info_list, args.mount_data_dirs,
           args.mount_storage_dirs, args.mount_sysprop_overrides);
    }

    finalize_post_specialize(&args, NULL, false);
    g_in_specialize = false;
}

/* Wrapper for com.android.internal.os.Zygote.nativeForkAndSpecialize */
static jint hooked_native_fork_and_specialize(
    JNIEnv *env, jclass clazz, jint uid, jint gid, jintArray gids, jint runtime_flags,
    jobjectArray rlimits, jint mount_external, jstring se_info, jstring nice_name,
    jintArray fds_to_close, jintArray fds_to_ignore, jboolean is_child_zygote,
    jstring instruction_set, jstring app_data_dir, jboolean is_top_app,
    jobjectArray pkg_data_info_list, jobjectArray whitelisted_data_info_list,
    jboolean mount_data_dirs, jboolean mount_storage_dirs,
    jboolean mount_sysprop_overrides) {
    zx_canonical_app_args_t args;
    memset(&args, 0, sizeof(args));
    args.uid = uid;
    args.gid = gid;
    args.gids = gids;
    args.runtime_flags = runtime_flags;
    args.rlimits = rlimits;
    args.mount_external = mount_external;
    args.se_info = se_info;
    args.nice_name = nice_name;
    args.fds_to_ignore = fds_to_ignore;
    args.is_child_zygote = is_child_zygote;
    args.instruction_set = instruction_set;
    args.app_data_dir = app_data_dir;
    args.is_top_app = is_top_app;
    args.pkg_data_info_list = pkg_data_info_list;
    args.whitelisted_data_info_list = whitelisted_data_info_list;
    args.mount_data_dirs = mount_data_dirs;
    args.mount_storage_dirs = mount_storage_dirs;
    args.mount_sysprop_overrides = mount_sysprop_overrides;

    g_in_specialize = true;
    g_is_system_server = false;
    zx_registry_on_pre_app_specialize(&g_registry, &args);

    jint child_pid = 0;
    if (g_orig_fork_and_specialize != NULL) {
        typedef jint (*orig_fn_t)(
            JNIEnv *, jclass, jint, jint, jintArray, jint, jobjectArray, jint,
            jstring, jstring, jintArray, jintArray, jboolean, jstring, jstring,
            jboolean, jobjectArray, jobjectArray, jboolean, jboolean, jboolean);
        orig_fn_t fn = NULL;
        memcpy(&fn, &g_orig_fork_and_specialize, sizeof(fn));
        child_pid = fn(env, clazz, args.uid, args.gid, args.gids, args.runtime_flags,
                       args.rlimits, args.mount_external, args.se_info, args.nice_name,
                       fds_to_close, args.fds_to_ignore, args.is_child_zygote,
                       args.instruction_set, args.app_data_dir, args.is_top_app,
                       args.pkg_data_info_list, args.whitelisted_data_info_list,
                       args.mount_data_dirs, args.mount_storage_dirs,
                       args.mount_sysprop_overrides);
    }

    if (child_pid == 0) {
        finalize_post_specialize(&args, NULL, false);
    }
    g_in_specialize = false;
    return child_pid;
}

/* Wrapper for com.android.internal.os.Zygote.nativeForkSystemServer */
static jint hooked_native_fork_system_server(
    JNIEnv *env, jclass clazz, uid_t uid, gid_t gid, jintArray gids,
    jint runtime_flags, jobjectArray rlimits, jlong permitted_capabilities,
    jlong effective_capabilities) {
    zx_canonical_server_args_t args;
    memset(&args, 0, sizeof(args));
    args.uid = (jint)uid;
    args.gid = (jint)gid;
    args.gids = gids;
    args.runtime_flags = runtime_flags;
    args.permitted_capabilities = permitted_capabilities;
    args.effective_capabilities = effective_capabilities;

    g_in_specialize = true;
    g_is_system_server = true;
    zx_registry_on_pre_server_specialize(&g_registry, &args);

    jint child_pid = 0;
    if (g_orig_fork_system_server != NULL) {
        typedef jint (*orig_fn_t)(JNIEnv *, jclass, uid_t, gid_t, jintArray,
                                  jint, jobjectArray, jlong, jlong);
        orig_fn_t fn = NULL;
        memcpy(&fn, &g_orig_fork_system_server, sizeof(fn));
        child_pid = fn(env, clazz, (uid_t)args.uid, (gid_t)args.gid, args.gids,
                       args.runtime_flags, rlimits, args.permitted_capabilities,
                       args.effective_capabilities);
    }

    if (child_pid == 0) {
        finalize_post_specialize(NULL, &args, true);
    }
    g_in_specialize = false;
    return child_pid;
}

static int hooked_jni_register_natives(JNIEnv *env, const char *class_name,
                                       const JNINativeMethod *methods, int num_methods) {
    if (class_name != NULL && methods != NULL && num_methods > 0 &&
        strcmp(class_name, "com/android/internal/os/Zygote") == 0) {
        JNINativeMethod *patched = calloc((size_t)num_methods, sizeof(JNINativeMethod));
        if (patched != NULL) {
            memcpy(patched, methods, (size_t)num_methods * sizeof(JNINativeMethod));
            for (int i = 0; i < num_methods; i++) {
                if (patched[i].name == NULL) {
                    continue;
                }
                if (strcmp(patched[i].name, "nativeForkAndSpecialize") == 0 &&
                    g_orig_fork_and_specialize == NULL) {
                    g_orig_fork_and_specialize = patched[i].fnPtr;
                    void *rep = NULL;
                    jint (*hook_fn)(JNIEnv *, jclass, jint, jint, jintArray, jint,
                                    jobjectArray, jint, jstring, jstring, jintArray,
                                    jintArray, jboolean, jstring, jstring, jboolean,
                                    jobjectArray, jobjectArray, jboolean, jboolean,
                                    jboolean) = hooked_native_fork_and_specialize;
                    memcpy(&rep, &hook_fn, sizeof(rep));
                    patched[i].fnPtr = rep;
                } else if (strcmp(patched[i].name, "nativeSpecializeAppProcess") == 0 &&
                           g_orig_specialize_app_process == NULL) {
                    g_orig_specialize_app_process = patched[i].fnPtr;
                    void *rep = NULL;
                    void (*hook_fn)(JNIEnv *, jclass, jint, jint, jintArray, jint,
                                    jobjectArray, jint, jstring, jstring, jboolean,
                                    jstring, jstring, jboolean, jobjectArray,
                                    jobjectArray, jboolean, jboolean,
                                    jboolean) = hooked_native_specialize_app_process;
                    memcpy(&rep, &hook_fn, sizeof(rep));
                    patched[i].fnPtr = rep;
                } else if (strcmp(patched[i].name, "nativeForkSystemServer") == 0 &&
                           g_orig_fork_system_server == NULL) {
                    g_orig_fork_system_server = patched[i].fnPtr;
                    void *rep = NULL;
                    jint (*hook_fn)(JNIEnv *, jclass, uid_t, gid_t, jintArray, jint,
                                    jobjectArray, jlong,
                                    jlong) = hooked_native_fork_system_server;
                    memcpy(&rep, &hook_fn, sizeof(rep));
                    patched[i].fnPtr = rep;
                }
            }

            int rc = 0;
            if (g_orig_jni_register_natives != NULL) {
                rc = g_orig_jni_register_natives(env, class_name, patched, num_methods);
            }
            free(patched);
            return rc;
        }
    }

    if (g_orig_jni_register_natives != NULL) {
        return g_orig_jni_register_natives(env, class_name, methods, num_methods);
    }
    return 0;
}

static int hooked_selinux_android_setcontext(uid_t uid, int is_system_server,
                                           const char *seinfo, const char *pkgname) {
    /*
     * Fallback specialization hook when libzygotex.so was injected after
     * com/android/internal/os/Zygote RegisterNatives already completed.
     */
    bool fallback_triggered = !g_in_specialize;
    zx_canonical_app_args_t fallback_app;
    zx_canonical_server_args_t fallback_srv;

    if (fallback_triggered) {
        if (is_system_server != 0) {
            memset(&fallback_srv, 0, sizeof(fallback_srv));
            fallback_srv.uid = (jint)uid;
            fallback_srv.gid = (jint)getgid();
            zx_registry_on_pre_server_specialize(&g_registry, &fallback_srv);
        } else {
            memset(&fallback_app, 0, sizeof(fallback_app));
            fallback_app.uid = (jint)uid;
            fallback_app.gid = (jint)getgid();
            zx_registry_on_pre_app_specialize(&g_registry, &fallback_app);
        }
    }

    int rc = 0;
    if (g_orig_selinux_android_setcontext != NULL) {
        rc = g_orig_selinux_android_setcontext(uid, is_system_server, seinfo, pkgname);
    }

    if (fallback_triggered) {
        if (is_system_server != 0) {
            finalize_post_specialize(NULL, &fallback_srv, true);
        } else {
            finalize_post_specialize(&fallback_app, NULL, false);
        }
    }
    return rc;
}

static pid_t hooked_fork(void) {
    pid_t pid = (g_orig_fork != NULL) ? g_orig_fork() : fork();
    if (pid == 0) {
        g_in_specialize = false;
        g_is_system_server = false;
    }
    return pid;
}

static bool install_zygote_plt_hooks(void) {
    void *old_jni = NULL;
    void *old_selinux = NULL;
    void *old_fork = NULL;

    void *new_jni = NULL;
    int (*jni_fn)(JNIEnv *, const char *, const JNINativeMethod *, int) =
        hooked_jni_register_natives;
    memcpy(&new_jni, &jni_fn, sizeof(new_jni));

    void *new_selinux = NULL;
    int (*selinux_fn)(uid_t, int, const char *, const char *) =
        hooked_selinux_android_setcontext;
    memcpy(&new_selinux, &selinux_fn, sizeof(new_selinux));

    void *new_fork = NULL;
    pid_t (*fork_fn)(void) = hooked_fork;
    memcpy(&new_fork, &fork_fn, sizeof(new_fork));

    zx_plt_hook_register_regex("libandroid_runtime\\.so", "jniRegisterNativeMethods",
                               new_jni, &old_jni);
    zx_plt_hook_register_regex("libandroid_runtime\\.so", "selinux_android_setcontext",
                               new_selinux, &old_selinux);
    zx_plt_hook_register_regex("libandroid_runtime\\.so", "fork",
                               new_fork, &old_fork);

    bool committed = zx_plt_hook_commit();
    if (old_jni != NULL) {
        memcpy(&g_orig_jni_register_natives, &old_jni, sizeof(g_orig_jni_register_natives));
    }
    if (old_selinux != NULL) {
        memcpy(&g_orig_selinux_android_setcontext, &old_selinux,
               sizeof(g_orig_selinux_android_setcontext));
    }
    if (old_fork != NULL) {
        memcpy(&g_orig_fork, &old_fork, sizeof(g_orig_fork));
    }

    return committed || (old_jni != NULL) || (old_selinux != NULL);
}

ZX_EXPORT bool entry(void *start_addr, size_t block_size, const char *workdir, int mode);
ZX_EXPORT zx_status_t zx_loader_run_specialize_cycle(const char *workdir,
                                                     bool is_server,
                                                     zx_canonical_app_args_t *app_args,
                                                     zx_canonical_server_args_t *srv_args);

ZX_EXPORT bool entry(void *start_addr, size_t block_size, const char *workdir, int mode) {
    (void)start_addr;
    (void)block_size;
    (void)mode;

    pthread_mutex_lock(&g_loader_lock);

    if (!g_loader_initialized) {
        zx_log_init(g_is_64bit ? "ZygoteX64" : "ZygoteX32");
        if (workdir != NULL && workdir[0] != '\0') {
            snprintf(g_workdir, sizeof(g_workdir), "%s", workdir);
        }
        zx_registry_init(&g_registry, g_workdir, g_is_64bit);
        g_loader_initialized = true;
    }

    size_t loaded = fetch_and_load_modules_from_daemon(g_workdir, g_is_64bit);
    bool hooked = install_zygote_plt_hooks();

    LOGI("ZygoteX loader entry complete (workdir=%s, loaded=%zu, hooked=%d)",
         g_workdir, loaded, hooked ? 1 : 0);

    report_telemetry_to_daemon(1, (uint32_t)g_registry.count, g_callback_runs);

    pthread_mutex_unlock(&g_loader_lock);
    return hooked;
}

ZX_EXPORT zx_status_t zx_loader_run_specialize_cycle(const char *workdir,
                                                     bool is_server,
                                                     zx_canonical_app_args_t *app_args,
                                                     zx_canonical_server_args_t *srv_args) {
    pthread_mutex_lock(&g_loader_lock);

    if (workdir != NULL && workdir[0] != '\0') {
        snprintf(g_workdir, sizeof(g_workdir), "%s", workdir);
    }
    if (!g_loader_initialized) {
        zx_registry_init(&g_registry, g_workdir, g_is_64bit);
        g_loader_initialized = true;
    } else {
        zx_registry_unload_all(&g_registry);
        zx_registry_init(&g_registry, g_workdir, g_is_64bit);
    }

    fetch_and_load_modules_from_daemon(g_workdir, g_is_64bit);

    if (is_server) {
        zx_canonical_server_args_t local_srv;
        memset(&local_srv, 0, sizeof(local_srv));
        zx_canonical_server_args_t *target = (srv_args != NULL) ? srv_args : &local_srv;
        zx_registry_on_pre_server_specialize(&g_registry, target);
        finalize_post_specialize(NULL, target, true);
    } else {
        zx_canonical_app_args_t local_app;
        memset(&local_app, 0, sizeof(local_app));
        zx_canonical_app_args_t *target = (app_args != NULL) ? app_args : &local_app;
        zx_registry_on_pre_app_specialize(&g_registry, target);
        finalize_post_specialize(target, NULL, false);
    }

    pthread_mutex_unlock(&g_loader_lock);
    return ZX_OK;
}

__attribute__((constructor)) static void zx_loader_constructor(void) {
    LOGD("ZygoteX shared library mapped (" ZX_VER_NAME ")");
}
