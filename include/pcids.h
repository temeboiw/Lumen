#pragma once
/* PCI display-device IDENTIFICATION (not driver support).
 *
 * Identifying a device here only means "we know what it is called". It never causes a miniport to bind: driver selection is
 * done by dxgkrnl from each miniport's own DxgkDdiAddDevice checks, with BasicDisplay as the fallback for devices whose
 * firmware framebuffer it can scan out. A table hit for an Intel/AMD/NVIDIA GPU therefore says nothing about acceleration,
 * modesetting or scanout.
 *
 * Provenance
 *   - pcids_gpu.h (Intel 0x8086, AMD/ATI 0x1002, NVIDIA 0x10DE): GENERATED from pci.ids by tools/gen_pcids.py. See that file
 *     for the codename rules; devices without a recognised codename are intentionally absent.
 *   - pcid_virt_tab below (virtual / emulated adapters): hand-written, every name copied verbatim from pci.ids.
 *     1234:1111 is the one exception: vendor 0x1234 is not in pci.ids; the ID is QEMU's "standard VGA"
 *     (PCI_VENDOR_ID_QEMU / PCI_DEVICE_ID_QEMU_VGA in QEMU's hw/pci headers) and is already what bochsvga.sys matches.
 *   - Only vendor and device fields are compared, in that order; (vendor, device) is never swapped or combined.
 * Header-only and libc-free so the kernel, user mode and host tests can all include it. */
#include <stdint.h>
#include "pci.h"
#include "pcids_gpu.h"

enum { PCID_UNKNOWN_VENDOR = 0, PCID_VENDOR_ONLY = 1, PCID_DEVICE = 2 };   /* pci_gpu_id_t.status */
#define PCID_F_VIRTUAL 0x1u        /* paravirtual / emulated-only device (never a physical board) */

typedef struct {
    int         status;            /* PCID_* */
    const char *vendor;            /* pci_vendor_name(), "Unknown" for an unknown vendor */
    const char *family;            /* GPU family/generation (real GPUs), else NULL */
    const char *model;             /* device name (virtual/emulated table), else NULL */
    uint32_t    flags;             /* PCID_F_* */
} pci_gpu_id_t;

typedef struct { uint16_t vendor, device; uint32_t flags; const char *model; } pcid_virt_ent_t;
static const pcid_virt_ent_t pcid_virt_tab[] = {
    { 0x1234, 0x1111, PCID_F_VIRTUAL, "standard VGA (stdvga)" },          /* not in pci.ids; QEMU "-vga std" */
    { 0x1AF4, 0x1050, PCID_F_VIRTUAL, "Virtio 1.0 GPU" },                 /* pci.ids; virtio-gpu / virtio-vga */
    { 0x1B36, 0x0100, PCID_F_VIRTUAL, "QXL paravirtual graphic card" },   /* pci.ids; QEMU "-vga qxl" */
    { 0x15AD, 0x0405, PCID_F_VIRTUAL, "SVGA II Adapter" },                /* pci.ids; VMware SVGA II, QEMU "-vga vmware" */
    { 0x15AD, 0x0710, PCID_F_VIRTUAL, "SVGA Adapter" },                   /* pci.ids; original VMware SVGA */
    { 0x1013, 0x00B8, 0,              "GD 5446" },                        /* pci.ids; Cirrus Logic, QEMU "-vga cirrus" */
    { 0x80EE, 0xBEEF, PCID_F_VIRTUAL, "VirtualBox Graphics Adapter" },    /* pci.ids */
    { 0x1414, 0x5353, PCID_F_VIRTUAL, "Hyper-V virtual VGA" },            /* pci.ids */
};
#define PCID_VIRT_COUNT ((uint32_t)(sizeof pcid_virt_tab / sizeof pcid_virt_tab[0]))

/* binary search in a table sorted by device ID; returns the family index or -1 */
static inline int pcid_find_family(const pcid_gpu_ent_t *t, uint32_t n, uint16_t device) {
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (t[mid].device == device) return (int)t[mid].family;
        if (t[mid].device < device) lo = mid + 1; else hi = mid;
    }
    return -1;
}

static inline void pci_gpu_identify(uint16_t vendor, uint16_t device, pci_gpu_id_t *o) {
    o->family = 0; o->model = 0; o->flags = 0;
    o->vendor = pci_vendor_name(vendor);
    o->status = pci_vendor_lookup(vendor) ? PCID_VENDOR_ONLY : PCID_UNKNOWN_VENDOR;
    for (uint32_t i = 0; i < PCID_VIRT_COUNT; i++) {
        if (pcid_virt_tab[i].vendor != vendor || pcid_virt_tab[i].device != device) continue;
        o->status = PCID_DEVICE; o->model = pcid_virt_tab[i].model; o->flags = pcid_virt_tab[i].flags;
        return;
    }
    int f = -1;
    if (vendor == PCI_VENDOR_INTEL) f = pcid_find_family(pcid_intel_tab, PCID_INTEL_COUNT, device);
    else if (vendor == PCI_VENDOR_ATI) f = pcid_find_family(pcid_amd_tab, PCID_AMD_COUNT, device);
    else if (vendor == PCI_VENDOR_NVIDIA) f = pcid_find_family(pcid_nvidia_tab, PCID_NVIDIA_COUNT, device);
    if (f >= 0 && f < PCID_FAMILY_COUNT) { o->status = PCID_DEVICE; o->family = pcid_family_names[f]; }
}

/* one-line, deterministic description: "NVIDIA: Turing", "Red Hat (QEMU): QXL paravirtual graphic card (virtual)", ... */
static inline uint32_t pcid_cat(char *buf, uint32_t cap, uint32_t n, const char *s) {
    while (*s && n + 1 < cap) buf[n++] = *s++;
    buf[n < cap ? n : cap - 1] = 0;
    return n;
}
static inline uint32_t pcid_cat_hex4(char *buf, uint32_t cap, uint32_t n, uint16_t v) {
    char h[7] = { '0', 'x', 0, 0, 0, 0, 0 };
    for (int i = 0; i < 4; i++) h[2 + i] = "0123456789abcdef"[(v >> (12 - 4 * i)) & 15];
    return pcid_cat(buf, cap, n, h);
}
static inline void pci_gpu_describe(uint16_t vendor, uint16_t device, char *buf, uint32_t cap) {
    pci_gpu_id_t id; uint32_t n = 0;
    if (!buf || !cap) return;
    buf[0] = 0;
    pci_gpu_identify(vendor, device, &id);
    if (id.status == PCID_UNKNOWN_VENDOR) {
        n = pcid_cat(buf, cap, n, "unknown vendor "); n = pcid_cat_hex4(buf, cap, n, vendor);
        n = pcid_cat(buf, cap, n, ", device "); pcid_cat_hex4(buf, cap, n, device);
        return;
    }
    n = pcid_cat(buf, cap, n, id.vendor); n = pcid_cat(buf, cap, n, ": ");
    if (id.status == PCID_VENDOR_ONLY) {
        n = pcid_cat(buf, cap, n, "device "); n = pcid_cat_hex4(buf, cap, n, device);
        pcid_cat(buf, cap, n, " not in the identification table");
        return;
    }
    n = pcid_cat(buf, cap, n, id.model ? id.model : id.family);
    if (id.flags & PCID_F_VIRTUAL) pcid_cat(buf, cap, n, " (virtual)");
}
