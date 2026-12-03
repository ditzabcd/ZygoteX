#ifndef REGISTERS_H
#define REGISTERS_H

static inline void registers_clear(void) {
#if defined(__aarch64__)
  __asm__ volatile(
    "mov x0, xzr\n\t"
    "mov x1, xzr\n\t"
    "mov x2, xzr\n\t"
    "mov x3, xzr\n\t"
    "mov x4, xzr\n\t"
    "mov x5, xzr\n\t"
    "mov x6, xzr\n\t"
    "mov x7, xzr\n\t"
    "mov x8, xzr\n\t"
    "mov x9, xzr\n\t"
    "mov x10, xzr\n\t"
    "mov x11, xzr\n\t"
    "mov x12, xzr\n\t"
    "mov x13, xzr\n\t"
    "mov x14, xzr\n\t"
    "mov x15, xzr\n\t"
    "mov x16, xzr\n\t"
    "mov x17, xzr\n\t"
    "eor v0.16b, v0.16b, v0.16b\n\t"
    "eor v1.16b, v1.16b, v1.16b\n\t"
    "eor v2.16b, v2.16b, v2.16b\n\t"
    "eor v3.16b, v3.16b, v3.16b\n\t"
    :
    :
    : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7",
      "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15",
      "x16", "x17", "v0", "v1", "v2", "v3", "memory"
  );
#elif defined(__arm__)
  __asm__ volatile(
    "mov r0, #0\n\t"
    "mov r1, #0\n\t"
    "mov r2, #0\n\t"
    "mov r3, #0\n\t"
    "mov r12, #0\n\t"
    :
    :
    : "r0", "r1", "r2", "r3", "r12", "memory"
  );
#elif defined(__x86_64__)
  __asm__ volatile(
    "xor %%rax, %%rax\n\t"
    "xor %%rcx, %%rcx\n\t"
    "xor %%rdx, %%rdx\n\t"
    "xor %%rsi, %%rsi\n\t"
    "xor %%rdi, %%rdi\n\t"
    "xor %%r8, %%r8\n\t"
    "xor %%r9, %%r9\n\t"
    "xor %%r10, %%r10\n\t"
    "xor %%r11, %%r11\n\t"
    "pxor %%xmm0, %%xmm0\n\t"
    "pxor %%xmm1, %%xmm1\n\t"
    :
    :
    : "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "xmm0", "xmm1", "memory"
  );
#elif defined(__i386__)
  __asm__ volatile(
    "xor %%eax, %%eax\n\t"
    "xor %%ecx, %%ecx\n\t"
    "xor %%edx, %%edx\n\t"
    :
    :
    : "eax", "ecx", "edx", "memory"
  );
#endif
}

#endif /* REGISTERS_H */
