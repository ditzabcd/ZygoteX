#include "core/common.h"
#include "core/config.h"
#include "internal/daemon_internal.h"
#include "internal/module_internal.h"
#include "ipc/protocol.h"
#include "platform/android.h"
#include "test_harness.h"
#include "zygisk/api.h"

#include <elf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static void write_synthetic_elf(const char *path, uint8_t elf_class, uint16_t machine) {
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        return;
    }
    if (elf_class == ELFCLASS64) {
        Elf64_Ehdr ehdr;
        memset(&ehdr, 0, sizeof(ehdr));
        memcpy(ehdr.e_ident, ELFMAG, SELFMAG);
        ehdr.e_ident[EI_CLASS] = ELFCLASS64;
        ehdr.e_ident[EI_DATA] = ELFDATA2LSB;
        ehdr.e_ident[EI_VERSION] = EV_CURRENT;
        ehdr.e_type = ET_DYN;
        ehdr.e_machine = machine;
        ehdr.e_version = EV_CURRENT;
        fwrite(&ehdr, 1, sizeof(ehdr), fp);
    } else {
        Elf32_Ehdr ehdr;
        memset(&ehdr, 0, sizeof(ehdr));
        memcpy(ehdr.e_ident, ELFMAG, SELFMAG);
        ehdr.e_ident[EI_CLASS] = ELFCLASS32;
        ehdr.e_ident[EI_DATA] = ELFDATA2LSB;
        ehdr.e_ident[EI_VERSION] = EV_CURRENT;
        ehdr.e_type = ET_DYN;
        ehdr.e_machine = machine;
        ehdr.e_version = EV_CURRENT;
        fwrite(&ehdr, 1, sizeof(ehdr), fp);
    }
    fclose(fp);
}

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

    ZX_ASSERT_FALSE(t, zx_proc_has_zygote_cmdline(self));
    ZX_ASSERT_TRUE(t, zx_proc_has_library_mapped(self, "libc"));
}

static void test_root_backend_helpers(zx_test_ctx_t *t) {
    ZX_ASSERT_EQ_STR(t, zx_root_backend_name(ZX_ROOT_MAGISK), "Magisk");
    ZX_ASSERT_EQ_STR(t, zx_root_backend_name(ZX_ROOT_KERNELSU), "KernelSU");
    ZX_ASSERT_EQ_STR(t, zx_root_backend_name(ZX_ROOT_APATCH), "APatch");
    ZX_ASSERT_EQ_STR(t, zx_root_backend_name(ZX_ROOT_NONE), "None");

    ZX_ASSERT_TRUE(t, zx_root_uid_granted_root(ZX_ROOT_NONE, 0));
    ZX_ASSERT_FALSE(t, zx_root_uid_should_umount(ZX_ROOT_KERNELSU, 1000));
}

static void test_granular_module_discovery_and_elf_validation(zx_test_ctx_t *t) {
    char tmp_dir[] = "/tmp/zygotex_scan_XXXXXX";
    ZX_ASSERT_NOT_NULL(t, mkdtemp(tmp_dir));

    char path_buf[ZX_MAX_PATH];

    /* 1. Valid arm64-v8a module */
    snprintf(path_buf, sizeof(path_buf), "%s/valid_mod", tmp_dir);
    mkdir(path_buf, 0755);
    snprintf(path_buf, sizeof(path_buf), "%s/valid_mod/zygisk", tmp_dir);
    mkdir(path_buf, 0755);
    snprintf(path_buf, sizeof(path_buf), "%s/valid_mod/zygisk/arm64-v8a.so", tmp_dir);
    write_synthetic_elf(path_buf, ELFCLASS64, EM_AARCH64);

    /* 2. Corrupt library module */
    snprintf(path_buf, sizeof(path_buf), "%s/corrupt_mod", tmp_dir);
    mkdir(path_buf, 0755);
    snprintf(path_buf, sizeof(path_buf), "%s/corrupt_mod/zygisk", tmp_dir);
    mkdir(path_buf, 0755);
    snprintf(path_buf, sizeof(path_buf), "%s/corrupt_mod/zygisk/arm64-v8a.so", tmp_dir);
    FILE *fp = fopen(path_buf, "wb");
    ZX_ASSERT_NOT_NULL(t, fp);
    fwrite("NOT_ELF", 1, 7, fp);
    fclose(fp);

    /* 3. ABI mismatch module (x86 ELF placed as arm64-v8a.so) */
    snprintf(path_buf, sizeof(path_buf), "%s/wrong_abi_mod", tmp_dir);
    mkdir(path_buf, 0755);
    snprintf(path_buf, sizeof(path_buf), "%s/wrong_abi_mod/zygisk", tmp_dir);
    mkdir(path_buf, 0755);
    snprintf(path_buf, sizeof(path_buf), "%s/wrong_abi_mod/zygisk/arm64-v8a.so", tmp_dir);
    write_synthetic_elf(path_buf, ELFCLASS32, EM_386);

    /* 4. Disabled module */
    snprintf(path_buf, sizeof(path_buf), "%s/disabled_mod", tmp_dir);
    mkdir(path_buf, 0755);
    snprintf(path_buf, sizeof(path_buf), "%s/disabled_mod/disable", tmp_dir);
    fp = fopen(path_buf, "wb");
    ZX_ASSERT_NOT_NULL(t, fp);
    fclose(fp);

    /* 5. Self directory (zygotex) must be skipped */
    snprintf(path_buf, sizeof(path_buf), "%s/zygotex", tmp_dir);
    mkdir(path_buf, 0755);

    zx_module_report_entry_t reports[16];
    size_t count = 0;
    ZX_ASSERT_EQ_INT(t, zx_discovery_scan_detailed(tmp_dir, "arm64-v8a", false,
                                                   reports, 16, &count), ZX_OK);
    ZX_ASSERT_EQ_SIZE(t, count, 4);

    /* Sorted alphabetically: corrupt_mod, disabled_mod, valid_mod, wrong_abi_mod */
    ZX_ASSERT_EQ_STR(t, reports[0].name, "corrupt_mod");
    ZX_ASSERT_EQ_INT(t, reports[0].status, ZX_MOD_STATUS_INVALID_LIB);

    ZX_ASSERT_EQ_STR(t, reports[1].name, "disabled_mod");
    ZX_ASSERT_EQ_INT(t, reports[1].status, ZX_MOD_STATUS_DISABLED);

    ZX_ASSERT_EQ_STR(t, reports[2].name, "valid_mod");
    ZX_ASSERT_EQ_INT(t, reports[2].status, ZX_MOD_STATUS_READY);

    ZX_ASSERT_EQ_STR(t, reports[3].name, "wrong_abi_mod");
    ZX_ASSERT_EQ_INT(t, reports[3].status, ZX_MOD_STATUS_ABI_MISMATCH);

    /* Cleanup */
    char rm_cmd[ZX_MAX_PATH + 32];
    snprintf(rm_cmd, sizeof(rm_cmd), "rm -rf %s", tmp_dir);
    ZX_ASSERT_EQ_INT(t, system(rm_cmd), 0);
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
    uint8_t elf_class = (sizeof(void *) == 8) ? ELFCLASS64 : ELFCLASS32;
    uint16_t machine = (sizeof(void *) == 8) ? EM_AARCH64 : EM_ARM;
#if defined(__x86_64__)
    abi_name = "x86_64";
    elf_class = ELFCLASS64;
    machine = EM_X86_64;
#elif defined(__i386__)
    abi_name = "x86";
    elf_class = ELFCLASS32;
    machine = EM_386;
#endif
    snprintf(so_path, sizeof(so_path), "%s/modules/demo_mod/zygisk/%s.so", tmp_dir, abi_name);

    mkdir(work_dir, 0755);
    mkdir(mods_dir, 0755);
    mkdir(mod_dir, 0755);
    mkdir(zyg_dir, 0755);

    write_synthetic_elf(so_path, elf_class, machine);

    zx_daemon_state_t state;
    ZX_ASSERT_EQ_INT(t, zx_daemon_init(&state, work_dir, mods_dir, sizeof(void *) == 8), ZX_OK);
    ZX_ASSERT_EQ_SIZE(t, state.module_count, 1);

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
        ZX_ASSERT_EQ_INT(t, h_st, ZX_ERR_PERMISSION);
    }

    close(sv[0]);
    close(sv[1]);
    zx_daemon_cleanup(&state);

    char rm_cmd[ZX_MAX_PATH + 32];
    snprintf(rm_cmd, sizeof(rm_cmd), "rm -rf %s", tmp_dir);
    ZX_ASSERT_EQ_INT(t, system(rm_cmd), 0);
}

int main(void) {
    ZX_TEST_INIT(ctx);
    ZX_RUN_TEST(ctx, test_proc_inspection_self);
    ZX_RUN_TEST(ctx, test_root_backend_helpers);
    ZX_RUN_TEST(ctx, test_granular_module_discovery_and_elf_validation);
    ZX_RUN_TEST(ctx, test_daemon_ipc_transaction_roundtrip);
    ZX_TEST_SUMMARY(ctx);
}
