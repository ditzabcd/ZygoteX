#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "elf_util.h"
#include "logging.h"
#include "misc.h"
#include "remote_csoloader.h"

#define PAGE_START(addr, page_sz) ((addr) & ~((page_sz) - 1))
#define PAGE_END(addr, page_sz)   (((addr) + (page_sz) - 1) & ~((page_sz) - 1))

static int phdr_flags_to_prot(ElfW(Word) flags) {
  int prot = PROT_NONE;
  if ((flags & PF_R) != 0) prot |= PROT_READ;
  if ((flags & PF_W) != 0) prot |= PROT_WRITE;
  if ((flags & PF_X) != 0) prot |= PROT_EXEC;
  return prot;
}

static bool apply_remote_relocations(pid_t pid, const struct elf_info *info,
                                     uintptr_t load_bias, uintptr_t table_vaddr,
                                     size_t table_sz, bool is_rela) {
  if (table_vaddr == 0 || table_sz == 0) return true;

  uintptr_t off = elf_vaddr_to_offset(info, table_vaddr);
  if (off == UINTPTR_MAX || off + table_sz > info->map_size) {
    LOGE("Invalid relocation table offset in %p", (void *)table_vaddr);
    return false;
  }

  const uint8_t *base = (const uint8_t *)info->map_base + off;
  size_t entry_size = is_rela ? sizeof(ElfW(Rela)) : sizeof(ElfW(Rel));
  size_t count = table_sz / entry_size;

  for (size_t i = 0; i < count; i++) {
    ElfW(Addr) r_offset = 0;
    ElfW(Xword) r_info = 0;
    ElfW(Sxword) r_addend = 0;

    if (is_rela) {
      const ElfW(Rela) *r = (const ElfW(Rela) *)(base + i * entry_size);
      r_offset = r->r_offset;
      r_info = r->r_info;
      r_addend = r->r_addend;
    } else {
      const ElfW(Rel) *r = (const ElfW(Rel) *)(base + i * entry_size);
      r_offset = r->r_offset;
      r_info = r->r_info;
    }

#ifdef __LP64__
    uint32_t r_type = (uint32_t)ELF64_R_TYPE(r_info);
    uint32_t r_sym = (uint32_t)ELF64_R_SYM(r_info);
#else
    uint32_t r_type = (uint32_t)ELF32_R_TYPE(r_info);
    uint32_t r_sym = (uint32_t)ELF32_R_SYM(r_info);
#endif

    uintptr_t target_addr = load_bias + (uintptr_t)r_offset;
    uintptr_t sym_val = 0;

    if (r_sym != 0) {
      const ElfW(Sym) *sym = &info->symtab[r_sym];
      const char *sym_name = (sym->st_name < info->strsz) ? (info->strtab + sym->st_name) : "";
      if (sym->st_shndx != SHN_UNDEF) {
        sym_val = load_bias + (uintptr_t)sym->st_value;
      } else {
        sym_val = resolve_remote_symbol(pid, "libc.so", sym_name);
        if (sym_val == 0) sym_val = resolve_remote_symbol(pid, "libdl.so", sym_name);
        if (sym_val == 0) sym_val = resolve_remote_symbol(pid, "liblog.so", sym_name);
        if (sym_val == 0) sym_val = resolve_remote_symbol(pid, "libm.so", sym_name);
        if (sym_val == 0 && ELF32_ST_BIND(sym->st_info) != STB_WEAK) {
          LOGW("Unresolved remote symbol: %s", sym_name);
        }
      }
    }

    uintptr_t resolved_val = 0;
    bool should_write = false;

#if defined(__aarch64__)
    switch (r_type) {
      case R_AARCH64_NONE:
        break;
      case R_AARCH64_RELATIVE:
        resolved_val = load_bias + (uintptr_t)r_addend;
        should_write = true;
        break;
      case R_AARCH64_ABS64:
      case R_AARCH64_GLOB_DAT:
      case R_AARCH64_JUMP_SLOT:
        resolved_val = sym_val + (uintptr_t)r_addend;
        should_write = true;
        break;
      default:
        LOGW("Unhandled AArch64 relocation type: %u", r_type);
        break;
    }
#elif defined(__arm__)
    switch (r_type) {
      case R_ARM_NONE:
        break;
      case R_ARM_RELATIVE: {
        uint32_t addend = 0;
        ptrace_read_mem(pid, target_addr, &addend, sizeof(addend));
        resolved_val = load_bias + addend;
        should_write = true;
        break;
      }
      case R_ARM_ABS32:
      case R_ARM_GLOB_DAT:
      case R_ARM_JUMP_SLOT: {
        uint32_t addend = 0;
        if (r_type == R_ARM_ABS32) {
          ptrace_read_mem(pid, target_addr, &addend, sizeof(addend));
        }
        resolved_val = sym_val + addend;
        should_write = true;
        break;
      }
      default:
        LOGW("Unhandled ARM relocation type: %u", r_type);
        break;
    }
#elif defined(__x86_64__)
    switch (r_type) {
      case R_X86_64_NONE:
        break;
      case R_X86_64_RELATIVE:
        resolved_val = load_bias + (uintptr_t)r_addend;
        should_write = true;
        break;
      case R_X86_64_64:
      case R_X86_64_GLOB_DAT:
      case R_X86_64_JUMP_SLOT:
        resolved_val = sym_val + (uintptr_t)r_addend;
        should_write = true;
        break;
      default:
        LOGW("Unhandled x86_64 relocation type: %u", r_type);
        break;
    }
#elif defined(__i386__)
    switch (r_type) {
      case R_386_NONE:
        break;
      case R_386_RELATIVE: {
        uint32_t addend = 0;
        ptrace_read_mem(pid, target_addr, &addend, sizeof(addend));
        resolved_val = load_bias + addend;
        should_write = true;
        break;
      }
      case R_386_32:
      case R_386_GLOB_DAT:
      case R_386_JUMP_SLOT: {
        uint32_t addend = 0;
        if (r_type == R_386_32) {
          ptrace_read_mem(pid, target_addr, &addend, sizeof(addend));
        }
        resolved_val = sym_val + addend;
        should_write = true;
        break;
      }
      default:
        LOGW("Unhandled i386 relocation type: %u", r_type);
        break;
    }
#endif

    if (should_write) {
      if (ptrace_write_mem(pid, target_addr, &resolved_val, sizeof(resolved_val)) != sizeof(resolved_val)) {
        LOGE("Failed writing relocation at %p", (void *)target_addr);
        return false;
      }
    }
  }

  return true;
}

bool remote_csoloader_inject(pid_t pid, zx_regs_t *regs, const char *lib_path,
                             const char *entry_symbol, struct remote_load_result *result) {
  if (lib_path == NULL || entry_symbol == NULL || result == NULL) return false;
  memset(result, 0, sizeof(*result));

  struct elf_info info;
  if (!elf_open(lib_path, &info)) {
    LOGE("Failed to open ELF %s", lib_path);
    return false;
  }

  size_t page_size = (size_t)sysconf(_SC_PAGESIZE);
  uintptr_t min_vaddr = UINTPTR_MAX;
  uintptr_t max_vaddr = 0;

  for (ElfW(Half) i = 0; i < info.phnum; i++) {
    const ElfW(Phdr) *ph = &info.phdr[i];
    if (ph->p_type != PT_LOAD) continue;

    uintptr_t seg_start = PAGE_START(ph->p_vaddr, page_size);
    uintptr_t seg_end = PAGE_END(ph->p_vaddr + ph->p_memsz, page_size);
    if (seg_start < min_vaddr) min_vaddr = seg_start;
    if (seg_end > max_vaddr) max_vaddr = seg_end;
  }

  if (min_vaddr >= max_vaddr) {
    LOGE("No PT_LOAD segments in %s", lib_path);
    elf_close(&info);
    return false;
  }

  size_t total_size = max_vaddr - min_vaddr;

#if defined(__NR_mmap2)
  long mmap_sysno = __NR_mmap2;
#else
  long mmap_sysno = __NR_mmap;
#endif

  uintptr_t remote_base = ptrace_remote_syscall(
    pid, regs, mmap_sysno,
    0, total_size, PROT_READ | PROT_WRITE,
    MAP_PRIVATE | MAP_ANONYMOUS, (uintptr_t)-1, 0
  );

  if (remote_base == (uintptr_t)MAP_FAILED || remote_base == 0 || (intptr_t)remote_base < 0) {
    LOGE("Remote mmap failed for %s (ret=%p)", lib_path, (void *)remote_base);
    elf_close(&info);
    return false;
  }

  uintptr_t load_bias = remote_base - min_vaddr;

  for (ElfW(Half) i = 0; i < info.phnum; i++) {
    const ElfW(Phdr) *ph = &info.phdr[i];
    if (ph->p_type != PT_LOAD) continue;

    if (ph->p_filesz > 0) {
      if (ph->p_offset + ph->p_filesz > info.map_size) {
        LOGE("Corrupt PT_LOAD segment in %s", lib_path);
        goto fail_unmap;
      }

      uintptr_t dst_addr = load_bias + ph->p_vaddr;
      const uint8_t *src_data = (const uint8_t *)info.map_base + ph->p_offset;
      if (ptrace_write_mem(pid, dst_addr, src_data, ph->p_filesz) != (ssize_t)ph->p_filesz) {
        LOGE("Failed copying PT_LOAD segment to remote process %d", pid);
        goto fail_unmap;
      }
    }
  }

  if (!apply_remote_relocations(pid, &info, load_bias, info.jmprel, info.pltrelsz, info.pltrel_type == DT_RELA) ||
      !apply_remote_relocations(pid, &info, load_bias, info.rel, info.relsz, false) ||
      !apply_remote_relocations(pid, &info, load_bias, info.rela, info.relasz, true)) {
    LOGE("Failed applying remote relocations for %s", lib_path);
    goto fail_unmap;
  }

  for (ElfW(Half) i = 0; i < info.phnum; i++) {
    const ElfW(Phdr) *ph = &info.phdr[i];
    if (ph->p_type != PT_LOAD) continue;

    uintptr_t seg_start = load_bias + PAGE_START(ph->p_vaddr, page_size);
    uintptr_t seg_end = load_bias + PAGE_END(ph->p_vaddr + ph->p_memsz, page_size);
    int prot = phdr_flags_to_prot(ph->p_flags);

    uintptr_t mprot_ret = ptrace_remote_syscall(
      pid, regs, __NR_mprotect,
      seg_start, seg_end - seg_start, (uintptr_t)prot,
      0, 0, 0
    );
    if ((intptr_t)mprot_ret < 0) {
      LOGW("Remote mprotect(%p) returned %zd", (void *)seg_start, (ssize_t)mprot_ret);
    }
  }

  uintptr_t entry_offset = elf_find_symbol_vaddr(&info, entry_symbol);
  if (entry_offset == 0) {
    LOGE("Failed to locate symbol '%s' in %s", entry_symbol, lib_path);
    goto fail_unmap;
  }

  result->map_base = remote_base;
  result->map_size = total_size;
  result->entry_addr = remote_base + entry_offset;

  elf_close(&info);
  return true;

fail_unmap:
  ptrace_remote_syscall(pid, regs, __NR_munmap, remote_base, total_size, 0, 0, 0, 0);
  elf_close(&info);
  return false;
}
