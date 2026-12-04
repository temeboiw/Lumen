/* Self-test for the milestone 2a kernel32 functions: a normal Windows-style program importing only from kernel32.dll. */
#include <stdint.h>
typedef void *HANDLE; typedef uint16_t WCHAR; typedef uint32_t DWORD;
#define IMP __declspec(dllimport)
IMP HANDLE GetStdHandle(DWORD); IMP int WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
IMP __attribute__((noreturn)) void ExitProcess(DWORD); IMP DWORD GetLastError(void);
IMP void InitializeCriticalSection(void *); IMP void EnterCriticalSection(void *); IMP void LeaveCriticalSection(void *); IMP void DeleteCriticalSection(void *);
IMP void InitializeSRWLock(void *); IMP void AcquireSRWLockExclusive(void *); IMP void ReleaseSRWLockExclusive(void *);
IMP DWORD TlsAlloc(void); IMP int TlsSetValue(DWORD, void *); IMP void *TlsGetValue(DWORD); IMP int TlsFree(DWORD);
IMP DWORD FlsAlloc(void *); IMP int FlsSetValue(DWORD, void *); IMP void *FlsGetValue(DWORD); IMP int FlsFree(DWORD);
IMP void InitializeSListHead(void *); IMP void *InterlockedPushEntrySList(void *, void *); IMP void *InterlockedPopEntrySList(void *); IMP uint16_t QueryDepthSList(void *);
IMP void *EncodePointer(void *); IMP void *DecodePointer(void *);
IMP void GetSystemInfo(void *); IMP int QueryPerformanceCounter(int64_t *); IMP int QueryPerformanceFrequency(int64_t *); IMP void GetSystemTimeAsFileTime(void *);
IMP int MultiByteToWideChar(DWORD, DWORD, const char *, int, WCHAR *, int); IMP int WideCharToMultiByte(DWORD, DWORD, const WCHAR *, int, char *, int, const char *, int *);
IMP int LCMapStringW(DWORD, DWORD, const WCHAR *, int, WCHAR *, int); IMP int GetStringTypeW(DWORD, const WCHAR *, int, uint16_t *);
IMP void *HeapAlloc(HANDLE, DWORD, uint64_t); IMP void *HeapReAlloc(HANDLE, DWORD, void *, uint64_t); IMP uint64_t HeapSize(HANDLE, DWORD, const void *); IMP HANDLE GetProcessHeap(void);
IMP HANDLE GetModuleHandleW(const WCHAR *); IMP void *GetProcAddress(HANDLE, const char *); IMP int VirtualProtect(void *, uint64_t, DWORD, DWORD *);
IMP int GetVersionExW(void *); IMP int WriteConsoleW(HANDLE, const WCHAR *, DWORD, DWORD *, void *); IMP const WCHAR *GetCommandLineW(void);
IMP const WCHAR *GetEnvironmentStringsW(void); IMP DWORD GetFileType(HANDLE);

__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");
static HANDLE out; static int checks, fails;
static void put(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(out, s, n, &w, 0); }
static void putu(uint64_t v) { char b[24]; int i = 24; b[--i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); put(b + i); }
static void check(int ok, const char *what) { checks++; if (!ok) { fails++; put("  FAIL: "); put(what); put("\n"); } }
static int weq(const WCHAR *a, const char *b) { while (*b) { if (*a++ != (WCHAR)(uint8_t)*b++) return 0; } return *a == 0; }

void w32main(void) {
    out = GetStdHandle((DWORD)-11);
    put("w32crt: kernel32 milestone 2a self-test\n");
    uint8_t cs[40]; InitializeCriticalSection(cs); EnterCriticalSection(cs); EnterCriticalSection(cs); LeaveCriticalSection(cs); LeaveCriticalSection(cs);
    check(*(int *)(cs + 12) == 0, "critical section recursion balances"); DeleteCriticalSection(cs);
    uint64_t srw = 5; InitializeSRWLock(&srw); AcquireSRWLockExclusive(&srw); ReleaseSRWLockExclusive(&srw); check(srw == 0, "SRW lock acquire/release");
    DWORD t = TlsAlloc(); check(t != 0xFFFFFFFFu && TlsSetValue(t, (void *)0x1234) && TlsGetValue(t) == (void *)0x1234, "TLS set/get"); check(TlsFree(t) && !TlsSetValue(t, 0), "TLS free invalidates the slot");
    DWORD f = FlsAlloc(0); check(f != 0xFFFFFFFFu && FlsSetValue(f, (void *)0x77) && FlsGetValue(f) == (void *)0x77, "FLS set/get"); FlsFree(f);
    struct { void *a; uint64_t b; } head __attribute__((aligned(16))); struct { void *next; } e1, e2;
    InitializeSListHead(&head); InterlockedPushEntrySList(&head, &e1); InterlockedPushEntrySList(&head, &e2);
    check(QueryDepthSList(&head) == 2 && InterlockedPopEntrySList(&head) == &e2 && InterlockedPopEntrySList(&head) == &e1 && !InterlockedPopEntrySList(&head), "SList is LIFO with depth");
    void *p = (void *)0xDEADBEEF1234ULL; check(DecodePointer(EncodePointer(p)) == p && EncodePointer(p) != p, "pointer encode/decode");
    uint8_t si[48]; GetSystemInfo(si); check(*(uint16_t *)si == 9 && *(DWORD *)(si + 4) == 4096 && *(DWORD *)(si + 32) == 1, "GetSystemInfo: x64, 4 KiB pages, 1 CPU");
    int64_t q1 = 0, q2 = 0, fq = 0; QueryPerformanceCounter(&q1); QueryPerformanceCounter(&q2); QueryPerformanceFrequency(&fq); check(q2 >= q1 && fq == 1000000, "performance counter monotonic, 1 MHz");
    uint32_t ft[2]; GetSystemTimeAsFileTime(ft); uint64_t ftv = ((uint64_t)ft[1] << 32) | ft[0]; check(ftv > 134000000000000000ULL, "FILETIME is after 2025 (real RTC)");
    static const char u8[] = "h\xC3\xA9llo \xE2\x82\xAC \xF0\x9F\x98\x80";      /* h é l l o space euro space grinning-face */
    WCHAR wb[32]; int wn = MultiByteToWideChar(65001, 0, u8, -1, wb, 32);
    check(wn == 11 && wb[1] == 0x00E9 && wb[6] == 0x20AC && wb[8] == 0xD83D && wb[9] == 0xDE00 && wb[10] == 0, "UTF-8 to UTF-16 incl. a surrogate pair");
    char ab[32]; int an = WideCharToMultiByte(65001, 0, wb, -1, ab, 32, 0, 0); int same = an == (int)sizeof u8; for (int i = 0; same && i < an; i++) same = ab[i] == u8[i];
    check(same, "UTF-16 back to the identical UTF-8"); check(MultiByteToWideChar(65001, 0, u8, -1, 0, 0) == 11, "size query");
    check(MultiByteToWideChar(65001, 0, u8, -1, wb, 3) == 0 && GetLastError() == 122, "too-small buffer reports ERROR_INSUFFICIENT_BUFFER");
    WCHAR up[8]; static const WCHAR lo[] = {'a','b','C','1',0}; LCMapStringW(0, 0x200, lo, -1, up, 8); check(up[0] == 'A' && up[1] == 'B' && up[2] == 'C' && up[3] == '1', "LCMapStringW uppercase");
    uint16_t ty[3]; static const WCHAR tt[] = {'A','5',' '}; GetStringTypeW(1, tt, 3, ty); check((ty[0] & 1) && (ty[1] & 4) && (ty[2] & 8), "GetStringTypeW upper/digit/space");
    HANDLE h = GetProcessHeap(); uint8_t *a = HeapAlloc(h, 8, 100); int hz = a != 0; for (int i = 0; hz && i < 100; i++) hz = a[i] == 0; check(hz && HeapSize(h, 0, a) == 100, "HeapAlloc zeroed and sized");
    for (int i = 0; i < 100; i++) a[i] = (uint8_t)i; uint8_t *b = HeapReAlloc(h, 0, a, 5000); int keep = b && HeapSize(h, 0, b) == 5000; for (int i = 0; keep && i < 100; i++) keep = b[i] == (uint8_t)i; check(keep, "HeapReAlloc grows and keeps the data");
    HANDLE k = GetModuleHandleW(u"KERNEL32.DLL"); void *ep = GetProcAddress(k, "HeapAlloc"); check(k && ep == (void *)HeapAlloc, "GetProcAddress returns the same address the import table holds");
    check(GetModuleHandleW(0) == (HANDLE)0x140000000ULL && !GetModuleHandleW(u"nosuch.dll") && GetLastError() == 126, "module handles");
    DWORD old = 0; check(VirtualProtect(b, 4096, 0x04, &old) && !VirtualProtect(b, 4096, 0x40, &old), "VirtualProtect accepts RW and refuses execute");
    uint32_t vi[71]; vi[0] = 284; check(GetVersionExW(vi) && vi[1] == 10, "GetVersionExW reports 10.x"); vi[0] = 4; check(!GetVersionExW(vi), "GetVersionExW rejects a too-small structure");
    check(weq(GetCommandLineW(), "lumen-win32-program") && GetEnvironmentStringsW()[0] == 0 && GetFileType(GetStdHandle((DWORD)-11)) == 2, "command line, empty environment, console file type");
    static const WCHAR msg[] = {'W','r','i','t','e','C','o','n','s','o','l','e','W',' ', 0x00E9, ' ', 0x20AC, '\n'}; DWORD wr = 0; check(WriteConsoleW(GetStdHandle((DWORD)-11), msg, 18, &wr, 0) && wr == 18, "WriteConsoleW");
    put("checks: "); putu((uint64_t)checks); put(", failed: "); putu((uint64_t)fails); put("\n");
    put(fails ? "W32CRT SELFTEST FAIL\n" : "W32CRT SELFTEST PASS\n");
    ExitProcess(fails ? 1 : 0);
}
