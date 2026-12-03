#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "elf_util.h"
#include "logging.h"

static uint32_t gnu_hash_str(const char *s) {
  uint32_t h = 5381;
  for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
    h = ((h << 5) + h) + *p;
  }
  return h;
}

static uint32_t sysv_hash_str(const char *s) {
  uint32_t h = 0;
  for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
    h = (h << 4) + *p;
    uint32_t g = h & 0xf0000000U;
    if (g != 0) h ^= g >> 24;
    h &= ~g;
  }
  return h;
}

static bool parse_mapped_elf(struct elf_info *info) {
  if (info->map_size < sizeof(ElfW(Ehdr))) return false;

  const ElfW(Ehdr) *ehdr = (const ElfW(Ehdr) *)info->map_base;
  if (memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) {
    LOGE("Invalid ELF magic");
    return false;
  }

#ifdef __LP64__
  if (ehdr->e_ident[EI_CLASS] != ELFCLASS64) return false;
#else
  if (ehdr->e_ident[EI_CLASS] != ELFCLASS32) return false;
#endif

  if (ehdr->e_phoff == 0 || ehdr->e_phnum == 0) return false;
  if (ehdr->e_phoff + (size_t)ehdr->e_phnum * sizeof(ElfW(Phdr)) > info->map_size) return false;

  info->ehdr = ehdr;
  info->phdr = (const ElfW(Phdr) *)((const uint8_t *)info->map_base + ehdr->e_phoff);
  info->phnum = ehdr->e_phnum;

  bool found_load = false;
  uintptr_t min_vaddr = UINTPTR_MAX;
  const ElfW(Phdr) *dyn_phdr = NULL;

  for (ElfW(Half) i = 0; i < info->phnum; i++) {
    const ElfW(Phdr) *ph = &info->phdr[i];
    if (ph->p_type == PT_LOAD) {
      if (!found_load || ph->p_vaddr < min_vaddr) {
        min_vaddr = ph->p_vaddr;
        found_load = true;
      }
    } else if (ph->p_type == PT_DYNAMIC) {
      dyn_phdr = ph;
    }
  }

  info->load_bias = found_load ? min_vaddr : 0;

  if (dyn_phdr == NULL || dyn_phdr->p_offset + dyn_phdr->p_filesz > info->map_size) {
    return false;
  }

  info->dyn = (const ElfW(Dyn) *)((const uint8_t *)info->map_base + dyn_phdr->p_offset);
  info->dyn_count = dyn_phdr->p_filesz / sizeof(ElfW(Dyn));

  uintptr_t strtab_vaddr = 0;
  uintptr_t symtab_vaddr = 0;
  uintptr_t gnu_hash_vaddr = 0;
  uintptr_t sysv_hash_vaddr = 0;

  for (size_t i = 0; i < info->dyn_count; i++) {
    const ElfW(Dyn) *d = &info->dyn[i];
    if (d->d_tag == DT_NULL) break;

    switch (d->d_tag) {
      case DT_STRTAB:
        strtab_vaddr = d->d_un.d_ptr;
        break;
      case DT_STRSZ:
        info->strsz = d->d_un.d_val;
        break;
      case DT_SYMTAB:
        symtab_vaddr = d->d_un.d_ptr;
        break;
      case DT_SYMENT:
        info->syment = d->d_un.d_val;
        break;
      case DT_GNU_HASH:
        gnu_hash_vaddr = d->d_un.d_ptr;
        break;
      case DT_HASH:
        sysv_hash_vaddr = d->d_un.d_ptr;
        break;
      case DT_JMPREL:
        info->jmprel = d->d_un.d_ptr;
        break;
      case DT_PLTRELSZ:
        info->pltrelsz = d->d_un.d_val;
        break;
      case DT_PLTREL:
        info->pltrel_type = (ElfW(Sxword))d->d_un.d_val;
        break;
      case DT_REL:
        info->rel = d->d_un.d_ptr;
        break;
      case DT_RELSZ:
        info->relsz = d->d_un.d_val;
        break;
      case DT_RELENT:
        info->relent = d->d_un.d_val;
        break;
      case DT_RELA:
        info->rela = d->d_un.d_ptr;
        break;
      case DT_RELASZ:
        info->relasz = d->d_un.d_val;
        break;
      case DT_RELAENT:
        info->relaent = d->d_un.d_val;
        break;
      default:
        break;
    }
  }

  uintptr_t strtab_off = elf_vaddr_to_offset(info, strtab_vaddr);
  uintptr_t symtab_off = elf_vaddr_to_offset(info, symtab_vaddr);
  if (strtab_off == UINTPTR_MAX || symtab_off == UINTPTR_MAX) return false;
  if (strtab_off + info->strsz > info->map_size || symtab_off >= info->map_size) return false;

  info->strtab = (const char *)((const uint8_t *)info->map_base + strtab_off);
  info->symtab = (const ElfW(Sym) *)((const uint8_t *)info->map_base + symtab_off);

  if (gnu_hash_vaddr != 0) {
    uintptr_t off = elf_vaddr_to_offset(info, gnu_hash_vaddr);
    if (off != UINTPTR_MAX && off + 4 * sizeof(uint32_t) <= info->map_size) {
      info->gnu_hash = (const uint32_t *)((const uint8_t *)info->map_base + off);
    }
  }

  if (sysv_hash_vaddr != 0) {
    uintptr_t off = elf_vaddr_to_offset(info, sysv_hash_vaddr);
    if (off != UINTPTR_MAX && off + 2 * sizeof(uint32_t) <= info->map_size) {
      info->sysv_hash = (const uint32_t *)((const uint8_t *)info->map_base + off);
    }
  }

  return true;
}

bool elf_open_fd(int fd, struct elf_info *info) {
  if (fd < 0 || info == NULL) return false;

  memset(info, 0, sizeof(*info));

  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_size <= 0) {
    PLOGE("fstat elf");
    return false;
  }

  size_t size = (size_t)st.st_size;
  void *mapped = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
  if (mapped == MAP_FAILED) {
    PLOGE("mmap elf");
    return false;
  }

  info->map_base = mapped;
  info->map_size = size;
  info->owns_mapping = true;

  if (!parse_mapped_elf(info)) {
    elf_close(info);
    return false;
  }

  return true;
}

bool elf_open(const char *path, struct elf_info *info) {
  if (path == NULL || info == NULL) return false;

  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    PLOGE("open %s", path);
    return false;
  }

  bool ok = elf_open_fd(fd, info);
  close(fd);
  return ok;
}

void elf_close(struct elf_info *info) {
  if (info == NULL) return;

  if (info->owns_mapping && info->map_base != NULL && info->map_base != MAP_FAILED) {
    munmap(info->map_base, info->map_size);
  }

  memset(info, 0, sizeof(*info));
}

uintptr_t elf_vaddr_to_offset(const struct elf_info *info, uintptr_t vaddr) {
  if (info == NULL || info->phdr == NULL) return UINTPTR_MAX;

  for (ElfW(Half) i = 0; i < info->phnum; i++) {
    const ElfW(Phdr) *ph = &info->phdr[i];
    if (ph->p_type != PT_LOAD) continue;

    if (vaddr >= ph->p_vaddr && vaddr < ph->p_vaddr + ph->p_filesz) {
      return (vaddr - ph->p_vaddr) + ph->p_offset;
    }
  }

  return UINTPTR_MAX;
}

static uint32_t find_symbol_index(const struct elf_info *info, const char *symbol_name) {
  if (info == NULL || symbol_name == NULL || info->symtab == NULL || info->strtab == NULL) {
    return 0;
  }

  size_t max_syms = (info->map_size - (size_t)((const uint8_t *)info->symtab - (const uint8_t *)info->map_base)) / sizeof(ElfW(Sym));

  if (info->gnu_hash != NULL) {
    uint32_t nbuckets = info->gnu_hash[0];
    uint32_t symoffset = info->gnu_hash[1];
    uint32_t bloom_size = info->gnu_hash[2];
    uint32_t bloom_shift = info->gnu_hash[3];

    if (nbuckets > 0 && bloom_size > 0) {
      const ElfW(Addr) *bloom = (const ElfW(Addr) *)(&info->gnu_hash[4]);
      const uint32_t *buckets = (const uint32_t *)(&bloom[bloom_size]);
      const uint32_t *chain = &buckets[nbuckets];

      uint32_t h = gnu_hash_str(symbol_name);
      const uint32_t elfclass_bits = sizeof(ElfW(Addr)) * 8;
      ElfW(Addr) word = bloom[(h / elfclass_bits) % bloom_size];
      ElfW(Addr) mask = ((ElfW(Addr))1 << (h % elfclass_bits)) |
                        ((ElfW(Addr))1 << ((h >> bloom_shift) % elfclass_bits));

      if ((word & mask) == mask) {
        uint32_t symidx = buckets[h % nbuckets];
        if (symidx >= symoffset) {
          while (symidx < max_syms) {
            uint32_t chain_val = chain[symidx - symoffset];
            if (((chain_val ^ h) >> 1) == 0) {
              uint32_t st_name = info->symtab[symidx].st_name;
              if (st_name < info->strsz && strcmp(info->strtab + st_name, symbol_name) == 0) {
                return symidx;
              }
            }
            if ((chain_val & 1U) != 0) break;
            symidx++;
          }
        }
      }
    }
  }

  if (info->sysv_hash != NULL) {
    uint32_t nbuckets = info->sysv_hash[0];
    uint32_t nchains = info->sysv_hash[1];

    if (nbuckets > 0 && nchains > 0) {
      const uint32_t *buckets = &info->sysv_hash[2];
      const uint32_t *chains = &buckets[nbuckets];
      uint32_t h = sysv_hash_str(symbol_name);

      for (uint32_t symidx = buckets[h % nbuckets]; symidx != STN_UNDEF && symidx < nchains && symidx < max_syms; symidx = chains[symidx]) {
        uint32_t st_name = info->symtab[symidx].st_name;
        if (st_name < info->strsz && strcmp(info->strtab + st_name, symbol_name) == 0) {
          return symidx;
        }
      }
    }
  }

  return 0;
}

uintptr_t elf_find_symbol_vaddr(const struct elf_info *info, const char *symbol_name) {
  uint32_t idx = find_symbol_index(info, symbol_name);
  if (idx == 0) return 0;

  const ElfW(Sym) *sym = &info->symtab[idx];
  if (sym->st_shndx == SHN_UNDEF || sym->st_value == 0) return 0;

  return (uintptr_t)(sym->st_value - info->load_bias);
}

static uintptr_t scan_rel_table(const struct elf_info *info, uintptr_t table_vaddr, size_t table_sz, bool is_rela, uint32_t target_sym_idx) {
  if (table_vaddr == 0 || table_sz == 0) return 0;

  uintptr_t off = elf_vaddr_to_offset(info, table_vaddr);
  if (off == UINTPTR_MAX || off + table_sz > info->map_size) return 0;

  const uint8_t *base = (const uint8_t *)info->map_base + off;
  size_t entry_size = is_rela ? sizeof(ElfW(Rela)) : sizeof(ElfW(Rel));
  size_t count = table_sz / entry_size;

  for (size_t i = 0; i < count; i++) {
    ElfW(Addr) r_offset = 0;
    ElfW(Xword) r_info = 0;

    if (is_rela) {
      const ElfW(Rela) *r = (const ElfW(Rela) *)(base + i * entry_size);
      r_offset = r->r_offset;
      r_info = r->r_info;
    } else {
      const ElfW(Rel) *r = (const ElfW(Rel) *)(base + i * entry_size);
      r_offset = r->r_offset;
      r_info = r->r_info;
    }

#ifdef __LP64__
    uint32_t sym = (uint32_t)ELF64_R_SYM(r_info);
#else
    uint32_t sym = (uint32_t)ELF32_R_SYM(r_info);
#endif

    if (sym == target_sym_idx) {
      return (uintptr_t)(r_offset - info->load_bias);
    }
  }

  return 0;
}

uintptr_t elf_find_got_vaddr(const struct elf_info *info, const char *symbol_name) {
  uint32_t sym_idx = find_symbol_index(info, symbol_name);
  if (sym_idx == 0) return 0;

  if (info->jmprel != 0 && info->pltrelsz != 0) {
    bool is_rela = (info->pltrel_type == DT_RELA);
    uintptr_t slot = scan_rel_table(info, info->jmprel, info->pltrelsz, is_rela, sym_idx);
    if (slot != 0) return slot;
  }

  if (info->rel != 0 && info->relsz != 0) {
    uintptr_t slot = scan_rel_table(info, info->rel, info->relsz, false, sym_idx);
    if (slot != 0) return slot;
  }

  if (info->rela != 0 && info->relasz != 0) {
    uintptr_t slot = scan_rel_table(info, info->rela, info->relasz, true, sym_idx);
    if (slot != 0) return slot;
  }

  return 0;
}
