/* Run-time loader test DLL (x64 and I386). DLL_ID 1: base library; 2: imports DLL 1 (dependency + relocation test);
 * 3: DllMain fails (LoadLibrary must fail with ERROR_DLL_INIT_FAILED). */
#include <stdint.h>
#if defined(__i386__)
#define CC __attribute__((stdcall))
#else
#define CC
#endif
#ifndef DLL_ID
#define DLL_ID 1
#endif
typedef void *HANDLE;
#define IMP __declspec(dllimport)
#define EXP __declspec(dllexport)
IMP HANDLE CC GetStdHandle(uint32_t);
IMP int CC WriteFile(HANDLE, const void *, uint32_t, uint32_t *, void *);
#if DLL_ID == 2
IMP int CC W32LdrAdd(int, int);
#endif

static int attaches;
static void put(const char *s) { uint32_t n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle((uint32_t)-11), s, n, &w, 0); }

int CC DllMain(void *h, uint32_t reason, void *reserved) {
    (void)h; (void)reserved;
    if (reason == 1) {
        attaches++;
        put(DLL_ID == 1 ? "  [dll1] DLL_PROCESS_ATTACH\n" : DLL_ID == 2 ? "  [dll2] DLL_PROCESS_ATTACH\n" : "  [dll3] DLL_PROCESS_ATTACH (failing)\n");
#if DLL_ID == 3
        return 0;
#endif
    } else if (reason == 0) {
        put(DLL_ID == 1 ? "  [dll1] DLL_PROCESS_DETACH\n" : "  [dll2] DLL_PROCESS_DETACH\n");
    }
    return 1;
}
#if DLL_ID == 1
EXP int CC W32LdrAdd(int a, int b);
static int (CC * volatile relocation_anchor)(int, int) = W32LdrAdd;
EXP int CC W32LdrAdd(int a, int b) { return a + b; }
EXP int CC W32LdrAttaches(void) { return attaches + (relocation_anchor == W32LdrAdd ? 0 : 1000); }
#elif DLL_ID == 2
EXP int CC W32LdrAdd3(int a, int b, int c) { return W32LdrAdd(W32LdrAdd(a, b), c); }
#endif
