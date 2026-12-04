#include "internal/module_internal.h"

#include <dirent.h>
#include <elf.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001U
#endif
#ifndef MFD_ALLOW_SEALING
#define MFD_ALLOW_SEALING 0x0002U
#endif
#ifndef F_ADD_SEALS
#define F_ADD_SEALS 1033
#endif
#ifndef F_SEAL_SEAL
#define F_SEAL_SEAL 0x0001
#define F_SEAL_SHRINK 0x0002
#define F_SEAL_GROW 0x0004
#define F_SEAL_WRITE 0x0008
#endif

static bool path_exists(const char *path) {
    return access(path, F_OK) == 0;
}

static bool dir_exists(const char *path) {
    struct stat st;
    return (stat(path, &st) == 0) && S_ISDIR(st.st_mode);
}

const char *zx_module_status_name(zx_module_status_t status) {
    switch (status) {
        case ZX_MOD_STATUS_DISCOVERED:
            return "discovered";
        case ZX_MOD_STATUS_DISABLED:
            return "disabled";
        case ZX_MOD_STATUS_REMOVED:
            return "removed";
        case ZX_MOD_STATUS_NO_ZYGISK:
            return "no_zygisk";
        case ZX_MOD_STATUS_ABI_MISMATCH:
            return "abi_mismatch";
        case ZX_MOD_STATUS_INVALID_LIB:
            return "invalid_lib";
        case ZX_MOD_STATUS_LOAD_FAILED:
            return "load_failed";
        case ZX_MOD_STATUS_READY:
            return "ready";
        case ZX_MOD_STATUS_REGISTERED:
            return "registered";
        default:
            return "unknown";
    }
}

zx_module_status_t zx_discovery_validate_elf_for_abi(const char *so_path, const char *abi_name) {
    if (so_path == NULL || abi_name == NULL) {
        return ZX_MOD_STATUS_INVALID_LIB;
    }

    uint8_t expected_class = 0;
    uint16_t expected_machine = 0;

    if (strcmp(abi_name, "arm64-v8a") == 0) {
        expected_class = ELFCLASS64;
        expected_machine = EM_AARCH64;
    } else if (strcmp(abi_name, "armeabi-v7a") == 0) {
        expected_class = ELFCLASS32;
        expected_machine = EM_ARM;
    } else if (strcmp(abi_name, "x86_64") == 0) {
        expected_class = ELFCLASS64;
        expected_machine = EM_X86_64;
    } else if (strcmp(abi_name, "x86") == 0) {
        expected_class = ELFCLASS32;
        expected_machine = EM_386;
    } else {
        return ZX_MOD_STATUS_ABI_MISMATCH;
    }

    struct stat st;
    if (stat(so_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return ZX_MOD_STATUS_ABI_MISMATCH;
    }
    if (st.st_size < (off_t)sizeof(Elf32_Ehdr)) {
        return ZX_MOD_STATUS_INVALID_LIB;
    }

    int fd = open(so_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return ZX_MOD_STATUS_LOAD_FAILED;
    }

    uint8_t hdr[sizeof(Elf64_Ehdr)];
    memset(hdr, 0, sizeof(hdr));
    ssize_t n = read(fd, hdr, sizeof(hdr));
    close(fd);

    if (n < (ssize_t)sizeof(Elf32_Ehdr)) {
        return ZX_MOD_STATUS_INVALID_LIB;
    }

    if (memcmp(hdr, ELFMAG, SELFMAG) != 0) {
        return ZX_MOD_STATUS_INVALID_LIB;
    }

    if (hdr[EI_DATA] != ELFDATA2LSB || hdr[EI_VERSION] != EV_CURRENT) {
        return ZX_MOD_STATUS_INVALID_LIB;
    }

    uint16_t e_type = 0;
    uint16_t e_machine = 0;
    memcpy(&e_type, hdr + offsetof(Elf32_Ehdr, e_type), sizeof(e_type));
    memcpy(&e_machine, hdr + offsetof(Elf32_Ehdr, e_machine), sizeof(e_machine));

    if (e_type != ET_DYN) {
        return ZX_MOD_STATUS_INVALID_LIB;
    }

    if (hdr[EI_CLASS] != expected_class || e_machine != expected_machine) {
        return ZX_MOD_STATUS_ABI_MISMATCH;
    }

    if (expected_class == ELFCLASS64 && n < (ssize_t)sizeof(Elf64_Ehdr)) {
        return ZX_MOD_STATUS_INVALID_LIB;
    }

    return ZX_MOD_STATUS_READY;
}

static int compare_report_entries(const void *a, const void *b) {
    const zx_module_report_entry_t *ma = (const zx_module_report_entry_t *)a;
    const zx_module_report_entry_t *mb = (const zx_module_report_entry_t *)b;
    return strcmp(ma->name, mb->name);
}

zx_status_t zx_discovery_scan_detailed(const char *modules_dir, const char *abi_name,
                                       bool ignore_disable,
                                       zx_module_report_entry_t *out_reports,
                                       size_t max_reports, size_t *out_report_count) {
    if (modules_dir == NULL || abi_name == NULL ||
        out_reports == NULL || out_report_count == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    *out_report_count = 0;

    DIR *dir = opendir(modules_dir);
    if (dir == NULL) {
        if (errno == ENOENT) {
            return ZX_OK;
        }
        return ZX_ERR_IO;
    }

    size_t count = 0;
    struct dirent *ent = NULL;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.') {
            continue;
        }
        if (strcmp(ent->d_name, ZX_MODULE_ID) == 0) {
            continue;
        }
        size_t name_len = strlen(ent->d_name);
        if (name_len >= ZX_MAX_MODULE_NAME) {
            continue;
        }

        char mod_root[ZX_MAX_PATH];
        int rn = snprintf(mod_root, sizeof(mod_root), "%s/%s", modules_dir, ent->d_name);
        if (rn < 0 || (size_t)rn >= sizeof(mod_root) || !dir_exists(mod_root)) {
            continue;
        }

        if (count >= max_reports) {
            LOGW("module report limit (%zu) reached; skipping '%s'", max_reports, ent->d_name);
            break;
        }

        zx_module_report_entry_t *rep = &out_reports[count];
        memset(rep, 0, sizeof(*rep));
        memcpy(rep->name, ent->d_name, name_len + 1);
        rep->status = ZX_MOD_STATUS_DISCOVERED;

        char check_path[ZX_MAX_PATH + 32];
        int cn = snprintf(check_path, sizeof(check_path), "%s/remove", mod_root);
        if (cn > 0 && (size_t)cn < sizeof(check_path) && path_exists(check_path)) {
            rep->status = ZX_MOD_STATUS_REMOVED;
            count++;
            continue;
        }

        if (!ignore_disable) {
            cn = snprintf(check_path, sizeof(check_path), "%s/disable", mod_root);
            if (cn > 0 && (size_t)cn < sizeof(check_path) && path_exists(check_path)) {
                rep->status = ZX_MOD_STATUS_DISABLED;
                count++;
                continue;
            }
        }

        char zygisk_dir[ZX_MAX_PATH + 32];
        int zn = snprintf(zygisk_dir, sizeof(zygisk_dir), "%s/%s", mod_root, ZX_ZYGISK_SUBDIR);
        if (zn < 0 || (size_t)zn >= sizeof(zygisk_dir) || !dir_exists(zygisk_dir)) {
            rep->status = ZX_MOD_STATUS_NO_ZYGISK;
            count++;
            continue;
        }

        int sn = snprintf(rep->so_path, sizeof(rep->so_path), "%s/%s/%s/%s.so",
                          modules_dir, ent->d_name, ZX_ZYGISK_SUBDIR, abi_name);
        if (sn < 0 || (size_t)sn >= sizeof(rep->so_path)) {
            rep->status = ZX_MOD_STATUS_INVALID_LIB;
            count++;
            continue;
        }

        rep->status = zx_discovery_validate_elf_for_abi(rep->so_path, abi_name);
        count++;
    }
    closedir(dir);

    if (count > 1) {
        qsort(out_reports, count, sizeof(zx_module_report_entry_t), compare_report_entries);
    }

    *out_report_count = count;
    return ZX_OK;
}

zx_status_t zx_discovery_scan_dir(const char *modules_dir, const char *abi_name,
                                  bool ignore_disable, zx_discovered_module_t *out_list,
                                  size_t max_count, size_t *out_count) {
    if (modules_dir == NULL || abi_name == NULL || out_list == NULL || out_count == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    *out_count = 0;

    zx_module_report_entry_t reports[ZX_MAX_MODULES];
    size_t report_count = 0;
    zx_status_t st = zx_discovery_scan_detailed(modules_dir, abi_name, ignore_disable,
                                                reports, ZX_MAX_MODULES, &report_count);
    if (st != ZX_OK) {
        return st;
    }

    size_t ready_count = 0;
    for (size_t i = 0; i < report_count; i++) {
        if (reports[i].status != ZX_MOD_STATUS_READY) {
            continue;
        }
        if (ready_count >= max_count) {
            break;
        }
        memcpy(out_list[ready_count].name, reports[i].name,
               sizeof(out_list[ready_count].name));
        out_list[ready_count].name[sizeof(out_list[ready_count].name) - 1] = '\0';

        memcpy(out_list[ready_count].so_path, reports[i].so_path,
               sizeof(out_list[ready_count].so_path));
        out_list[ready_count].so_path[sizeof(out_list[ready_count].so_path) - 1] = '\0';
        ready_count++;
    }

    *out_count = ready_count;
    return ZX_OK;
}

int zx_discovery_create_sealed_memfd(const char *so_path, const char *memfd_name) {
    if (so_path == NULL || so_path[0] == '\0') {
        return -1;
    }

    int src_fd = open(so_path, O_RDONLY | O_CLOEXEC);
    if (src_fd < 0) {
        return -1;
    }

    const char *label = (memfd_name != NULL && memfd_name[0] != '\0') ? memfd_name : "zygotex-mod";
    int mfd = (int)syscall(SYS_memfd_create, label, MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (mfd < 0) {
        close(src_fd);
        return -1;
    }

    uint8_t buf[16384];
    for (;;) {
        ssize_t r = read(src_fd, buf, sizeof(buf));
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            close(src_fd);
            close(mfd);
            return -1;
        }
        if (r == 0) {
            break;
        }

        size_t off = 0;
        while (off < (size_t)r) {
            ssize_t w = write(mfd, buf + off, (size_t)r - off);
            if (w < 0) {
                if (errno == EINTR) {
                    continue;
                }
                close(src_fd);
                close(mfd);
                return -1;
            }
            off += (size_t)w;
        }
    }
    close(src_fd);

    if (lseek(mfd, 0, SEEK_SET) < 0) {
        close(mfd);
        return -1;
    }

    int seals = F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE;
    if (fcntl(mfd, F_ADD_SEALS, seals) != 0) {
        LOGD("memfd sealing skipped for %s: %s", so_path, strerror(errno));
    }

    return mfd;
}
