/* Run-time loader self-test (x64 and I386): LoadLibrary / GetProcAddress / FreeLibrary / GetModuleHandle,
 * dependency loading, relocation, forwarded exports, DllMain order and failure. Run: w32ldr.exe */
#include <stdint.h>
#if defined(__i386__)
#define CC __attribute__((stdcall))
#else
#define CC
#endif
typedef void *HANDLE;
#define IMP __declspec(dllimport)
IMP HANDLE CC GetStdHandle(uint32_t);
IMP int CC WriteFile(HANDLE, const void *, uint32_t, uint32_t *, void *);
IMP __attribute__((noreturn)) void CC ExitProcess(uint32_t);
IMP HANDLE CC LoadLibraryA(const char *);
IMP void *CC GetProcAddress(HANDLE, const char *);
IMP int CC FreeLibrary(HANDLE);
IMP HANDLE CC GetModuleHandleA(const char *);
IMP uint32_t CC GetModuleFileNameA(HANDLE, char *, uint32_t);
IMP uint32_t CC GetLastError(void);
IMP uint32_t CC GetCurrentProcessId(void);

#if defined(__i386__)
__asm__(".text\n.globl _w32start\n_w32start:\n andl $-16,%esp\n subl $12,%esp\n call _w32main\n ud2\n");
#else
__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");
#endif

static HANDLE out;
static int failures;
static void put(const char *s) { uint32_t n = 0, w; while (s[n]) n++; WriteFile(out, s, n, &w, 0); }
static void check(int ok, const char *what) { put(ok ? "  ok   " : "  FAIL "); put(what); put("\n"); if (!ok) failures++; }
static int contains(const char *h, const char *n) { for (; *h; h++) { const char *a = h, *b = n; while (*a && *b && *a == *b) { a++; b++; } if (!*b) return 1; } return 0; }

typedef int (CC *add3_t)(int, int, int);
typedef int (CC *attaches_t)(void);
typedef uint32_t (CC *pid_t_)(void);

void w32main(void) {
    char path[160];
    out = GetStdHandle((uint32_t)-11);
    put("w32ldr: run-time loader test\n");

    HANDLE k32 = GetModuleHandleA("kernel32.dll");
    check(k32 != 0 && LoadLibraryA("KERNEL32") == k32, "LoadLibrary(kernel32) returns the loaded module");
    check(GetModuleHandleA("w32ldrdll2.dll") == 0, "dll2 is not loaded yet");

    HANDLE h2 = LoadLibraryA("w32ldrdll2.dll");
    check(h2 != 0, "LoadLibrary(w32ldrdll2.dll)");
    HANDLE h1 = GetModuleHandleA("w32ldrdll");
    check(h1 != 0, "dependency w32ldrdll was loaded by its importer");
    add3_t add3 = (add3_t)GetProcAddress(h2, "W32LdrAdd3");
    check(add3 && add3(1, 2, 3) == 6, "W32LdrAdd3(1,2,3) == 6 (import from dll1 resolved, image relocated)");
    attaches_t att = (attaches_t)GetProcAddress(h1, "W32LdrAttaches");
    check(att && att() == 1, "DllMain(ATTACH) ran exactly once");
    pid_t_ fwd = (pid_t_)GetProcAddress(h1, "W32LdrFwd");
    check(fwd && fwd() == GetCurrentProcessId(), "forwarded export kernel32.GetCurrentProcessId");
    check(GetProcAddress(h2, "NoSuchExport") == 0 && GetLastError() == 127, "GetProcAddress(missing) fails with 127");
    check(LoadLibraryA("nosuchdll.dll") == 0 && GetLastError() == 126, "LoadLibrary(missing) fails with 126");
    path[0] = 0;
    check(GetModuleFileNameA(h2, path, sizeof path) > 0 && contains(path, "w32ldrdll2.dll"), "GetModuleFileName of a loaded DLL");
    check(LoadLibraryA("w32ldrdll2.dll") == h2, "second LoadLibrary returns the same handle");

    check(FreeLibrary(h2) != 0, "FreeLibrary #1 (reference count 2 -> 1)");
    check(GetModuleHandleA("w32ldrdll2") == h2, "still loaded after the first FreeLibrary");
    put("  (expect dll2 DETACH, then dll1 DETACH)\n");
    check(FreeLibrary(h2) != 0, "FreeLibrary #2 unloads dll2 and its dependency");
    check(GetModuleHandleA("w32ldrdll2") == 0 && GetModuleHandleA("w32ldrdll") == 0, "both modules are gone");

    check(LoadLibraryA("w32ldrdll3.dll") == 0 && GetLastError() == 1114, "failing DllMain -> LoadLibrary fails with 1114");
    check(GetModuleHandleA("w32ldrdll3") == 0, "failed DLL is unmapped again");

    h2 = LoadLibraryA("w32ldrdll2.dll");
    add3 = h2 ? (add3_t)GetProcAddress(h2, "W32LdrAdd3") : 0;
    check(add3 && add3(10, 20, 30) == 60, "reload after unload works");

    put(failures ? "W32LDR SELFTEST FAIL\n" : "W32LDR SELFTEST PASS\n");
    ExitProcess(failures ? 1 : 0);
}
