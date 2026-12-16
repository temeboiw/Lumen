/* ntoskrnl input + interrupt plumbing: IRQ handler registry (IoConnectInterrupt), keyboard queue
 * (kbdclass-like) and mouse state (mouclass-like). Hardware drivers feed these via KbdInject/MouseInject. */
#include "kernel.h"

static struct { isr_fn fn; void *ctx; } irqh[16];
int IoConnectInterrupt(uint32_t irq, isr_fn fn, void *ctx) {
    if (irq >= 16 || !fn) return -1;
    irqh[irq].fn = fn; irqh[irq].ctx = ctx;
    HalEnableIrq(irq);
    return 0;
}
void irq_dispatch(uint32_t irq) { if (irq < 16 && irqh[irq].fn) irqh[irq].fn(irqh[irq].ctx); }

static uint8_t serial_esc, serial_param;

static void serial_key(uint8_t c) {
    if (serial_esc == 1) {
        serial_esc = c == '[' ? 2 : 0;
        return;
    }
    if (serial_esc == 2) {
        if (c >= '0' && c <= '9') {
            if (serial_param < 100) serial_param = (uint8_t)(serial_param * 10 + c - '0');
            return;
        }
        switch (c) {
        case 'A': KbdInject(KEY_UP); break;
        case 'B': KbdInject(KEY_DOWN); break;
        case 'C': KbdInject(KEY_RIGHT); break;
        case 'D': KbdInject(KEY_LEFT); break;
        case 'H': KbdInject(KEY_HOME); break;
        case 'F': KbdInject(KEY_END); break;
        case '~':
            if (serial_param == 3) KbdInject(KEY_DEL);
            else if (serial_param == 1 || serial_param == 7) KbdInject(KEY_HOME);
            else if (serial_param == 4 || serial_param == 8) KbdInject(KEY_END);
            else if (serial_param == 5) KbdInject(KEY_PGUP);
            else if (serial_param == 6) KbdInject(KEY_PGDN);
            break;
        }
        serial_esc = serial_param = 0;
        return;
    }
    if (c == 0x1B) { serial_esc = 1; serial_param = 0; return; }
    if (c == '\r' || c == '\n') c = '\n';
    else if (c == 0x7F || c == '\b') c = '\b';
    if (c >= 32 || c == '\n' || c == '\b' || (c > 0 && c < 32))
        KbdInject((int)c);
}

static void serial_rx_isr(void *ctx) {
    (void)ctx;
    for (int i = 0; i < 64; i++) {
        if (!(READ_PORT_UCHAR(0x3FD) & 1)) break;
        serial_key(READ_PORT_UCHAR(0x3F8));
    }
}

static int16_t kq[256]; static volatile uint32_t kh, kt;
void KbdInject(int key) {
    if (key == 3) CapNoteCtrlC();            /* lets the desktop's Command Prompt stop a running program */
    uint32_t n = (kt + 1) & 255; if (n != kh) { kq[kt] = (int16_t)key; kt = n; }
}
int kbd_available(void) { return kh != kt; }
int kbd_get(void) { if (kh == kt) return -1; int k = kq[kh]; kh = (kh + 1) & 255; return k; }

static volatile int32_t ms_x, ms_y, ms_b;
static int ms_w = 1024, ms_h = 768;
void input_init(const BootInfo *bi) {
    ms_w = (int)bi->fb_width; ms_h = (int)bi->fb_height; ms_x = ms_w / 2; ms_y = ms_h / 2;
    /* QEMU -serial stdio feeds COM1. Route received bytes into the same
       keyboard queue used by the PS/2 driver and the interactive shell. */
    while (READ_PORT_UCHAR(0x3FD) & 1) (void)READ_PORT_UCHAR(0x3F8);
    IoConnectInterrupt(4, serial_rx_isr, 0);
    WRITE_PORT_UCHAR(0x3F9, 0x01); /* UART receive-data interrupt */
}
void MouseInject(int dx, int dy, int buttons) {
    if (dx > 6 || dx < -6) dx *= 2;
    if (dy > 6 || dy < -6) dy *= 2;
    int x = ms_x + dx, y = ms_y - dy;
    if (x < 0) x = 0; if (x >= ms_w) x = ms_w - 1;
    if (y < 0) y = 0; if (y >= ms_h) y = ms_h - 1;
    ms_x = x; ms_y = y; ms_b = buttons & 7;
}
void mouse_get(int32_t *x, int32_t *y, int32_t *b) { *x = ms_x; *y = ms_y; *b = ms_b; }
volatile uint64_t ticks;
