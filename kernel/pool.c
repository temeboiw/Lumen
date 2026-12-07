/* ntoskrnl.exe - Mm system address space + Ex non-paged pool.
 *   MmMapIoSpace / MmUnmapIoSpace   device memory (BARs), uncached or write-combined, with guard pages
 *   MmAllocateContiguousMemory      physically contiguous DMA buffers (rings, command buffers)
 *   ExAllocatePool* / ExFreePool    kernel heap for drivers (first-fit, coalescing, double-free detection)
 * Both regions sit in PML4 slots created once at boot, so every process address space shares them. */
#include "kernel.h"

#ifndef MMIO_BASE
#define MMIO_BASE 0xFFFFA00000000000ULL      /* PML4 slot 320 */
#endif
#ifndef POOL_BASE
#define POOL_BASE 0xFFFFA80000000000ULL      /* PML4 slot 336 */
#endif
#define MMIO_SPAN       (256ULL << 30)
#define MMIO_MAX_BYTES  (256ULL << 20)
#define MMIO_MAX_MAPS   64
#define POOL_SPAN       (512ULL << 20)
#define POOL_MAX_ALLOC  (64ULL << 20)

#ifndef LUMEN_HOST_TEST
static inline uint64_t irq_save(void) { uint64_t f; __asm__ volatile("pushfq; popq %0; cli" : "=r"(f) :: "memory"); return f; }
static inline void irq_restore(uint64_t f) { if (f & 0x200) __asm__ volatile("sti" ::: "memory"); }
#else
static inline uint64_t irq_save(void) { return 0; }
static inline void irq_restore(uint64_t f) { (void)f; }
#endif

static int prime_slot(uint64_t va) {
    uint64_t *k = P2V(kernel_pml4);
    int idx = (int)((va >> 39) & 511);
    if (k[idx] & PTE_P) return 0;
    uint64_t p = pmm_alloc();
    if (!p) return -1;
    k[idx] = p | PTE_P | PTE_W;                       /* supervisor-only: no PTE_U */
    return 0;
}
void MmInitializeSystem(void) {
    if (prime_slot(MMIO_BASE) || prime_slot(POOL_BASE)) kpanic("Mm: cannot reserve system address space");
}

/* ---------------- I/O space ---------------- */
static struct { uint64_t va, pages; } mmio_map[MMIO_MAX_MAPS];
static uint64_t mmio_next = MMIO_BASE;

static int overlaps_ram(uint64_t s, uint64_t e) {
    const BootInfo *bi = boot_info();
    const MemRegion *m = (const MemRegion *)bi->mem_regions;
    for (uint64_t i = 0; i < bi->mem_count; i++) {
        if (m[i].type != MEM_USABLE && m[i].type != MEM_BOOTLOADER) continue;
        if (s < m[i].base + m[i].length && e > m[i].base) return 1;
    }
    return 0;
}

void *MmMapIoSpace(uint64_t phys, uint64_t bytes, uint32_t cache) {
    if (!bytes || bytes > MMIO_MAX_BYTES || phys + bytes < phys || phys + bytes > (1ULL << 52)) return 0;
    if (overlaps_ram(phys, phys + bytes)) { DbgPrint("MmMapIoSpace: %lx+%lx overlaps system RAM, refused\n", phys, bytes); return 0; }
    uint64_t flags = PTE_W | PTE_NX | PTE_NOFREE;
    if (cache == MM_NONCACHED) flags |= PTE_PCD | PTE_PWT;        /* PAT index 3 = UC  */
    else if (cache == MM_WRITECOMBINED) flags |= PTE_PAT;         /* PAT index 4 = WC  */
    else if (cache != MM_CACHED) return 0;
    uint64_t off = phys & 0xFFF, pages = (off + bytes + 4095) >> 12, pa = phys & ~0xFFFULL;
    uint64_t fl = irq_save();
    int slot = -1;
    for (int i = 0; i < MMIO_MAX_MAPS; i++) if (!mmio_map[i].va) { slot = i; break; }
    uint64_t va = mmio_next;
    if (slot < 0 || va + (pages + 1) * 4096 > MMIO_BASE + MMIO_SPAN) { irq_restore(fl); return 0; }
    for (uint64_t i = 0; i < pages; i++) {
        if (vmm_map(kernel_pml4, va + i * 4096, pa + i * 4096, flags)) {
            while (i--) vmm_unmap(kernel_pml4, va + i * 4096);
            irq_restore(fl);
            return 0;
        }
    }
    mmio_map[slot].va = va; mmio_map[slot].pages = pages;
    mmio_next = va + (pages + 1) * 4096;              /* one unmapped guard page after every mapping */
    irq_restore(fl);
    return (void *)(va + off);
}

void MmUnmapIoSpace(void *addr, uint64_t bytes) {
    (void)bytes;
    uint64_t va = (uint64_t)addr & ~0xFFFULL;
    if (va < MMIO_BASE || va >= MMIO_BASE + MMIO_SPAN) return;
    uint64_t fl = irq_save();
    for (int s = 0; s < MMIO_MAX_MAPS; s++) {
        if (mmio_map[s].va != va) continue;
        for (uint64_t i = 0; i < mmio_map[s].pages; i++) vmm_unmap(kernel_pml4, va + i * 4096);
        if (va + (mmio_map[s].pages + 1) * 4096 == mmio_next) mmio_next = va;   /* top of window: reuse */
        mmio_map[s].va = 0; mmio_map[s].pages = 0;
        break;
    }
    irq_restore(fl);
}

/* ---------------- contiguous DMA memory + address translation ---------------- */
void *MmAllocateContiguousMemory(uint64_t bytes, uint64_t max_phys, uint64_t *phys_out) {
    if (!bytes || bytes > (256ULL << 20)) return 0;
    uint64_t fl = irq_save();
    uint64_t phys = pmm_alloc_contig((bytes + 4095) >> 12, max_phys);
    irq_restore(fl);
    if (!phys) return 0;
    if (phys_out) *phys_out = phys;
    return P2V(phys);
}
void MmFreeContiguousMemory(void *va, uint64_t bytes) {
    uint64_t a = (uint64_t)va;
    if (!bytes || a < HHDM_BASE || a >= HHDM_BASE + (512ULL << 30)) return;
    uint64_t fl = irq_save();
    pmm_free_contig(a - HHDM_BASE, (bytes + 4095) >> 12);
    irq_restore(fl);
}
uint64_t MmGetPhysicalAddress(void *va) {
    uint64_t a = (uint64_t)va;
    if (a >= HHDM_BASE && a < HHDM_BASE + (512ULL << 30)) return a - HHDM_BASE;
    if (a >= KERNEL_VIRT_BASE) return boot_info()->kernel_phys + (a - KERNEL_VIRT_BASE);
    return vmm_virt_to_phys(kernel_pml4, a);
}

/* ---------------- non-paged pool ---------------- */
typedef struct pblk { uint64_t size; struct pblk *next, *prev; uint32_t magic, tag; } pblk_t;   /* 32 bytes */
#define PB_HDR  32u
#define PB_USED 0x44455355u
#define PB_FREE 0x45455246u
static pblk_t *pool_first, *pool_last;
static uint64_t pool_end = POOL_BASE, pool_used;

static int pool_grow(uint64_t need) {
    uint64_t pages = (need + PB_HDR + 4095) >> 12;
    if (pages < 4) pages = 4;
    if (pool_end + pages * 4096 > POOL_BASE + POOL_SPAN) return -1;
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t f = pmm_alloc();
        if (!f || vmm_map(kernel_pml4, pool_end + i * 4096, f, PTE_W | PTE_NX)) {
            if (f) pmm_free(f);
            while (i--) pmm_free(vmm_unmap_phys(kernel_pml4, pool_end + i * 4096));
            return -1;
        }
    }
    if (pool_last && pool_last->magic == PB_FREE) {
        pool_last->size += pages * 4096;
    } else {
        pblk_t *b = (pblk_t *)pool_end;
        b->size = pages * 4096 - PB_HDR; b->magic = PB_FREE; b->tag = 0;
        b->next = 0; b->prev = pool_last;
        if (pool_last) pool_last->next = b; else pool_first = b;
        pool_last = b;
    }
    pool_end += pages * 4096;
    return 0;
}

void *ExAllocatePoolWithTag(uint64_t bytes, uint32_t tag) {
    if (!bytes || bytes > POOL_MAX_ALLOC) return 0;
    bytes = (bytes + 15) & ~15ULL;
    uint64_t fl = irq_save();
    for (int pass = 0; pass < 2; pass++) {
        for (pblk_t *b = pool_first; b; b = b->next) {
            if (b->magic != PB_FREE || b->size < bytes) continue;
            if (b->size >= bytes + PB_HDR + 16) {         /* split off the remainder */
                pblk_t *n = (pblk_t *)((uint8_t *)b + PB_HDR + bytes);
                n->size = b->size - bytes - PB_HDR; n->magic = PB_FREE; n->tag = 0;
                n->prev = b; n->next = b->next;
                if (b->next) b->next->prev = n; else pool_last = n;
                b->next = n; b->size = bytes;
            }
            b->magic = PB_USED; b->tag = tag; pool_used += b->size;
            irq_restore(fl);
            return (uint8_t *)b + PB_HDR;
        }
        if (pass == 0 && pool_grow(bytes)) break;
    }
    irq_restore(fl);
    return 0;
}
void *ExAllocatePool(uint64_t bytes) { return ExAllocatePoolWithTag(bytes, 0x206E6D4Cu /* 'Lmn ' */); }
void *ExAllocatePoolZero(uint64_t bytes, uint32_t tag) {
    void *p = ExAllocatePoolWithTag(bytes, tag);
    if (p) memset(p, 0, bytes);
    return p;
}

void ExFreePool(void *p) {
    if (!p) return;
    pblk_t *b = (pblk_t *)((uint8_t *)p - PB_HDR);
    uint64_t fl = irq_save();
    if ((uint64_t)b < POOL_BASE || (uint64_t)b >= pool_end || b->magic != PB_USED)
        kpanic("ExFreePool: bad pointer or double free (%p)", p);
    b->magic = PB_FREE; pool_used -= b->size;
    if (b->next && b->next->magic == PB_FREE) {           /* merge with the following block */
        pblk_t *n = b->next;
        b->size += PB_HDR + n->size; b->next = n->next;
        if (n->next) n->next->prev = b; else pool_last = b;
        n->magic = 0;
    }
    if (b->prev && b->prev->magic == PB_FREE) {           /* merge into the preceding block */
        pblk_t *pr = b->prev;
        pr->size += PB_HDR + b->size; pr->next = b->next;
        if (b->next) b->next->prev = pr; else pool_last = pr;
        b->magic = 0;
    }
    irq_restore(fl);
}

void ExQueryPoolUsage(uint64_t *used, uint64_t *total) {
    if (used) *used = pool_used;
    if (total) *total = pool_end - POOL_BASE;
}
