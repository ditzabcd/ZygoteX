#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include "elf_util.h"
#include "logging.h"
#include "misc.h"
#include "utils.h"

#ifndef NT_PRSTATUS
  #define NT_PRSTATUS 1
#endif

#ifndef NT_ARM_SYSTEM_CALL
  #define NT_ARM_SYSTEM_CALL 0x404
#endif

#ifndef PTRACE_SET_SYSCALL
  #define PTRACE_SET_SYSCALL 23
#endif

bool ptrace_get_regs(pid_t pid, zx_regs_t *regs) {
  if (regs == NULL) return false;

#if defined(__aarch64__)
  struct iovec iov = {
    .iov_base = regs,
    .iov_len = sizeof(*regs)
  };
  if (ptrace(PTRACE_GETREGSET, pid, (void *)NT_PRSTATUS, &iov) == -1) {
    PLOGE("PTRACE_GETREGSET(%d)", pid);
    return false;
  }
  return true;
#else
  if (ptrace(PTRACE_GETREGS, pid, NULL, regs) == -1) {
    PLOGE("PTRACE_GETREGS(%d)", pid);
    return false;
  }
  return true;
#endif
}

bool ptrace_set_regs(pid_t pid, const zx_regs_t *regs) {
  if (regs == NULL) return false;

#if defined(__aarch64__)
  struct iovec iov = {
    .iov_base = (void *)regs,
    .iov_len = sizeof(*regs)
  };
  if (ptrace(PTRACE_SETREGSET, pid, (void *)NT_PRSTATUS, &iov) == -1) {
    PLOGE("PTRACE_SETREGSET(%d)", pid);
    return false;
  }
  return true;
#else
  if (ptrace(PTRACE_SETREGS, pid, NULL, (void *)regs) == -1) {
    PLOGE("PTRACE_SETREGS(%d)", pid);
    return false;
  }
  return true;
#endif
}

ssize_t ptrace_read_mem(pid_t pid, uintptr_t remote_addr, void *buf, size_t len) {
  if (len == 0) return 0;

  struct iovec local_iov = {
    .iov_base = buf,
    .iov_len = len
  };
  struct iovec remote_iov = {
    .iov_base = (void *)remote_addr,
    .iov_len = len
  };

  ssize_t n = process_vm_readv(pid, &local_iov, 1, &remote_iov, 1, 0);
  if (n == (ssize_t)len) return n;

  char mem_path[64];
  snprintf(mem_path, sizeof(mem_path), "/proc/%d/mem", pid);
  int fd = open(mem_path, O_RDONLY | O_CLOEXEC);
  if (fd >= 0) {
    n = read_loop_offset(fd, buf, len, (off_t)remote_addr);
    close(fd);
    if (n == (ssize_t)len) return n;
  }

  size_t copied = 0;
  uint8_t *dst = (uint8_t *)buf;
  while (copied < len) {
    errno = 0;
    long word = ptrace(PTRACE_PEEKDATA, pid, (void *)(remote_addr + copied), NULL);
    if (word == -1 && errno != 0) {
      PLOGE("PTRACE_PEEKDATA(%d, %p)", pid, (void *)(remote_addr + copied));
      return -1;
    }
    size_t chunk = len - copied < sizeof(long) ? len - copied : sizeof(long);
    memcpy(dst + copied, &word, chunk);
    copied += chunk;
  }

  return (ssize_t)copied;
}

ssize_t ptrace_write_mem(pid_t pid, uintptr_t remote_addr, const void *buf, size_t len) {
  if (len == 0) return 0;

  struct iovec local_iov = {
    .iov_base = (void *)buf,
    .iov_len = len
  };
  struct iovec remote_iov = {
    .iov_base = (void *)remote_addr,
    .iov_len = len
  };

  ssize_t n = process_vm_writev(pid, &local_iov, 1, &remote_iov, 1, 0);
  if (n == (ssize_t)len) return n;

  char mem_path[64];
  snprintf(mem_path, sizeof(mem_path), "/proc/%d/mem", pid);
  int fd = open(mem_path, O_WRONLY | O_CLOEXEC);
  if (fd >= 0) {
    ssize_t written = pwrite(fd, buf, len, (off_t)remote_addr);
    close(fd);
    if (written == (ssize_t)len) return written;
  }

  size_t written = 0;
  const uint8_t *src = (const uint8_t *)buf;
  while (written < len) {
    long word = 0;
    size_t chunk = len - written < sizeof(long) ? len - written : sizeof(long);
    if (chunk < sizeof(long)) {
      errno = 0;
      word = ptrace(PTRACE_PEEKDATA, pid, (void *)(remote_addr + written), NULL);
      if (word == -1 && errno != 0) {
        PLOGE("PTRACE_PEEKDATA(%d) partial write", pid);
        return -1;
      }
    }
    memcpy(&word, src + written, chunk);
    if (ptrace(PTRACE_POKEDATA, pid, (void *)(remote_addr + written), (void *)word) == -1) {
      PLOGE("PTRACE_POKEDATA(%d, %p)", pid, (void *)(remote_addr + written));
      return -1;
    }
    written += chunk;
  }

  return (ssize_t)written;
}

bool ptrace_wait_for_signal(pid_t pid, int *status, int expected_sig) {
  int st = 0;
  while (true) {
    pid_t res;
    do {
      res = waitpid(pid, &st, __WALL);
    } while (res == -1 && errno == EINTR);

    if (res == -1) {
      PLOGE("waitpid(%d)", pid);
      return false;
    }

    if (status != NULL) *status = st;

    if (WIFEXITED(st) || WIFSIGNALED(st)) {
      LOGE("Target process %d terminated unexpectedly (status=0x%x)", pid, st);
      return false;
    }

    if (WIFSTOPPED(st)) {
      int sig = WSTOPSIG(st);
      if (expected_sig == 0 || sig == expected_sig || sig == (SIGTRAP | 0x80)) {
        return true;
      }
      if (ptrace(PTRACE_CONT, pid, NULL, (void *)(intptr_t)sig) == -1) {
        PLOGE("PTRACE_CONT(%d) forwarding sig %d", pid, sig);
        return false;
      }
    }
  }
}

uintptr_t ptrace_remote_syscall(pid_t pid, zx_regs_t *regs, long sysno,
                                uintptr_t arg0, uintptr_t arg1, uintptr_t arg2,
                                uintptr_t arg3, uintptr_t arg4, uintptr_t arg5) {
  zx_regs_t saved = *regs;
  zx_regs_t work = *regs;

#if defined(__aarch64__)
  work.regs[8] = (uint64_t)sysno;
  work.regs[0] = arg0;
  work.regs[1] = arg1;
  work.regs[2] = arg2;
  work.regs[3] = arg3;
  work.regs[4] = arg4;
  work.regs[5] = arg5;

  /* Execute svc #0 using existing syscall gadget or PC rewind if already at syscall */
  uint32_t orig_insn = 0;
  uintptr_t pc = (uintptr_t)work.pc;
  if (ptrace_read_mem(pid, pc, &orig_insn, sizeof(orig_insn)) != sizeof(orig_insn)) {
    return (uintptr_t)-1;
  }
  uint32_t svc_insn = 0xd4000001U; /* svc #0 */
  if (ptrace_write_mem(pid, pc, &svc_insn, sizeof(svc_insn)) != sizeof(svc_insn)) {
    return (uintptr_t)-1;
  }
#elif defined(__arm__)
  work.ARM_r7 = (unsigned long)sysno;
  work.ARM_r0 = arg0;
  work.ARM_r1 = arg1;
  work.ARM_r2 = arg2;
  work.ARM_r3 = arg3;
  work.ARM_r4 = arg4;
  work.ARM_r5 = arg5;

  bool is_thumb = (work.ARM_cpsr & (1U << 5)) != 0;
  uintptr_t pc = (uintptr_t)work.ARM_pc;
  uint32_t orig_insn = 0;
  size_t insn_size = is_thumb ? 2 : 4;
  if (ptrace_read_mem(pid, pc, &orig_insn, insn_size) != (ssize_t)insn_size) {
    return (uintptr_t)-1;
  }
  if (is_thumb) {
    uint16_t svc_thumb = 0xdf00U; /* svc #0 */
    if (ptrace_write_mem(pid, pc, &svc_thumb, sizeof(svc_thumb)) != sizeof(svc_thumb)) {
      return (uintptr_t)-1;
    }
  } else {
    uint32_t svc_arm = 0xef000000U; /* svc #0 */
    if (ptrace_write_mem(pid, pc, &svc_arm, sizeof(svc_arm)) != sizeof(svc_arm)) {
      return (uintptr_t)-1;
    }
  }
#elif defined(__x86_64__)
  work.rax = (unsigned long)sysno;
  work.rdi = arg0;
  work.rsi = arg1;
  work.rdx = arg2;
  work.r10 = arg3;
  work.r8 = arg4;
  work.r9 = arg5;

  uintptr_t pc = (uintptr_t)work.rip;
  uint16_t orig_insn = 0;
  if (ptrace_read_mem(pid, pc, &orig_insn, sizeof(orig_insn)) != sizeof(orig_insn)) {
    return (uintptr_t)-1;
  }
  uint16_t syscall_insn = 0x050fU; /* syscall */
  if (ptrace_write_mem(pid, pc, &syscall_insn, sizeof(syscall_insn)) != sizeof(syscall_insn)) {
    return (uintptr_t)-1;
  }
#elif defined(__i386__)
  work.eax = (long)sysno;
  work.ebx = (long)arg0;
  work.ecx = (long)arg1;
  work.edx = (long)arg2;
  work.esi = (long)arg3;
  work.edi = (long)arg4;
  work.ebp = (long)arg5;

  uintptr_t pc = (uintptr_t)work.eip;
  uint16_t orig_insn = 0;
  if (ptrace_read_mem(pid, pc, &orig_insn, sizeof(orig_insn)) != sizeof(orig_insn)) {
    return (uintptr_t)-1;
  }
  uint16_t int80_insn = 0x80cdU; /* int $0x80 */
  if (ptrace_write_mem(pid, pc, &int80_insn, sizeof(int80_insn)) != sizeof(int80_insn)) {
    return (uintptr_t)-1;
  }
#endif

  uintptr_t result = (uintptr_t)-1;
  if (!ptrace_set_regs(pid, &work)) goto restore_insn;

  if (ptrace(PTRACE_SINGLESTEP, pid, NULL, NULL) == -1) {
    PLOGE("PTRACE_SINGLESTEP(%d) syscall %ld", pid, sysno);
    goto restore_insn;
  }

  int status = 0;
  if (!ptrace_wait_for_signal(pid, &status, SIGTRAP)) goto restore_insn;

  if (ptrace_get_regs(pid, &work)) {
    result = (uintptr_t)REG_RET(work);
  }

restore_insn:
#if defined(__arm__)
  ptrace_write_mem(pid, pc, &orig_insn, insn_size);
#else
  ptrace_write_mem(pid, pc, &orig_insn, sizeof(orig_insn));
#endif
  ptrace_set_regs(pid, &saved);
  return result;
}

uintptr_t ptrace_remote_call(pid_t pid, zx_regs_t *regs, uintptr_t func_addr,
                             uintptr_t return_addr, const uintptr_t *args, size_t argc) {
  zx_regs_t saved = *regs;
  zx_regs_t work = *regs;

#if defined(__aarch64__)
  for (size_t i = 0; i < argc && i < 8; i++) {
    work.regs[i] = args[i];
  }
  if (argc > 8) {
    size_t stack_bytes = (argc - 8) * sizeof(uint64_t);
    work.sp = (work.sp - stack_bytes) & ~0xFULL;
    ptrace_write_mem(pid, (uintptr_t)work.sp, &args[8], stack_bytes);
  }
  work.regs[30] = return_addr; /* LR */
  work.pc = func_addr;
#elif defined(__arm__)
  for (size_t i = 0; i < argc && i < 4; i++) {
    work.uregs[i] = (unsigned long)args[i];
  }
  if (argc > 4) {
    size_t stack_bytes = (argc - 4) * sizeof(uint32_t);
    work.ARM_sp = (work.ARM_sp - stack_bytes) & ~0x7UL;
    uint32_t stack_args[16];
    size_t count = argc - 4 < 16 ? argc - 4 : 16;
    for (size_t i = 0; i < count; i++) stack_args[i] = (uint32_t)args[4 + i];
    ptrace_write_mem(pid, (uintptr_t)work.ARM_sp, stack_args, count * sizeof(uint32_t));
  }
  work.ARM_lr = (unsigned long)return_addr;
  if ((func_addr & 1U) != 0) {
    work.ARM_cpsr |= (1U << 5);
    work.ARM_pc = (unsigned long)(func_addr & ~1U);
  } else {
    work.ARM_cpsr &= ~(1U << 5);
    work.ARM_pc = (unsigned long)func_addr;
  }
#elif defined(__x86_64__)
  if (argc > 0) work.rdi = args[0];
  if (argc > 1) work.rsi = args[1];
  if (argc > 2) work.rdx = args[2];
  if (argc > 3) work.rcx = args[3];
  if (argc > 4) work.r8 = args[4];
  if (argc > 5) work.r9 = args[5];

  work.rsp = (work.rsp - sizeof(uint64_t)) & ~0xFULL;
  if (argc > 6) {
    size_t stack_bytes = (argc - 6) * sizeof(uint64_t);
    work.rsp = (work.rsp - stack_bytes) & ~0xFULL;
    ptrace_write_mem(pid, (uintptr_t)work.rsp, &args[6], stack_bytes);
  }
  work.rsp -= sizeof(uint64_t);
  uint64_t ret_slot = (uint64_t)return_addr;
  ptrace_write_mem(pid, (uintptr_t)work.rsp, &ret_slot, sizeof(ret_slot));
  work.rip = func_addr;
#elif defined(__i386__)
  work.esp = (work.esp - sizeof(uint32_t)) & ~0xFUL;
  if (argc > 0) {
    size_t count = argc < 16 ? argc : 16;
    uint32_t stack_args[16];
    for (size_t i = 0; i < count; i++) stack_args[i] = (uint32_t)args[i];
    size_t stack_bytes = count * sizeof(uint32_t);
    work.esp -= stack_bytes;
    ptrace_write_mem(pid, (uintptr_t)work.esp, stack_args, stack_bytes);
  }
  work.esp -= sizeof(uint32_t);
  uint32_t ret_slot = (uint32_t)return_addr;
  ptrace_write_mem(pid, (uintptr_t)work.esp, &ret_slot, sizeof(ret_slot));
  work.eip = (long)func_addr;
#endif

  uintptr_t result = (uintptr_t)-1;
  if (!ptrace_set_regs(pid, &work)) {
    ptrace_set_regs(pid, &saved);
    return result;
  }

  if (ptrace(PTRACE_CONT, pid, NULL, NULL) == -1) {
    PLOGE("PTRACE_CONT(%d) remote call", pid);
    ptrace_set_regs(pid, &saved);
    return result;
  }

  int status = 0;
  /* Expect SIGSEGV when returning to invalid return_addr (e.g. 0x0) or SIGTRAP */
  if (ptrace_wait_for_signal(pid, &status, 0)) {
    if (ptrace_get_regs(pid, &work)) {
      result = (uintptr_t)REG_RET(work);
    }
  }

  ptrace_set_regs(pid, &saved);
  return result;
}

uintptr_t find_module_base(pid_t pid, const char *module_substr, char *resolved_path, size_t path_size) {
  if (module_substr == NULL) return 0;

  char pid_str[32];
  snprintf(pid_str, sizeof(pid_str), "%d", pid);

  struct maps_info maps;
  if (!parse_maps(pid_str, &maps)) return 0;

  uintptr_t base = 0;
  for (size_t i = 0; i < maps.length; i++) {
    const struct map_entry *m = &maps.maps[i];
    if (m->path == NULL || m->path[0] == '\0') continue;
    if (strstr(m->path, module_substr) == NULL) continue;

    if (base == 0 || m->start < base) {
      base = m->start;
      if (resolved_path != NULL && path_size > 0) {
        snprintf(resolved_path, path_size, "%s", m->path);
      }
    }
  }

  free_maps(&maps);
  return base;
}

uintptr_t resolve_remote_symbol(pid_t pid, const char *lib_substr, const char *symbol_name) {
  char path[PATH_MAX] = { 0 };
  uintptr_t base = find_module_base(pid, lib_substr, path, sizeof(path));
  if (base == 0 || path[0] == '\0') return 0;

  struct elf_info info;
  if (!elf_open(path, &info)) return 0;

  uintptr_t sym_vaddr = elf_find_symbol_vaddr(&info, symbol_name);
  elf_close(&info);

  if (sym_vaddr == 0) return 0;
  return base + sym_vaddr;
}

uintptr_t resolve_remote_got(pid_t pid, const char *lib_substr, const char *symbol_name) {
  char path[PATH_MAX] = { 0 };
  uintptr_t base = find_module_base(pid, lib_substr, path, sizeof(path));
  if (base == 0 || path[0] == '\0') return 0;

  struct elf_info info;
  if (!elf_open(path, &info)) return 0;

  uintptr_t got_vaddr = elf_find_got_vaddr(&info, symbol_name);
  elf_close(&info);

  if (got_vaddr == 0) return 0;
  return base + got_vaddr;
}
