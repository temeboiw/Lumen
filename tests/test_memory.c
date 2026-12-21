#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#define LUMEN_HOST_TEST 1
#include "../kernel/mem.c"

static uint8_t physical_memory[64u * 1024u * 1024u];
void *MmHostPhysToVirt(uint64_t phys) {
    if (phys >= sizeof physical_memory) abort();
    return physical_memory + phys;
}
void kpanic(const char *fmt, ...) { (void)fmt; abort(); }
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "memory test failed at line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    MemRegion region = {0, sizeof physical_memory, MEM_USABLE, 0};
    BootInfo bi;
    memset(&bi, 0, sizeof bi);
    bi.mem_regions = (uint64_t)(uintptr_t)&region;
    bi.mem_count = 1;
    pmm_init(&bi);
    CHECK(pmm_total_kb() > 0 && pmm_free_kb() > 0);

    kernel_pml4 = pmm_alloc();
    CHECK(kernel_pml4 != 0);
    uint64_t *kp = (uint64_t *)P2V(kernel_pml4);
    uint64_t shared_l3 = pmm_alloc();
    CHECK(shared_l3 != 0);
    kp[320] = shared_l3 | PTE_P | PTE_W;

    uint64_t free_before_space = free_pages;
    uint64_t space = vmm_new_space();
    CHECK(space != 0);
    CHECK(vmm_range_free(space, 0x400000, 4096));
    CHECK(!vmm_range_free(space, UINT64_MAX - 2047, 4096));

    uint64_t frame = pmm_alloc();
    CHECK(frame != 0);
    CHECK(vmm_map(space, 0x400000, frame, PTE_U | PTE_W | PTE_NX) == 0);
    CHECK(vmm_virt_to_phys(space, 0x400123) == frame + 0x123);
    CHECK(vmm_user_ok(space, 0x400000, 4096, 1));
    CHECK(vmm_user_ok(space, 0x400000, 4096, 0));
    CHECK(!vmm_range_free(space, 0x3FF000, 8192));
    CHECK(vmm_map(space, 0x400000, frame, PTE_U | PTE_W) != 0);
    CHECK(vmm_map(space, 0xFFFFA00000000000ULL, frame, PTE_W) != 0);
    CHECK(vmm_unmap(space, 0x400000) == 0);
    CHECK(vmm_range_free(space, 0x3FF000, 8192));
    CHECK(vmm_unmap(space, 0x400000) != 0);

    const uint64_t mmio_va = 0xFFFFA00000000000ULL;
    CHECK(vmm_map(kernel_pml4, mmio_va, 0xFEC00000ULL, PTE_W | PTE_NX | PTE_NOFREE) == 0);
    CHECK(vmm_virt_to_phys(space, mmio_va) == 0xFEC00000ULL);
    CHECK(vmm_unmap(kernel_pml4, mmio_va) == 0);
    CHECK(vmm_virt_to_phys(space, mmio_va) == 0);
    CHECK((kp[320] & PTE_P) != 0);

    frame = pmm_alloc();
    CHECK(frame != 0);
    CHECK(vmm_map(space, 0x500000, frame, PTE_U | PTE_W | PTE_NX) == 0);
    uint64_t before_active_destroy = free_pages;
    host_active_cr3 = space;
    vmm_destroy(space);
    CHECK(free_pages == before_active_destroy);
    host_active_cr3 = 0;
    vmm_destroy(space);
    CHECK(free_pages == free_before_space);

    uint64_t run = pmm_alloc_contig(3, 0xFFFFFFFFULL);
    CHECK(run != 0);
    pmm_free_contig(run, 3);
    CHECK(pmm_alloc_contig(0, 0) == 0);
    run = pmm_alloc_contig(3, 0xFFFFFFFFULL);
    CHECK(run != 0);
    pmm_free(run + 4096);
    uint64_t before_bad_free = free_pages;
    pmm_free_contig(run, 3);
    CHECK(free_pages == before_bad_free);
    pmm_free(run);
    pmm_free(run + 8192);

    printf("memory manager tests passed\n");
    return 0;
}
