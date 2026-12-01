/* ntoskrnl.exe - PCI bus enumeration (recursive bridge walk, BAR sizing) and the Pci* driver API. */
#include "kernel.h"

#define PCI_MAX_DEVICES 128
static pci_info_t devs[PCI_MAX_DEVICES];
static int ndevs;
static uint8_t bus_seen[256];

static uint32_t rd(const pci_info_t *p, uint32_t off, uint32_t sz) { return HalPciReadConfig(p->bus, p->dev, p->func, off, sz); }
static void wr(const pci_info_t *p, uint32_t off, uint32_t sz, uint32_t v) { HalPciWriteConfig(p->bus, p->dev, p->func, off, sz, v); }

/* Size every BAR by writing all-ones and reading back (decode is switched off while doing so). */
static void decode_bars(pci_info_t *p, int nbars) {
    uint32_t cmd = rd(p, 0x04, 2);
    wr(p, 0x04, 2, cmd & ~(uint32_t)(PCI_CMD_IO | PCI_CMD_MEMORY));
    for (int i = 0; i < nbars; i++) {
        uint32_t off = 0x10 + 4u * (uint32_t)i;
        uint32_t orig = rd(p, off, 4);
        wr(p, off, 4, 0xFFFFFFFFu);
        uint32_t mask = rd(p, off, 4);
        wr(p, off, 4, orig);
        if (mask == 0 || mask == 0xFFFFFFFFu) continue;
        pci_bar_t *b = &p->bar[i];
        if (orig & 1) {                                   /* I/O port BAR */
            uint32_t m = mask & ~3u, sz = ~m + 1u;
            if (!(m & 0xFFFF0000u)) sz &= 0xFFFFu;
            if (!sz) continue;
            b->base = orig & ~3u; b->size = sz; b->flags = PCI_BAR_VALID | PCI_BAR_IO;
            continue;
        }
        uint64_t m = mask & ~0xFull, base = orig & ~0xFull, sz;
        uint32_t fl = PCI_BAR_VALID | ((orig & 8) ? PCI_BAR_PREF : 0);
        if (((orig >> 1) & 3) == 2 && i + 1 < nbars) {    /* 64-bit memory BAR uses two slots */
            uint32_t ohi = rd(p, off + 4, 4);
            wr(p, off + 4, 4, 0xFFFFFFFFu);
            uint32_t mhi = rd(p, off + 4, 4);
            wr(p, off + 4, 4, ohi);
            m |= (uint64_t)mhi << 32; base |= (uint64_t)ohi << 32;
            sz = ~m + 1; fl |= PCI_BAR_64; i++;
        } else sz = (uint32_t)(~(uint32_t)m + 1u);
        if (!sz) continue;
        b->base = base; b->size = sz; b->flags = fl;
    }
    wr(p, 0x04, 2, cmd);
}

static void probe_function(uint32_t bus, uint32_t dev, uint32_t fn) {
    if (ndevs >= PCI_MAX_DEVICES) return;
    pci_info_t *p = &devs[ndevs];
    memset(p, 0, sizeof *p);
    p->bus = (uint8_t)bus; p->dev = (uint8_t)dev; p->func = (uint8_t)fn;
    uint32_t id = rd(p, 0x00, 4), cls = rd(p, 0x08, 4);
    p->vendor = (uint16_t)(id & 0xFFFF); p->device = (uint16_t)(id >> 16);
    p->revision = (uint8_t)cls; p->prog_if = (uint8_t)(cls >> 8);
    p->subclass = (uint8_t)(cls >> 16); p->class_code = (uint8_t)(cls >> 24);
    p->header_type = (uint8_t)(rd(p, 0x0E, 1) & 0x7F);
    if (rd(p, 0x06, 2) & 0x10) p->cap_ptr = (uint8_t)(rd(p, 0x34, 1) & 0xFC);
    if (p->header_type == 0) {
        p->subsys_vendor = (uint16_t)rd(p, 0x2C, 2); p->subsys_device = (uint16_t)rd(p, 0x2E, 2);
        p->irq_line = (uint8_t)rd(p, 0x3C, 1); p->irq_pin = (uint8_t)rd(p, 0x3D, 1);
        decode_bars(p, 6);
    } else if (p->header_type == 1) {
        p->irq_line = (uint8_t)rd(p, 0x3C, 1); p->irq_pin = (uint8_t)rd(p, 0x3D, 1);
        decode_bars(p, 2);
    }
    ndevs++;
}

static void scan_bus(uint32_t bus, int depth) {
    if (bus > 255 || bus_seen[bus] || depth > 8) return;
    bus_seen[bus] = 1;
    for (uint32_t d = 0; d < 32; d++) {
        if ((HalPciReadConfig(bus, d, 0, 0, 2) & 0xFFFF) == 0xFFFF) continue;
        uint32_t nf = (HalPciReadConfig(bus, d, 0, 0x0E, 1) & 0x80) ? 8 : 1;
        for (uint32_t f = 0; f < nf; f++) {
            if ((HalPciReadConfig(bus, d, f, 0, 2) & 0xFFFF) == 0xFFFF) continue;
            int before = ndevs;
            probe_function(bus, d, f);
            if (ndevs == before) continue;
            if (devs[before].header_type == 1) {          /* PCI-PCI bridge: follow its secondary bus */
                uint32_t sec = HalPciReadConfig(bus, d, f, 0x19, 1);
                if (sec) scan_bus(sec, depth + 1);
            }
        }
    }
}

void PciInitializeSystem(void) {
    ndevs = 0;
    memset(bus_seen, 0, sizeof bus_seen);
    scan_bus(0, 0);
    for (uint32_t f = 1; f < 8; f++) {                    /* additional host bridges (multi-root systems) */
        if ((HalPciReadConfig(0, 0, f, 0, 2) & 0xFFFF) == 0xFFFF) continue;
        if ((HalPciReadConfig(0, 0, f, 0x0A, 2)) == 0x0600) scan_bus(f, 0);
    }
}

int PciGetDeviceCount(void) { return ndevs; }
const pci_info_t *PciGetDevice(int idx) { return (idx >= 0 && idx < ndevs) ? &devs[idx] : 0; }
const pci_info_t *PciFindDevice(uint16_t vendor, uint16_t device, int index) {
    for (int i = 0; i < ndevs; i++) {
        if (vendor != 0xFFFF && devs[i].vendor != vendor) continue;
        if (device != 0xFFFF && devs[i].device != device) continue;
        if (index-- == 0) return &devs[i];
    }
    return 0;
}
const pci_info_t *PciFindClass(uint8_t cls, uint8_t sub, int index) {
    for (int i = 0; i < ndevs; i++) {
        if (devs[i].class_code != cls || (sub != 0xFF && devs[i].subclass != sub)) continue;
        if (index-- == 0) return &devs[i];
    }
    return 0;
}
uint32_t PciReadConfig(const pci_info_t *p, uint32_t off, uint32_t size) { return p ? rd(p, off, size) : 0xFFFFFFFFu; }
void PciWriteConfig(const pci_info_t *p, uint32_t off, uint32_t size, uint32_t val) { if (p) wr(p, off, size, val); }
void PciEnableDevice(const pci_info_t *p, uint32_t cmd_bits) {
    if (p) wr(p, 0x04, 2, rd(p, 0x04, 2) | (cmd_bits & 7u));
}
