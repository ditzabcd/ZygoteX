#include "core/common.h"
#include "core/config.h"
#include "internal/module_internal.h"
#include "ipc/protocol.h"
#include "test_harness.h"
#include "zygisk/api.h"
#include "zygisk/compatibility.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void write_versioned_mock_module(const char *path, int api_ver) {
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        return;
    }

    fprintf(f,
            "#include \"zygisk/api.h\"\n"
            "#include <stdbool.h>\n"
            "#include <stddef.h>\n"
            "static int g_instance = %d;\n"
            "static void on_pre_app(void *impl, void *args) {\n"
            "    (void)impl;\n"
            "    if (%d == 1) {\n"
            "        zx_app_specialize_args_v1_t *a = (zx_app_specialize_args_v1_t *)args;\n"
            "        if (a && a->runtime_flags) *a->runtime_flags |= 0x10;\n"
            "    } else if (%d < 5) {\n"
            "        zx_app_specialize_args_v2_t *a = (zx_app_specialize_args_v2_t *)args;\n"
            "        if (a && a->mount_data_dirs) *a->mount_data_dirs = 1;\n"
            "    } else {\n"
            "        zx_app_specialize_args_v5_t *a = (zx_app_specialize_args_v5_t *)args;\n"
            "        if (a && a->mount_sysprop_overrides) *a->mount_sysprop_overrides = 1;\n"
            "    }\n"
            "}\n"
            "static void on_post_app(void *impl, const void *args) { (void)impl; (void)args; }\n"
            "static void on_pre_srv(void *impl, void *args) {\n"
            "    (void)impl;\n"
            "    zx_server_specialize_args_t *s = (zx_server_specialize_args_t *)args;\n"
            "    if (s && s->runtime_flags) *s->runtime_flags |= 0x20;\n"
            "}\n"
            "static void on_post_srv(void *impl, const void *args) { (void)impl; (void)args; }\n"
            "static zx_module_abi_t g_abi = {\n"
            "    .api_version = %d,\n"
            "    .impl = &g_instance,\n"
            "    .preAppSpecialize = on_pre_app,\n"
            "    .postAppSpecialize = on_post_app,\n"
            "    .preServerSpecialize = on_pre_srv,\n"
            "    .postServerSpecialize = on_post_srv,\n"
            "};\n"
            "__attribute__((visibility(\"default\")))\n"
            "void zygisk_module_entry(void *module_abi, void *api_table) {\n"
            "    *(zx_module_abi_t *)module_abi = g_abi;\n"
            "    if (%d <= 3) {\n"
            "        zx_api_table_v1_t *api = (zx_api_table_v1_t *)api_table;\n"
            "        if (api->registerModule(api->impl, (zx_module_abi_t *)module_abi)) {\n"
            "            api->pltHookExclude(\".*\", \"nonexistent_sym\");\n"
            "            (void)api->pltHookCommit();\n"
            "        }\n"
            "    } else {\n"
            "        zx_api_table_v4_t *api = (zx_api_table_v4_t *)api_table;\n"
            "        if (api->registerModule(api->impl, (zx_module_abi_t *)module_abi)) {\n"
            "            api->exemptFd(0);\n"
            "            (void)api->pltHookCommit();\n"
            "        }\n"
            "    }\n"
            "}\n",
            api_ver, api_ver, api_ver, api_ver, api_ver);

    fclose(f);
}

static void test_all_api_versions_v1_to_v5(zx_test_ctx_t *t) {
    for (int ver = 1; ver <= 5; ver++) {
        char src_path[128];
        char so_path[128];
        char cmd[512];
        char mod_name[32];

        snprintf(src_path, sizeof(src_path), "build/tests/mock_mod_v%d.c", ver);
        snprintf(so_path, sizeof(so_path), "build/tests/libmock_mod_v%d.so", ver);
        snprintf(mod_name, sizeof(mod_name), "mock_v%d", ver);

        write_versioned_mock_module(src_path, ver);
        snprintf(cmd, sizeof(cmd),
                 "cc -std=c11 -shared -fPIC -Iinclude %s -o %s", src_path, so_path);
        ZX_ASSERT_EQ_INT(t, system(cmd), 0);

        zx_module_registry_t reg;
        zx_registry_init(&reg, "/tmp", sizeof(void *) == 8);

        int memfd = zx_discovery_create_sealed_memfd(so_path, mod_name);
        ZX_ASSERT_TRUE(t, memfd >= 0);

        ZX_ASSERT_EQ_INT(t, zx_registry_add_from_fd(&reg, mod_name, memfd), ZX_OK);
        ZX_ASSERT_EQ_SIZE(t, reg.count, 1);
        ZX_ASSERT_EQ_INT(t, reg.modules[0].compat.negotiated_api_version, ver);
        ZX_ASSERT_TRUE(t, reg.modules[0].active);

        if (ver == 1) {
            zx_api_table_v1_t *live_v1 = (zx_api_table_v1_t *)&reg.modules[0].api_v4;
            ZX_ASSERT_TRUE(t, live_v1->getModuleDir == NULL);
            ZX_ASSERT_TRUE(t, live_v1->getFlags == NULL);
        }

        zx_canonical_app_args_t app_args;
        memset(&app_args, 0, sizeof(app_args));
        app_args.uid = 10000 + ver;
        zx_registry_on_pre_app_specialize(&reg, &app_args);

        if (ver == 1) {
            ZX_ASSERT_EQ_INT(t, app_args.runtime_flags & 0x10, 0x10);
            ZX_ASSERT_EQ_INT(t, app_args.mount_data_dirs, 0);
            ZX_ASSERT_EQ_INT(t, app_args.mount_sysprop_overrides, 0);
        } else if (ver < 5) {
            ZX_ASSERT_EQ_INT(t, app_args.mount_data_dirs, 1);
            ZX_ASSERT_EQ_INT(t, app_args.mount_sysprop_overrides, 0);
        } else {
            ZX_ASSERT_EQ_INT(t, app_args.mount_sysprop_overrides, 1);
        }

        zx_registry_on_post_app_specialize(&reg, &app_args);

        zx_canonical_server_args_t srv_args;
        memset(&srv_args, 0, sizeof(srv_args));
        srv_args.uid = 1000;
        zx_registry_on_pre_server_specialize(&reg, &srv_args);
        ZX_ASSERT_EQ_INT(t, srv_args.runtime_flags & 0x20, 0x20);
        zx_registry_on_post_server_specialize(&reg, &srv_args);

        zx_registry_unload_all(&reg);
        ZX_ASSERT_EQ_SIZE(t, reg.count, 0);
    }
}

static void test_cpp_module_abi_vtable_compatibility(zx_test_ctx_t *t) {
    /* Verify C++ ModuleBase + REGISTER_ZYGISK_MODULE ABI layout compatibility */
    struct cpp_module_vtable_sim {
        void (*dtor_deleting)(void *self);
        void (*dtor_complete)(void *self);
        void (*preAppSpecialize)(void *self, void *args);
        void (*postAppSpecialize)(void *self, const void *args);
        void (*preServerSpecialize)(void *self, void *args);
        void (*postServerSpecialize)(void *self, const void *args);
    };

    struct cpp_module_instance_sim {
        const struct cpp_module_vtable_sim *vptr;
        int marker;
    };

    struct cpp_module_instance_sim cpp_obj = { .vptr = NULL, .marker = 42 };
    zx_module_abi_t abi = {
        .api_version = ZYGISK_API_VERSION_5,
        .impl = &cpp_obj,
        .preAppSpecialize = (void (*)(void *, void *))1,
        .postAppSpecialize = NULL,
        .preServerSpecialize = NULL,
        .postServerSpecialize = NULL
    };

    zx_compat_module_state_t state;
    ZX_ASSERT_EQ_INT(t, zx_compat_validate_module_abi(&abi, &state), ZX_OK);
    ZX_ASSERT_EQ_INT(t, state.negotiated_api_version, 5);
    ZX_ASSERT_TRUE(t, state.is_valid);

    /* Reject invalid API versions and modules with zero callbacks */
    abi.api_version = 0;
    ZX_ASSERT_EQ_INT(t, zx_compat_validate_module_abi(&abi, &state), ZX_ERR_UNSUPPORTED);
    abi.api_version = 6;
    ZX_ASSERT_EQ_INT(t, zx_compat_validate_module_abi(&abi, &state), ZX_ERR_UNSUPPORTED);

    abi.api_version = ZYGISK_API_VERSION_4;
    abi.preAppSpecialize = NULL;
    ZX_ASSERT_EQ_INT(t, zx_compat_validate_module_abi(&abi, &state), ZX_ERR_INVALID_ARG);
}

int main(void) {
    ZX_TEST_INIT(ctx);
    ZX_RUN_TEST(ctx, test_all_api_versions_v1_to_v5);
    ZX_RUN_TEST(ctx, test_cpp_module_abi_vtable_compatibility);
    ZX_TEST_SUMMARY(ctx);
}
