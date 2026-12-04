#include "platform/android.h"
#include "core/config.h"
#include "internal/core_internal.h"

#include <dlfcn.h>
#include <errno.h>
#include <inttypes.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef NT_PRSTATUS
#define NT_PRSTATUS 1
#endif

#if defined(__aarch64__)
typedef struct user_pt_regs zx_regs_t;
#elif defined(__arm__)
typedef struct user_regs zx_regs_t;
#elif defined(__x86_64__) || defined(__i386__)
typedef struct user_regs_struct zx_regs_t;
#else
#error "Unsupported target architecture for ptrace injection"
#endif

static bool get_regs(pid_t pid, zx_regs_t *regs) {
    struct iovec iov = {
        .iov_base = regs,
        .iov_len = sizeof(*regs)
    };
    return ptrace(PTRACE_GETREGSET, pid, (void *)(uintptr_t)NT_PRSTATUS, &iov) == 0;
}

static bool set_regs(pid_t pid, const zx_regs_t *regs) {
    struct iovec iov = {
        .iov_base = (void *)regs,
        .iov_len = sizeof(*regs)
    };
    return ptrace(PTRACE_SETREGSET, pid, (void *)(uintptr_t)NT_PRSTATUS, &iov) == 0;
}

static uintptr_t get_pc(const zx_regs_t *regs) {
#if defined(__aarch64__)
    return (uintptr_t)regs->pc;
#elif defined(__arm__)
    return (uintptr_t)regs->uregs[15];
#elif defined(__x86_64__)
    return (uintptr_t)regs->rip;
#elif defined(__i386__)
    return (uintptr_t)regs->eip;
#endif
}

static void set_pc(zx_regs_t *regs, uintptr_t pc) {
#if defined(__aarch64__)
    regs->pc = (uint64_t)pc;
    regs->pstate &= ~(0x3ULL << 10);
#elif defined(__arm__)
    regs->uregs[15] = (unsigned long)(pc & ~1UL);
    if ((pc & 1UL) != 0) {
        regs->uregs[16] |= (1UL << 5);
    } else {
        regs->uregs[16] &= ~(1UL << 5);
    }
#elif defined(__x86_64__)
    regs->rip = (unsigned long long)pc;
#elif defined(__i386__)
    regs->eip = (unsigned long)pc;
#endif
}

ZX_UNUSED static uintptr_t get_sp(const zx_regs_t *regs) {
#if defined(__aarch64__)
    return (uintptr_t)regs->sp;
#elif defined(__arm__)
    return (uintptr_t)regs->uregs[13];
#elif defined(__x86_64__)
    return (uintptr_t)regs->rsp;
#elif defined(__i386__)
    return (uintptr_t)regs->esp;
#endif
}

ZX_UNUSED static void set_sp(zx_regs_t *regs, uintptr_t sp) {
#if defined(__aarch64__)
    regs->sp = (uint64_t)sp;
#elif defined(__arm__)
    regs->uregs[13] = (unsigned long)sp;
#elif defined(__x86_64__)
    regs->rsp = (unsigned long long)sp;
#elif defined(__i386__)
    regs->esp = (unsigned long)sp;
#endif
}

static uintptr_t get_ret_val(const zx_regs_t *regs) {
#if defined(__aarch64__)
    return (uintptr_t)regs->regs[0];
#elif defined(__arm__)
    return (uintptr_t)regs->uregs[0];
#elif defined(__x86_64__)
    return (uintptr_t)regs->rax;
#elif defined(__i386__)
    return (uintptr_t)regs->eax;
#endif
}

static bool write_remote_mem(pid_t pid, uintptr_t remote_addr, const void *data, size_t len) {
    const uint8_t *bytes = (const uint8_t *)data;
    size_t word_size = sizeof(long);
    size_t off = 0;

    while (off < len) {
        long word = 0;
        size_t chunk = len - off;
        if (chunk < word_size) {
            errno = 0;
            word = ptrace(PTRACE_PEEKDATA, pid, (void *)(remote_addr + off), NULL);
            if (errno != 0) {
                return false;
            }
            memcpy(&word, bytes + off, chunk);
        } else {
            memcpy(&word, bytes + off, word_size);
        }

        if (ptrace(PTRACE_POKEDATA, pid, (void *)(remote_addr + off), (void *)word) != 0) {
            return false;
        }
        off += word_size;
    }
    return true;
}

static void fixup_interrupted_syscall(pid_t pid, zx_regs_t *regs) {
    uintptr_t pc = get_pc(regs);
    if (pc == 0) {
        return;
    }

    errno = 0;
    long word = ptrace(PTRACE_PEEKTEXT, pid, (void *)pc, NULL);
    if (errno != 0) {
        return;
    }

#if defined(__aarch64__)
    if ((uint32_t)word == 0xd4000001U) {
        regs->pc += 4;
        regs->regs[0] = (uint64_t)(-(int64_t)EINTR);
    }
#elif defined(__arm__)
    if ((regs->uregs[16] & (1UL << 5)) != 0) {
        if ((uint16_t)word == 0xdf00U) {
            regs->uregs[15] += 2;
            regs->uregs[0] = (unsigned long)(-EINTR);
        }
    } else if ((uint32_t)word == 0xef000000U) {
        regs->uregs[15] += 4;
        regs->uregs[0] = (unsigned long)(-EINTR);
    }
#elif defined(__x86_64__)
    if ((uint16_t)word == 0x050fU) {
        regs->rip += 2;
        regs->rax = (unsigned long long)(-(long long)EINTR);
    }
#elif defined(__i386__)
    if ((uint16_t)word == 0x80cdU) {
        regs->eip += 2;
        regs->eax = (unsigned long)(-EINTR);
    }
#endif
}

static uintptr_t find_remote_module_base(pid_t pid, const char *mod_substr,
                                         char *out_path, size_t path_cap) {
    char maps_path[64];
    snprintf(maps_path, sizeof(maps_path), "/proc/%d/maps", (int)pid);
    FILE *fp = fopen(maps_path, "r");
    if (fp == NULL) {
        return 0;
    }

    char line[512];
    uintptr_t base = 0;
    while (fgets(line, sizeof(line), fp) != NULL) {
        if (strstr(line, mod_substr) == NULL) {
            continue;
        }
        uintptr_t start = 0;
        uintptr_t offset = 0;
        int path_pos = 0;
        if (sscanf(line, "%" SCNxPTR "-%*x %*4s %" SCNxPTR " %*x:%*x %*u %n",
                   &start, &offset, &path_pos) >= 2) {
            if (base == 0 || offset == 0) {
                base = start - offset;
                if (out_path != NULL && path_cap > 0 && path_pos > 0) {
                    char *p = line + path_pos;
                    while (*p == ' ' || *p == '\t') {
                        p++;
                    }
                    size_t l = strcspn(p, "\r\n");
                    if (l > 0 && l < path_cap) {
                        memcpy(out_path, p, l);
                        out_path[l] = '\0';
                    }
                }
                if (offset == 0) {
                    break;
                }
            }
        }
    }
    fclose(fp);
    return base;
}

static uintptr_t resolve_remote_symbol(pid_t pid, const char *mod_substr, const char *sym_name) {
    char local_path[ZX_MAX_PATH] = {0};
    char remote_path[ZX_MAX_PATH] = {0};

    uintptr_t local_base = find_remote_module_base(getpid(), mod_substr,
                                                   local_path, sizeof(local_path));
    uintptr_t remote_base = find_remote_module_base(pid, mod_substr,
                                                    remote_path, sizeof(remote_path));
    if (local_base == 0 || remote_base == 0 || local_path[0] == '\0') {
        return 0;
    }

    zx_elf_image_t img;
    if (zx_elf_open_by_path(local_path, local_base, &img) != ZX_OK) {
        return 0;
    }
    void *local_sym = zx_elf_find_symbol(&img, sym_name);
    zx_elf_close(&img);

    if (local_sym == NULL) {
        return 0;
    }
    uintptr_t offset = (uintptr_t)local_sym - local_base;
    return remote_base + offset;
}

static bool wait_for_trap(pid_t pid) {
    for (;;) {
        int status = 0;
        pid_t r = waitpid(pid, &status, __WALL);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (WIFEXITED(status) || WIFSIGNALED(status)) {
            return false;
        }
        if (WIFSTOPPED(status)) {
            int sig = WSTOPSIG(status);
            if (sig == SIGTRAP) {
                return true;
            }
            if (sig == SIGCHLD || sig == SIGURG || sig == SIGWINCH) {
                (void)ptrace(PTRACE_CONT, pid, NULL, (void *)(uintptr_t)sig);
                continue;
            }
            return true;
        }
    }
}

static bool remote_call(pid_t pid, zx_regs_t *regs, uintptr_t func_addr,
                        uintptr_t return_addr, const uintptr_t *args,
                        size_t arg_count, uintptr_t *out_ret) {
    set_pc(regs, func_addr);

#if defined(__aarch64__)
    for (size_t i = 0; i < arg_count && i < 8; i++) {
        regs->regs[i] = (uint64_t)args[i];
    }
    regs->regs[30] = (uint64_t)return_addr;
#elif defined(__arm__)
    for (size_t i = 0; i < arg_count && i < 4; i++) {
        regs->uregs[i] = (unsigned long)args[i];
    }
    regs->uregs[14] = (unsigned long)return_addr;
#elif defined(__x86_64__)
    uintptr_t sp = (get_sp(regs) - 128u) & ~0xFULL;
    sp -= sizeof(uintptr_t);
    if (!write_remote_mem(pid, sp, &return_addr, sizeof(return_addr))) {
        return false;
    }
    set_sp(regs, sp);
    if (arg_count > 0) regs->rdi = args[0];
    if (arg_count > 1) regs->rsi = args[1];
    if (arg_count > 2) regs->rdx = args[2];
    if (arg_count > 3) regs->rcx = args[3];
    if (arg_count > 4) regs->r8 = args[4];
    if (arg_count > 5) regs->r9 = args[5];
#elif defined(__i386__)
    uintptr_t sp = (get_sp(regs) - 64u) & ~0xFULL;
    for (size_t i = arg_count; i > 0; i--) {
        sp -= sizeof(uintptr_t);
        if (!write_remote_mem(pid, sp, &args[i - 1], sizeof(uintptr_t))) {
            return false;
        }
    }
    sp -= sizeof(uintptr_t);
    if (!write_remote_mem(pid, sp, &return_addr, sizeof(return_addr))) {
        return false;
    }
    set_sp(regs, sp);
#endif

    if (!set_regs(pid, regs)) {
        return false;
    }

    if (ptrace(PTRACE_CONT, pid, NULL, NULL) != 0) {
        return false;
    }

    if (!wait_for_trap(pid)) {
        return false;
    }

    if (!get_regs(pid, regs)) {
        return false;
    }

    if (out_ret != NULL) {
        *out_ret = get_ret_val(regs);
    }
    return true;
}

bool zx_ptrace_inject(pid_t pid, const char *lib_path, const char *workdir,
                      zx_trace_mode_t mode, bool *out_hooked) {
    if (out_hooked != NULL) {
        *out_hooked = false;
    }
    if (pid <= 1 || lib_path == NULL || lib_path[0] == '\0') {
        return false;
    }

    bool attached = false;
    if (ptrace(PTRACE_SEIZE, pid, NULL, (void *)(uintptr_t)PTRACE_O_TRACESYSGOOD) == 0) {
        if (ptrace(PTRACE_INTERRUPT, pid, NULL, NULL) != 0) {
            ptrace(PTRACE_DETACH, pid, NULL, NULL);
            return false;
        }
        attached = true;
    } else if (ptrace(PTRACE_ATTACH, pid, NULL, NULL) == 0) {
        attached = true;
    }

    if (!attached) {
        PLOGE("failed to attach to target pid %d", (int)pid);
        return false;
    }

    if (!wait_for_trap(pid)) {
        ptrace(PTRACE_DETACH, pid, NULL, NULL);
        return false;
    }

    zx_regs_t saved_regs;
    zx_regs_t work_regs;
    if (!get_regs(pid, &saved_regs)) {
        ptrace(PTRACE_DETACH, pid, NULL, NULL);
        return false;
    }
    work_regs = saved_regs;

    uintptr_t remote_mmap = resolve_remote_symbol(pid, "libc.so", "mmap");
    uintptr_t remote_munmap = resolve_remote_symbol(pid, "libc.so", "munmap");
    uintptr_t remote_dlopen = resolve_remote_symbol(pid, "libdl.so", "dlopen");
    uintptr_t remote_dlsym = resolve_remote_symbol(pid, "libdl.so", "dlsym");
    uintptr_t libc_base = find_remote_module_base(pid, "libc.so", NULL, 0);

    bool success = false;
    if (remote_mmap != 0 && remote_munmap != 0 && remote_dlopen != 0 &&
        remote_dlsym != 0 && libc_base != 0) {
        uintptr_t mmap_args[6] = {
            0, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
            MAP_PRIVATE | MAP_ANONYMOUS, (uintptr_t)-1, 0
        };
        uintptr_t scratch = 0;
        if (remote_call(pid, &work_regs, remote_mmap, libc_base, mmap_args, 6, &scratch) &&
            scratch != 0 && scratch != (uintptr_t)MAP_FAILED) {
            const char *dir = (workdir != NULL) ? workdir : ZX_DEFAULT_WORKDIR;
            const char *entry_sym = "entry";

            uintptr_t lib_str_addr = scratch;
            uintptr_t dir_str_addr = scratch + 512;
            uintptr_t sym_str_addr = scratch + 1024;
            uintptr_t trap_addr = scratch + 2048;

#if defined(__aarch64__)
            uint32_t trap_insn = 0xd4200000U;
#elif defined(__arm__)
            uint32_t trap_insn = 0xe1200070U;
#elif defined(__x86_64__) || defined(__i386__)
            uint32_t trap_insn = 0x909090ccU;
#endif
            write_remote_mem(pid, lib_str_addr, lib_path, strlen(lib_path) + 1);
            write_remote_mem(pid, dir_str_addr, dir, strlen(dir) + 1);
            write_remote_mem(pid, sym_str_addr, entry_sym, strlen(entry_sym) + 1);
            write_remote_mem(pid, trap_addr, &trap_insn, sizeof(trap_insn));

            uintptr_t dlopen_args[2] = { lib_str_addr, RTLD_NOW };
            uintptr_t handle = 0;
            if (remote_call(pid, &work_regs, remote_dlopen, trap_addr, dlopen_args, 2, &handle) &&
                handle != 0) {
                uintptr_t dlsym_args[2] = { handle, sym_str_addr };
                uintptr_t entry_fn = 0;
                if (remote_call(pid, &work_regs, remote_dlsym, trap_addr, dlsym_args, 2, &entry_fn) &&
                    entry_fn != 0) {
                    uintptr_t entry_args[4] = { 0, 0, dir_str_addr, (uintptr_t)mode };
                    uintptr_t entry_ret = 0;
                    if (remote_call(pid, &work_regs, entry_fn, trap_addr, entry_args, 4, &entry_ret)) {
                        success = true;
                        if (out_hooked != NULL) {
                            *out_hooked = (entry_ret != 0);
                        }
                    }
                }
            }

            uintptr_t munmap_args[2] = { scratch, 4096 };
            uintptr_t unmap_ret = 0;
            remote_call(pid, &work_regs, remote_munmap, trap_addr, munmap_args, 2, &unmap_ret);
        }
    }

    fixup_interrupted_syscall(pid, &saved_regs);
    set_regs(pid, &saved_regs);
    ptrace(PTRACE_DETACH, pid, NULL, NULL);
    return success;
}
