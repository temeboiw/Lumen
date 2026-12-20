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
    MmInitializeSystem();
    ok("Mm: system I/O space mapper + non-paged pool");
    PciInitializeSystem();
    ok("Io: PCI bus scan, %d device(s)", PciGetDeviceCount());
    for (int i = 0; i < PciGetDeviceCount(); i++) {
        const pci_info_t *pd = PciGetDevice(i);
        if (pd->class_code != PCI_CLASS_DISPLAY) continue;
        ok("Io: display adapter %04x:%04x (%s) at %02x:%02x.%u", pd->vendor, pd->device, pci_vendor_name(pd->vendor), pd->bus, pd->dev, pd->func);
    }
    vfs_init_boot(bi);
    ok("Io: RAM disk mounted as C:\\ (%lu boot files)", bi->file_count);
    input_init(bi);
    proc_init();
    int ntio_checks=NtIoRunSelfTest();
    if (ntio_checks<0) kpanic("NT I/O Manager self-test failed");
    ok("Io: native NT file objects, handles, sharing and synchronous I/O (%d checks)",ntio_checks);
    HalEnableIrq(0);
    ok("Ps: preemptive scheduler, user processes in ring 3");
    for (uint64_t i = 0; i < bi->module_count; i++) {
        if (!m[i].is_driver) continue;
        int (*entry)(void) = (int (*)(void))m[i].entry;
        int st = entry();
        ok("Io: DriverEntry(%s) returned %d", m[i].name, st);
    }
    int ntfs_volumes = NtfsInitializeVolumes();
    if (NtfsIsMounted()) ok("Io: persistent NTFS filesystem mounted at C: (%d validated volume(s)); boot files remain a RAM overlay", ntfs_volumes);
    else kprintf("\x1b[93mIo: NTFS mount failed; C: is running from the boot RAM filesystem only\x1b[0m\n");
    DxgkStartAdapters();
    ok("Dxgkrnl: %d display adapter(s) started", DxgkGetAdapterCount());
    for (int i = 0; i < DxgkGetAdapterCount(); i++) {
        gfxinfo_t gi;
        if (DxgkQueryAdapterStatus(i, &gi) != DXGK_OK) continue;
        ok("Dxgkrnl: adapter %d: %s via %s, %ux%u%s", i, gi.name, gi.driver, gi.width, gi.height, gi.primary ? " (primary)" : "");
    }
    if (!DxgkGetAdapterCount()) kprintf("\x1b[93mDxgkrnl: no display adapter started - the desktop will use the raw framebuffer\x1b[0m\n");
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
