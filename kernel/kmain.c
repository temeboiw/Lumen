/* ntoskrnl.exe - system initialisation (KiMain, called from KiSystemStartup). */
#include "kernel.h"

static const BootInfo *g_bi;
const BootInfo *boot_info(void) { return g_bi; }

static void ok(const char *fmt, ...) {
    char buf[256]; va_list ap; va_start(ap, fmt);
    kvsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    kprintf("\x1b[38;2;86;95;137m[\x1b[38;2;158;206;106m  OK  \x1b[38;2;86;95;137m]\x1b[0m %s\n", buf);
}

void KiMain(BootInfo *bi) {
    g_bi = bi;
    HalInitializeSystem();
    if (bi->magic != LUMEN_BOOT_MAGIC) for (;;) __asm__ volatile("hlt");
    VidInitialize(bi);
    VidBigText("LUMEN", bi->fb_height >= 1000 ? 10 : 6, 0x7dcfff, 0xbb9af7);
    kprintf("\x1b[38;2;169;177;214mNT-style architecture  -  ntoskrnl.exe / hal.dll / bootvid.dll / *.sys\x1b[0m\n\n");

    const BootModule *m = (const BootModule *)bi->modules;
    for (uint64_t i = 0; i < bi->module_count; i++)
        ok("Boot image %-14s base %lx  %lu KiB%s", m[i].name, m[i].base, m[i].size / 1024, m[i].is_driver ? "  (driver)" : "");
    arch_init();
    ok("Ke: GDT + TSS + IDT, SYSCALL/SYSRET, NX, ring 0/3 separation");
    pmm_init(bi);
    ok("Mm: %lu MiB usable physical memory", pmm_total_kb() / 1024);
    vmm_init();
    ok("Mm: 4-level paging, higher-half kernel, per-process address spaces");
    vfs_init_boot(bi);
    ok("Io: RAM disk mounted as C:\\ (%lu boot files)", bi->file_count);
    input_init(bi);
    proc_init();
    HalEnableIrq(0);
    ok("Ps: preemptive scheduler, user processes in ring 3");
    for (uint64_t i = 0; i < bi->module_count; i++) {
        if (!m[i].is_driver) continue;
        int (*entry)(void) = (int (*)(void))m[i].entry;
        int st = entry();
        ok("Io: DriverEntry(%s) returned %d", m[i].name, st);
    }
    kprintf("\n");

    int init_pid = proc_spawn("smss.exe", 0);
    if (init_pid < 0) kpanic("cannot start C:\\Windows\\System32\\smss.exe (error %d)", init_pid);

    for (;;) {
        __asm__ volatile("cli");
        proc_reap_orphans();
        if (!proc_alive(init_pid)) init_pid = proc_spawn("smss.exe", 0);
        schedule();
        __asm__ volatile("sti; hlt");
    }
}
