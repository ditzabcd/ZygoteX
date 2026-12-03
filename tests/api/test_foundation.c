#include <stddef.h>

#include "core/common.h"
#include "core/config.h"
#include "ipc/protocol.h"
#include "platform/android.h"
#include "test_harness.h"
#include "zygisk/api.h"
#include "zygisk/compatibility.h"

static void test_project_identity(zx_test_ctx_t *t) {
    ZX_ASSERT_EQ_STR(t, ZX_PROJECT_NAME, "ZygoteX");
    ZX_ASSERT_EQ_STR(t, ZX_MODULE_ID, "zygotex");
    ZX_ASSERT_EQ_STR(t, ZX_LIB_NAME, "libzygotex.so");
    ZX_ASSERT_EQ_INT(t, ZYGISK_API_VERSION, 5);
}

static void test_zygisk_abi_struct_layouts(zx_test_ctx_t *t) {
    /* Verify pointer-sized field counts across Zygisk API v1, v2..v4, and v5 */
    ZX_ASSERT_EQ_SIZE(t, sizeof(zx_app_specialize_args_v1_t), 10 * sizeof(void *));
    ZX_ASSERT_EQ_SIZE(t, sizeof(zx_app_specialize_args_v2_t), 17 * sizeof(void *));
    ZX_ASSERT_EQ_SIZE(t, sizeof(zx_app_specialize_args_v5_t), 18 * sizeof(void *));

    /* Verify offset continuity so v1/v2 pointers alias the prefix of v5 cleanly */
    ZX_ASSERT_EQ_SIZE(t, offsetof(zx_app_specialize_args_v1_t, app_data_dir),
                      offsetof(zx_app_specialize_args_v5_t, app_data_dir));
    ZX_ASSERT_EQ_SIZE(t, offsetof(zx_app_specialize_args_v2_t, mount_storage_dirs),
                      offsetof(zx_app_specialize_args_v5_t, mount_storage_dirs));

    /* ServerSpecializeArgs layout across all API versions */
    ZX_ASSERT_EQ_SIZE(t, sizeof(zx_server_specialize_args_t), 6 * sizeof(void *));

    /* Module ABI & Host API table layout */
    ZX_ASSERT_EQ_SIZE(t, sizeof(zx_module_abi_t), sizeof(long) + 5 * sizeof(void *));
    ZX_ASSERT_EQ_SIZE(t, sizeof(zx_api_table_v1_t), 10 * sizeof(void *));
    ZX_ASSERT_EQ_SIZE(t, sizeof(zx_api_table_v4_t), 10 * sizeof(void *));
}

static void test_zygisk_process_flags(zx_test_ctx_t *t) {
    ZX_ASSERT_EQ_INT(t, ZX_PROCESS_GRANTED_ROOT, 1u << 0);
    ZX_ASSERT_EQ_INT(t, ZX_PROCESS_ON_DENYLIST, 1u << 1);
    ZX_ASSERT_EQ_INT(t, ZX_PROCESS_IS_MANAGER, 1u << 27);
    ZX_ASSERT_EQ_INT(t, ZX_PROCESS_ROOT_IS_APATCH, 1u << 28);
    ZX_ASSERT_EQ_INT(t, ZX_PROCESS_ROOT_IS_KSU, 1u << 29);
    ZX_ASSERT_EQ_INT(t, ZX_PROCESS_ROOT_IS_MAGISK, 1u << 30);
}

static void test_ipc_opcode_ordering(zx_test_ctx_t *t) {
    ZX_ASSERT_EQ_INT(t, ZX_IPC_PING_HEARTBEAT, 0);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_GET_PROCESS_FLAGS, 1);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_CACHE_MOUNT_NAMESPACE, 2);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_UPDATE_MOUNT_NAMESPACE, 3);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_READ_MODULES, 4);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_REQUEST_COMPANION, 5);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_GET_MODULE_DIR, 6);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_ZYGOTE_RESTART, 7);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_SYSTEM_SERVER_STARTED, 8);
    ZX_ASSERT_EQ_INT(t, ZX_IPC_REFRESH_MODULES, 9);
}

int main(void) {
    ZX_TEST_INIT(ctx);
    ZX_RUN_TEST(ctx, test_project_identity);
    ZX_RUN_TEST(ctx, test_zygisk_abi_struct_layouts);
    ZX_RUN_TEST(ctx, test_zygisk_process_flags);
    ZX_RUN_TEST(ctx, test_ipc_opcode_ordering);
    ZX_TEST_SUMMARY(ctx);
}
