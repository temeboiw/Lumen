/* Self-test for milestone 3: advapi32 (registry, token, status mapping), ole32, oleaut32 (imported BY ORDINAL, like setup.exe does)
 * and user32. A Windows-style program. */
#include <stdint.h>
typedef void *HANDLE; typedef uint16_t WCHAR; typedef uint32_t DWORD; typedef int32_t LONG; typedef uint8_t BYTE;
#define IMP __declspec(dllimport)
IMP HANDLE GetStdHandle(DWORD); IMP int WriteFile(HANDLE, const void *, DWORD, DWORD *, void *); IMP __attribute__((noreturn)) void ExitProcess(DWORD); IMP DWORD GetLastError(void); IMP int CloseHandle(HANDLE);
IMP LONG RegCreateKeyExW(void *, const WCHAR *, DWORD, WCHAR *, DWORD, DWORD, void *, void **, DWORD *); IMP LONG RegOpenKeyExW(void *, const WCHAR *, DWORD, DWORD, void **);
IMP LONG RegCloseKey(void *); IMP LONG RegSetValueExW(void *, const WCHAR *, DWORD, DWORD, const BYTE *, DWORD); IMP LONG RegQueryValueExW(void *, const WCHAR *, DWORD *, DWORD *, BYTE *, DWORD *);
IMP LONG RegDeleteValueW(void *, const WCHAR *); IMP LONG RegDeleteKeyW(void *, const WCHAR *); IMP LONG RegEnumKeyExW(void *, DWORD, WCHAR *, DWORD *, DWORD *, WCHAR *, DWORD *, void *);
IMP LONG RegEnumValueW(void *, DWORD, WCHAR *, DWORD *, DWORD *, DWORD *, BYTE *, DWORD *); IMP LONG RegQueryInfoKeyW(void *, WCHAR *, DWORD *, DWORD *, DWORD *, DWORD *, DWORD *, DWORD *, DWORD *, DWORD *, DWORD *, void *);
IMP LONG RegOpenCurrentUser(DWORD, void **); IMP int OpenProcessToken(HANDLE, DWORD, HANDLE *); IMP int GetTokenInformation(HANDLE, DWORD, void *, DWORD, DWORD *); IMP DWORD LsaNtStatusToWinError(LONG);
IMP LONG CoInitializeEx(void *, DWORD); IMP void CoUninitialize(void); IMP LONG CoInitializeSecurity(void *, LONG, void *, void *, DWORD, DWORD, void *, DWORD, void *);
IMP WCHAR *SysAllocString(const WCHAR *); IMP WCHAR *SysAllocStringLen(const WCHAR *, unsigned); IMP void SysFreeString(WCHAR *); IMP unsigned SysStringLen(WCHAR *); IMP void VariantInit(void *); IMP LONG VariantClear(void *);
IMP void *SafeArrayCreate(uint16_t, DWORD, const void *); IMP LONG SafeArrayLock(void *); IMP LONG SafeArrayUnlock(void *); IMP LONG SafeArrayGetLBound(void *, DWORD, LONG *); IMP LONG SafeArrayGetUBound(void *, DWORD, LONG *); IMP LONG VariantChangeType(void *, const void *, uint16_t, uint16_t);
IMP int MessageBoxW(HANDLE, const WCHAR *, const WCHAR *, unsigned);
IMP HANDLE GetCurrentProcess(void);

__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");
static HANDLE out; static int checks, fails;
static void put(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(out, s, n, &w, 0); }
static void putu(uint64_t v) { char b[24]; int i = 24; b[--i] = 0; do { b[--i] = '0' + v % 10; v /= 10; } while (v); put(b + i); }
static void check(int ok, const char *what) { checks++; if (!ok) { fails++; put("  FAIL: "); put(what); put("\n"); } }
static int weq(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
#define HKCU ((void *)(intptr_t)(int32_t)0x80000001)
#define HKLM ((void *)(intptr_t)(int32_t)0x80000002)
static LONG setsz(void *k, const WCHAR *name, const WCHAR *v) { DWORD n = 0; while (v[n]) n++; return RegSetValueExW(k, name, 0, 1, (const BYTE *)v, (n + 1) * 2); }

void w32main(void) {
    out = GetStdHandle((DWORD)-11);
    put("w32adv: advapi32 / ole32 / oleaut32 / user32 self-test\n");
    void *root = 0, *sub = 0, *again = 0; DWORD disp = 0;
    check(RegCreateKeyExW(HKLM, u"SOFTWARE\\LumenTest\\Sub", 0, 0, 0, 0, 0, &sub, &disp) == 0 && disp == 1, "create a key path: REG_CREATED_NEW_KEY");
    check(RegCreateKeyExW(HKLM, u"software\\LUMENTEST\\sub", 0, 0, 0, 0, 0, &again, &disp) == 0 && disp == 2, "same path in other case: REG_OPENED_EXISTING_KEY");
    RegCloseKey(again);
    check(RegOpenKeyExW(HKLM, u"SOFTWARE\\LumenTest", 0, 0, &root) == 0 && root, "open the parent key");
    check(RegOpenKeyExW(HKLM, u"SOFTWARE\\Nope", 0, 0, &again) == 2, "open a missing key: ERROR_FILE_NOT_FOUND");
    check(RegOpenKeyExW(HKCU, u"SOFTWARE\\LumenTest", 0, 0, &again) == 2, "HKCU and HKLM are separate trees");

    check(setsz(sub, u"Name", u"Lumen") == 0, "set a REG_SZ value");
    DWORD dw = 0xCAFEF00D; check(RegSetValueExW(sub, u"Count", 0, 4, (const BYTE *)&dw, 4) == 0, "set a REG_DWORD value");
    BYTE bin[5] = {1, 2, 3, 4, 5}; check(RegSetValueExW(sub, u"Blob", 0, 3, bin, 5) == 0, "set a REG_BINARY value");
    check(setsz(sub, 0, u"default") == 0, "set the default (unnamed) value");
    DWORD type = 0, cb = 0; WCHAR sb[16];
    check(RegQueryValueExW(sub, u"name", 0, &type, 0, &cb) == 0 && type == 1 && cb == 12, "size query (name matched case-insensitively)");
    cb = 12; check(RegQueryValueExW(sub, u"Name", 0, &type, (BYTE *)sb, &cb) == 0 && weq(sb, u"Lumen"), "read the string back");
    cb = 4; check(RegQueryValueExW(sub, u"Name", 0, &type, (BYTE *)sb, &cb) == 234 && cb == 12, "buffer too small: ERROR_MORE_DATA and the needed size");
    DWORD got = 0; cb = 4; check(RegQueryValueExW(sub, u"Count", 0, &type, (BYTE *)&got, &cb) == 0 && type == 4 && got == 0xCAFEF00D, "read the DWORD back");
    cb = 16; check(RegQueryValueExW(sub, 0, 0, &type, (BYTE *)sb, &cb) == 0 && weq(sb, u"default"), "NULL name reads the default value");
    check(RegQueryValueExW(sub, u"Missing", 0, &type, 0, &cb) == 2, "missing value: ERROR_FILE_NOT_FOUND");
    setsz(sub, u"Name", u"Replaced and longer"); cb = 64; WCHAR big[32]; check(RegQueryValueExW(sub, u"Name", 0, &type, (BYTE *)big, &cb) == 0 && weq(big, u"Replaced and longer") && cb == 40, "setting an existing value replaces it");

    void *k2 = 0, *k3 = 0, *k4 = 0;
    RegCreateKeyExW(root, u"b", 0, 0, 0, 0, 0, &k2, 0); RegCreateKeyExW(root, u"A", 0, 0, 0, 0, 0, &k3, 0); RegCreateKeyExW(root, u"c", 0, 0, 0, 0, 0, &k4, 0);
    WCHAR nm[16]; DWORD nl = 16; int order = 1; static const WCHAR *want[4] = {u"A", u"b", u"c", u"Sub"};
    for (DWORD i = 0; i < 4; i++) { nl = 16; if (RegEnumKeyExW(root, i, nm, &nl, 0, 0, 0, 0) != 0 || !weq(nm, want[i])) order = 0; }
    check(order, "RegEnumKeyExW lists subkeys sorted case-insensitively: A b c Sub");
    nl = 16; check(RegEnumKeyExW(root, 4, nm, &nl, 0, 0, 0, 0) == 259, "enumeration ends with ERROR_NO_MORE_ITEMS");
    nl = 1; check(RegEnumKeyExW(root, 3, nm, &nl, 0, 0, 0, 0) == 234 && nl == 3, "name buffer too small: ERROR_MORE_DATA");
    int vorder = 1; static const WCHAR *vn[4] = {u"Name", u"Count", u"Blob", u""};
    for (DWORD i = 0; i < 4; i++) { nl = 16; DWORD t = 0, c2 = 0; if (RegEnumValueW(sub, i, nm, &nl, 0, &t, 0, &c2) != 0 || !weq(nm, vn[i])) vorder = 0; }
    check(vorder, "RegEnumValueW lists values in creation order");
    nl = 16; check(RegEnumValueW(sub, 4, nm, &nl, 0, 0, 0, 0) == 259, "value enumeration ends with ERROR_NO_MORE_ITEMS");
    DWORD nsub = 9, maxsub = 9, nval = 9, maxvn = 9, maxvd = 9;
    check(RegQueryInfoKeyW(sub, 0, 0, 0, &nsub, &maxsub, 0, &nval, &maxvn, &maxvd, 0, 0) == 0 && nsub == 0 && nval == 4 && maxvn == 5 && maxvd == 40, "RegQueryInfoKeyW: value count and maximum lengths");
    check(RegQueryInfoKeyW(root, 0, 0, 0, &nsub, &maxsub, 0, &nval, 0, 0, 0, 0) == 0 && nsub == 4 && maxsub == 3, "RegQueryInfoKeyW: subkey count and longest name");

    check(RegDeleteValueW(sub, u"Blob") == 0 && RegDeleteValueW(sub, u"Blob") == 2, "RegDeleteValueW, then it is gone");
    check(RegDeleteKeyW(HKLM, u"SOFTWARE\\LumenTest") == 5, "a key with subkeys cannot be deleted");
    check(RegDeleteKeyW(root, u"Sub") == 0 && RegOpenKeyExW(root, u"Sub", 0, 0, &again) == 2, "delete a leaf key");
    cb = 4; check(RegQueryValueExW(sub, u"Count", 0, &type, (BYTE *)&got, &cb) == 1018, "a handle to a deleted key: ERROR_KEY_DELETED");
    check(RegCloseKey(sub) == 0 && RegCloseKey(sub) == 6 && RegCloseKey(HKLM) == 0, "RegCloseKey: a handle closes once; predefined keys always succeed");
    void *cu = 0; check(RegOpenCurrentUser(0, &cu) == 0 && cu && RegOpenKeyExW(cu, u"SOFTWARE", 0, 0, &again) == 2, "RegOpenCurrentUser gives the HKCU tree"); RegCloseKey(cu);

    HANDLE tok = 0; DWORD elev = 0, rl = 0;
    check(OpenProcessToken(GetCurrentProcess(), 8, &tok) && tok, "OpenProcessToken");
    check(GetTokenInformation(tok, 20, &elev, 4, &rl) && elev == 1 && rl == 4, "TokenElevation says elevated");
    check(!GetTokenInformation(tok, 20, &elev, 2, &rl) && rl == 4, "too-small buffer reports the needed size");
    check(!GetTokenInformation(tok, 1, &elev, 4, &rl), "an unsupported information class fails");
    check(CloseHandle(tok), "CloseHandle accepts the OpenProcessToken pseudo-handle");
    check(LsaNtStatusToWinError(0) == 0 && LsaNtStatusToWinError((LONG)0xC0000022u) == 5 && LsaNtStatusToWinError((LONG)0xC0001234u) == 317, "LsaNtStatusToWinError: known and unmapped statuses");

    check(CoInitializeEx(0, 2) == 0 && CoInitializeEx(0, 2) == 1, "CoInitializeEx: S_OK first, S_FALSE when repeated");
    CoUninitialize(); CoUninitialize(); check(CoInitializeEx(0, 0) == 0, "after balanced CoUninitialize it is S_OK again"); CoUninitialize();
    check(CoInitializeSecurity(0, -1, 0, 0, 0, 3, 0, 0, 0) == 0, "CoInitializeSecurity succeeds");

    WCHAR *bs = SysAllocString(u"hello"); check(bs && SysStringLen(bs) == 5 && weq(bs, u"hello") && bs[5] == 0, "SysAllocString (ordinal 2): length-prefixed, terminated copy");
    WCHAR *z = SysAllocStringLen(0, 4); check(z && SysStringLen(z) == 4 && z[0] == 0 && z[3] == 0 && z[4] == 0, "SysAllocStringLen (ordinal 4) with NULL: zero-filled");
    WCHAR *part = SysAllocStringLen(u"abcdef", 3); check(part && SysStringLen(part) == 3 && part[2] == 'c' && part[3] == 0, "SysAllocStringLen copies exactly len characters");
    check(SysAllocString(0) == 0 && SysStringLen(0) == 0, "NULL in, NULL/0 out");
    uint64_t var[3]; VariantInit(var); check(var[0] == 0 && var[1] == 0 && var[2] == 0, "VariantInit zeroes the 24 bytes");
    var[0] = 8; var[1] = (uint64_t)(uintptr_t)bs; check(VariantClear(var) == 0 && var[0] == 0 && var[1] == 0, "VariantClear on a VT_BSTR empties it");
    var[0] = 0x7777; check(VariantClear(var) == (LONG)0x80020008, "VariantClear rejects a bad variant type");
    var[0] = 0x4003; var[1] = 5; check(VariantClear(var) == 0 && var[0] == 0, "VariantClear accepts a valid by-reference variant (VT_BYREF|VT_I4)");
    var[0] = 0x8003; check(VariantClear(var) == (LONG)0x80020008, "VariantClear rejects the reserved flag bit");
    struct { DWORD c; LONG l; } bnd[2] = { { 5, 1 }, { 3, -2 } }; void *sa = SafeArrayCreate(3, 2, bnd); LONG lb = 99, ub = 99;
    check(sa && SafeArrayGetLBound(sa, 1, &lb) == 0 && lb == 1 && SafeArrayGetUBound(sa, 1, &ub) == 0 && ub == 5, "SafeArrayGetLBound/GetUBound (ordinals 20, 19): dimension 1");
    check(SafeArrayGetLBound(sa, 2, &lb) == 0 && lb == -2 && SafeArrayGetUBound(sa, 2, &ub) == 0 && ub == 0, "SafeArrayGetLBound/GetUBound: dimension 2");
    check(SafeArrayGetUBound(sa, 3, &ub) == (LONG)0x8002000B, "SafeArrayGetUBound: a dimension out of range is DISP_E_BADINDEX");
    check(SafeArrayLock(sa) == 0 && SafeArrayUnlock(sa) == 0 && SafeArrayUnlock(sa) == (LONG)0x8000FFFF, "SafeArrayLock (ordinal 21) pairs with SafeArrayUnlock");
    uint64_t vs[3], vd[3]; VariantInit(vs); VariantInit(vd); vs[0] = 8; vs[1] = (uint64_t)(uintptr_t)SysAllocString(u"123");
    check(VariantChangeType(vd, vs, 0, 3) == 0 && (uint16_t)vd[0] == 3 && (int32_t)vd[1] == 123, "VariantChangeType (ordinal 12): BSTR \"123\" -> VT_I4");
    check(VariantChangeType(vd, vs, 0, 17) == 0 && (uint16_t)vd[0] == 17 && (uint8_t)vd[1] == 123, "VariantChangeType: BSTR -> VT_UI1");
    vs[1] = (uint64_t)(uintptr_t)SysAllocString(u"abc"); check(VariantChangeType(vd, vs, 0, 3) == (LONG)0x80020005, "VariantChangeType: non-numeric text is a type mismatch");
    vs[0] = 3; vs[1] = 70000; check(VariantChangeType(vd, vs, 0, 2) == (LONG)0x8002000A, "VariantChangeType: VT_I4 70000 -> VT_I2 overflows");
    vs[0] = 3; vs[1] = (uint64_t)(uint32_t)-42; check(VariantChangeType(vd, vs, 0, 8) == 0 && (uint16_t)vd[0] == 8 && SysStringLen((WCHAR *)(uintptr_t)vd[1]) == 3 && ((WCHAR *)(uintptr_t)vd[1])[0] == '-', "VariantChangeType: VT_I4 -42 -> BSTR \"-42\"");
    SysFreeString(z); SysFreeString(part);

    check(MessageBoxW(0, u"text", u"caption", 0) == 1 && MessageBoxW(0, u"?", u"q", 4) == 6, "MessageBoxW prints and answers with the default button");
    put("checks: "); putu((uint64_t)checks); put(", failed: "); putu((uint64_t)fails); put("\n");
    put(fails ? "W32ADV SELFTEST FAIL\n" : "W32ADV SELFTEST PASS\n");
    ExitProcess(fails ? 1 : 0);
}
