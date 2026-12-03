#pragma once
/* NVIDIA chip identification from the PMC_BOOT_0 register (BAR0 + 0x000000). Pure functions, no I/O, libc-free.
 *
 * Provenance / limits: the register offset and the decode (chipset = bits 28:20, revision = bits 7:0, valid when bits 28:24 are
 * not all zero) follow the open-source nouveau driver (nvkm/engine/device/base.c) and envytools' register documentation, from the
 * author's knowledge of those sources. They were NOT checked against NVIDIA hardware or an authoritative copy in this build
 * environment. The architecture ranges are bucketed by chipset number and are approximate at the edges. Treat every result as
 * "unverified until a real card has reported it" - that is exactly what the nvprobe.sys log line on real hardware is for.
 *
 * Support tiers describe what Lumen could one day attempt, NOT what exists today. Nothing here implies a working driver. */
#include <stdint.h>

#define NV_PMC_BOOT_0 0x000000u

enum {
    NV_TIER_UNKNOWN = 0,
    NV_TIER_LEGACY  = 1,   /* older than Kepler (Fermi and before): not a Lumen target */
    NV_TIER_DISPLAY = 2,   /* Kepler..Pascal (GTX 600/700 .. 10xx): display-engine work is conceivable without NVIDIA firmware */
    NV_TIER_FIRMWARE = 3   /* Volta and newer: needs NVIDIA signed firmware (GSP on Turing+); probe/identify only */
};

typedef struct {
    uint32_t    chipset;       /* e.g. 0x0E7 */
    uint32_t    revision;      /* BOOT_0 bits 7:0 */
    int         tier;          /* NV_TIER_* */
    const char *arch;          /* "Kepler", "Pascal", ... */
} nv_chip_t;

/* returns 0 and fills *o for a plausible BOOT_0 value, -1 otherwise (all ones = device not responding, zero = no device/pre-NV10) */
static inline int nv_decode_boot0(uint32_t boot0, nv_chip_t *o) {
    if (boot0 == 0 || boot0 == 0xFFFFFFFFu) return -1;
    if ((boot0 & 0x1F000000u) == 0) return -1;                 /* pre-NV10 layout: not handled */
    o->chipset = (boot0 & 0x1FF00000u) >> 20;
    o->revision = boot0 & 0xFFu;
    uint32_t c = o->chipset;
    if (c < 0xC0)        { o->arch = "pre-Fermi";      o->tier = NV_TIER_LEGACY; }
    else if (c < 0xE0)   { o->arch = "Fermi";          o->tier = NV_TIER_LEGACY; }
    else if (c < 0x110)  { o->arch = "Kepler";         o->tier = NV_TIER_DISPLAY; }
    else if (c < 0x130)  { o->arch = "Maxwell";        o->tier = NV_TIER_DISPLAY; }
    else if (c < 0x140)  { o->arch = "Pascal";         o->tier = NV_TIER_DISPLAY; }
    else if (c < 0x160)  { o->arch = "Volta";          o->tier = NV_TIER_FIRMWARE; }
    else if (c < 0x170)  { o->arch = "Turing";         o->tier = NV_TIER_FIRMWARE; }
    else if (c < 0x180)  { o->arch = "Ampere";         o->tier = NV_TIER_FIRMWARE; }
    else if (c < 0x190)  { o->arch = "Hopper";         o->tier = NV_TIER_FIRMWARE; }
    else if (c < 0x1A0)  { o->arch = "Ada Lovelace";   o->tier = NV_TIER_FIRMWARE; }
    else                 { o->arch = "Blackwell or newer"; o->tier = NV_TIER_FIRMWARE; }
    return 0;
}
