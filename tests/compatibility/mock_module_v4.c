#include "core/common.h"
#include "zygisk/api.h"
#include <unistd.h>

static void *g_my_impl = (void *)0x4242;

static void mock_pre_app(void *impl, void *args) {
    (void)impl;
    zx_app_specialize_args_v5_t *a = (zx_app_specialize_args_v5_t *)args;
    if (a->mount_sysprop_overrides != NULL) {
        *a->mount_sysprop_overrides = 1;
    }
}

static void mock_post_app(void *impl, const void *args) {
    (void)impl;
    (void)args;
}

ZX_EXPORT void zygisk_module_entry(void *module_abi, void *api_table) {
    zx_module_abi_t *abi = (zx_module_abi_t *)module_abi;
    zx_api_table_v4_t *api = (zx_api_table_v4_t *)api_table;

    abi->api_version = ZYGISK_API_VERSION_5;
    abi->impl = g_my_impl;
    abi->preAppSpecialize = mock_pre_app;
    abi->postAppSpecialize = mock_post_app;

    if (api != NULL && api->registerModule != NULL) {
        api->registerModule(api->impl, abi);
    }
}

ZX_EXPORT void zygisk_companion_entry(int client_fd) {
    char buf[16] = "companion-ok";
    write(client_fd, buf, sizeof(buf));
    close(client_fd);
}
