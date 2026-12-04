/* A normal Windows-style program: no Lumen runtime, only imports from kernel32.dll (linked via the kernel32 import library). */
#include <stdint.h>
typedef void *HANDLE;
#define IMP __declspec(dllimport)
IMP HANDLE GetStdHandle(uint32_t);
IMP int WriteFile(HANDLE, const void *, uint32_t, uint32_t *, void *);
IMP __attribute__((noreturn)) void ExitProcess(uint32_t);
IMP uint32_t GetLastError(void);
IMP void SetLastError(uint32_t);
IMP HANDLE GetProcessHeap(void);
IMP void *HeapAlloc(HANDLE, uint32_t, uint64_t);
IMP uint64_t GetTickCount64(void);
IMP uint32_t GetCurrentProcessId(void);

/* Windows entry: called like a function, so make the stack look like it */
__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");

static HANDLE out;
static void put(const char *s) { uint32_t n = 0, w; while (s[n]) n++; WriteFile(out, s, n, &w, 0); }
static void putu(uint64_t v) { char b[24]; int i = 24; b[--i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); put(b + i); }

void w32main(void) {
    int ok = 1;
    out = GetStdHandle((uint32_t)-11);
    put("Hello from a Win32 program (imports from kernel32.dll)\n");
    put("pid="); putu(GetCurrentProcessId()); put("  tick(ms)="); putu(GetTickCount64()); put("\n");

    uint8_t *p = HeapAlloc(GetProcessHeap(), 8, 8192);                 /* HEAP_ZERO_MEMORY */
    if (!p) ok = 0;
    else { for (int i = 0; i < 8192; i++) if (p[i]) ok = 0; for (int i = 0; i < 8192; i++) p[i] = (uint8_t)i; for (int i = 0; i < 8192; i++) if (p[i] != (uint8_t)i) ok = 0; }

    uint32_t w = 123;                                                  /* error path: a bad handle must fail and set the error */
    SetLastError(0);
    if (WriteFile((HANDLE)(uintptr_t)0x999, "x", 1, &w, 0) != 0 || w != 0 || GetLastError() != 6) ok = 0;

    put(ok ? "W32 SELFTEST PASS\n" : "W32 SELFTEST FAIL\n");
    ExitProcess(ok ? 0 : 1);
}
