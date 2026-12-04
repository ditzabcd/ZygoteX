#include <elf.h>
#include "core/common.h"
#include "core/config.h"
#include "internal/core_internal.h"
#include "internal/module_internal.h"
#include "ipc/protocol.h"
#include "test_harness.h"
#include "zygisk/api.h"
#include "zygisk/compatibility.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_call_order[16];
static size_t g_call_order_len = 0;

static void record_call(int code) {
    if (g_call_order_len < ZX_ARRAY_LEN(g_call_order)) {
        g_call_order[g_call_order_len++] = code;
    }
}

static void mock_pre_app_v1(void *impl, void *args) {
    int id = *(int *)impl;
    zx_app_specialize_args_v1_t *a = (zx_app_specialize_args_v1_t *)args;
    *a->uid = 10123;
    record_call(id * 10 + 1);
}

static void mock_post_app_v1(void *impl, const void *args) {
    int id = *(int *)impl;
    const zx_app_specialize_args_v1_t *a = (const zx_app_specialize_args_v1_t *)args;
    if (*a->uid == 10123) {
        record_call(id * 10 + 2);
    }
}

static void mock_pre_app_v5(void *impl, void *args) {
    int id = *(int *)impl;
    zx_app_specialize_args_v5_t *a = (zx_app_specialize_args_v5_t *)args;
    *a->mount_sysprop_overrides = 1;
    record_call(id * 10 + 1);
}

static void mock_post_app_v5(void *impl, const void *args) {
    int id = *(int *)impl;
    const zx_app_specialize_args_v5_t *a = (const zx_app_specialize_args_v5_t *)args;
    if (*a->mount_sysprop_overrides == 1) {
        record_call(id * 10 + 2);
    }
}

static void test_compat_api_validation_and_binding(zx_test_ctx_t *t) {
    ZX_ASSERT_FALSE(t, zx_compat_is_api_supported(0));
    ZX_ASSERT_TRUE(t, zx_compat_is_api_supported(1));
    ZX_ASSERT_TRUE(t, zx_compat_is_api_supported(4));
    ZX_ASSERT_TRUE(t, zx_compat_is_api_supported(5));
    ZX_ASSERT_FALSE(t, zx_compat_is_api_supported(6));

    int dummy_impl = 1;
    zx_module_abi_t abi = {
        .api_version = 5,
        .impl = &dummy_impl,
        .preAppSpecialize = mock_pre_app_v5,
        .postAppSpecialize = mock_post_app_v5
    };
    zx_compat_module_state_t state;
    ZX_ASSERT_EQ_INT(t, zx_compat_validate_module_abi(&abi, &state), ZX_OK);
    ZX_ASSERT_TRUE(t, state.is_valid);
    ZX_ASSERT_EQ_INT(t, state.negotiated_api_version, 5);

    abi.api_version = 99;
    ZX_ASSERT_EQ_INT(t, zx_compat_validate_module_abi(&abi, &state), ZX_ERR_UNSUPPORTED);
}

static void test_lifecycle_callback_ordering(zx_test_ctx_t *t) {
    zx_module_registry_t reg;
    zx_registry_init(&reg, "/tmp", sizeof(void *) == 8);

    int impl1 = 1;
    int impl2 = 2;

    reg.modules[0].index = 0;
    snprintf(reg.modules[0].name, sizeof(reg.modules[0].name), "mod_alpha");
    reg.modules[0].abi.api_version = 1;
    reg.modules[0].abi.impl = &impl1;
    reg.modules[0].abi.preAppSpecialize = mock_pre_app_v1;
    reg.modules[0].abi.postAppSpecialize = mock_post_app_v1;
    zx_compat_validate_module_abi(&reg.modules[0].abi, &reg.modules[0].compat);
    reg.modules[0].registered = true;
    reg.modules[0].active = true;

    reg.modules[1].index = 1;
    snprintf(reg.modules[1].name, sizeof(reg.modules[1].name), "mod_beta");
    reg.modules[1].abi.api_version = 5;
    reg.modules[1].abi.impl = &impl2;
    reg.modules[1].abi.preAppSpecialize = mock_pre_app_v5;
    reg.modules[1].abi.postAppSpecialize = mock_post_app_v5;
    zx_compat_validate_module_abi(&reg.modules[1].abi, &reg.modules[1].compat);
    reg.modules[1].registered = true;
    reg.modules[1].active = true;
    reg.count = 2;

    g_call_order_len = 0;
    zx_canonical_app_args_t args;
    memset(&args, 0, sizeof(args));
    args.uid = 1000;

    zx_registry_on_pre_app_specialize(&reg, &args);
    zx_registry_on_post_app_specialize(&reg, &args);

    ZX_ASSERT_EQ_SIZE(t, g_call_order_len, 4);
    ZX_ASSERT_EQ_INT(t, g_call_order[0], 11);
    ZX_ASSERT_EQ_INT(t, g_call_order[1], 21);
    ZX_ASSERT_EQ_INT(t, g_call_order[2], 22);
    ZX_ASSERT_EQ_INT(t, g_call_order[3], 12);
    ZX_ASSERT_EQ_INT(t, args.uid, 10123);
    ZX_ASSERT_EQ_INT(t, args.mount_sysprop_overrides, 1);
}

static void test_ipc_stream_and_fd_passing(zx_test_ctx_t *t) {
    int sv[2];
    ZX_ASSERT_EQ_INT(t, socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv), 0);

    ZX_ASSERT_EQ_INT(t, zx_ipc_write_u8(sv[0], ZX_IPC_READ_MODULES), ZX_OK);
    ZX_ASSERT_EQ_INT(t, zx_ipc_write_u32(sv[0], 0x12345678u), ZX_OK);
    ZX_ASSERT_EQ_INT(t, zx_ipc_write_string(sv[0], "zygotex-test-module"), ZX_OK);

    int pipe_fds[2];
    ZX_ASSERT_EQ_INT(t, pipe(pipe_fds), 0);
    const char *payload = "fd-ok";
    ZX_ASSERT_EQ_INT(t, zx_ipc_write_full(pipe_fds[1], payload, 5), ZX_OK);
    close(pipe_fds[1]);

    ZX_ASSERT_EQ_INT(t, zx_ipc_send_fd(sv[0], pipe_fds[0]), ZX_OK);
    close(pipe_fds[0]);

    uint8_t op = 0;
    uint32_t val = 0;
    char str_buf[64];
    int recv_pipe = -1;
    char recv_data[8] = {0};

    ZX_ASSERT_EQ_INT(t, zx_ipc_read_u8(sv[1], &op), ZX_OK);
    ZX_ASSERT_EQ_INT(t, op, ZX_IPC_READ_MODULES);
    ZX_ASSERT_EQ_INT(t, zx_ipc_read_u32(sv[1], &val), ZX_OK);
    ZX_ASSERT_EQ_INT(t, val, 0x12345678u);
    ZX_ASSERT_EQ_INT(t, zx_ipc_read_string(sv[1], str_buf, sizeof(str_buf), NULL), ZX_OK);
    ZX_ASSERT_EQ_STR(t, str_buf, "zygotex-test-module");
    ZX_ASSERT_EQ_INT(t, zx_ipc_recv_fd(sv[1], &recv_pipe), ZX_OK);
    ZX_ASSERT_TRUE(t, recv_pipe >= 0);
    ZX_ASSERT_EQ_INT(t, zx_ipc_read_full(recv_pipe, recv_data, 5), ZX_OK);
    ZX_ASSERT_EQ_STR(t, recv_data, "fd-ok");

    zx_peer_cred_t cred;
    ZX_ASSERT_EQ_INT(t, zx_ipc_get_peer_cred(sv[1], &cred), ZX_OK);
    ZX_ASSERT_EQ_INT(t, cred.pid, getpid());

    close(recv_pipe);
    close(sv[0]);
    close(sv[1]);
}

static void test_elf_parser_self(zx_test_ctx_t *t) {
    zx_elf_image_t img;
    ZX_ASSERT_EQ_INT(t, zx_elf_open_by_path("/proc/self/exe", 0, &img), ZX_OK);
    ZX_ASSERT_NOT_NULL(t, img.ehdr);
    void *sym = zx_elf_find_symbol(&img, "main");
    ZX_ASSERT_NOT_NULL(t, sym);
    ZX_ASSERT_NULL(t, zx_elf_find_symbol(&img, "nonexistent_zygotex_symbol_xyz"));
    zx_elf_close(&img);
}

static void test_discovery_and_sealed_memfd(zx_test_ctx_t *t) {
    char tmp_dir[] = "/tmp/zygotex_disc_XXXXXX";
    ZX_ASSERT_NOT_NULL(t, mkdtemp(tmp_dir));

    char mod_a[ZX_MAX_PATH], mod_b[ZX_MAX_PATH], sub_a[ZX_MAX_PATH], sub_b[ZX_MAX_PATH];
    char so_a[ZX_MAX_PATH], so_b[ZX_MAX_PATH], dis_b[ZX_MAX_PATH];

    snprintf(mod_a, sizeof(mod_a), "%s/alpha", tmp_dir);
    snprintf(mod_b, sizeof(mod_b), "%s/beta", tmp_dir);
    snprintf(sub_a, sizeof(sub_a), "%s/alpha/zygisk", tmp_dir);
    snprintf(sub_b, sizeof(sub_b), "%s/beta/zygisk", tmp_dir);
    snprintf(so_a, sizeof(so_a), "%s/alpha/zygisk/arm64-v8a.so", tmp_dir);
    snprintf(so_b, sizeof(so_b), "%s/beta/zygisk/arm64-v8a.so", tmp_dir);
    snprintf(dis_b, sizeof(dis_b), "%s/beta/disable", tmp_dir);

    mkdir(mod_a, 0755);
    mkdir(mod_b, 0755);
    mkdir(sub_a, 0755);
    mkdir(sub_b, 0755);

    Elf64_Ehdr ehdr;
    memset(&ehdr, 0, sizeof(ehdr));
    memcpy(ehdr.e_ident, ELFMAG, SELFMAG);
    ehdr.e_ident[EI_CLASS] = ELFCLASS64;
    ehdr.e_ident[EI_DATA] = ELFDATA2LSB;
    ehdr.e_ident[EI_VERSION] = EV_CURRENT;
    ehdr.e_type = ET_DYN;
    ehdr.e_machine = EM_AARCH64;
    ehdr.e_version = EV_CURRENT;

    FILE *fa = fopen(so_a, "wb");
    ZX_ASSERT_NOT_NULL(t, fa);
    ZX_ASSERT_EQ_SIZE(t, fwrite(&ehdr, 1, sizeof(ehdr), fa), sizeof(ehdr));
    fclose(fa);

    FILE *fb = fopen(so_b, "wb");
    ZX_ASSERT_NOT_NULL(t, fb);
    ZX_ASSERT_EQ_SIZE(t, fwrite(&ehdr, 1, sizeof(ehdr), fb), sizeof(ehdr));
    fclose(fb);

    FILE *fd = fopen(dis_b, "wb");
    ZX_ASSERT_NOT_NULL(t, fd);
    fclose(fd);

    zx_discovered_module_t list[8];
    size_t count = 0;
    ZX_ASSERT_EQ_INT(t, zx_discovery_scan_dir(tmp_dir, "arm64-v8a", false, list, 8, &count), ZX_OK);
    ZX_ASSERT_EQ_SIZE(t, count, 1);
    ZX_ASSERT_EQ_STR(t, list[0].name, "alpha");

    int mfd = zx_discovery_create_sealed_memfd(so_a, "alpha");
    ZX_ASSERT_TRUE(t, mfd >= 0);

    ssize_t w = write(mfd, "X", 1);
    ZX_ASSERT_EQ_INT(t, w, -1);
    close(mfd);

    unlink(dis_b);
    unlink(so_b);
    unlink(so_a);
    rmdir(sub_b);
    rmdir(sub_a);
    rmdir(mod_b);
    rmdir(mod_a);
    rmdir(tmp_dir);
}

int main(void) {
    ZX_TEST_INIT(ctx);
    ZX_RUN_TEST(ctx, test_compat_api_validation_and_binding);
    ZX_RUN_TEST(ctx, test_lifecycle_callback_ordering);
    ZX_RUN_TEST(ctx, test_ipc_stream_and_fd_passing);
    ZX_RUN_TEST(ctx, test_elf_parser_self);
    ZX_RUN_TEST(ctx, test_discovery_and_sealed_memfd);
    ZX_TEST_SUMMARY(ctx);
}
