#ifndef ZYGOTEX_INTERNAL_CORE_H
#define ZYGOTEX_INTERNAL_CORE_H

#include <elf.h>
#include <link.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "core/common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Mapped ELF file view for zero-allocation symbol resolution */
typedef struct {
    void *map_base;
    size_t map_size;
    uintptr_t load_bias;
    const ElfW(Ehdr) *ehdr;
    const ElfW(Shdr) *shdrs;
    const char *shstrtab;
    size_t shstrtab_size;
    /* Dynamic symbol tables */
    const ElfW(Sym) *dynsym;
    size_t dynsym_count;
    const char *dynstr;
    size_t dynstr_size;
    /* GNU & SysV hash tables */
    const uint32_t *gnu_hash;
    const uint32_t *sysv_hash;
    /* Static symbol tables (fallback for unstripped binaries) */
    const ElfW(Sym) *symtab;
    size_t symtab_count;
    const char *strtab;
    size_t strtab_size;
} zx_elf_image_t;

zx_status_t zx_elf_open_by_path(const char *path, uintptr_t load_bias, zx_elf_image_t *out_img);
zx_status_t zx_elf_open_by_dev_inode(dev_t dev, ino_t inode, zx_elf_image_t *out_img);
void *zx_elf_find_symbol(const zx_elf_image_t *img, const char *symbol_name);
void zx_elf_close(zx_elf_image_t *img);

/* PLT/GOT hook engine */
zx_status_t zx_plt_hook_register_inode(dev_t dev, ino_t inode, const char *symbol,
                                       void *new_func, void **old_func);
zx_status_t zx_plt_hook_register_regex(const char *regex, const char *symbol,
                                       void *new_func, void **old_func);
zx_status_t zx_plt_hook_exclude_regex(const char *regex, const char *symbol);
bool zx_plt_hook_commit(void);
void zx_plt_hook_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* ZYGOTEX_INTERNAL_CORE_H */
