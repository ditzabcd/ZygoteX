#ifndef ELF_UTIL_H
#define ELF_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <elf.h>
#include <link.h>

struct elf_info {
  void *map_base;
  size_t map_size;
  bool owns_mapping;

  const ElfW(Ehdr) *ehdr;
  const ElfW(Phdr) *phdr;
  ElfW(Half) phnum;

  uintptr_t load_bias;

  const ElfW(Dyn) *dyn;
  size_t dyn_count;

  const char *strtab;
  size_t strsz;
  const ElfW(Sym) *symtab;
  size_t syment;

  const uint32_t *gnu_hash;
  const uint32_t *sysv_hash;

  uintptr_t jmprel;
  size_t pltrelsz;
  ElfW(Sxword) pltrel_type;

  uintptr_t rel;
  size_t relsz;
  size_t relent;

  uintptr_t rela;
  size_t relasz;
  size_t relaent;
};

bool elf_open(const char *path, struct elf_info *info);

bool elf_open_fd(int fd, struct elf_info *info);

void elf_close(struct elf_info *info);

uintptr_t elf_vaddr_to_offset(const struct elf_info *info, uintptr_t vaddr);

uintptr_t elf_find_symbol_vaddr(const struct elf_info *info, const char *symbol_name);

uintptr_t elf_find_got_vaddr(const struct elf_info *info, const char *symbol_name);

#endif /* ELF_UTIL_H */
