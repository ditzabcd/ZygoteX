#include <inttypes.h>
#include "core/config.h"
#include "internal/core_internal.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

static uint32_t elf_gnu_hash_func(const char *name) {
    uint32_t h = 5381u;
    for (const unsigned char *s = (const unsigned char *)name; *s != '\0'; s++) {
        h = (h << 5) + h + *s;
    }
    return h;
}

static uint32_t elf_sysv_hash_func(const char *name) {
    uint32_t h = 0;
    for (const unsigned char *s = (const unsigned char *)name; *s != '\0'; s++) {
        h = (h << 4) + *s;
        uint32_t g = h & 0xf0000000u;
        if (g != 0) {
            h ^= g >> 24;
        }
        h &= ~g;
    }
    return h;
}

static bool check_bounds(size_t total, size_t offset, size_t size) {
    if (offset > total) {
        return false;
    }
    return size <= (total - offset);
}

zx_status_t zx_elf_open_by_path(const char *path, uintptr_t load_bias, zx_elf_image_t *out_img) {
    if (path == NULL || out_img == NULL) {
        return ZX_ERR_INVALID_ARG;
    }
    memset(out_img, 0, sizeof(*out_img));

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return ZX_ERR_IO;
    }

    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)sizeof(ElfW(Ehdr))) {
        close(fd);
        return ZX_ERR_IO;
    }

    size_t file_size = (size_t)st.st_size;
    void *base = mmap(NULL, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (base == MAP_FAILED) {
        return ZX_ERR_NO_MEMORY;
    }

    const ElfW(Ehdr) *ehdr = (const ElfW(Ehdr) *)base;
    if (memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) {
        munmap(base, file_size);
        return ZX_ERR_PROTOCOL;
    }

    uint8_t expected_class = (sizeof(void *) == 8) ? ELFCLASS64 : ELFCLASS32;
    if (ehdr->e_ident[EI_CLASS] != expected_class) {
        munmap(base, file_size);
        return ZX_ERR_UNSUPPORTED;
    }

    out_img->map_base = base;
    out_img->map_size = file_size;
    out_img->load_bias = load_bias;
    out_img->ehdr = ehdr;

    if (ehdr->e_shoff == 0 || ehdr->e_shnum == 0) {
        return ZX_OK;
    }

    size_t sh_bytes = (size_t)ehdr->e_shnum * sizeof(ElfW(Shdr));
    if (!check_bounds(file_size, (size_t)ehdr->e_shoff, sh_bytes)) {
        zx_elf_close(out_img);
        return ZX_ERR_PROTOCOL;
    }

    const ElfW(Shdr) *shdrs = (const ElfW(Shdr) *)((const uint8_t *)base + ehdr->e_shoff);
    out_img->shdrs = shdrs;

    if (ehdr->e_shstrndx < ehdr->e_shnum) {
        const ElfW(Shdr) *shstr = &shdrs[ehdr->e_shstrndx];
        if (check_bounds(file_size, (size_t)shstr->sh_offset, (size_t)shstr->sh_size)) {
            out_img->shstrtab = (const char *)base + shstr->sh_offset;
            out_img->shstrtab_size = (size_t)shstr->sh_size;
        }
    }

    for (uint16_t i = 0; i < ehdr->e_shnum; i++) {
        const ElfW(Shdr) *sh = &shdrs[i];
        if (!check_bounds(file_size, (size_t)sh->sh_offset, (size_t)sh->sh_size)) {
            continue;
        }
        const uint8_t *sec_ptr = (const uint8_t *)base + sh->sh_offset;

        if (sh->sh_type == SHT_DYNSYM && sh->sh_entsize == sizeof(ElfW(Sym))) {
            out_img->dynsym = (const ElfW(Sym) *)sec_ptr;
            out_img->dynsym_count = (size_t)(sh->sh_size / sizeof(ElfW(Sym)));
            if (sh->sh_link < ehdr->e_shnum) {
                const ElfW(Shdr) *str_sh = &shdrs[sh->sh_link];
                if (check_bounds(file_size, (size_t)str_sh->sh_offset, (size_t)str_sh->sh_size)) {
                    out_img->dynstr = (const char *)base + str_sh->sh_offset;
                    out_img->dynstr_size = (size_t)str_sh->sh_size;
                }
            }
        } else if (sh->sh_type == SHT_SYMTAB && sh->sh_entsize == sizeof(ElfW(Sym))) {
            out_img->symtab = (const ElfW(Sym) *)sec_ptr;
            out_img->symtab_count = (size_t)(sh->sh_size / sizeof(ElfW(Sym)));
            if (sh->sh_link < ehdr->e_shnum) {
                const ElfW(Shdr) *str_sh = &shdrs[sh->sh_link];
                if (check_bounds(file_size, (size_t)str_sh->sh_offset, (size_t)str_sh->sh_size)) {
                    out_img->strtab = (const char *)base + str_sh->sh_offset;
                    out_img->strtab_size = (size_t)str_sh->sh_size;
                }
            }
        } else if (sh->sh_type == SHT_GNU_HASH && sh->sh_size >= 16) {
            out_img->gnu_hash = (const uint32_t *)sec_ptr;
        } else if (sh->sh_type == SHT_HASH && sh->sh_size >= 8) {
            out_img->sysv_hash = (const uint32_t *)sec_ptr;
        }
    }

    return ZX_OK;
}

zx_status_t zx_elf_open_by_dev_inode(dev_t dev, ino_t inode, zx_elf_image_t *out_img) {
    FILE *fp = fopen("/proc/self/maps", "r");
    if (fp == NULL) {
        return ZX_ERR_IO;
    }

    char line[1024];
    uintptr_t min_start = UINTPTR_MAX;
    uintptr_t base_offset = 0;
    char found_path[ZX_MAX_PATH] = {0};

    while (fgets(line, sizeof(line), fp) != NULL) {
        uintptr_t start = 0;
        uintptr_t end = 0;
        uintptr_t offset = 0;
        unsigned int maj = 0;
        unsigned int min = 0;
        unsigned long ino = 0;
        int path_pos = 0;

        if (sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %*4s %" SCNxPTR " %x:%x %lu %n",
                   &start, &end, &offset, &maj, &min, &ino, &path_pos) != 6) {
            continue;
        }
        if (makedev(maj, min) != dev || (ino_t)ino != inode) {
            continue;
        }

        if (start < min_start) {
            min_start = start;
            base_offset = offset;
        }
        if (found_path[0] == '\0' && path_pos > 0) {
            char *p = line + path_pos;
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            size_t len = strcspn(p, "\r\n");
            if (len > 0 && len < sizeof(found_path)) {
                memcpy(found_path, p, len);
                found_path[len] = '\0';
            }
        }
    }
    fclose(fp);

    if (min_start == UINTPTR_MAX || found_path[0] == '\0') {
        return ZX_ERR_NOT_FOUND;
    }

    size_t plen = strlen(found_path);
    const char *del_suffix = " (deleted)";
    size_t dlen = strlen(del_suffix);
    if (plen > dlen && strcmp(found_path + plen - dlen, del_suffix) == 0) {
        found_path[plen - dlen] = '\0';
    }

    uintptr_t load_bias = (min_start >= base_offset) ? (min_start - base_offset) : 0;
    return zx_elf_open_by_path(found_path, load_bias, out_img);
}

static void *lookup_gnu_hash(const zx_elf_image_t *img, const char *name) {
    if (img->gnu_hash == NULL || img->dynsym == NULL || img->dynstr == NULL) {
        return NULL;
    }

    uint32_t nbuckets = img->gnu_hash[0];
    uint32_t symoffset = img->gnu_hash[1];
    uint32_t bloom_size = img->gnu_hash[2];
    uint32_t bloom_shift = img->gnu_hash[3];

    if (nbuckets == 0 || bloom_size == 0) {
        return NULL;
    }

    const ElfW(Addr) *bloom = (const ElfW(Addr) *)(&img->gnu_hash[4]);
    const uint32_t *buckets = (const uint32_t *)(&bloom[bloom_size]);
    const uint32_t *chains = &buckets[nbuckets];

    uint32_t hash = elf_gnu_hash_func(name);
    size_t word_bits = sizeof(ElfW(Addr)) * 8u;
    ElfW(Addr) word = bloom[(hash / word_bits) % bloom_size];
    ElfW(Addr) mask = ((ElfW(Addr))1u << (hash % word_bits)) |
                      ((ElfW(Addr))1u << ((hash >> bloom_shift) % word_bits));
    if ((word & mask) != mask) {
        return NULL;
    }

    uint32_t sym_idx = buckets[hash % nbuckets];
    if (sym_idx < symoffset) {
        return NULL;
    }

    while (sym_idx < img->dynsym_count) {
        const ElfW(Sym) *sym = &img->dynsym[sym_idx];
        uint32_t chain_val = chains[sym_idx - symoffset];
        if (((chain_val ^ hash) >> 1) == 0) {
            if (sym->st_name < img->dynstr_size &&
                strcmp(img->dynstr + sym->st_name, name) == 0 &&
                sym->st_shndx != SHN_UNDEF) {
                return (void *)(img->load_bias + sym->st_value);
            }
        }
        if ((chain_val & 1u) != 0) {
            break;
        }
        sym_idx++;
    }
    return NULL;
}

static void *lookup_sysv_hash(const zx_elf_image_t *img, const char *name) {
    if (img->sysv_hash == NULL || img->dynsym == NULL || img->dynstr == NULL) {
        return NULL;
    }

    uint32_t nbucket = img->sysv_hash[0];
    uint32_t nchain = img->sysv_hash[1];
    if (nbucket == 0 || nchain == 0) {
        return NULL;
    }

    const uint32_t *bucket = &img->sysv_hash[2];
    const uint32_t *chain = &bucket[nbucket];
    uint32_t hash = elf_sysv_hash_func(name);

    for (uint32_t i = bucket[hash % nbucket]; i != STN_UNDEF && i < nchain && i < img->dynsym_count;
         i = chain[i]) {
        const ElfW(Sym) *sym = &img->dynsym[i];
        if (sym->st_name < img->dynstr_size &&
            strcmp(img->dynstr + sym->st_name, name) == 0 &&
            sym->st_shndx != SHN_UNDEF) {
            return (void *)(img->load_bias + sym->st_value);
        }
    }
    return NULL;
}

static void *lookup_linear(const ElfW(Sym) *syms, size_t count, const char *strs,
                           size_t str_size, uintptr_t load_bias, const char *name) {
    if (syms == NULL || strs == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < count; i++) {
        const ElfW(Sym) *sym = &syms[i];
        if (sym->st_shndx != SHN_UNDEF && sym->st_name < str_size &&
            strcmp(strs + sym->st_name, name) == 0) {
            return (void *)(load_bias + sym->st_value);
        }
    }
    return NULL;
}

void *zx_elf_find_symbol(const zx_elf_image_t *img, const char *symbol_name) {
    if (img == NULL || symbol_name == NULL || symbol_name[0] == '\0') {
        return NULL;
    }

    void *addr = lookup_gnu_hash(img, symbol_name);
    if (addr != NULL) {
        return addr;
    }

    addr = lookup_sysv_hash(img, symbol_name);
    if (addr != NULL) {
        return addr;
    }

    addr = lookup_linear(img->dynsym, img->dynsym_count, img->dynstr,
                         img->dynstr_size, img->load_bias, symbol_name);
    if (addr != NULL) {
        return addr;
    }

    return lookup_linear(img->symtab, img->symtab_count, img->strtab,
                         img->strtab_size, img->load_bias, symbol_name);
}

void zx_elf_close(zx_elf_image_t *img) {
    if (img == NULL) {
        return;
    }
    if (img->map_base != NULL && img->map_size > 0) {
        munmap(img->map_base, img->map_size);
    }
    memset(img, 0, sizeof(*img));
}
