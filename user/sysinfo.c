#include "lumen.h"

static void cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d) {
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}
static void col(int r, int g, int b) { printf("\x1b[38;2;%d;%d;%dm", r, g, b); }

int main(void) {
    char brand[49] = {0};
    uint32_t r[4];
    for (uint32_t i = 0; i < 3; i++) { cpuid(0x80000002 + i, &r[0], &r[1], &r[2], &r[3]); memcpy(brand + i * 16, r, 16); }
    const char *b = brand; while (*b == ' ') b++;
    sysinfo_t si; sysinfo(&si);
    rtc_t t; get_time(&t);
    unsigned long long up = (unsigned long long)(si.uptime_ms / 1000);
    static const char *logo[] = {
        "        /\\        ", "       /  \\       ", "      / /\\ \\      ",
        "     / /  \\ \\     ", "    / /    \\ \\    ", "   / /______\\ \\   ", "  /_/________\\_\\  " };
    char info[9][96];
    snprintf(info[0], 96, "\x1b[96mlumen\x1b[0m@\x1b[95mprism\x1b[0m");
    snprintf(info[1], 96, "\x1b[90m-----------\x1b[0m");
    snprintf(info[2], 96, "\x1b[96mOS\x1b[0m       LUMEN OS x86_64");
    snprintf(info[3], 96, "\x1b[96mKernel\x1b[0m   %s", si.kernel);
    snprintf(info[4], 96, "\x1b[96mUptime\x1b[0m   %lum %lus", up / 60, up % 60);
    snprintf(info[5], 96, "\x1b[96mCPU\x1b[0m      %s", b);
    snprintf(info[6], 96, "\x1b[96mMemory\x1b[0m   %lu / %lu MiB", (si.mem_total_kb - si.mem_free_kb) / 1024, si.mem_total_kb / 1024);
    snprintf(info[7], 96, "\x1b[96mDisplay\x1b[0m  %ux%u", si.fb_w, si.fb_h);
    snprintf(info[8], 96, "\x1b[96mTime\x1b[0m     %04u-%02u-%02u %02u:%02u:%02u", t.year, t.month, t.day, t.hour, t.min, t.sec);
    printf("\n");
    for (int i = 0; i < 9; i++) {
        if (i < 7) { col(125 + i * 10, 207 - i * 8, 255 - i * 2); printf("%s", logo[i]); printf("\x1b[0m"); }
        else printf("                  ");
        printf("  %s\n", info[i]);
    }
    printf("\n                    ");
    for (int i = 0; i < 8; i++) printf("\x1b[4%dm   ", i);
    printf("\x1b[0m\n                    ");
    for (int i = 0; i < 8; i++) printf("\x1b[10%dm   ", i);
    printf("\x1b[0m\n\n");
    return 0;
}
