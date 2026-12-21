#include "kernel.h"
#ifdef LUMEN_HOST_TEST
extern void *MmHostPhysToVirt(uint64_t phys);
#undef P2V
#define P2V(p) MmHostPhysToVirt((uint64_t)(p))
static uint64_t host_active_cr3;
#endif

#define PAGE_SIZE 4096ULL
#define PAGE_MASK (PAGE_SIZE - 1)
#define PHYS_MASK 0x000FFFFFFFFFF000ULL
#define PTE_ADDR(e) ((e) & PHYS_MASK)

static uint64_t *bitmap;
static uint64_t *owned;
static uint64_t npages, free_pages, usable_pages, hint;
uint64_t kernel_pml4;

static inline int bit_get(const uint64_t *map, uint64_t i) { return (int)((map[i >> 6] >> (i & 63)) & 1); }
static inline void bit_set(uint64_t *map, uint64_t i) { map[i >> 6] |= 1ULL << (i & 63); }
static inline void bit_clr(uint64_t *map, uint64_t i) { map[i >> 6] &= ~(1ULL << (i & 63)); }

static int range_end(uint64_t base, uint64_t len, uint64_t *end) {
    if (!len || base > UINT64_MAX - len) return 0;
    *end = base + len;
    return 1;
}

void pmm_init(const BootInfo *bi) {
    if (!bi || !bi->mem_regions || !bi->mem_count) kpanic("PMM: invalid memory map");
    const MemRegion *m = (const MemRegion *)bi->mem_regions;
    uint64_t top = 0;
    for (uint64_t i = 0; i < bi->mem_count; i++) {
        uint64_t end;
        if (m[i].type == MEM_USABLE && range_end(m[i].base, m[i].length, &end) && end > top) top = end;
    }
    npages = top >> 12;
    if (!npages || npages > (1ULL << 40)) kpanic("PMM: invalid physical address limit");
    uint64_t words = (npages + 63) >> 6;
    uint64_t map_bytes = words * sizeof(uint64_t);
    uint64_t one_pages = (map_bytes + PAGE_MASK) >> 12;
    uint64_t both_pages = one_pages * 2;
    uint64_t bphys = 0;
    for (uint64_t i = 0; i < bi->mem_count; i++) {
        uint64_t end;
        if (m[i].type != MEM_USABLE || !range_end(m[i].base, m[i].length, &end)) continue;
        uint64_t start = m[i].base < 0x100000 ? 0x100000 : m[i].base;
        if (start > UINT64_MAX - PAGE_MASK) continue;
        start = (start + PAGE_MASK) & ~PAGE_MASK;
        if (end > start && end - start >= both_pages * PAGE_SIZE) { bphys = start; break; }
    }
    if (!bphys) kpanic("PMM: no memory for allocation bitmaps");
    bitmap = (uint64_t *)P2V(bphys);
    owned = (uint64_t *)P2V(bphys + one_pages * PAGE_SIZE);
    memset(bitmap, 0xFF, (size_t)(one_pages * PAGE_SIZE));
    memset(owned, 0, (size_t)(one_pages * PAGE_SIZE));
    free_pages = 0;
    for (uint64_t i = 0; i < bi->mem_count; i++) {
        uint64_t end;
        if (m[i].type != MEM_USABLE || !range_end(m[i].base, m[i].length, &end)) continue;
        uint64_t start = m[i].base < 0x100000 ? 0x100000 : m[i].base;
        if (start > UINT64_MAX - PAGE_MASK) continue;
        uint64_t first = (start + PAGE_MASK) >> 12, last = end >> 12;
        if (last > npages) last = npages;
        for (uint64_t p = first; p < last; p++) {
            if (bit_get(bitmap, p)) { bit_clr(bitmap, p); free_pages++; }
        }
    }
    uint64_t reserve_first = bphys >> 12;
    for (uint64_t p = reserve_first; p < reserve_first + both_pages; p++) {
        if (!bit_get(bitmap, p)) { bit_set(bitmap, p); free_pages--; }
    }
    usable_pages = free_pages;
    hint = reserve_first + both_pages;
    if (hint >= npages) hint = 0;
}

uint64_t pmm_alloc(void) {
    if (!bitmap || !free_pages) return 0;
    uint64_t first = hint < npages ? hint : 0;
    for (uint64_t pass = 0; pass < 2; pass++) {
        uint64_t begin = pass ? 0 : first;
        uint64_t end = pass ? first : npages;
        for (uint64_t pg = begin; pg < end; pg++) {
            if (bit_get(bitmap, pg)) continue;
            bit_set(bitmap, pg);
            bit_set(owned, pg);
            free_pages--;
            hint = pg + 1;
            if (hint >= npages) hint = 0;
            memset(P2V(pg << 12), 0, PAGE_SIZE);
            return pg << 12;
        }
    }
    return 0;
}

void pmm_free(uint64_t phys) {
    if (!bitmap || (phys & PAGE_MASK)) return;
    uint64_t pg = phys >> 12;
    if (pg >= npages || !bit_get(owned, pg)) return;
    bit_clr(owned, pg);
    bit_clr(bitmap, pg);
    free_pages++;
    if (pg < hint) hint = pg;
}
uint64_t pmm_total_kb(void) { return usable_pages * 4; }
uint64_t pmm_free_kb(void) { return free_pages * 4; }

void vmm_init(void) {
    uint64_t cr3;
    __asm__ volatile("mov %%cr3,%0" : "=r"(cr3));
    uint64_t *old = (uint64_t *)P2V(cr3 & ~PAGE_MASK);
    kernel_pml4 = pmm_alloc();
    if (!kernel_pml4) kpanic("VMM: cannot allocate kernel PML4");
    uint64_t *n = (uint64_t *)P2V(kernel_pml4);
    for (int i = 256; i < 512; i++) n[i] = old[i];
    __asm__ volatile("mov %0,%%cr3" :: "r"(kernel_pml4) : "memory");
}

uint64_t vmm_new_space(void) {
    uint64_t p = pmm_alloc();
    if (!p) return 0;
    uint64_t *n = (uint64_t *)P2V(p), *k = (uint64_t *)P2V(kernel_pml4);
    for (int i = 256; i < 512; i++) n[i] = k[i];
    return p;
}

static int canonical(uint64_t va) {
    uint64_t top = va >> 48;
    return ((va & (1ULL << 47)) ? top == 0xFFFF : top == 0);
}

static int phys_page_valid(uint64_t phys) {
    return !(phys & PAGE_MASK) && (phys >> 12) < npages;
}
static uint64_t active_cr3(void) {
#ifdef LUMEN_HOST_TEST
    return host_active_cr3;
#else
    uint64_t cr3;
    __asm__ volatile("mov %%cr3,%0" : "=r"(cr3));
    return cr3 & ~PAGE_MASK;
#endif
}
static void invalidate_page(uint64_t pml4, uint64_t va) {
    uint64_t active = active_cr3();
    if (active == pml4 || (pml4 == kernel_pml4 && (((va >> 39) & 511) >= 256))) {
#ifndef LUMEN_HOST_TEST
        __asm__ volatile("invlpg (%0)" :: "r"(va) : "memory");
#endif
    }
}
static uint64_t *walk_leaf(uint64_t pml4, uint64_t va) {
    if (!phys_page_valid(pml4) || !canonical(va)) return 0;
    uint64_t *t = (uint64_t *)P2V(pml4);
    uint32_t idx[4] = { (uint32_t)((va >> 39) & 511), (uint32_t)((va >> 30) & 511), (uint32_t)((va >> 21) & 511), (uint32_t)((va >> 12) & 511) };
    for (int l = 0; l < 3; l++) {
        uint64_t e = t[idx[l]];
        if (!(e & PTE_P) || (e & PTE_PAT) || !phys_page_valid(PTE_ADDR(e))) return 0;
        t = (uint64_t *)P2V(PTE_ADDR(e));
    }
    return &t[idx[3]];
}

int vmm_map(uint64_t pml4, uint64_t va, uint64_t pa, uint64_t flags) {
    if (!phys_page_valid(pml4) || (va & PAGE_MASK) || (pa & PAGE_MASK) ||
        !canonical(va) || (pa & ~PHYS_MASK)) return -1;
    uint32_t pml4_index = (uint32_t)((va >> 39) & 511);
    int kernel_mapping = pml4 == kernel_pml4 && pml4_index >= 256;
    if ((pml4 != kernel_pml4 && pml4_index >= 256) || (kernel_mapping && (flags & PTE_U))) return -1;
    const uint64_t allowed = PTE_W | PTE_U | PTE_PWT | PTE_PCD | PTE_NX | PTE_NOFREE | PTE_PAT;
    if (flags & ~allowed) return -1;
    uint64_t *tables[4], created[3] = {0, 0, 0};
    uint32_t idx[4] = { (uint32_t)((va >> 39) & 511), (uint32_t)((va >> 30) & 511), (uint32_t)((va >> 21) & 511), (uint32_t)((va >> 12) & 511) };
    tables[0] = (uint64_t *)P2V(pml4);
    if (kernel_mapping && !(tables[0][idx[0]] & PTE_P)) return -1;
    for (int l = 0; l < 3; l++) {
        uint64_t e = tables[l][idx[l]];
        if (!(e & PTE_P)) {
            uint64_t page = pmm_alloc();
            if (!page) {
                for (int j = l - 1; j >= 0; j--) if (created[j]) { tables[j][idx[j]] = 0; pmm_free(created[j]); }
                return -1;
            }
            created[l] = page;
            tables[l][idx[l]] = page | PTE_P | PTE_W | (flags & PTE_U);
            e = tables[l][idx[l]];
        } else {
            if ((e & PTE_PAT) || !phys_page_valid(PTE_ADDR(e))) goto fail;
            e = tables[l][idx[l]];
        }
        tables[l + 1] = (uint64_t *)P2V(PTE_ADDR(e));
    }
    if (tables[3] == 0 || (tables[3][idx[3]] & PTE_P)) goto fail;
    tables[3][idx[3]] = (pa & PHYS_MASK) | (flags & allowed) | PTE_P;
    for (int l = 0; l < 3; l++) {
        if (flags & PTE_U) tables[l][idx[l]] |= PTE_U;
        if (flags & PTE_W) tables[l][idx[l]] |= PTE_W;
    }
    invalidate_page(pml4, va);
    return 0;
fail:
    for (int j = 2; j >= 0; j--) if (created[j]) { tables[j][idx[j]] = 0; pmm_free(created[j]); }
    return -1;
}

int vmm_range_free(uint64_t pml4, uint64_t va, uint64_t len) {
    if (!phys_page_valid(pml4) || !len || !canonical(va) || len > UINT64_MAX - va) return 0;
    uint64_t end = va + len;
    if (!canonical(end - 1)) return 0;
    uint64_t page = va & ~PAGE_MASK;
    uint64_t last = (end - 1) & ~PAGE_MASK;
    for (;;) {
        uint64_t *e = walk_leaf(pml4, page);
        if (e && (*e & PTE_P)) return 0;
        if (page == last) break;
        if (page > UINT64_MAX - PAGE_SIZE) return 0;
        page += PAGE_SIZE;
    }
    return 1;
}

uint64_t vmm_virt_to_phys(uint64_t pml4, uint64_t va) {
    uint64_t *e = walk_leaf(pml4, va);
    if (!e || !(*e & PTE_P)) return 0;
    return PTE_ADDR(*e) | (va & PAGE_MASK);
}

int vmm_user_ok(uint64_t pml4, uint64_t va, uint64_t len, int write) {
    if (va >= USER_LIMIT || len > USER_LIMIT || va > USER_LIMIT - len) return 0;
    if (!len) return 1;
    uint64_t last = va + len - 1;
    uint64_t page = va & ~PAGE_MASK;
    for (;;) {
        uint64_t *e = walk_leaf(pml4, page);
        if (!e || (*e & (PTE_P | PTE_U)) != (PTE_P | PTE_U)) return 0;
        if (write && !(*e & PTE_W)) return 0;
        if (page >= (last & ~PAGE_MASK)) break;
        if (page > UINT64_MAX - PAGE_SIZE) return 0;
        page += PAGE_SIZE;
    }
    return 1;
}

static int table_empty(uint64_t *t) {
    for (uint32_t i = 0; i < 512; i++) if (t[i] & PTE_P) return 0;
    return 1;
}

static int unmap_common(uint64_t pml4, uint64_t va, uint64_t *physical, int release) {
    if (!phys_page_valid(pml4) || (va & PAGE_MASK) || !canonical(va)) return -1;
    uint32_t pml4_index = (uint32_t)((va >> 39) & 511);
    int kernel_mapping = pml4 == kernel_pml4 && pml4_index >= 256;
    if (pml4 != kernel_pml4 && pml4_index >= 256) return -1;
    uint64_t *tables[4];
    uint32_t idx[4] = { (uint32_t)((va >> 39) & 511), (uint32_t)((va >> 30) & 511), (uint32_t)((va >> 21) & 511), (uint32_t)((va >> 12) & 511) };
    tables[0] = (uint64_t *)P2V(pml4);
    for (int l = 0; l < 3; l++) {
        uint64_t e = tables[l][idx[l]];
        if (!(e & PTE_P) || (e & PTE_PAT) || !phys_page_valid(PTE_ADDR(e))) return -1;
        tables[l + 1] = (uint64_t *)P2V(PTE_ADDR(e));
    }
    uint64_t old = tables[3][idx[3]];
    if (!(old & PTE_P)) return -1;
    tables[3][idx[3]] = 0;
    invalidate_page(pml4, va);
    if (physical) *physical = PTE_ADDR(old);
    if (release && !(old & PTE_NOFREE)) pmm_free(PTE_ADDR(old));
    for (int l = 3; l > (kernel_mapping ? 1 : 0); l--) {
        if (!table_empty(tables[l])) break;
        uint64_t parent = tables[l - 1][idx[l - 1]];
        tables[l - 1][idx[l - 1]] = 0;
        pmm_free(PTE_ADDR(parent));
    }
    return 0;
}

int vmm_unmap(uint64_t pml4, uint64_t va) { return unmap_common(pml4, va, 0, 1); }
uint64_t vmm_unmap_phys(uint64_t pml4, uint64_t va) {
    uint64_t pa = 0;
    return unmap_common(pml4, va, &pa, 0) ? 0 : pa;
}

void vmm_destroy(uint64_t pml4) {
    if (!phys_page_valid(pml4) || pml4 == kernel_pml4 || active_cr3() == pml4) return;
    uint64_t *l4 = (uint64_t *)P2V(pml4);
    for (uint32_t a = 0; a < 256; a++) {
        if (!(l4[a] & PTE_P) || (l4[a] & PTE_PAT) || !phys_page_valid(PTE_ADDR(l4[a]))) continue;
        uint64_t *l3 = (uint64_t *)P2V(PTE_ADDR(l4[a]));
        for (uint32_t b = 0; b < 512; b++) {
            if (!(l3[b] & PTE_P) || (l3[b] & PTE_PAT) || !phys_page_valid(PTE_ADDR(l3[b]))) continue;
            uint64_t *l2 = (uint64_t *)P2V(PTE_ADDR(l3[b]));
            for (uint32_t c = 0; c < 512; c++) {
                if (!(l2[c] & PTE_P) || (l2[c] & PTE_PAT) || !phys_page_valid(PTE_ADDR(l2[c]))) continue;
                uint64_t *l1 = (uint64_t *)P2V(PTE_ADDR(l2[c]));
                for (uint32_t d = 0; d < 512; d++) {
                    uint64_t e = l1[d];
                    if ((e & PTE_P) && !(e & PTE_NOFREE)) pmm_free(PTE_ADDR(e));
                }
                pmm_free(PTE_ADDR(l2[c]));
            }
            pmm_free(PTE_ADDR(l3[b]));
        }
        pmm_free(PTE_ADDR(l4[a]));
    }
    pmm_free(pml4);
}

/* ---- contiguous physical allocation for DMA ---- */
uint64_t pmm_alloc_contig(uint64_t n, uint64_t max_phys) {
    if (!bitmap || !n || n > free_pages || n > npages) return 0;
    uint64_t limit = npages;
    if (max_phys) {
        uint64_t max_page = (max_phys >> 12) + 1;
        if (max_page < limit) limit = max_page;
    }
    uint64_t run = 0;
    for (uint64_t pg = 256; pg < limit; pg++) {
        if (bit_get(bitmap, pg)) { run = 0; continue; }
        if (++run == n) {
            uint64_t start = pg - n + 1;
            for (uint64_t i = start; i <= pg; i++) {
                bit_set(bitmap, i); bit_set(owned, i); free_pages--;
                memset(P2V(i << 12), 0, PAGE_SIZE);
            }
            if (start < hint) hint = start;
            return start << 12;
        }
    }
    return 0;
}
void pmm_free_contig(uint64_t phys, uint64_t n) {
    if (!bitmap || !n || (phys & PAGE_MASK)) return;
    uint64_t first = phys >> 12;
    if (first >= npages || n > npages - first) return;
    /* Validate the complete run before releasing any page. */
    for (uint64_t i = 0; i < n; i++)
        if (!bit_get(owned, first + i) || !bit_get(bitmap, first + i)) return;
    for (uint64_t i = 0; i < n; i++) pmm_free((first + i) << 12);
}
