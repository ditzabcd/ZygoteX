#ifndef PTRACER_UTILS_H
#define PTRACER_UTILS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/user.h>

#if defined(__aarch64__)
  typedef struct user_pt_regs zx_regs_t;
  #define REG_PC(r) ((r).pc)
  #define REG_SP(r) ((r).sp)
  #define REG_RET(r) ((r).regs[0])
#elif defined(__arm__)
  typedef struct pt_regs zx_regs_t;
  #define REG_PC(r) ((r).ARM_pc)
  #define REG_SP(r) ((r).ARM_sp)
  #define REG_RET(r) ((r).ARM_r0)
#elif defined(__x86_64__)
  typedef struct user_regs_struct zx_regs_t;
  #define REG_PC(r) ((r).rip)
  #define REG_SP(r) ((r).rsp)
  #define REG_RET(r) ((r).rax)
#elif defined(__i386__)
  typedef struct user_regs_struct zx_regs_t;
  #define REG_PC(r) ((r).eip)
  #define REG_SP(r) ((r).esp)
  #define REG_RET(r) ((r).eax)
#else
  #error "Unsupported architecture"
#endif

bool ptrace_get_regs(pid_t pid, zx_regs_t *regs);

bool ptrace_set_regs(pid_t pid, const zx_regs_t *regs);

ssize_t ptrace_read_mem(pid_t pid, uintptr_t remote_addr, void *buf, size_t len);

ssize_t ptrace_write_mem(pid_t pid, uintptr_t remote_addr, const void *buf, size_t len);

bool ptrace_wait_for_signal(pid_t pid, int *status, int expected_sig);

uintptr_t ptrace_remote_syscall(pid_t pid, zx_regs_t *regs, long sysno,
                                uintptr_t arg0, uintptr_t arg1, uintptr_t arg2,
                                uintptr_t arg3, uintptr_t arg4, uintptr_t arg5);

uintptr_t ptrace_remote_call(pid_t pid, zx_regs_t *regs, uintptr_t func_addr,
                             uintptr_t return_addr, const uintptr_t *args, size_t argc);

uintptr_t find_module_base(pid_t pid, const char *module_substr, char *resolved_path, size_t path_size);

uintptr_t resolve_remote_symbol(pid_t pid, const char *lib_substr, const char *symbol_name);

uintptr_t resolve_remote_got(pid_t pid, const char *lib_substr, const char *symbol_name);

#endif /* PTRACER_UTILS_H */
