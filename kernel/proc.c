#include "kernel.h"
#include "../include/pe.h"

proc_t procs[MAX_PROC];
proc_t *current;
static uint8_t kstacks[MAX_PROC][16384] __attribute__((aligned(16)));
static int next_pid = 1;

void proc_init(void) {
    memset(procs, 0, sizeof procs);
    procs[0].pid = 0; procs[0].state = P_RUN; procs[0].cr3 = kernel_pml4;
    procs[0].kstack_top = (uint64_t)kstacks[0] + sizeof kstacks[0];
    memcpy(procs[0].name, "idle", 5);
    current = &procs[0];
    tss_set_rsp0(procs[0].kstack_top);
}

int proc_alive(int pid) {
    for (int i = 1; i < MAX_PROC; i++) if (procs[i].state != P_FREE && procs[i].pid == pid) return 1;
    return 0;
}
int proc_count(void) { int n = 0; for (int i = 0; i < MAX_PROC; i++) if (procs[i].state != P_FREE) n++; return n; }

static int runnable(proc_t *p) {
    switch (p->state) {
    case P_RUN: return 1;
    case P_BLOCKED:
        if (p->wait_kind == W_KEY) return kbd_available();
        if (p->wait_kind == W_SLEEP) return ticks >= p->wait_arg;
        if (p->wait_kind == W_PID) {
            for (int i = 1; i < MAX_PROC; i++)
                if (procs[i].state != P_FREE && procs[i].pid == (int)p->wait_arg) return procs[i].state == P_ZOMBIE;
            return 1;
        }
        return 1;
    default: return 0;
    }
}

void schedule(void) {
    proc_t *prev = current, *next = &procs[0];
    int start = (int)(prev - procs);
    for (int k = 1; k <= MAX_PROC; k++) {
        int i = (start + k) % MAX_PROC;
        if (i == 0) continue;
        if (procs[i].state != P_FREE && runnable(&procs[i])) { next = &procs[i]; break; }
    }
    if (next == prev) return;
    if (next->state == P_BLOCKED) { next->state = P_RUN; next->wait_kind = W_NONE; }
    current = next;
    if (next->cr3 != prev->cr3) __asm__ volatile("mov %0,%%cr3" :: "r"(next->cr3) : "memory");
    tss_set_rsp0(next->kstack_top);
    switch_context(&prev->ksp, next->ksp);
}

void proc_block(int kind, uint64_t arg) {
    current->wait_kind = kind; current->wait_arg = arg; current->state = P_BLOCKED;
    schedule();
}

static void reap(proc_t *p) {
    vmm_destroy(p->cr3);
    memset(p, 0, sizeof *p);
}
void proc_reap_orphans(void) {
    for (int i = 1; i < MAX_PROC; i++)
        if (procs[i].state == P_ZOMBIE && procs[i].parent == 0) reap(&procs[i]);
}
int proc_wait(int pid) {
    proc_t *p = 0;
    for (int i = 1; i < MAX_PROC; i++)
        if (procs[i].state != P_FREE && procs[i].pid == pid && procs[i].parent == current->pid) p = &procs[i];
    if (!p) return -1;
    while (p->state != P_ZOMBIE) proc_block(W_PID, (uint64_t)pid);
    int code = p->exit_code;
    reap(p);
    return code;
}

void proc_exit(int code) {
    if (console_gfx_owner_get() == current->pid) console_gfx_owner(0);
    current->exit_code = code; current->state = P_ZOMBIE;
    for (int i = 1; i < MAX_PROC; i++) if (procs[i].state != P_FREE && procs[i].parent == current->pid) procs[i].parent = 0;
    schedule();
    for (;;) __asm__ volatile("hlt");
}

static void copy_to_space(uint64_t pml4, uint64_t va, const void *src, uint64_t n) {
    const uint8_t *s = src;
    while (n) {
        uint64_t pa = vmm_virt_to_phys(pml4, va), chunk = 4096 - (va & 0xFFF);
        if (chunk > n) chunk = n;
        memcpy((uint8_t *)P2V(pa), s, chunk);
        va += chunk; s += chunk; n -= chunk;
    }
}

static uint8_t spawn_buf[1 << 20];   /* scratch for reading an executable (syscalls are not preemptible) */

/* Map a PE32+ executable into a fresh address space. Returns 0 and the entry point, or <0. */
static int pe_map_user(uint64_t cr3, const uint8_t *img, uint64_t fsz, uint64_t *entry) {
    const IMAGE_DOS_HEADER *dh = (const IMAGE_DOS_HEADER *)img;
    if (fsz < 0x200 || dh->e_magic != IMAGE_DOS_SIGNATURE || dh->e_lfanew + sizeof(IMAGE_NT_HEADERS64) > fsz) return -2;
    const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(img + dh->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_MACHINE_AMD64 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return -2;
    uint64_t base = nt->OptionalHeader.ImageBase, soi = (nt->OptionalHeader.SizeOfImage + 4095ULL) & ~4095ULL;
    if (!(base >= 0x100000000ULL || base + soi <= 0x10000000ULL) || base + soi >= USER_LIMIT || (base & 0xFFF)) return -2;
    if (nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size) return -2;   /* DLL imports: not yet */
    /* headers (read-only) */
    uint64_t hsz = (nt->OptionalHeader.SizeOfHeaders + 4095ULL) & ~4095ULL;
    for (uint64_t o = 0; o < hsz; o += 4096) {
        uint64_t f = pmm_alloc();
        if (!f || vmm_map(cr3, base + o, f, PTE_U | PTE_NX)) return -4;
        uint64_t n = fsz > o ? fsz - o : 0; if (n > 4096) n = 4096;
        memcpy(P2V(f), img + o, n);
    }
    const IMAGE_SECTION_HEADER *sh = (const IMAGE_SECTION_HEADER *)((const uint8_t *)&nt->OptionalHeader + nt->FileHeader.SizeOfOptionalHeader);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        uint64_t va = base + sh[i].VirtualAddress;
        uint64_t sz = sh[i].VirtualSize > sh[i].SizeOfRawData ? sh[i].VirtualSize : sh[i].SizeOfRawData;
        if (va + sz > base + soi || sh[i].PointerToRawData + (uint64_t)sh[i].SizeOfRawData > fsz) return -2;
        uint64_t fl = PTE_U | ((sh[i].Characteristics & IMAGE_SCN_MEM_WRITE) ? PTE_W : 0) | ((sh[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) ? 0 : PTE_NX);
        for (uint64_t pg = va & ~0xFFFULL; pg < va + sz; pg += 4096) {
            if (vmm_virt_to_phys(cr3, pg)) continue;
            uint64_t f = pmm_alloc();
            if (!f || vmm_map(cr3, pg, f, fl)) return -4;
        }
        uint64_t n = sh[i].SizeOfRawData < sh[i].VirtualSize || !sh[i].VirtualSize ? sh[i].SizeOfRawData : sh[i].VirtualSize;
        copy_to_space(cr3, va, img + sh[i].PointerToRawData, n);
    }
    *entry = base + nt->OptionalHeader.AddressOfEntryPoint;
    return 0;
}

static const char *base_name(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1; return b; }

int proc_spawn(const char *cmdline, int parent) {
    char buf[256]; char *argv[9]; int argc = 0;
    size_t len = strlen(cmdline); if (len > 255) len = 255;
    memcpy(buf, cmdline, len); buf[len] = 0;
    for (char *p = buf; *p && argc < 8;) {
        while (*p == ' ') p++;
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
    }
    if (!argc) return -1;

    /* program lookup like CreateProcess: as given, + ".exe", then C:\Windows\System32 */
    char path[128]; long long fsz = -1;
    for (int attempt = 0; attempt < 4 && fsz < 0; attempt++) {
        const char *pre = attempt >= 2 ? "/Windows/System32/" : "", *suf = (attempt & 1) ? ".exe" : "";
        if (strlen(pre) + strlen(argv[0]) + strlen(suf) >= sizeof path) continue;
        size_t o = 0; for (const char *q = pre; *q; q++) path[o++] = *q;
        for (const char *q = argv[0]; *q; q++) path[o++] = *q;
        for (const char *q = suf; *q; q++) path[o++] = *q;
        path[o] = 0;
        fsz = vfs_read_all(path, spawn_buf, sizeof spawn_buf);
    }
    if (fsz < 0) return -1;

    int slot = -1;
    for (int i = 1; i < MAX_PROC; i++) if (procs[i].state == P_FREE) { slot = i; break; }
    if (slot < 0) return -3;
    uint64_t cr3 = vmm_new_space();
    if (!cr3) return -4;
    uint64_t entry;
    int rc = pe_map_user(cr3, spawn_buf, (uint64_t)fsz, &entry);
    if (rc) { vmm_destroy(cr3); return rc == -4 ? -4 : -2; }
    for (int i = 1; i <= USER_STACK_PAGES; i++) {
        uint64_t f = pmm_alloc();
        if (!f || vmm_map(cr3, USER_STACK_TOP - i * 4096ULL, f, PTE_U | PTE_W | PTE_NX)) { vmm_destroy(cr3); return -4; }
    }
    /* argv on the user stack: [argc][argv...][NULL], strings above */
    uint64_t sp = USER_STACK_TOP - 16, av[9];
    for (int i = argc - 1; i >= 0; i--) {
        size_t l = strlen(argv[i]) + 1; sp -= l;
        copy_to_space(cr3, sp, argv[i], l); av[i] = sp;
    }
    av[argc] = 0;
    sp &= ~15ULL;
    sp -= 8 * (uint64_t)(argc + 1); copy_to_space(cr3, sp, av, 8 * (uint64_t)(argc + 1));
    sp -= 8; uint64_t ac = (uint64_t)argc; copy_to_space(cr3, sp, &ac, 8);

    proc_t *p = &procs[slot];
    memset(p, 0, sizeof *p);
    p->pid = next_pid++; p->parent = parent; p->cr3 = cr3; p->brk = 0x10000000ULL;
    const char *bn = base_name(path);
    size_t nl = strlen(bn); if (nl > 31) nl = 31;
    memcpy(p->name, bn, nl);
    p->kstack_top = (uint64_t)kstacks[slot] + sizeof kstacks[slot];
    uint64_t *k = (uint64_t *)p->kstack_top;
    *--k = 0x1B; *--k = sp; *--k = 0x202; *--k = 0x23; *--k = entry;
    *--k = (uint64_t)first_entry;
    for (int i = 0; i < 8; i++) *--k = 0;      /* rbp rbx rdi rsi r12-r15 (see switch_context) */
    p->ksp = (uint64_t)k;
    p->state = P_RUN;
    return p->pid;
}
