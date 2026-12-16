/* i8042prt.sys - PS/2 keyboard + mouse port driver (boot-start driver). */
#include <stdint.h>
#include "../include/abi.h"

/* ntoskrnl.exe / hal.dll imports */
int  DbgPrint(const char *fmt, ...);
int  IoConnectInterrupt(uint32_t irq, void (*isr)(void *), void *ctx);
void KbdInject(int key);
void MouseInject(int dx, int dy, int buttons);
uint8_t READ_PORT_UCHAR(uint16_t port);
void WRITE_PORT_UCHAR(uint16_t port, uint8_t v);

#define inb READ_PORT_UCHAR
#define outb WRITE_PORT_UCHAR

static const char map_n[] = "\0" "\033" "1234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char map_s[] = "\0" "\033" "!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
static int shift, ctrl, caps, ext;

static void kbd_isr(void *ctx) {
    (void)ctx;
    uint8_t sc = inb(0x60);
    if (sc == 0xE0) { ext = 1; return; }
    int rel = sc & 0x80; sc &= 0x7F;
    if (ext) {
        ext = 0;
        if (rel) { if (sc == 0x1D) ctrl = 0; return; }
        switch (sc) {
        case 0x48: KbdInject(KEY_UP); break;   case 0x50: KbdInject(KEY_DOWN); break;
        case 0x4B: KbdInject(KEY_LEFT); break; case 0x4D: KbdInject(KEY_RIGHT); break;
        case 0x47: KbdInject(KEY_HOME); break; case 0x4F: KbdInject(KEY_END); break;
        case 0x53: KbdInject(KEY_DEL); break;
        case 0x49: KbdInject(KEY_PGUP); break; case 0x51: KbdInject(KEY_PGDN); break;
        case 0x1D: ctrl = 1; break;
        }
        return;
    }
    if (sc == 0x2A || sc == 0x36) { shift = !rel; return; }
    if (sc == 0x1D) { ctrl = !rel; return; }
    if (rel) return;
    if (sc == 0x3A) { caps = !caps; return; }
    if (sc >= sizeof(map_n) - 1) return;
    char c = (shift ? map_s : map_n)[sc];
    if (!c) return;
    int letter = (map_n[sc] >= 'a' && map_n[sc] <= 'z');
    if (letter && caps) c = shift ? map_n[sc] : map_s[sc];
    if (ctrl && letter) c = map_n[sc] - 'a' + 1;
    KbdInject((uint8_t)c);
}

static uint8_t mpk[3]; static int mpi;
static void mouse_isr(void *ctx) {
    (void)ctx;
    uint8_t b = inb(0x60);
    if (mpi == 0 && !(b & 8)) return;
    mpk[mpi++] = b;
    if (mpi < 3) return;
    mpi = 0;
    if (mpk[0] & 0xC0) return;
    int dx = mpk[1] - ((mpk[0] & 0x10) ? 256 : 0), dy = mpk[2] - ((mpk[0] & 0x20) ? 256 : 0);
    MouseInject(dx, dy, mpk[0] & 7);
}

static void kbc_wait_in(void) { for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ; }
static void kbc_wait_out(void) { for (int i = 0; i < 100000 && !(inb(0x64) & 1); i++) ; }
static void ms_cmd(uint8_t c) { kbc_wait_in(); outb(0x64, 0xD4); kbc_wait_in(); outb(0x60, c); kbc_wait_out(); if (inb(0x64) & 1) inb(0x60); }

int DriverEntry(void) {
    while (inb(0x64) & 1) inb(0x60);
    kbc_wait_in(); outb(0x64, 0xA8);
    kbc_wait_in(); outb(0x64, 0x20); kbc_wait_out();
    uint8_t s = inb(0x60); s |= 2; s &= (uint8_t)~0x20;
    kbc_wait_in(); outb(0x64, 0x60); kbc_wait_in(); outb(0x60, s);
    ms_cmd(0xF6); ms_cmd(0xF4);
    IoConnectInterrupt(1, kbd_isr, 0);
    IoConnectInterrupt(12, mouse_isr, 0);
    return 0;
}
