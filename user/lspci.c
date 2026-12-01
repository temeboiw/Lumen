#include "lumen.h"

static void size_str(char *o, uint64_t s, int io) {
    if (io) snprintf(o, 24, "%lu ports", (unsigned long long)s);
    else if (s >= (1ULL << 30)) snprintf(o, 24, "%lu GiB", (unsigned long long)(s >> 30));
    else if (s >= (1ULL << 20)) snprintf(o, 24, "%lu MiB", (unsigned long long)(s >> 20));
    else if (s >= 1024) snprintf(o, 24, "%lu KiB", (unsigned long long)(s >> 10));
    else snprintf(o, 24, "%lu B", (unsigned long long)s);
}

int main(int argc, char **argv) {
    int verbose = argc > 1 && argv[1][0] == '-' && argv[1][1] == 'v';
    pci_info_t d;
    int n = pci_info(0, &d);
    if (n <= 0) { printf("lspci: no PCI devices found\n"); return 1; }
    printf("\n\x1b[96m%d PCI device(s)\x1b[0m   (lspci -v shows BARs for every device)\n\n", n);
    for (int i = 0; i < n; i++) {
        if (pci_info(i, &d) < 0) break;
        int disp = d.class_code == PCI_CLASS_DISPLAY;
        printf("\x1b[90m%02x:%02x.%u\x1b[0m  %04x:%04x  %s%-22s\x1b[0m %s\n", d.bus, d.dev, d.func, d.vendor, d.device,
               disp ? "\x1b[93m" : "", pci_class_name(d.class_code, d.subclass), pci_vendor_name(d.vendor));
        if (!disp && !verbose) continue;
        for (int b = 0; b < 6; b++) {
            if (!(d.bar[b].flags & PCI_BAR_VALID)) continue;
            char sz[24]; size_str(sz, d.bar[b].size, d.bar[b].flags & PCI_BAR_IO);
            printf("          BAR%d  %s %016lx  %s%s%s\n", b, (d.bar[b].flags & PCI_BAR_IO) ? "io  " : "mem ",
                   (unsigned long long)d.bar[b].base, sz, (d.bar[b].flags & PCI_BAR_64) ? "  64-bit" : "",
                   (d.bar[b].flags & PCI_BAR_PREF) ? "  prefetchable" : "");
        }
        if (disp) printf("          subsystem %04x:%04x  irq %u  rev %02x\n", d.subsys_vendor, d.subsys_device, d.irq_line, d.revision);
    }
    printf("\n");
    return 0;
}
