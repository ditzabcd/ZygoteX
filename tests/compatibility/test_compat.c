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

static void test_mock_module_loading_and_lifecycle(zx_test_ctx_t *t) {
    int rc = system("cc -std=c11 -shared -fPIC -Iinclude tests/compatibility/mock_module_v4.c -o build/tests/libmock_module.so");
    ZX_ASSERT_EQ_INT(t, rc, 0);

    zx_module_registry_t reg;
    zx_registry_init(&reg, "/tmp", sizeof(void *) == 8);

    int memfd = zx_discovery_create_sealed_memfd("build/tests/libmock_module.so", "mock_mod");
    ZX_ASSERT_TRUE(t, memfd >= 0);

    ZX_ASSERT_EQ_INT(t, zx_registry_add_from_fd(&reg, "mock_mod", memfd), ZX_OK);
    ZX_ASSERT_EQ_SIZE(t, reg.count, 1);
    ZX_ASSERT_EQ_INT(t, reg.modules[0].compat.negotiated_api_version, 5);
    ZX_ASSERT_TRUE(t, reg.modules[0].active);

    zx_canonical_app_args_t args;
    memset(&args, 0, sizeof(args));
    args.uid = 10000;

    zx_registry_on_pre_app_specialize(&reg, &args);
    ZX_ASSERT_EQ_INT(t, args.mount_sysprop_overrides, 1);

    zx_registry_on_post_app_specialize(&reg, &args);

    zx_registry_unload_all(&reg);
    ZX_ASSERT_EQ_SIZE(t, reg.count, 0);
}

int main(void) {
    ZX_TEST_INIT(ctx);
    ZX_RUN_TEST(ctx, test_mock_module_loading_and_lifecycle);
    ZX_TEST_SUMMARY(ctx);
}
