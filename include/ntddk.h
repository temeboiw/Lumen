#pragma once
/* Driver SDK: the kernel-mode API a *.sys image can import from ntoskrnl.exe / hal.dll. */
#include <stdint.h>
#include <stddef.h>
#include "pci.h"

enum { MM_NONCACHED = 0, MM_WRITECOMBINED = 1, MM_CACHED = 2 };

int   DbgPrint(const char *fmt, ...);
int   IoConnectInterrupt(uint32_t irq, void (*fn)(void *), void *ctx);

/* non-paged pool */
void *ExAllocatePoolWithTag(uint64_t bytes, uint32_t tag);
void *ExAllocatePool(uint64_t bytes);
void *ExAllocatePoolZero(uint64_t bytes, uint32_t tag);
void  ExFreePool(void *p);
void  ExQueryPoolUsage(uint64_t *used, uint64_t *total);

/* memory manager: device memory, DMA, address translation */
void    *MmMapIoSpace(uint64_t phys, uint64_t bytes, uint32_t cache);
void     MmUnmapIoSpace(void *va, uint64_t bytes);
void    *MmAllocateContiguousMemory(uint64_t bytes, uint64_t max_phys, uint64_t *phys_out);
void     MmFreeContiguousMemory(void *va, uint64_t bytes);
uint64_t MmGetPhysicalAddress(void *va);

/* PCI bus */
int  PciGetDeviceCount(void);
const pci_info_t *PciGetDevice(int idx);
const pci_info_t *PciFindDevice(uint16_t vendor, uint16_t device, int index);   /* 0xFFFF = any */
const pci_info_t *PciFindClass(uint8_t cls, uint8_t sub, int index);            /* sub 0xFF = any */
uint32_t PciReadConfig(const pci_info_t *p, uint32_t off, uint32_t size);
void     PciWriteConfig(const pci_info_t *p, uint32_t off, uint32_t size, uint32_t val);
void     PciEnableDevice(const pci_info_t *p, uint32_t cmd_bits);               /* PCI_CMD_* */

/* busy-wait for at least `us` microseconds (hal.dll) */
void KeStallExecutionProcessor(uint32_t us);

/* runtime helpers exported by ntoskrnl.exe */
void  *memcpy(void *dst, const void *src, size_t n);
void  *memmove(void *dst, const void *src, size_t n);
void  *memset(void *dst, int c, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);
