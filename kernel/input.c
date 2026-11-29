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

static int16_t kq[256]; static volatile uint32_t kh, kt;
void KbdInject(int key) { uint32_t n = (kt + 1) & 255; if (n != kh) { kq[kt] = (int16_t)key; kt = n; } }
int kbd_available(void) { return kh != kt; }
int kbd_get(void) { if (kh == kt) return -1; int k = kq[kh]; kh = (kh + 1) & 255; return k; }

static volatile int32_t ms_x, ms_y, ms_b;
static int ms_w = 1024, ms_h = 768;
void input_init(const BootInfo *bi) {
    ms_w = (int)bi->fb_width; ms_h = (int)bi->fb_height; ms_x = ms_w / 2; ms_y = ms_h / 2;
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
