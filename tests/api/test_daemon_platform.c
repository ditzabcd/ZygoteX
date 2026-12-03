#include "core/common.h"
#include "core/config.h"
#include "internal/daemon_internal.h"
#include "ipc/protocol.h"
#include "platform/android.h"
#include "test_harness.h"
#include "zygisk/api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static void test_proc_inspection_self(zx_test_ctx_t *t) {
    pid_t self = getpid();
    char exe[ZX_MAX_PATH] = {0};
    char comm[64] = {0};

    ZX_ASSERT_EQ_INT(t, zx_proc_get_exe(self, exe, sizeof(exe)), ZX_OK);
    ZX_ASSERT_TRUE(t, exe[0] == '/');

    ZX_ASSERT_EQ_INT(t, zx_proc_get_comm(self, comm, sizeof(comm)), ZX_OK);
    ZX_ASSERT_TRUE(t, comm[0] != '\0');

    ZX_ASSERT_TRUE(t, zx_proc_get_ppid(self) > 0);
    ZX_ASSERT_TRUE(t, zx_proc_get_tracer_pid(self) >= 0);

    char st = zx_proc_get_state(self);
    ZX_ASSERT_TRUE(t, st == 'R' || st == 'S');

    /* Self is a test binary, not a zygote process */
    ZX_ASSERT_FALSE(t, zx_proc_has_zygote_cmdline(self));
    ZX_ASSERT_TRUE(t, zx_proc_has_library_mapped(self, "libc"));
}

static void test_root_backend_helpers(zx_test_ctx_t *t) {
    ZX_ASSERT_EQ_STR(t, zx_root_backend_name(ZX_ROOT_MAGISK), "Magisk");
    ZX_ASSERT_EQ_STR(t, zx_root_backend_name(ZX_ROOT_KERNELSU), "KernelSU");
    ZX_ASSERT_EQ_STR(t, zx_root_backend_name(ZX_ROOT_APATCH), "APatch");
    ZX_ASSERT_EQ_STR(t, zx_root_backend_name(ZX_ROOT_NONE), "None");

    /* UID 0 always has root capability */
    ZX_ASSERT_TRUE(t, zx_root_uid_granted_root(ZX_ROOT_NONE, 0));
    /* System UIDs < 10000 are never marked for denylist unmount */
    ZX_ASSERT_FALSE(t, zx_root_uid_should_umount(ZX_ROOT_KERNELSU, 1000));
}

static void test_daemon_ipc_transaction_roundtrip(zx_test_ctx_t *t) {
    char tmp_dir[] = "/tmp/zygotex_dmn_XXXXXX";
    ZX_ASSERT_NOT_NULL(t, mkdtemp(tmp_dir));

    char work_dir[ZX_MAX_PATH];
    char mods_dir[ZX_MAX_PATH];
    char mod_dir[ZX_MAX_PATH];
    char zyg_dir[ZX_MAX_PATH];
    char so_path[ZX_MAX_PATH];

    snprintf(work_dir, sizeof(work_dir), "%s/work", tmp_dir);
    snprintf(mods_dir, sizeof(mods_dir), "%s/modules", tmp_dir);
    snprintf(mod_dir, sizeof(mod_dir), "%s/modules/demo_mod", tmp_dir);
    snprintf(zyg_dir, sizeof(zyg_dir), "%s/modules/demo_mod/zygisk", tmp_dir);

    const char *abi_name = (sizeof(void *) == 8) ? "arm64-v8a" : "armeabi-v7a";
#if defined(__x86_64__)
    abi_name = "x86_64";
#elif defined(__i386__)
    abi_name = "x86";
#endif
    snprintf(so_path, sizeof(so_path), "%s/modules/demo_mod/zygisk/%s.so", tmp_dir, abi_name);

    mkdir(work_dir, 0755);
    mkdir(mods_dir, 0755);
    mkdir(mod_dir, 0755);
    mkdir(zyg_dir, 0755);

    FILE *fp = fopen(so_path, "wb");
    ZX_ASSERT_NOT_NULL(t, fp);
    ZX_ASSERT_EQ_SIZE(t, fwrite("TESTELF", 1, 7, fp), 7);
    fclose(fp);

    zx_daemon_state_t state;
    ZX_ASSERT_EQ_INT(t, zx_daemon_init(&state, work_dir, mods_dir, sizeof(void *) == 8), ZX_OK);
    ZX_ASSERT_EQ_SIZE(t, state.module_count, 1);

    /* Test READ_MODULES over socketpair (trusted current UID if root, or verify cred check) */
    int sv[2];
    ZX_ASSERT_EQ_INT(t, socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv), 0);

    ZX_ASSERT_EQ_INT(t, zx_ipc_write_u8(sv[0], ZX_IPC_READ_MODULES), ZX_OK);
    zx_status_t h_st = zx_daemon_handle_client(&state, sv[1]);
    if (geteuid() == 0 || geteuid() == 1000) {
        ZX_ASSERT_EQ_INT(t, h_st, ZX_OK);
        size_t mod_cnt = 0;
        char name_buf[64] = {0};
        int recv_mfd = -1;
        ZX_ASSERT_EQ_INT(t, zx_ipc_read_size(sv[0], &mod_cnt), ZX_OK);
        ZX_ASSERT_EQ_SIZE(t, mod_cnt, 1);
        ZX_ASSERT_EQ_INT(t, zx_ipc_read_string(sv[0], name_buf, sizeof(name_buf), NULL), ZX_OK);
        ZX_ASSERT_EQ_STR(t, name_buf, "demo_mod");
        ZX_ASSERT_EQ_INT(t, zx_ipc_recv_fd(sv[0], &recv_mfd), ZX_OK);
        ZX_ASSERT_TRUE(t, recv_mfd >= 0);
        close(recv_mfd);
    } else {
        /* Unprivileged host user is rejected by SO_PEERCRED UID 0/1000 policy */
        ZX_ASSERT_EQ_INT(t, h_st, ZX_ERR_PERMISSION);
    }

    close(sv[0]);
    close(sv[1]);
    zx_daemon_cleanup(&state);

    unlink(so_path);
    rmdir(zyg_dir);
    rmdir(mod_dir);
    rmdir(mods_dir);
    rmdir(work_dir);
    rmdir(tmp_dir);
}

int main(void) {
    ZX_TEST_INIT(ctx);
    ZX_RUN_TEST(ctx, test_proc_inspection_self);
    ZX_RUN_TEST(ctx, test_root_backend_helpers);
    ZX_RUN_TEST(ctx, test_daemon_ipc_transaction_roundtrip);
    ZX_TEST_SUMMARY(ctx);
}
