#include "kernel.h"

static uint64_t *bitmap;
static uint64_t npages, free_pages, usable_pages, hint;
uint64_t kernel_pml4;

static inline int bit_get(uint64_t i) { return (bitmap[i >> 6] >> (i & 63)) & 1; }
static inline void bit_set(uint64_t i) { bitmap[i >> 6] |= 1ULL << (i & 63); }
static inline void bit_clr(uint64_t i) { bitmap[i >> 6] &= ~(1ULL << (i & 63)); }

void pmm_init(const BootInfo *bi) {
    const MemRegion *m = (const MemRegion *)bi->mem_regions;
    uint64_t top = 0;
    for (uint64_t i = 0; i < bi->mem_count; i++)
        if (m[i].type == MEM_USABLE && m[i].base + m[i].length > top) top = m[i].base + m[i].length;
    npages = top >> 12;
    uint64_t bytes = ((npages + 63) / 64) * 8, bpages = (bytes + 4095) >> 12;
    uint64_t bphys = 0;
    for (uint64_t i = 0; i < bi->mem_count && !bphys; i++) {
        if (m[i].type != MEM_USABLE) continue;
        uint64_t s = m[i].base < 0x100000 ? 0x100000 : m[i].base, e = m[i].base + m[i].length;
        if (e > s && e - s >= bpages * 4096) bphys = s;
    }
    if (!bphys) kpanic("no memory for page bitmap");
    bitmap = P2V(bphys);
    memset(bitmap, 0xFF, bpages * 4096);
    for (uint64_t i = 0; i < bi->mem_count; i++) {
        if (m[i].type != MEM_USABLE) continue;
        uint64_t s = m[i].base < 0x100000 ? 0x100000 : m[i].base, e = m[i].base + m[i].length;
        for (uint64_t p = (s + 4095) >> 12; p < (e >> 12); p++) { bit_clr(p); free_pages++; }
    }
    for (uint64_t p = bphys >> 12; p < (bphys >> 12) + bpages; p++) if (!bit_get(p)) { bit_set(p); free_pages--; }
    usable_pages = free_pages;
}

uint64_t pmm_alloc(void) {
    uint64_t words = (npages + 63) / 64;
    for (uint64_t n = 0; n < words; n++) {
        uint64_t w = (hint + n) % words;
        if (bitmap[w] != ~0ULL) {
            uint64_t b = (uint64_t)__builtin_ctzll(~bitmap[w]), pg = w * 64 + b;
            if (pg >= npages) continue;
            bit_set(pg); free_pages--; hint = w;
            memset(P2V(pg << 12), 0, 4096);
            return pg << 12;
        }
    }
    return 0;
}
void pmm_free(uint64_t phys) {
    uint64_t pg = phys >> 12;
    if (pg < npages && bit_get(pg)) { bit_clr(pg); free_pages++; }
}
uint64_t pmm_total_kb(void) { return usable_pages * 4; }
uint64_t pmm_free_kb(void) { return free_pages * 4; }

/* ---- virtual memory ---- */
void vmm_init(void) {
    uint64_t cr3; __asm__ volatile("mov %%cr3,%0" : "=r"(cr3));
    uint64_t *old = P2V(cr3 & ~0xFFFULL);
    kernel_pml4 = pmm_alloc();
    uint64_t *n = P2V(kernel_pml4);
    for (int i = 256; i < 512; i++) n[i] = old[i];   /* HHDM + kernel image; lower half is now empty */
    __asm__ volatile("mov %0,%%cr3" :: "r"(kernel_pml4) : "memory");
}
uint64_t vmm_new_space(void) {
    uint64_t p = pmm_alloc();
    if (!p) return 0;
    uint64_t *n = P2V(p), *k = P2V(kernel_pml4);
    for (int i = 256; i < 512; i++) n[i] = k[i];
    return p;
}
int vmm_map(uint64_t pml4, uint64_t va, uint64_t pa, uint64_t flags) {
    uint64_t *t = P2V(pml4);
    int idx[4] = { (int)((va >> 39) & 511), (int)((va >> 30) & 511), (int)((va >> 21) & 511), (int)((va >> 12) & 511) };
    for (int l = 0; l < 3; l++) {
        if (!(t[idx[l]] & PTE_P)) {
            uint64_t p = pmm_alloc();
            if (!p) return -1;
            t[idx[l]] = p | PTE_P | PTE_W | PTE_U;
        }
        t = P2V(t[idx[l]] & 0x000FFFFFFFFFF000ULL);
    }
    t[idx[3]] = (pa & 0x000FFFFFFFFFF000ULL) | flags | PTE_P;
    return 0;
}
static uint64_t *walk_leaf(uint64_t pml4, uint64_t va) {
    uint64_t *t = P2V(pml4);
    int idx[4] = { (int)((va >> 39) & 511), (int)((va >> 30) & 511), (int)((va >> 21) & 511), (int)((va >> 12) & 511) };
    for (int l = 0; l < 3; l++) {
        if (!(t[idx[l]] & PTE_P) || (t[idx[l]] & 0x80)) return 0;
        t = P2V(t[idx[l]] & 0x000FFFFFFFFFF000ULL);
    }
    return &t[idx[3]];
}
uint64_t vmm_virt_to_phys(uint64_t pml4, uint64_t va) {
    uint64_t *e = walk_leaf(pml4, va);
    if (!e || !(*e & PTE_P)) return 0;
    return (*e & 0x000FFFFFFFFFF000ULL) | (va & 0xFFF);
}
int vmm_user_ok(uint64_t pml4, uint64_t va, uint64_t len, int write) {
    if (va >= USER_LIMIT || len > USER_LIMIT || va + len > USER_LIMIT) return 0;
    if (!len) return 1;
    for (uint64_t p = va & ~0xFFFULL; p < va + len; p += 4096) {
        uint64_t *e = walk_leaf(pml4, p);
        if (!e || (*e & (PTE_P | PTE_U)) != (PTE_P | PTE_U)) return 0;
        if (write && !(*e & PTE_W)) return 0;
    }
    return 1;
}
int vmm_unmap(uint64_t pml4, uint64_t va) {
    uint64_t *e = walk_leaf(pml4, va);
    if (!e || !(*e & PTE_P)) return -1;
    uint64_t old = *e;
    *e = 0;
    uint64_t active;
    __asm__ volatile("mov %%cr3,%0" : "=r"(active));
    if ((active & ~0xFFFULL) == pml4) __asm__ volatile("invlpg (%0)" :: "r"(va) : "memory");
    if (!(old & PTE_NOFREE)) pmm_free(old & 0x000FFFFFFFFFF000ULL);
    return 0;
}
void vmm_destroy(uint64_t pml4) {
    uint64_t *l4 = P2V(pml4);
    for (int a = 0; a < 256; a++) {
        if (!(l4[a] & PTE_P)) continue;
        uint64_t *l3 = P2V(l4[a] & 0x000FFFFFFFFFF000ULL);
        for (int b = 0; b < 512; b++) {
            if (!(l3[b] & PTE_P)) continue;
            uint64_t *l2 = P2V(l3[b] & 0x000FFFFFFFFFF000ULL);
            for (int c = 0; c < 512; c++) {
                if (!(l2[c] & PTE_P)) continue;
                uint64_t *l1 = P2V(l2[c] & 0x000FFFFFFFFFF000ULL);
                for (int d = 0; d < 512; d++)
                    if ((l1[d] & PTE_P) && !(l1[d] & PTE_NOFREE)) pmm_free(l1[d] & 0x000FFFFFFFFFF000ULL);
                pmm_free(l2[c] & 0x000FFFFFFFFFF000ULL);
            }
            pmm_free(l3[b] & 0x000FFFFFFFFFF000ULL);
        }
        pmm_free(l4[a] & 0x000FFFFFFFFFF000ULL);
    }
    pmm_free(pml4);
}

/* ---- GPU stack phase 1: contiguous physical allocation (DMA) and single-page unmap ---- */
uint64_t pmm_alloc_contig(uint64_t n, uint64_t max_phys) {
    if (!n || n > npages) return 0;
    uint64_t limit = npages;
    if (max_phys && (max_phys >> 12) < limit) limit = max_phys >> 12;
    uint64_t run = 0;
    for (uint64_t pg = 256; pg < limit; pg++) {               /* never below 1 MiB */
        if (bit_get(pg)) { run = 0; continue; }
        if (++run == n) {
            uint64_t s = pg - n + 1;
            for (uint64_t i = s; i <= pg; i++) { bit_set(i); free_pages--; memset(P2V(i << 12), 0, 4096); }
            return s << 12;
        }
    }
    return 0;
}
void pmm_free_contig(uint64_t phys, uint64_t n) { for (uint64_t i = 0; i < n; i++) pmm_free(phys + i * 4096); }
uint64_t vmm_unmap_phys(uint64_t pml4, uint64_t va) {
    uint64_t *e = walk_leaf(pml4, va);
    if (!e || !(*e & PTE_P)) return 0;
    uint64_t pa = *e & 0x000FFFFFFFFFF000ULL;
    *e = 0;
    __asm__ volatile("invlpg (%0)" :: "r"(va) : "memory");
    return pa;
}
