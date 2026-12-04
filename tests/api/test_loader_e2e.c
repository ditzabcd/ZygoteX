#include "core/common.h"
#include "core/config.h"
#include "internal/daemon_internal.h"
#include "internal/module_internal.h"
#include "ipc/protocol.h"
#include "test_harness.h"
#include "zygisk/api.h"
#include "zygisk/compatibility.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

zx_status_t zx_loader_run_specialize_cycle(const char *workdir,
                                           bool is_server,
                                           zx_canonical_app_args_t *app_args,
                                           zx_canonical_server_args_t *srv_args);

typedef struct {
    zx_daemon_state_t *state;
    int server_fd;
    int max_requests;
} mock_daemon_srv_t;

static void *daemon_server_worker(void *arg) {
    mock_daemon_srv_t *ctx = (mock_daemon_srv_t *)arg;
    for (int i = 0; i < ctx->max_requests; i++) {
        int cfd = accept4(ctx->server_fd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd < 0) {
            break;
        }
        zx_daemon_handle_client(ctx->state, cfd);
        close(cfd);
    }
    return NULL;
}

static void test_end_to_end_daemon_to_loader_specialize(zx_test_ctx_t *t) {
    char tmp_dir[] = "/tmp/zygotex_e2e_XXXXXX";
    ZX_ASSERT_NOT_NULL(t, mkdtemp(tmp_dir));

    char work_dir[ZX_MAX_PATH];
    char mods_dir[ZX_MAX_PATH];
    char mod_dir[ZX_MAX_PATH];
    char zyg_dir[ZX_MAX_PATH];
    char src_path[ZX_MAX_PATH];
    char so_path[ZX_MAX_PATH];

    snprintf(work_dir, sizeof(work_dir), "%s/work", tmp_dir);
    snprintf(mods_dir, sizeof(mods_dir), "%s/modules", tmp_dir);
    snprintf(mod_dir, sizeof(mod_dir), "%s/modules/e2e_mod", tmp_dir);
    snprintf(zyg_dir, sizeof(zyg_dir), "%s/modules/e2e_mod/zygisk", tmp_dir);
    snprintf(src_path, sizeof(src_path), "%s/e2e_mod.c", tmp_dir);

    const char *abi_name = (sizeof(void *) == 8) ? "arm64-v8a" : "armeabi-v7a";
#if defined(__x86_64__)
    abi_name = "x86_64";
#elif defined(__i386__)
    abi_name = "x86";
#endif
    snprintf(so_path, sizeof(so_path), "%s/modules/e2e_mod/zygisk/%s.so", tmp_dir, abi_name);

    mkdir(work_dir, 0755);
    mkdir(mods_dir, 0755);
    mkdir(mod_dir, 0755);
    mkdir(zyg_dir, 0755);

    FILE *fp = fopen(src_path, "w");
    ZX_ASSERT_NOT_NULL(t, fp);
    fprintf(fp,
            "#include \"zygisk/api.h\"\n"
            "static int g_mod = 1;\n"
            "static void pre_app(void *impl, void *args) {\n"
            "    (void)impl;\n"
            "    zx_app_specialize_args_v5_t *a = (zx_app_specialize_args_v5_t *)args;\n"
            "    if (a && a->runtime_flags) *a->runtime_flags |= 0x400;\n"
            "    if (a && a->mount_sysprop_overrides) *a->mount_sysprop_overrides = 1;\n"
            "}\n"
            "static void post_app(void *impl, const void *args) { (void)impl; (void)args; }\n"
            "static zx_module_abi_t g_abi = {\n"
            "    .api_version = ZYGISK_API_VERSION_5,\n"
            "    .impl = &g_mod,\n"
            "    .preAppSpecialize = pre_app,\n"
            "    .postAppSpecialize = post_app,\n"
            "};\n"
            "__attribute__((visibility(\"default\")))\n"
            "void zygisk_module_entry(void *module_abi, void *api_table) {\n"
            "    *(zx_module_abi_t *)module_abi = g_abi;\n"
            "    zx_api_table_v4_t *api = (zx_api_table_v4_t *)api_table;\n"
            "    api->registerModule(api->impl, (zx_module_abi_t *)module_abi);\n"
            "}\n");
    fclose(fp);

    char cmd[ZX_MAX_PATH * 3];
    snprintf(cmd, sizeof(cmd), "cc -std=c11 -shared -fPIC -Iinclude %s -o %s", src_path, so_path);
    ZX_ASSERT_EQ_INT(t, system(cmd), 0);

    zx_daemon_state_t dstate;
    ZX_ASSERT_EQ_INT(t, zx_daemon_init(&dstate, work_dir, mods_dir, sizeof(void *) == 8), ZX_OK);
    ZX_ASSERT_EQ_SIZE(t, dstate.module_count, 1);

    char sock_path[ZX_MAX_PATH + 32];
    snprintf(sock_path, sizeof(sock_path), "%s/%s",
             work_dir, (sizeof(void *) == 8) ? ZX_SOCK_DAEMON_64 : ZX_SOCK_DAEMON_32);
    int srv_fd = zx_ipc_create_server_socket(sock_path, geteuid(), getegid(), 0600);
    ZX_ASSERT_TRUE(t, srv_fd >= 0);

    mock_daemon_srv_t srv_ctx = {
        .state = &dstate,
        .server_fd = srv_fd,
        .max_requests = 1
    };
    pthread_t th;
    ZX_ASSERT_EQ_INT(t, pthread_create(&th, NULL, daemon_server_worker, &srv_ctx), 0);

    zx_canonical_app_args_t app_args;
    memset(&app_args, 0, sizeof(app_args));
    app_args.uid = 10123;
    app_args.runtime_flags = 0x1;

    ZX_ASSERT_EQ_INT(t, zx_loader_run_specialize_cycle(work_dir, false, &app_args, NULL), ZX_OK);

    if (geteuid() == 0 || geteuid() == 1000) {
        ZX_ASSERT_EQ_INT(t, app_args.runtime_flags & 0x400, 0x400);
        ZX_ASSERT_EQ_INT(t, app_args.mount_sysprop_overrides, 1);
    }

    shutdown(srv_fd, SHUT_RDWR);
    close(srv_fd);
    pthread_join(th, NULL);
    zx_daemon_cleanup(&dstate);

    snprintf(cmd, sizeof(cmd), "rm -rf %s", tmp_dir);
    ZX_ASSERT_EQ_INT(t, system(cmd), 0);
}

int main(void) {
    ZX_TEST_INIT(ctx);
    ZX_RUN_TEST(ctx, test_end_to_end_daemon_to_loader_specialize);
    ZX_TEST_SUMMARY(ctx);
}
