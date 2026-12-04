/* Self-test for the milestone 2b file API: a Windows-style program importing only from kernel32.dll. */
#include <stdint.h>
typedef void *HANDLE; typedef uint16_t WCHAR; typedef uint32_t DWORD;
#define IMP __declspec(dllimport)
IMP HANDLE GetStdHandle(DWORD); IMP int WriteFile(HANDLE, const void *, DWORD, DWORD *, void *); IMP __attribute__((noreturn)) void ExitProcess(DWORD); IMP DWORD GetLastError(void);
IMP HANDLE CreateFileW(const WCHAR *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE); IMP int ReadFile(HANDLE, void *, DWORD, DWORD *, void *); IMP int CloseHandle(HANDLE);
IMP int SetFilePointerEx(HANDLE, int64_t, int64_t *, DWORD); IMP int GetFileSizeEx(HANDLE, int64_t *); IMP DWORD GetFileType(HANDLE); IMP int FlushFileBuffers(HANDLE);
IMP DWORD GetFileAttributesW(const WCHAR *); IMP int CreateDirectoryW(const WCHAR *, void *); IMP int RemoveDirectoryW(const WCHAR *); IMP int DeleteFileW(const WCHAR *); IMP int MoveFileExW(const WCHAR *, const WCHAR *, DWORD);
IMP DWORD GetCurrentDirectoryW(DWORD, WCHAR *); IMP int SetCurrentDirectoryW(const WCHAR *); IMP DWORD GetFullPathNameW(const WCHAR *, DWORD, WCHAR *, WCHAR **);
IMP DWORD GetSystemDirectoryW(WCHAR *, DWORD); IMP DWORD GetTempPathW(DWORD, WCHAR *);
IMP HANDLE FindFirstFileExW(const WCHAR *, DWORD, void *, DWORD, void *, DWORD); IMP int FindNextFileW(HANDLE, void *); IMP int FindClose(HANDLE);

__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");
static HANDLE out; static int checks, fails;
static void put(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(out, s, n, &w, 0); }
static void putu(uint64_t v) { char b[24]; int i = 24; b[--i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); put(b + i); }
static void check(int ok, const char *what) { checks++; if (!ok) { fails++; put("  FAIL: "); put(what); put(" (last error "); putu(GetLastError()); put(")\n"); } }
static int weq(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
#define BAD ((HANDLE)(intptr_t)-1)
#define GR 0x80000000u
#define GW 0x40000000u
typedef struct { DWORD attr, ct[2], at[2], wt[2], hi, lo, r0, r1; WCHAR name[260]; WCHAR alt[14]; } FD;

static int count_find(const WCHAR *pat, int *dots, int *files) {
    FD d; *dots = 0; *files = 0; int n = 0;
    HANDLE h = FindFirstFileExW(pat, 0, &d, 0, 0, 0);
    if (h == BAD) return -1;
    do { n++; if (d.name[0] == '.' && (d.name[1] == 0 || (d.name[1] == '.' && d.name[2] == 0))) (*dots)++; else if (!(d.attr & 0x10)) (*files)++; } while (FindNextFileW(h, &d));
    int endok = GetLastError() == 18;
    FindClose(h);
    return endok ? n : -2;
}

void w32main(void) {
    out = GetStdHandle((DWORD)-11);
    put("w32fs: kernel32 milestone 2b file API self-test\n");
    static const WCHAR dir[] = u"C:\\Temp\\w32fs", f1[] = u"C:\\Temp\\w32fs\\data.bin", f2[] = u"C:\\Temp\\w32fs\\moved.txt", dirdots[] = u"C:\\Temp\\a\\..\\w32fs\\.\\data.bin";
    DeleteFileW(f1); DeleteFileW(f2); RemoveDirectoryW(dir);                                  /* clean up an earlier run */
    check(CreateDirectoryW(dir, 0) && (GetFileAttributesW(dir) & 0x10), "CreateDirectoryW, then the attribute says directory");
    check(!CreateDirectoryW(dir, 0) && GetLastError() == 183, "creating it again fails with ERROR_ALREADY_EXISTS");
    check(!CreateDirectoryW(u"C:\\Temp\\nope\\inner", 0) && GetLastError() == 3, "missing parent gives ERROR_PATH_NOT_FOUND");

    HANDLE h = CreateFileW(f1, GR | GW, 0, 0, 1, 0x80, 0);                                    /* CREATE_NEW */
    check(h != BAD && GetFileType(h) == 1, "CREATE_NEW makes a disk file");
    static uint8_t pat[10000], back[10000]; for (int i = 0; i < 10000; i++) pat[i] = (uint8_t)(i * 7 + 3);
    DWORD n = 0; check(WriteFile(h, pat, 10000, &n, 0) && n == 10000, "write 10000 bytes");
    int64_t pos = -1; check(SetFilePointerEx(h, 0, &pos, 1) && pos == 10000, "position after the write is 10000");
    check(SetFilePointerEx(h, 0, &pos, 0) && pos == 0, "seek to the start");
    check(ReadFile(h, back, 10000, &n, 0) && n == 10000, "read it back");
    int same = 1; for (int i = 0; i < 10000; i++) if (back[i] != pat[i]) same = 0; check(same, "contents identical");
    check(ReadFile(h, back, 10, &n, 0) && n == 0, "read at the end returns 0 bytes");
    check(SetFilePointerEx(h, -100, &pos, 2) && pos == 9900, "seek 100 bytes before the end");
    ReadFile(h, back, 100, &n, 0); same = n == 100; for (int i = 0; same && i < 100; i++) if (back[i] != pat[9900 + i]) same = 0; check(same, "tail bytes match");
    check(!SetFilePointerEx(h, -1, &pos, 0) && GetLastError() == 131, "negative position fails with ERROR_NEGATIVE_SEEK");
    int64_t sz = 0; check(GetFileSizeEx(h, &sz) && sz == 10000, "GetFileSizeEx");
    check(FlushFileBuffers(h) && CloseHandle(h) && !CloseHandle(h), "flush, close, and a second close is refused");

    check(CreateFileW(f1, GR, 0, 0, 1, 0x80, 0) == BAD && GetLastError() == 80, "CREATE_NEW on an existing file fails with ERROR_FILE_EXISTS");
    check(CreateFileW(u"C:\\Temp\\w32fs\\absent.bin", GR, 0, 0, 3, 0x80, 0) == BAD && GetLastError() == 2, "OPEN_EXISTING of a missing file: ERROR_FILE_NOT_FOUND");
    check(CreateFileW(u"C:\\Temp\\nodir\\absent.bin", GR, 0, 0, 3, 0x80, 0) == BAD && GetLastError() == 3, "missing directory: ERROR_PATH_NOT_FOUND");
    h = CreateFileW(f1, GR, 0, 0, 3, 0x80, 0);
    check(h != BAD && !WriteFile(h, pat, 1, &n, 0), "a read-only handle refuses writes"); CloseHandle(h);
    h = CreateFileW(dirdots, GR, 0, 0, 3, 0x80, 0); check(h != BAD, "path with .\\ and ..\\ resolves to the same file"); if (h != BAD) CloseHandle(h);
    h = CreateFileW(f1, GW, 0, 0, 5, 0x80, 0); GetFileSizeEx(h, &sz); check(h != BAD && sz == 0, "TRUNCATE_EXISTING empties the file"); CloseHandle(h);
    h = CreateFileW(u"c:/TEMP/W32FS/Data.BIN", GR, 0, 0, 3, 0x80, 0); check(h != BAD, "drive letter case, forward slashes and name case are all accepted"); if (h != BAD) CloseHandle(h);
    h = CreateFileW(dir, GR, 0, 0, 3, 0x80, 0); check(h == BAD && GetLastError() == 5, "opening a directory without BACKUP_SEMANTICS is denied");
    h = CreateFileW(dir, GR, 0, 0, 3, 0x02000000, 0); check(h != BAD && GetFileType(h) == 1 && !ReadFile(h, back, 1, &n, 0), "a directory handle exists but cannot be read"); if (h != BAD) CloseHandle(h);

    h = CreateFileW(u"C:\\Temp\\w32fs\\log.txt", GW, 0, 0, 4, 0x80, 0); WriteFile(h, "ab", 2, &n, 0); CloseHandle(h);           /* OPEN_ALWAYS creates */
    h = CreateFileW(u"C:\\Temp\\w32fs\\log.txt", 4u, 0, 0, 4, 0x80, 0); WriteFile(h, "cd", 2, &n, 0); CloseHandle(h);            /* FILE_APPEND_DATA appends */
    h = CreateFileW(u"C:\\Temp\\w32fs\\log.txt", GR, 0, 0, 3, 0x80, 0); ReadFile(h, back, 10, &n, 0); CloseHandle(h);
    check(n == 4 && back[0] == 'a' && back[1] == 'b' && back[2] == 'c' && back[3] == 'd', "append-only access appends after the existing data");

    int dots, files;
    check(count_find(u"C:\\Temp\\w32fs\\*", &dots, &files) == 4 && dots == 2 && files == 2, "FindFirstFileExW * lists '.', '..' and both files");
    check(count_find(u"C:\\Temp\\w32fs\\*.*", &dots, &files) == 4, "*.* matches everything");
    check(count_find(u"C:\\Temp\\w32fs\\*.txt", &dots, &files) == 1 && files == 1, "*.txt matches one file");
    check(count_find(u"C:\\Temp\\w32fs\\DATA.b?n", &dots, &files) == 1 && files == 1, "case-insensitive pattern with ?");
    check(count_find(u"C:\\Temp\\w32fs\\none*", &dots, &files) == -1 && GetLastError() == 2, "no match gives ERROR_FILE_NOT_FOUND");
    check(count_find(u"C:\\Temp\\ghostdir\\*", &dots, &files) == -1 && GetLastError() == 3, "missing directory gives ERROR_PATH_NOT_FOUND");
    check(count_find(u"C:\\*", &dots, &files) >= 3 && dots == 0, "the root lists its entries without '.' and '..'");
    FD one; HANDLE fh = FindFirstFileExW(u"C:\\Temp\\w32fs\\data.bin", 0, &one, 0, 0, 0); check(fh != BAD && one.lo == 0 && one.attr == 0x80, "a name without wildcards returns that single entry"); if (fh != BAD) FindClose(fh);
    check(!FindClose((HANDLE)0x1000) , "FindClose rejects a handle that is not a find handle");

    check(SetCurrentDirectoryW(dir), "SetCurrentDirectoryW"); WCHAR cwd[64]; DWORD cn = GetCurrentDirectoryW(64, cwd); check(cn == 13 && weq(cwd, dir), "GetCurrentDirectoryW returns C:\\Temp\\w32fs");
    WCHAR full[64]; WCHAR *fp = 0; DWORD fn = GetFullPathNameW(u"..\\w32fs\\x.dat", 64, full, &fp); check(fn == 19 && weq(full, u"C:\\Temp\\w32fs\\x.dat") && fp && weq(fp, u"x.dat"), "GetFullPathNameW resolves a relative path and the file part");
    h = CreateFileW(u"data.bin", GR, 0, 0, 3, 0x80, 0); check(h != BAD, "a relative name opens relative to the current directory"); if (h != BAD) CloseHandle(h);
    check(!SetCurrentDirectoryW(u"C:\\Temp\\w32fs\\data.bin") && GetLastError() == 3, "a file is not a valid current directory");
    SetCurrentDirectoryW(u"C:\\");
    WCHAR sd[64]; check(GetSystemDirectoryW(sd, 64) == 19 && GetTempPathW(64, sd) == 8 && GetSystemDirectoryW(sd, 5) == 20, "system/temp directory strings and the too-small-buffer convention");

    check(MoveFileExW(u"C:\\Temp\\w32fs\\log.txt", f2, 0) && GetFileAttributesW(f2) == 0x80 && GetFileAttributesW(u"C:\\Temp\\w32fs\\log.txt") == 0xFFFFFFFFu, "MoveFileExW moves a file");
    h = CreateFileW(f2, GR, 0, 0, 3, 0x80, 0); ReadFile(h, back, 10, &n, 0); CloseHandle(h); check(n == 4 && back[0] == 'a' && back[3] == 'd', "moved file kept its contents");
    check(!MoveFileExW(f1, f2, 0) && GetLastError() == 183 && MoveFileExW(f1, f2, 1), "move onto an existing file needs REPLACE_EXISTING");
    check(!MoveFileExW(dir, u"C:\\Temp\\w32fs2", 0) && GetLastError() == 50, "moving a directory is refused as unsupported");
    check(!RemoveDirectoryW(dir) && GetLastError() == 145, "removing a non-empty directory fails");
    check(!DeleteFileW(dir) && GetLastError() == 5, "DeleteFileW refuses a directory");
    check(DeleteFileW(f2) && !DeleteFileW(f2) && GetLastError() == 2, "DeleteFileW, then it is gone");
    check(RemoveDirectoryW(dir) && GetFileAttributesW(dir) == 0xFFFFFFFFu, "RemoveDirectoryW on the now-empty directory");

    h = CreateFileW(u"C:\\Windows\\System32\\kernel32.dll", GR, 0, 0, 3, 0x80, 0); uint8_t mz[2] = {0, 0};
    check(h != BAD && ReadFile(h, mz, 2, &n, 0) && mz[0] == 'M' && mz[1] == 'Z' && GetFileSizeEx(h, &sz) && sz > 4000, "reads a real boot file: kernel32.dll starts with MZ"); if (h != BAD) CloseHandle(h);
    put("checks: "); putu((uint64_t)checks); put(", failed: "); putu((uint64_t)fails); put("\n");
    put(fails ? "W32FS SELFTEST FAIL\n" : "W32FS SELFTEST PASS\n");
    ExitProcess(fails ? 1 : 0);
}
