#include "platform/android.h"
#include "core/config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define KSU_INSTALL_MAGIC1 0xDEADBEEFu
#define KSU_INSTALL_MAGIC2 0xCAFEBABEu
#define KSU_CMD_GET_VERSION 2

static int probe_ksu_version(void) {
    unsigned int version = 0;
    unsigned int flags = 0;
    prctl((int)KSU_INSTALL_MAGIC1, KSU_CMD_GET_VERSION, &version, &flags, 0);
    return (int)version;
}

static bool dir_exists(const char *path) {
    struct stat st;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
}

zx_root_backend_t zx_root_detect(void) {
    int ksu_ver = probe_ksu_version();
    bool has_ksu = (ksu_ver > 0) || dir_exists("/data/adb/ksu");
    bool has_apatch = dir_exists("/data/adb/ap");
    bool has_magisk = dir_exists("/data/adb/magisk") || (access("/sbin/magisk", X_OK) == 0) ||
                      (access("/system/bin/magisk", X_OK) == 0);

    int detected = (has_ksu ? 1 : 0) + (has_apatch ? 1 : 0) + (has_magisk ? 1 : 0);
    if (detected > 1) {
        return ZX_ROOT_MULTIPLE;
    }
    if (has_ksu) {
        if (ksu_ver > 0 && ksu_ver < ZX_MIN_KSU_VERSION) {
            return ZX_ROOT_TOO_OLD;
        }
        return ZX_ROOT_KERNELSU;
    }
    if (has_apatch) {
        return ZX_ROOT_APATCH;
    }
    if (has_magisk) {
        return ZX_ROOT_MAGISK;
    }
    return ZX_ROOT_NONE;
}

const char *zx_root_backend_name(zx_root_backend_t backend) {
    switch (backend) {
        case ZX_ROOT_MAGISK:
            return "Magisk";
        case ZX_ROOT_KERNELSU:
            return "KernelSU";
        case ZX_ROOT_APATCH:
            return "APatch";
        case ZX_ROOT_TOO_OLD:
            return "Unsupported (Too Old)";
        case ZX_ROOT_MULTIPLE:
            return "Unsupported (Multiple Root Implementations)";
        case ZX_ROOT_NONE:
        default:
            return "None";
    }
}

bool zx_root_uid_granted_root(zx_root_backend_t backend, uid_t uid) {
    if (uid == 0) {
        return true;
    }
    if (backend == ZX_ROOT_KERNELSU) {
        unsigned int result = 0;
        bool granted = false;
        /* KSU_CMD_UID_GRANTED_ROOT = 12 */
        prctl((int)KSU_INSTALL_MAGIC1, 12, (unsigned long)uid, &granted, &result);
        return granted;
    }
    return false;
}

bool zx_root_uid_should_umount(zx_root_backend_t backend, uid_t uid) {
    if (uid < 10000) {
        return false;
    }
    if (backend == ZX_ROOT_KERNELSU) {
        unsigned int result = 0;
        bool should_umount = false;
        /* KSU_CMD_UID_SHOULD_UMOUNT = 13 */
        prctl((int)KSU_INSTALL_MAGIC1, 13, (unsigned long)uid, &should_umount, &result);
        return should_umount;
    }
    return false;
}

bool zx_root_uid_is_manager(zx_root_backend_t backend, uid_t uid) {
    if (uid < 10000) {
        return false;
    }
    const char *pkg_path = NULL;
    if (backend == ZX_ROOT_KERNELSU) {
        pkg_path = "/data/user_de/0/me.weishu.kernelsu";
    } else if (backend == ZX_ROOT_APATCH) {
        pkg_path = "/data/user_de/0/me.bmax.apatch";
    } else if (backend == ZX_ROOT_MAGISK) {
        pkg_path = "/data/user_de/0/com.topjohnwu.magisk";
    }
    if (pkg_path == NULL) {
        return false;
    }
    struct stat st;
    if (stat(pkg_path, &st) == 0) {
        return (st.st_uid == uid);
    }
    return false;
}
