#pragma once
/* PCI definitions shared by the kernel, drivers and user mode (lspci). */
#include <stdint.h>

#define PCI_BAR_VALID 0x1u
#define PCI_BAR_IO    0x2u
#define PCI_BAR_64    0x4u
#define PCI_BAR_PREF  0x8u

#define PCI_CMD_IO     0x0001u
#define PCI_CMD_MEMORY 0x0002u
#define PCI_CMD_MASTER 0x0004u

#define PCI_CLASS_DISPLAY 0x03

#define PCI_VENDOR_INTEL  0x8086
#define PCI_VENDOR_ATI    0x1002   /* AMD Radeon */
#define PCI_VENDOR_NVIDIA 0x10DE
#define PCI_VENDOR_QEMU   0x1234   /* QEMU / Bochs standard VGA */
#define PCI_VENDOR_REDHAT 0x1AF4   /* virtio */

typedef struct { uint64_t base, size; uint32_t flags, _pad; } pci_bar_t;

typedef struct {
    uint8_t  bus, dev, func, header_type;
    uint16_t vendor, device;
    uint8_t  class_code, subclass, prog_if, revision;
    uint16_t subsys_vendor, subsys_device;
    uint8_t  irq_line, irq_pin, cap_ptr, _pad;
    uint32_t _pad2;
    pci_bar_t bar[6];
} pci_info_t;

/* NULL when the vendor ID is not in the table (callers that must tell "known" from "unknown" use this one). */
static inline const char *pci_vendor_lookup(uint16_t v) {
    switch (v) {
    case 0x8086: return "Intel";
    case 0x10DE: return "NVIDIA";
    case 0x1002: return "AMD/ATI";
    case 0x1022: return "AMD";
    case 0x1234: return "QEMU/Bochs";
    case 0x1AF4: return "Red Hat (virtio)";
    case 0x1B36: return "Red Hat (QEMU)";
    case 0x15AD: return "VMware";
    case 0x80EE: return "VirtualBox";
    case 0x1414: return "Microsoft";
    case 0x1013: return "Cirrus Logic";
    case 0x1AB8: return "Parallels";
    default:     return 0;
    }
}
static inline const char *pci_vendor_name(uint16_t v) {
    const char *n = pci_vendor_lookup(v);
    return n ? n : "Unknown";
}

static inline const char *pci_class_name(uint8_t c, uint8_t s) {
    switch (c) {
    case 0x00: return "Unclassified";
    case 0x01: return s == 0x08 ? "NVM controller" : s == 0x06 ? "SATA controller" : "Storage controller";
    case 0x02: return s == 0x00 ? "Ethernet controller" : "Network controller";
    case 0x03: return s == 0x00 ? "VGA controller" : s == 0x02 ? "3D controller" : "Display controller";
    case 0x04: return "Multimedia controller";
    case 0x05: return "Memory controller";
    case 0x06: return s == 0x00 ? "Host bridge" : s == 0x01 ? "ISA bridge" : s == 0x04 ? "PCI bridge" : "Bridge";
    case 0x07: return "Communication controller";
    case 0x08: return "System peripheral";
    case 0x09: return "Input device";
    case 0x0C: return s == 0x03 ? "USB controller" : "Serial bus controller";
    default:   return "Other device";
    }
}
