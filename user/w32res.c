/* Self-test for milestone 2c: PE resources (read from this very image), events/mutexes, FormatMessage.
 * Windows-style program importing only from kernel32.dll. */
#include <stdint.h>
typedef void *HANDLE; typedef uint16_t WCHAR; typedef uint32_t DWORD;
#define IMP __declspec(dllimport)
IMP HANDLE GetStdHandle(DWORD); IMP int WriteFile(HANDLE, const void *, DWORD, DWORD *, void *); IMP __attribute__((noreturn)) void ExitProcess(DWORD); IMP DWORD GetLastError(void);
IMP HANDLE FindResourceW(HANDLE, const WCHAR *, const WCHAR *); IMP HANDLE FindResourceExW(HANDLE, const WCHAR *, const WCHAR *, uint16_t);
IMP HANDLE LoadResource(HANDLE, HANDLE); IMP void *LockResource(HANDLE); IMP DWORD SizeofResource(HANDLE, HANDLE); IMP HANDLE GetModuleHandleW(const WCHAR *);
IMP HANDLE CreateEventW(void *, int, int, const WCHAR *); IMP int SetEvent(HANDLE); IMP int ResetEvent(HANDLE); IMP DWORD WaitForSingleObject(HANDLE, DWORD); IMP int CloseHandle(HANDLE);
IMP HANDLE CreateMutexW(void *, int, const WCHAR *); IMP int ReleaseMutex(HANDLE);
IMP DWORD FormatMessageW(DWORD, const void *, DWORD, DWORD, WCHAR *, DWORD, void *); IMP DWORD FormatMessageA(DWORD, const void *, DWORD, DWORD, char *, DWORD, void *);

/* a hand-built resource tree: RCDATA(10) / 101 / {0x407 "Hallo", 0x409 "Hello"} and RCDATA(10) / "GREETING" / 0x409 "Named!" */
__asm__(
".section .rsrc$01,\"dr\"\n"
"rsrc_root:\n .long 0,0\n .short 0,0\n .short 0,1\n .long 10, 0x80000000 + (type_dir - rsrc_root)\n"
"type_dir:\n .long 0,0\n .short 0,0\n .short 1,1\n"
" .long 0x80000000 + (str_greet - rsrc_root), 0x80000000 + (greet_dir - rsrc_root)\n"
" .long 101, 0x80000000 + (name_dir - rsrc_root)\n"
"str_greet:\n .short 8\n .short 71,82,69,69,84,73,78,71\n .balign 4\n"
"greet_dir:\n .long 0,0\n .short 0,0\n .short 0,1\n .long 0x409, data_named - rsrc_root\n"
"name_dir:\n .long 0,0\n .short 0,0\n .short 0,2\n .long 0x407, data_de - rsrc_root\n .long 0x409, data_en - rsrc_root\n"
"data_de:\n .long bytes_de@IMGREL, 5, 0, 0\n"
"data_en:\n .long bytes_en@IMGREL, 5, 0, 0\n"
"data_named:\n .long bytes_named@IMGREL, 6, 0, 0\n"
".section .rsrc$02,\"dr\"\n"
"bytes_de:\n .ascii \"Hallo\"\n .balign 4\n"
"bytes_en:\n .ascii \"Hello\"\n .balign 4\n"
"bytes_named:\n .ascii \"Named!\"\n .balign 4\n"
);

__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");
static HANDLE out; static int checks, fails;
static void put(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(out, s, n, &w, 0); }
static void putu(uint64_t v) { char b[24]; int i = 24; b[--i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); put(b + i); }
static void check(int ok, const char *what) { checks++; if (!ok) { fails++; put("  FAIL: "); put(what); put(" (last error "); putu(GetLastError()); put(")\n"); } }
static int weq(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int beq(const void *a, const char *b, int n) { const uint8_t *p = a; for (int i = 0; i < n; i++) if (p[i] != (uint8_t)b[i]) return 0; return 1; }
#define ID(n) ((const WCHAR *)(uintptr_t)(n))
static DWORD fmt_va(const WCHAR *tpl, WCHAR *buf, DWORD n, ...) { __builtin_va_list ap; __builtin_va_start(ap, n); DWORD r = FormatMessageW(0x400, tpl, 0, 0, buf, n, (void *)&ap); __builtin_va_end(ap); return r; }

void w32main(void) {
    out = GetStdHandle((DWORD)-11);
    put("w32res: kernel32 milestone 2c self-test\n");
    HANDLE r = FindResourceW(0, ID(101), ID(10));
    check(r && SizeofResource(0, r) == 5 && beq(LockResource(LoadResource(0, r)), "Hello", 5), "neutral lookup of RCDATA/101 picks the en-US data");
    r = FindResourceExW(0, ID(10), ID(101), 0x407); check(r && beq(LockResource(LoadResource(0, r)), "Hallo", 5), "exact language 0x407 returns the German data");
    check(!FindResourceExW(0, ID(10), ID(101), 0x411) && GetLastError() == 1815, "a language that is not present: ERROR_RESOURCE_LANG_NOT_FOUND");
    check(!FindResourceW(0, ID(999), ID(10)) && GetLastError() == 1814, "unknown name: ERROR_RESOURCE_NAME_NOT_FOUND");
    check(!FindResourceW(0, ID(101), ID(99)) && GetLastError() == 1813, "unknown type: ERROR_RESOURCE_TYPE_NOT_FOUND");
    r = FindResourceW(0, u"greeting", ID(10)); check(r && SizeofResource(0, r) == 6 && beq(LockResource(LoadResource(0, r)), "Named!", 6), "string names match case-insensitively");
    r = FindResourceW(0, u"#101", ID(10)); check(r && beq(LockResource(LoadResource(0, r)), "Hello", 5), "\"#101\" means the integer id 101");
    check(!FindResourceW(GetModuleHandleW(u"kernel32.dll"), ID(101), ID(10)) && GetLastError() == 1812, "kernel32.dll has no resource section: ERROR_RESOURCE_DATA_NOT_FOUND");
    check(!FindResourceW((HANDLE)0x12345, ID(101), ID(10)) && GetLastError() == 126, "an arbitrary module handle is refused");
    check(!LoadResource(0, (HANDLE)0x1000) && GetLastError() == 87 && !SizeofResource(0, (HANDLE)0x1000), "a forged resource handle is refused");
    uint8_t *p = LockResource(LoadResource(0, FindResourceW(0, ID(101), ID(10)))); check((uintptr_t)p >= 0x140000000ULL && (uintptr_t)p < 0x140100000ULL, "resource data lives inside the program image");

    HANDLE e = CreateEventW(0, 0, 0, 0);                                                  /* auto-reset, unsignaled */
    check(e && WaitForSingleObject(e, 0) == 0x102, "unsignaled event: wait with timeout 0 gives WAIT_TIMEOUT");
    SetEvent(e); check(WaitForSingleObject(e, 0) == 0 && WaitForSingleObject(e, 0) == 0x102, "auto-reset event is consumed by one wait");
    check(WaitForSingleObject(e, 0xFFFFFFFFu) == 0xFFFFFFFFu, "an infinite wait that nothing could satisfy fails instead of hanging");
    CloseHandle(e);
    e = CreateEventW(0, 1, 1, 0); check(WaitForSingleObject(e, 0) == 0 && WaitForSingleObject(e, 0) == 0, "manual-reset event stays signaled");
    ResetEvent(e); check(WaitForSingleObject(e, 0) == 0x102 && CloseHandle(e) && !CloseHandle(e), "ResetEvent clears it; CloseHandle frees the handle once");
    HANDLE m = CreateMutexW(0, 0, 0); check(m && WaitForSingleObject(m, 0) == 0 && ReleaseMutex(m) && !ReleaseMutex(m) && GetLastError() == 288, "mutex acquire/release, extra release: ERROR_NOT_OWNER");
    check(WaitForSingleObject((HANDLE)0x77, 0) == 0xFFFFFFFFu && GetLastError() == 6, "waiting on a bogus handle fails");

    WCHAR buf[128]; DWORD n;
    n = FormatMessageW(0x1000 | 0x200, 0, 2, 0, buf, 128, 0); check(n > 2 && buf[n - 2] == '\r' && buf[n - 1] == '\n', "system message for error 2 ends with CRLF");
    check(FormatMessageW(0x1000, 0, 0xDEADBEEF, 0, buf, 128, 0) == 0 && GetLastError() == 317, "unknown system message id: ERROR_MR_MID_NOT_FOUND");
    uintptr_t args[2] = {(uintptr_t)u"list", 42};
    n = FormatMessageW(0x400 | 0x2000, u"%1 has %2!d! items%%%n", 0, 0, buf, 128, args); check(n == 20 && weq(buf, u"list has 42 items%\r\n"), "inserts from an argument array, %% and %n");
    n = fmt_va(u"%2!d! %1 %3!x! [%4!05u!] [%5!-4d!]", buf, 128, (uintptr_t)u"abc", (int)42, (int)255, (int)77, (int)-3); check(weq(buf, u"42 abc ff [00077] [-3  ]") && n == 24, "inserts from a va_list: reordering, hex, zero-pad, left-align, negative");
    check(FormatMessageW(0x400 | 0x200, u"keep %1 as is", 0, 0, buf, 128, 0) == 13 && weq(buf, u"keep %1 as is"), "IGNORE_INSERTS leaves %1 untouched");
    check(FormatMessageW(0x400, u"too long for four", 0, 0, buf, 5, 0) == 0 && GetLastError() == 122, "a too-small buffer: ERROR_INSUFFICIENT_BUFFER");
    WCHAR *al = 0; n = FormatMessageW(0x100 | 0x400 | 0x200, u"allocated", 0, 0, (WCHAR *)&al, 0, 0); check(n == 9 && al && weq(al, u"allocated"), "ALLOCATE_BUFFER returns a buffer");
    char nb[64]; uintptr_t a2[1] = {7};
    n = FormatMessageA(0x400 | 0x2000, "x=%1!u! \xC3\xA9", 0, 0, nb, 64, a2); check(n == 6 && nb[0] == 'x' && nb[2] == '7' && (uint8_t)nb[4] == 0xC3 && (uint8_t)nb[5] == 0xA9, "FormatMessageA: narrow template and UTF-8 output");
    uintptr_t a3[1] = {(uintptr_t)"narrow"}; n = FormatMessageA(0x400 | 0x2000, "<%1>", 0, 0, nb, 64, a3); check(n == 8 && nb[1] == 'n' && nb[6] == 'w', "FormatMessageA: narrow string insert");

    put("checks: "); putu((uint64_t)checks); put(", failed: "); putu((uint64_t)fails); put("\n");
    put(fails ? "W32RES SELFTEST FAIL\n" : "W32RES SELFTEST PASS\n");
    ExitProcess(fails ? 1 : 0);
}
