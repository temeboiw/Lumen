/* hal.dll - Hardware Abstraction Layer: ports, PIC, PIT, serial, RTC, power. */
#include <stdint.h>
#include "../include/abi.h"

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outw(uint16_t p, uint16_t v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void io_wait(void) { outb(0x80, 0); }

uint8_t READ_PORT_UCHAR(uint16_t port) { return inb(port); }
void WRITE_PORT_UCHAR(uint16_t port, uint8_t v) { outb(port, v); }
void WRITE_PORT_USHORT(uint16_t port, uint16_t v) { outw(port, v); }

void HalSerialWrite(char c) {
    for (int i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, (uint8_t)c);
}

void HalInitializeSystem(void) {
    /* COM1 115200 8N1 */
    outb(0x3F9, 0); outb(0x3FB, 0x80); outb(0x3F8, 1); outb(0x3F9, 0);
    outb(0x3FB, 0x03); outb(0x3FA, 0xC7); outb(0x3FC, 0x0B);
    /* PIC remap to vectors 0x20..0x2F, everything masked until a driver connects its IRQ */
    outb(0x20, 0x11); io_wait(); outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait(); outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait(); outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait(); outb(0xA1, 0x01); io_wait();
    outb(0x21, 0xFF); outb(0xA1, 0xFF);
    /* PIT channel 0 at ~100 Hz */
    uint16_t div = 11932;
    outb(0x43, 0x36); outb(0x40, div & 0xFF); outb(0x40, div >> 8);
}
void HalEnableIrq(uint32_t irq) {
    if (irq < 8) outb(0x21, inb(0x21) & (uint8_t)~(1u << irq));
    else { outb(0xA1, inb(0xA1) & (uint8_t)~(1u << (irq - 8))); outb(0x21, inb(0x21) & (uint8_t)~(1u << 2)); }
}
void HalEndOfInterrupt(uint32_t irq) {
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

static uint8_t cmos(uint8_t r) { outb(0x70, r); return inb(0x71); }
void HalReadRtc(rtc_t *t) {
    for (int i = 0; i < 100000 && (cmos(0x0A) & 0x80); i++) ;
    uint8_t s = cmos(0), m = cmos(2), h = cmos(4), d = cmos(7), mo = cmos(8), y = cmos(9), b = cmos(0x0B);
    if (!(b & 4)) {
#define BCD(x) (((x) & 15) + ((x) >> 4) * 10)
        s = BCD(s); m = BCD(m); h = ((h & 0x7F) ? BCD(h & 0x7F) : 0) | (h & 0x80); d = BCD(d); mo = BCD(mo); y = BCD(y);
    }
    if (!(b & 2) && (h & 0x80)) h = ((h & 0x7F) + 12) % 24;
    t->year = 2000 + y; t->month = mo; t->day = d; t->hour = h; t->min = m; t->sec = s;
}

void HalReboot(void) {
    __asm__ volatile("cli");
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ;
    outb(0x64, 0xFE);
    struct { uint16_t l; uint64_t b; } __attribute__((packed)) z = {0, 0};
    __asm__ volatile("lidt %0; int3" :: "m"(z));
    for (;;) __asm__ volatile("hlt");
}
void HalPowerOff(void) {
    __asm__ volatile("cli");
    outw(0x604, 0x2000);    /* QEMU / newer */
    outw(0xB004, 0x2000);   /* Bochs / older QEMU */
    outw(0x4004, 0x3400);   /* VirtualBox */
}
