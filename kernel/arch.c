#include "kernel.h"

typedef struct __attribute__((packed)) { uint16_t limit; uint64_t base; } dtr_t;
typedef struct __attribute__((packed)) {
    uint32_t r0; uint64_t rsp0, rsp1, rsp2, r1, ist[7], r2; uint16_t r3, iomap;
} tss_t;
typedef struct __attribute__((packed)) {
    uint16_t off0, sel; uint8_t ist, type; uint16_t off1; uint32_t off2, zero;
} idt_gate_t;

static uint64_t gdt[9];
static tss_t tss;
static idt_gate_t idt[256];
static uint8_t df_stack[8192] __attribute__((aligned(16)));
extern uint64_t isr_table[];

static const char *exc_names[] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow", "bound range", "invalid opcode",
    "device not available", "double fault", "coprocessor", "invalid TSS", "segment not present",
    "stack fault", "general protection", "page fault", "reserved", "x87 FP", "alignment check",
    "machine check", "SIMD FP" };

static inline uint64_t rdmsr(uint32_t m) { uint32_t a, d; __asm__ volatile("rdmsr" : "=a"(a), "=d"(d) : "c"(m)); return ((uint64_t)d << 32) | a; }
static inline void wrmsr(uint32_t m, uint64_t v) { __asm__ volatile("wrmsr" :: "c"(m), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }

void tss_set_rsp0(uint64_t rsp0) { tss.rsp0 = rsp0; kernel_rsp0 = rsp0; }

void arch_init(void) {
    gdt[0] = 0;
    gdt[1] = 0x00AF9A000000FFFFULL;  /* 0x08 kernel code */
    gdt[2] = 0x00CF92000000FFFFULL;  /* 0x10 kernel data */
    gdt[3] = 0x00CFF2000000FFFFULL;  /* 0x18 user data   */
    gdt[4] = 0x00AFFA000000FFFFULL;  /* 0x20 user code   */
    uint64_t tb = (uint64_t)&tss, tl = sizeof(tss) - 1;
    gdt[5] = (tl & 0xFFFF) | ((tb & 0xFFFFFF) << 16) | (0x89ULL << 40) | (((tl >> 16) & 0xF) << 48) | (((tb >> 24) & 0xFF) << 56);
    gdt[6] = tb >> 32;
    gdt[7] = 0x00CFF2000000FFFFULL;  /* 0x38 32-bit user data (compatibility mode) */
    gdt[8] = 0x00CFFA000000FFFFULL;  /* 0x40 32-bit user code (compatibility mode) */
    tss.iomap = sizeof(tss);
    tss.ist[0] = (uint64_t)df_stack + sizeof df_stack;
    dtr_t g = { sizeof gdt - 1, (uint64_t)gdt };
    __asm__ volatile("lgdt %0" :: "m"(g));
    __asm__ volatile("pushq $0x08\n\tlea 1f(%%rip), %%rax\n\tpushq %%rax\n\tlretq\n1:\n\t"
                     "mov $0x10, %%ax\n\tmov %%ax, %%ds\n\tmov %%ax, %%es\n\tmov %%ax, %%ss\n\t"
                     "xor %%eax, %%eax\n\tmov %%ax, %%fs\n\tmov %%ax, %%gs" ::: "rax", "memory");
    __asm__ volatile("ltr %0" :: "r"((uint16_t)0x28));

    for (int i = 0; i < 48; i++) {
        uint64_t a = isr_table[i];
        idt[i].off0 = a & 0xFFFF; idt[i].sel = 0x08; idt[i].ist = (i == 8) ? 1 : 0;
        idt[i].type = 0x8E; idt[i].off1 = (a >> 16) & 0xFFFF; idt[i].off2 = a >> 32;
    }
    extern void isr128(void);
    uint64_t a128 = (uint64_t)isr128;
    idt[128].off0 = a128 & 0xFFFF; idt[128].sel = 0x08; idt[128].ist = 0;
    idt[128].type = 0xEE; /* present, DPL3, 64-bit interrupt gate */
    idt[128].off1 = (a128 >> 16) & 0xFFFF; idt[128].off2 = a128 >> 32;
    dtr_t d = { sizeof idt - 1, (uint64_t)idt };
    __asm__ volatile("lidt %0" :: "m"(d));

    /* EFER: SCE + NXE, SYSCALL MSRs */
    wrmsr(0xC0000080, rdmsr(0xC0000080) | 1 | (1 << 11));
    wrmsr(0xC0000081, (0x10ULL << 48) | (0x08ULL << 32));
    wrmsr(0xC0000082, (uint64_t)syscall_entry);
    wrmsr(0xC0000084, 0x700);
    /* PAT: make entry 4 write-combining (default PAT: WB,WT,UC-,UC,WB,WT,UC-,UC) for the framebuffer */
    wrmsr(0x277, 0x0007040100070406ULL);
    /* SMEP if available */
    uint32_t a = 7, b, c = 0, dd;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(dd));
    if (b & (1 << 7)) {
        uint64_t cr4; __asm__ volatile("mov %%cr4,%0" : "=r"(cr4)); cr4 |= 1 << 20;
        __asm__ volatile("mov %0,%%cr4" :: "r"(cr4));
    }
}

void isr_handler(regs_t *r) {
    if (r->int_no == 128) { syscall_dispatch(r); return; }
    if (r->int_no >= 32) {
        uint32_t irq = (uint32_t)r->int_no - 32;
        HalEndOfInterrupt(irq);
        if (irq == 0) {
            ticks++;
            if (current) current->cpu_ticks++;
            VidBlink();
            if ((r->cs & 3) || current_thread == &threads[0]) schedule();
        } else irq_dispatch(irq);
        return;
    }
    uint64_t cr2; __asm__ volatile("mov %%cr2,%0" : "=r"(cr2));
    const char *nm = r->int_no < 20 ? exc_names[r->int_no] : "exception";
    if (r->cs & 3) {
        if(current&&current->wow64){
            kprintf("\nWOW64 TRAP vector=%lu err=%lx CR2=%lx RIP=%lx RSP=%lx RFLAGS=%lx CS=%lx SS=%lx FSBASE=%lx\n",
                    r->int_no,r->err,cr2,r->rip,r->rsp,r->rflags,r->cs,r->ss,user_fs_base);
            wow64_trace_dump(r->int_no==14?"page fault":"user exception");
        }
        kprintf("\n\x1b[91m[%s pid %d] %s at rip=%lx", current->name, current->pid, nm, r->rip);
        if (r->int_no == 14) {
            kprintf(" addr=%lx err=%lx", cr2, r->err);
            kprintf("\n  RAX=%lx RBX=%lx RCX=%lx RDX=%lx", r->rax, r->rbx, r->rcx, r->rdx);
            kprintf("\n  RSI=%lx RDI=%lx RBP=%lx RSP=%lx", r->rsi, r->rdi, r->rbp, r->rsp);
            kprintf("\n  R8=%lx R9=%lx R10=%lx R11=%lx", r->r8, r->r9, r->r10, r->r11);
            kprintf("\n  R12=%lx R13=%lx R14=%lx R15=%lx", r->r12, r->r13, r->r14, r->r15);
            kprintf("\n  CS=%lx SS=%lx TEB=%lx\n  CODE:", r->cs, r->ss, current && current->wow64 ? current->wow64_teb : 0);
            if (current && current->wow64) {
                uint32_t teb = (uint32_t)current->wow64_teb, tls = 0, block = 0;
                uint32_t tls_epoch = 0, global_epoch = 0, object_vtable = 0;
                uint64_t pa = vmm_virt_to_phys(current->cr3, (uint64_t)teb + 0x2C);
                if (pa) memcpy(&tls, P2V(pa), 4);
                pa = tls ? vmm_virt_to_phys(current->cr3, tls) : 0;
                if (pa) memcpy(&block, P2V(pa), 4);
                pa = block ? vmm_virt_to_phys(current->cr3, (uint64_t)block + 4) : 0;
                if (pa) memcpy(&tls_epoch, P2V(pa), 4);
                pa = vmm_virt_to_phys(current->cr3, 0x454184);
                if (pa) memcpy(&global_epoch, P2V(pa), 4);
                pa = vmm_virt_to_phys(current->cr3, 0x45418C);
                if (pa) memcpy(&object_vtable, P2V(pa), 4);
                kprintf("\n  WOWTLS teb.vector=%lx slot0=%lx epoch=%lx global=%lx object.vtbl=%lx",
                        (uint64_t)tls, (uint64_t)block, (uint64_t)tls_epoch,
                        (uint64_t)global_epoch, (uint64_t)object_vtable);
            }
            for (uint32_t i = 0; i < 16; i++) {
                uint64_t pa = current ? vmm_virt_to_phys(current->cr3, r->rip + i) : 0;
                if (!pa) { kprintf(" ??"); break; }
                kprintf(" %02x", *(const uint8_t *)P2V(pa));
            }
            /* RIP=0 has no instruction bytes to decode. Dump the user stack
               and nearby frame slots so a null RET/indirect CALL target can
               be distinguished from a bad exception continuation. */
            if (current && current->wow64) {
                kprintf("\n  STACK:");
                for (uint32_t i = 0; i < 16; i++) {
                    uint64_t va = r->rsp + (uint64_t)i * 4u;
                    uint64_t spa = vmm_virt_to_phys(current->cr3, va);
                    uint32_t word = 0;
                    if (!spa || va + 4u > 0x100000000ull) {
                        kprintf(" [%lx]=??", va);
                        continue;
                    }
                    memcpy(&word, P2V(spa), 4);
                    kprintf(" [%lx]=%08x", va, word);
                }
                kprintf("\n  FRAME:");
                for (int32_t i = -4; i <= 4; i++) {
                    uint64_t va = (uint32_t)r->rbp + (int64_t)i * 4;
                    uint64_t fpa = vmm_virt_to_phys(current->cr3, va);
                    uint32_t word = 0;
                    if (!fpa) { kprintf(" [%lx]=??", va); continue; }
                    memcpy(&word, P2V(fpa), 4);
                    kprintf(" [%lx]=%08x", va, word);
                }
                {
                    /* Decode the CALL that was just executed: [esp] is its return address. */
                    uint32_t ret = 0;
                    uint64_t rpa = vmm_virt_to_phys(current->cr3, (uint32_t)r->rsp);
                    if (rpa) memcpy(&ret, P2V(rpa), 4);
                    kprintf("\n  CALLSITE ret=%08x bytes-before:", ret);
                    uint8_t cb[16]; int have = 0;
                    for (int i = 0; i < 16; i++) {
                        uint64_t bpa = ret ? vmm_virt_to_phys(current->cr3, (uint64_t)ret - 16 + i) : 0;
                        if (!bpa) { cb[i] = 0; kprintf(" ??"); continue; }
                        cb[i] = *(const uint8_t *)P2V(bpa); have = 1;
                        kprintf(" %02x", cb[i]);
                    }
                    if (have) {
                        uint32_t slot = 0; int kind = 0;
                        if (cb[10] == 0xFF && cb[11] == 0x15) { memcpy(&slot, cb + 12, 4); kind = 1; }              /* call [abs32] (IAT / global fn ptr) */
                        else if (cb[14] == 0xFF && cb[15] >= 0xD0 && cb[15] <= 0xD7) kind = 2;                      /* call reg */
                        else if (cb[13] == 0xFF && (cb[14] & 0xF8) == 0x50) {                                       /* call [reg+disp8] */
                            const uint64_t rv[] = { r->rax, r->rcx, r->rdx, r->rbx, 0, r->rbp, r->rsi, r->rdi };
                            slot = (uint32_t)rv[cb[14] & 7] + (int32_t)(int8_t)cb[15]; kind = 3;
                        } else if (cb[10] == 0xFF && (cb[11] & 0xF8) == 0x90) {                                     /* call [reg+disp32] */
                            const uint64_t rv[] = { r->rax, r->rcx, r->rdx, r->rbx, 0, r->rbp, r->rsi, r->rdi };
                            int32_t d32; memcpy(&d32, cb + 12, 4);
                            slot = (uint32_t)rv[cb[11] & 7] + d32; kind = 3;
                        }
                        if (kind == 1 || kind == 3) {
                            uint32_t val = 0xDEADBEEF;
                            uint64_t spa = vmm_virt_to_phys(current->cr3, slot);
                            if (spa) memcpy(&val, P2V(spa), 4);
                            kprintf("\n  CALLSITE target-slot=%08x value=%08x kind=%d", slot, val, kind);
                        } else kprintf("\n  CALLSITE kind=%d (reg call or unrecognised; use the bytes above)", kind);
                    }
                }
                kprintf("\n  INDIRECT:");
                const uint64_t regs[] = { r->rax, r->rcx, r->rdx, r->rsi, r->rdi };
                const char *names[] = { "RAX", "RCX", "RDX", "RSI", "RDI" };
                for (uint32_t i = 0; i < 5; i++) {
                    uint64_t va = (uint32_t)regs[i];
                    uint64_t ipa = va ? vmm_virt_to_phys(current->cr3, va) : 0;
                    uint32_t word = 0;
                    if (ipa) memcpy(&word, P2V(ipa), 4);
                    kprintf(" %s[%08x]=%08x", names[i], (uint32_t)va, word);
                }
            }
        }
        kprintf("\n -- terminated\x1b[0m\n");
        proc_exit(139);
    }
    kpanic("%s (#%lu) in kernel  rip=%lx err=%lx cr2=%lx rsp=%lx", nm, r->int_no, r->rip, r->err, cr2, r->rsp);
}
