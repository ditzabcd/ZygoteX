#include "internal/module_internal.h"

#include <dirent.h>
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

static int compare_discovered_modules(const void *a, const void *b) {
    const zx_discovered_module_t *ma = (const zx_discovered_module_t *)a;
    const zx_discovered_module_t *mb = (const zx_discovered_module_t *)b;
    return strcmp(ma->name, mb->name);
}

zx_status_t zx_discovery_scan_dir(const char *modules_dir, const char *abi_name,
                                  bool ignore_disable, zx_discovered_module_t *out_list,
                                  size_t max_count, size_t *out_count) {
    if (modules_dir == NULL || abi_name == NULL || out_list == NULL || out_count == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    *out_count = 0;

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
        if (strlen(ent->d_name) >= ZX_MAX_MODULE_NAME) {
            continue;
        }

        char marker_path[ZX_MAX_PATH];
        snprintf(marker_path, sizeof(marker_path), "%s/%s/remove", modules_dir, ent->d_name);
        if (path_exists(marker_path)) {
            continue;
        }

        if (!ignore_disable) {
            snprintf(marker_path, sizeof(marker_path), "%s/%s/disable", modules_dir, ent->d_name);
            if (path_exists(marker_path)) {
                continue;
            }
        }

        char so_path[ZX_MAX_PATH];
        int n = snprintf(so_path, sizeof(so_path), "%s/%s/%s/%s.so",
                         modules_dir, ent->d_name, ZX_ZYGISK_SUBDIR, abi_name);
        if (n < 0 || (size_t)n >= sizeof(so_path)) {
            continue;
        }

        struct stat st;
        if (stat(so_path, &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }

        if (count >= max_count) {
            LOGW("module limit (%zu) reached; skipping '%s'", max_count, ent->d_name);
            break;
        }

        snprintf(out_list[count].name, sizeof(out_list[count].name), "%s", ent->d_name);
        snprintf(out_list[count].so_path, sizeof(out_list[count].so_path), "%s", so_path);
        count++;
    }
    closedir(dir);

    if (count > 1) {
        qsort(out_list, count, sizeof(zx_discovered_module_t), compare_discovered_modules);
    }

    *out_count = count;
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
