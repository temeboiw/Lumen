/* Minimal compiler-runtime helpers required by freestanding I386 PE DLLs.
 * Keep these implementations independent of compiler-rt/libgcc. */
#include <stdint.h>

/* One restoring divider built only from 32-bit ops: quotient and remainder of an unsigned 64-bit division. */
static void udivmod64(uint64_t numerator, uint64_t denominator, uint64_t *quot, uint64_t *rem) {
    uint32_t nh = (uint32_t)(numerator >> 32);
    uint32_t nl = (uint32_t)numerator;
    uint32_t dh = (uint32_t)(denominator >> 32);
    uint32_t dl = (uint32_t)denominator;
    uint32_t rh = 0, rl = 0;
    uint32_t qh = 0, ql = 0;

    for (unsigned i = 0; i < 64; ++i) {
        uint32_t bit = nh >> 31;
        nh = (nh << 1) | (nl >> 31);
        nl <<= 1;

        uint32_t carry = rh >> 31;
        rh = (rh << 1) | (rl >> 31);
        rl = (rl << 1) | bit;

        uint32_t qbit = 0;
        if (carry || rh > dh || (rh == dh && rl >= dl)) {
            uint32_t old_rl = rl;
            rl -= dl;
            rh = rh - dh - (old_rl < dl);
            qbit = 1;
        }

        qh = (qh << 1) | (ql >> 31);
        ql = (ql << 1) | qbit;
    }
    *quot = ((uint64_t)qh << 32) | ql;
    *rem = ((uint64_t)rh << 32) | rl;
}

/* LLVM's Windows I386 lowering calls these exact COFF symbols for unsigned 64-bit division / remainder.
 * They are __stdcall: the four argument dwords are popped by the callee ("ret 16"), result in edx:eax. */
__attribute__((stdcall)) uint64_t lumen_aulldiv(uint64_t numerator, uint64_t denominator)
    __asm__("__aulldiv");
__attribute__((stdcall)) uint64_t lumen_aullrem(uint64_t numerator, uint64_t denominator)
    __asm__("__aullrem");

__attribute__((stdcall)) uint64_t lumen_aulldiv(uint64_t numerator, uint64_t denominator) {
    uint64_t q, r;
    if (!denominator) return UINT64_MAX;
    udivmod64(numerator, denominator, &q, &r);
    return q;
}

__attribute__((stdcall)) uint64_t lumen_aullrem(uint64_t numerator, uint64_t denominator) {
    uint64_t q, r;
    if (!denominator) return numerator;
    udivmod64(numerator, denominator, &q, &r);
    return r;
}

/* MSVC-compatible x86 stack probe. EAX contains the requested allocation
 * size. Probe each intervening page; the caller adjusts ESP after return. */
void lumen_chkstk(void) __asm__("__chkstk");
__attribute__((naked)) void lumen_chkstk(void) {
    __asm__ volatile(
        "pushl %ecx\n"
        "pushl %edx\n"
        "leal 12(%esp), %ecx\n"
        "movl %ecx, %edx\n"
        "subl %eax, %edx\n"
        "1:\n"
        "subl $4096, %ecx\n"
        "cmpl %edx, %ecx\n"
        "jbe 2f\n"
        "testl %eax, (%ecx)\n"
        "jmp 1b\n"
        "2:\n"
        "testl %eax, (%edx)\n"
        "popl %edx\n"
        "popl %ecx\n"
        "ret\n"
    );
}
