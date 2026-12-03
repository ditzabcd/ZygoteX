#include "internal/core_internal.h"

#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define ZX_MAX_PLT_HOOKS    256
#define ZX_MAX_PLT_EXCLUDES 64

typedef struct {
    bool use_inode;
    dev_t dev;
    ino_t inode;
    char regex_str[256];
    regex_t compiled_regex;
    bool regex_valid;
    char symbol[192];
    void *new_func;
    void **old_func;
    bool applied;
} zx_plt_hook_entry_t;

typedef struct {
    char regex_str[256];
    regex_t compiled_regex;
    char symbol[192];
} zx_plt_exclude_entry_t;

static zx_plt_hook_entry_t g_hooks[ZX_MAX_PLT_HOOKS];
static size_t g_hook_count = 0;

static zx_plt_exclude_entry_t g_excludes[ZX_MAX_PLT_EXCLUDES];
static size_t g_exclude_count = 0;

void zx_plt_hook_reset(void) {
    for (size_t i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].regex_valid) {
            regfree(&g_hooks[i].compiled_regex);
        }
    }
    for (size_t i = 0; i < g_exclude_count; i++) {
        regfree(&g_excludes[i].compiled_regex);
    }
    memset(g_hooks, 0, sizeof(g_hooks));
    memset(g_excludes, 0, sizeof(g_excludes));
    g_hook_count = 0;
    g_exclude_count = 0;
}

zx_status_t zx_plt_hook_register_inode(dev_t dev, ino_t inode, const char *symbol,
                                       void *new_func, void **old_func) {
    if (symbol == NULL || symbol[0] == '\0' || new_func == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    if (g_hook_count >= ZX_MAX_PLT_HOOKS) {
        return ZX_ERR_NO_MEMORY;
    }

    zx_plt_hook_entry_t *e = &g_hooks[g_hook_count++];
    memset(e, 0, sizeof(*e));
    e->use_inode = true;
    e->dev = dev;
    e->inode = inode;
    snprintf(e->symbol, sizeof(e->symbol), "%s", symbol);
    e->new_func = new_func;
    e->old_func = old_func;
    return ZX_OK;
}

zx_status_t zx_plt_hook_register_regex(const char *regex, const char *symbol,
                                       void *new_func, void **old_func) {
    if (regex == NULL || symbol == NULL || symbol[0] == '\0' || new_func == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    if (g_hook_count >= ZX_MAX_PLT_HOOKS) {
        return ZX_ERR_NO_MEMORY;
    }

    zx_plt_hook_entry_t *e = &g_hooks[g_hook_count++];
    memset(e, 0, sizeof(*e));
    e->use_inode = false;
    snprintf(e->regex_str, sizeof(e->regex_str), "%s", regex);
    snprintf(e->symbol, sizeof(e->symbol), "%s", symbol);
    e->new_func = new_func;
    e->old_func = old_func;

    if (regcomp(&e->compiled_regex, e->regex_str, REG_EXTENDED | REG_NOSUB) != 0) {
        g_hook_count--;
        return ZX_ERR_INVALID_ARG;
    }
    e->regex_valid = true;
    return ZX_OK;
}

zx_status_t zx_plt_hook_exclude_regex(const char *regex, const char *symbol) {
    if (regex == NULL || symbol == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    if (g_exclude_count >= ZX_MAX_PLT_EXCLUDES) {
        return ZX_ERR_NO_MEMORY;
    }

    zx_plt_exclude_entry_t *ex = &g_excludes[g_exclude_count++];
    memset(ex, 0, sizeof(*ex));
    snprintf(ex->regex_str, sizeof(ex->regex_str), "%s", regex);
    snprintf(ex->symbol, sizeof(ex->symbol), "%s", symbol);

    if (regcomp(&ex->compiled_regex, ex->regex_str, REG_EXTENDED | REG_NOSUB) != 0) {
        g_exclude_count--;
        return ZX_ERR_INVALID_ARG;
    }
    return ZX_OK;
}

static bool is_symbol_excluded(const char *soname, const char *symbol) {
    for (size_t i = 0; i < g_exclude_count; i++) {
        if (strcmp(g_excludes[i].symbol, symbol) == 0 &&
            regexec(&g_excludes[i].compiled_regex, soname, 0, NULL, 0) == 0) {
            return true;
        }
    }
    return false;
}

static bool patch_got_slot(void **got_slot, void *new_func, void **old_func) {
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        page_size = 4096;
    }
    uintptr_t addr = (uintptr_t)got_slot;
    uintptr_t page_start = addr & ~((uintptr_t)page_size - 1u);

    if (mprotect((void *)page_start, (size_t)page_size, PROT_READ | PROT_WRITE) != 0) {
        return false;
    }

    void *prev = *got_slot;
    if (prev != new_func) {
        if (old_func != NULL && *old_func == NULL) {
            *old_func = prev;
        }
        *got_slot = new_func;
        __builtin___clear_cache((char *)got_slot, (char *)got_slot + sizeof(void *));
    }

    mprotect((void *)page_start, (size_t)page_size, PROT_READ);
    return true;
}

static void process_reloc_table(uintptr_t load_bias, const ElfW(Sym) *dynsym,
                                const char *dynstr, const void *rel_base,
                                size_t rel_bytes, bool is_rela,
                                const char *soname, dev_t dev, ino_t inode) {
    size_t entry_size = is_rela ? sizeof(ElfW(Rela)) : sizeof(ElfW(Rel));
    if (entry_size == 0 || rel_bytes == 0 || dynsym == NULL || dynstr == NULL) {
        return;
    }

    size_t count = rel_bytes / entry_size;
    for (size_t i = 0; i < count; i++) {
        ElfW(Addr) r_offset = 0;
        ElfW(Xword) r_info = 0;

        if (is_rela) {
            const ElfW(Rela) *rela = (const ElfW(Rela) *)((const uint8_t *)rel_base + i * entry_size);
            r_offset = rela->r_offset;
            r_info = rela->r_info;
        } else {
            const ElfW(Rel) *rel = (const ElfW(Rel) *)((const uint8_t *)rel_base + i * entry_size);
            r_offset = rel->r_offset;
            r_info = rel->r_info;
        }

#if defined(__LP64__)
        size_t sym_idx = (size_t)ELF64_R_SYM(r_info);
#else
        size_t sym_idx = (size_t)ELF32_R_SYM(r_info);
#endif
        if (sym_idx == 0) {
            continue;
        }

        const char *sym_name = dynstr + dynsym[sym_idx].st_name;
        if (sym_name[0] == '\0' || is_symbol_excluded(soname, sym_name)) {
            continue;
        }

        for (size_t h = 0; h < g_hook_count; h++) {
            zx_plt_hook_entry_t *hk = &g_hooks[h];
            if (strcmp(hk->symbol, sym_name) != 0) {
                continue;
            }
            bool target_match = false;
            if (hk->use_inode) {
                target_match = (hk->dev == dev && hk->inode == inode);
            } else if (hk->regex_valid) {
                target_match = (regexec(&hk->compiled_regex, soname, 0, NULL, 0) == 0);
            }

            if (target_match) {
                void **got_slot = (void **)(load_bias + r_offset);
                if (patch_got_slot(got_slot, hk->new_func, hk->old_func)) {
                    hk->applied = true;
                }
            }
        }
    }
}

static int phdr_callback(struct dl_phdr_info *info, size_t size ZX_UNUSED, void *data ZX_UNUSED) {
    const char *soname = (info->dlpi_name != NULL && info->dlpi_name[0] != '\0')
                             ? info->dlpi_name
                             : "/proc/self/exe";

    struct stat st;
    dev_t dev = 0;
    ino_t inode = 0;
    if (stat(soname, &st) == 0) {
        dev = st.st_dev;
        inode = st.st_ino;
    }

    const ElfW(Dyn) *dyn = NULL;
    for (ElfW(Half) i = 0; i < info->dlpi_phnum; i++) {
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
            dyn = (const ElfW(Dyn) *)(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
            break;
        }
    }
    if (dyn == NULL) {
        return 0;
    }

    const ElfW(Sym) *dynsym = NULL;
    const char *dynstr = NULL;
    const void *jmprel = NULL;
    size_t pltrelsz = 0;
    ElfW(Sxword) pltrel_type = 0;
    const void *rel = NULL;
    size_t relsz = 0;
    const void *rela = NULL;
    size_t relasz = 0;

    for (; dyn->d_tag != DT_NULL; dyn++) {
        switch (dyn->d_tag) {
            case DT_SYMTAB:
                dynsym = (const ElfW(Sym) *)dyn->d_un.d_ptr;
                break;
            case DT_STRTAB:
                dynstr = (const char *)dyn->d_un.d_ptr;
                break;
            case DT_JMPREL:
                jmprel = (const void *)dyn->d_un.d_ptr;
                break;
            case DT_PLTRELSZ:
                pltrelsz = (size_t)dyn->d_un.d_val;
                break;
            case DT_PLTREL:
                pltrel_type = (ElfW(Sxword))dyn->d_un.d_val;
                break;
            case DT_REL:
                rel = (const void *)dyn->d_un.d_ptr;
                break;
            case DT_RELSZ:
                relsz = (size_t)dyn->d_un.d_val;
                break;
            case DT_RELA:
                rela = (const void *)dyn->d_un.d_ptr;
                break;
            case DT_RELASZ:
                relasz = (size_t)dyn->d_un.d_val;
                break;
            default:
                break;
        }
    }

    if (jmprel != NULL && pltrelsz > 0) {
        process_reloc_table(info->dlpi_addr, dynsym, dynstr, jmprel, pltrelsz,
                            pltrel_type == DT_RELA, soname, dev, inode);
    }
    if (rel != NULL && relsz > 0) {
        process_reloc_table(info->dlpi_addr, dynsym, dynstr, rel, relsz,
                            false, soname, dev, inode);
    }
    if (rela != NULL && relasz > 0) {
        process_reloc_table(info->dlpi_addr, dynsym, dynstr, rela, relasz,
                            true, soname, dev, inode);
    }

    return 0;
}

bool zx_plt_hook_commit(void) {
    if (g_hook_count == 0) {
        return true;
    }
    dl_iterate_phdr(phdr_callback, NULL);
    return true;
}
