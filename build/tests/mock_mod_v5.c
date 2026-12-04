#include "zygisk/api.h"
#include <stdbool.h>
#include <stddef.h>
static int g_instance = 5;
static void on_pre_app(void *impl, void *args) {
    (void)impl;
    if (5 == 1) {
        zx_app_specialize_args_v1_t *a = (zx_app_specialize_args_v1_t *)args;
        if (a && a->runtime_flags) *a->runtime_flags |= 0x10;
    } else if (5 < 5) {
        zx_app_specialize_args_v2_t *a = (zx_app_specialize_args_v2_t *)args;
        if (a && a->mount_data_dirs) *a->mount_data_dirs = 1;
    } else {
        zx_app_specialize_args_v5_t *a = (zx_app_specialize_args_v5_t *)args;
        if (a && a->mount_sysprop_overrides) *a->mount_sysprop_overrides = 1;
    }
}
static void on_post_app(void *impl, const void *args) { (void)impl; (void)args; }
static void on_pre_srv(void *impl, void *args) {
    (void)impl;
    zx_server_specialize_args_t *s = (zx_server_specialize_args_t *)args;
    if (s && s->runtime_flags) *s->runtime_flags |= 0x20;
}
static void on_post_srv(void *impl, const void *args) { (void)impl; (void)args; }
static zx_module_abi_t g_abi = {
    .api_version = 5,
    .impl = &g_instance,
    .preAppSpecialize = on_pre_app,
    .postAppSpecialize = on_post_app,
    .preServerSpecialize = on_pre_srv,
    .postServerSpecialize = on_post_srv,
};
__attribute__((visibility("default")))
void zygisk_module_entry(void *module_abi, void *api_table) {
    *(zx_module_abi_t *)module_abi = g_abi;
    if (5 <= 3) {
        zx_api_table_v1_t *api = (zx_api_table_v1_t *)api_table;
        if (api->registerModule(api->impl, (zx_module_abi_t *)module_abi)) {
            api->pltHookExclude(".*", "nonexistent_sym");
            (void)api->pltHookCommit();
        }
    } else {
        zx_api_table_v4_t *api = (zx_api_table_v4_t *)api_table;
        if (api->registerModule(api->impl, (zx_module_abi_t *)module_abi)) {
            api->exemptFd(0);
            (void)api->pltHookCommit();
        }
    }
}
