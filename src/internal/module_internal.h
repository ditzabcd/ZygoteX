#ifndef ZYGOTEX_INTERNAL_MODULE_H
#define ZYGOTEX_INTERNAL_MODULE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/common.h"
#include "core/config.h"
#include "zygisk/api.h"
#include "zygisk/compatibility.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ZX_MAX_EXEMPT_FDS 64

struct zx_module_registry;

/* Granular module discovery & registration states */
typedef enum {
    ZX_MOD_STATUS_DISCOVERED   = 0,
    ZX_MOD_STATUS_DISABLED     = 1,
    ZX_MOD_STATUS_REMOVED      = 2,
    ZX_MOD_STATUS_NO_ZYGISK    = 3,
    ZX_MOD_STATUS_ABI_MISMATCH = 4,
    ZX_MOD_STATUS_INVALID_LIB  = 5,
    ZX_MOD_STATUS_LOAD_FAILED  = 6,
    ZX_MOD_STATUS_READY        = 7,
    ZX_MOD_STATUS_REGISTERED   = 8
} zx_module_status_t;

/* Detailed diagnostic entry per scanned module directory */
typedef struct {
    char name[ZX_MAX_MODULE_NAME];
    char so_path[ZX_MAX_PATH];
    zx_module_status_t status;
    long api_version;
} zx_module_report_entry_t;

/* Single loaded Zygisk module instance */
typedef struct {
    size_t index;
    char name[ZX_MAX_MODULE_NAME];
    int memfd;
    void *dl_handle;
    zx_module_abi_t abi;
    zx_compat_module_state_t compat;
    zx_api_table_v1_t api_v1;
    zx_api_table_v4_t api_v4;
    struct zx_module_registry *registry;
    bool registered;
    bool active;
} zx_loaded_module_t;

/* Process-wide module registry */
typedef struct zx_module_registry {
    zx_loaded_module_t modules[ZX_MAX_MODULES];
    size_t count;
    char workdir[ZX_MAX_PATH];
    bool is_64bit;
    uint32_t process_flags;
    bool force_denylist_unmount;
    bool dlclose_requested;
    int exempt_fds[ZX_MAX_EXEMPT_FDS];
    size_t exempt_fd_count;
} zx_module_registry_t;

/* Discovered module metadata on disk (used by daemon & tests) */
typedef struct {
    char name[ZX_MAX_MODULE_NAME];
    char so_path[ZX_MAX_PATH];
} zx_discovered_module_t;

/* ELF validation & granular module discovery */
const char *zx_module_status_name(zx_module_status_t status);
zx_module_status_t zx_discovery_validate_elf_for_abi(const char *so_path, const char *abi_name);

zx_status_t zx_discovery_scan_detailed(const char *modules_dir, const char *abi_name,
                                       bool ignore_disable,
                                       zx_module_report_entry_t *out_reports,
                                       size_t max_reports, size_t *out_report_count);

zx_status_t zx_discovery_scan_dir(const char *modules_dir, const char *abi_name,
                                  bool ignore_disable, zx_discovered_module_t *out_list,
                                  size_t max_count, size_t *out_count);
int zx_discovery_create_sealed_memfd(const char *so_path, const char *memfd_name);

/* Host API bridge binding */
void zx_api_bridge_bind_module(zx_module_registry_t *reg, zx_loaded_module_t *mod);

/* Module registry & lifecycle execution */
void zx_registry_init(zx_module_registry_t *reg, const char *workdir, bool is_64bit);
zx_status_t zx_registry_add_from_fd(zx_module_registry_t *reg, const char *name, int memfd);
void zx_registry_unload_all(zx_module_registry_t *reg);

void zx_registry_on_pre_app_specialize(zx_module_registry_t *reg, zx_canonical_app_args_t *args);
void zx_registry_on_post_app_specialize(zx_module_registry_t *reg,
                                        const zx_canonical_app_args_t *args);
void zx_registry_on_pre_server_specialize(zx_module_registry_t *reg,
                                          zx_canonical_server_args_t *args);
void zx_registry_on_post_server_specialize(zx_module_registry_t *reg,
                                           const zx_canonical_server_args_t *args);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_INTERNAL_MODULE_H */
