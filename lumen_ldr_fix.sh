#!/bin/sh
# Lumen: run-time LoadLibrary (x64 + SysWOW64) -- aja projektin rootissa:  sh lumen_ldr_fix.sh
set -e
[ -f build.sh ] && [ -d kernel ] && [ -d win32 ] || { echo "Aja tama projektin rootissa (siella missa build.sh on)"; exit 1; }
T="${TMPDIR:-/tmp}"; P="$T/lumen_ldr.patch"; R="$T/k32_region.txt"; A="$T/k32_apply.py"
cat > "$P" <<'LUMEN_LDR_PATCH_EOF'
diff -ruN pa2/build.sh pb2/build.sh
--- pa2/build.sh	2026-12-10 11:30:58.381678529 +0000
+++ pb2/build.sh	2026-12-10 11:30:58.388733588 +0000
@@ -88,6 +88,54 @@
 $CLANG $UF -c user/w32adv.c -o $B/win32/w32adv.o
 $LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/w32adv.exe $B/win32/w32adv.o $B/win32/kernel32.lib $B/win32/advapi32.lib $B/win32/ole32.lib $B/win32/user32.lib $B/win32/oleaut32_ord.lib
 
+# 3e. run-time loader (LoadLibrary) self-test: w32ldr.exe + three test DLLs, for x64 and for I386 (SysWOW64)
+echo "== [3e] run-time loader tests"
+cat > $B/win32/w32ldrdll1.def <<'EOT'
+LIBRARY w32ldrdll.dll
+EXPORTS
+    W32LdrAdd
+    W32LdrAttaches
+    W32LdrFwd = kernel32.GetCurrentProcessId
+EOT
+cat > $B/win32/w32ldrdll2.def <<'EOT'
+LIBRARY w32ldrdll2.dll
+EXPORTS
+    W32LdrAdd3
+EOT
+cat > $B/win32/w32ldrdll3.def <<'EOT'
+LIBRARY w32ldrdll3.dll
+EXPORTS
+    DllMain
+EOT
+for v in 1:w32ldrdll 2:w32ldrdll2 3:w32ldrdll3; do
+  id=${v%%:*}; n=${v##*:}
+  $CLANG $UF -DDLL_ID=$id -c user/w32ldrdll.c -o $B/win32/$n.o
+  extra=""; [ "$id" = 2 ] && extra="$B/win32/w32ldrdll.lib"
+  $LLD_LINK /dll /entry:DllMain /nodefaultlib /subsystem:console /fixed:no /dynamicbase /base:0x180600000 /def:$B/win32/w32ldrdll$id.def /out:$B/win32/$n.dll /implib:$B/win32/$n.lib $B/win32/$n.o $B/win32/kernel32.lib $extra
+done
+$CLANG $UF -c user/w32ldr.c -o $B/win32/w32ldr.o
+$LLD_LINK /subsystem:console /entry:w32start /nodefaultlib /base:0x140000000 /fixed /out:$B/user/w32ldr.exe $B/win32/w32ldr.o $B/win32/kernel32.lib
+# I386 flavour. Stdcall imports of the undecorated import libraries are bound with /alternatename, like w32eh above.
+ALT=""; for f in GetStdHandle:4 WriteFile:20 ExitProcess:4 LoadLibraryA:4 GetProcAddress:8 FreeLibrary:4 GetModuleHandleA:4 GetModuleFileNameA:12 GetLastError:0 GetCurrentProcessId:0 W32LdrAdd:8; do
+  ALT="$ALT /alternatename:__imp__${f%%:*}@${f##*:}=__imp__${f%%:*}"
+done
+$LLD_LINK /lib /machine:x86 /def:$B/win32/w32ldrdll1.def /out:$B/syswow/w32ldrdll.lib >/dev/null
+$LLD_LINK /lib /machine:x86 /def:win32/kernel32.def /out:$B/syswow/kernel32_all.lib >/dev/null
+for v in 1:w32ldrdll 2:w32ldrdll2 3:w32ldrdll3; do
+  id=${v%%:*}; n=${v##*:}
+  $CLANG $WF -DDLL_ID=$id -c user/w32ldrdll.c -o $B/syswow/$n.o
+  extra=""; [ "$id" = 2 ] && extra="$B/syswow/w32ldrdll.lib"
+  $LLD_LINK /machine:x86 /dll /entry:DllMain@12 /nodefaultlib /subsystem:console /base:0x10000000 /kill-at $ALT /def:$B/win32/w32ldrdll$id.def /out:$B/syswow/$n.dll $B/syswow/$n.o $B/syswow/kernel32_all.lib $extra
+done
+# lld prefixes the forwarder of an I386 export with "_" ("_kernel32.X"); Windows tools do not. Patch the test DLL in place.
+python3 - $B/syswow/w32ldrdll.dll <<'EOT'
+import sys
+p=sys.argv[1]; d=open(p,"rb").read(); o=b"_kernel32.GetCurrentProcessId\0"
+open(p,"wb").write(d.replace(o,o[1:]+b"\0"))
+EOT
+$CLANG $WF -c user/w32ldr.c -o $B/syswow/w32ldr.o
+$LLD_LINK /machine:x86 /subsystem:console /entry:w32start /nodefaultlib /base:0x14000000 /fixed $ALT /out:$B/user/w32ldr32.exe $B/syswow/w32ldr.o $B/syswow/kernel32_all.lib
+
 # 4. boot configuration files
 echo "== [4/5] boot configuration"
 mkdir -p $B/config
@@ -140,6 +188,14 @@
 \Windows\System32\w32bad.exe
 \Windows\System32\w32thread.exe
 \Windows\System32\w32eh.exe
+\Windows\System32\w32ldr.exe
+\Windows\System32\w32ldr32.exe
+\Windows\System32\w32ldrdll.dll
+\Windows\System32\w32ldrdll2.dll
+\Windows\System32\w32ldrdll3.dll
+\Windows\SysWOW64\w32ldrdll.dll
+\Windows\SysWOW64\w32ldrdll2.dll
+\Windows\SysWOW64\w32ldrdll3.dll
 \readme.txt
 EOT
 
diff -ruN pa2/build_kernel.sh pb2/build_kernel.sh
--- pa2/build_kernel.sh	2026-12-10 11:30:58.381688539 +0000
+++ pb2/build_kernel.sh	2026-12-10 11:30:58.388778199 +0000
@@ -25,7 +25,7 @@
 
 # ntoskrnl.exe (wow64.c provides the width-correct PE32 inspection boundary)
 OBJS=""
-for f in lib arch mem input proc syscall ramfs pool pci dxgkrnl wow64 kmain; do $CLANG $CF -c kernel/$f.c -o $B/k_$f.o; OBJS="$OBJS $B/k_$f.o"; done
+for f in lib arch mem input proc syscall ramfs pool pci dxgkrnl wow64 ldr kmain; do $CLANG $CF -c kernel/$f.c -o $B/k_$f.o; OBJS="$OBJS $B/k_$f.o"; done
 $CLANG $CF -c kernel/entry.S -o $B/k_entry.o
 $LLD_LINK /subsystem:native /entry:KiSystemStartup $LF /def:kernel/ntoskrnl.def /out:$B/ntoskrnl.exe /implib:$B/ntoskrnl_self.lib $B/k_entry.o $OBJS $B/hal.lib $B/bootvid.lib
 
diff -ruN pa2/include/abi.h pb2/include/abi.h
--- pa2/include/abi.h	2026-12-10 11:30:58.381291459 +0000
+++ pb2/include/abi.h	2026-12-10 11:30:58.385781755 +0000
@@ -14,9 +14,21 @@
     SYS_GETTIME,
     SYS_SBRK, SYS_MOUSE, SYS_OPEN, SYS_READ, SYS_FWRITE, SYS_CLOSE, SYS_UNLINK, SYS_MKDIR,
     SYS_READDIR, SYS_STAT, SYS_PCIINFO, SYS_GFXINFO, SYS_GFXPRESENT, SYS_GFXMODE, SYS_SEEK,
-    SYS_THREAD_CREATE, SYS_THREAD_EXIT, SYS_GETTID, SYS_THREAD_WAIT, SYS_THREAD_CLOSE, SYS_THREAD_QUERY, SYS_COUNT
+    SYS_THREAD_CREATE, SYS_THREAD_EXIT, SYS_GETTID, SYS_THREAD_WAIT, SYS_THREAD_CLOSE, SYS_THREAD_QUERY,
+    SYS_LDR_LOAD, SYS_LDR_INIT, SYS_LDR_PROC, SYS_LDR_UNLOAD, SYS_LDR_QUERY, SYS_COUNT
 };
 
+/* ---- run-time loader (LoadLibrary): same numbers for x64 SYSCALL and x86 int 0x80 ----
+ * SYS_LDR_LOAD   a=ASCII name/path, b=LDR_F_*            -> module base, or -(Win32 error)
+ * SYS_LDR_INIT   a=ldrent_t[] out, b=max                 -> number of modules whose DllMain must run now (dependencies first)
+ * SYS_LDR_PROC   a=module base, b=name pointer or ordinal (<0x10000) -> address, or -(Win32 error)
+ * SYS_LDR_UNLOAD a=base, b=0 plan (ldrent_t[] out in c, max in d) / 1 release -> count / 0
+ * SYS_LDR_QUERY  a=0 name in b (0 = EXE) / 1 address in b / 2 path of base b into buffer c (size d) */
+#define LDR_F_NOLOAD    1u   /* only find an already loaded module (adds a reference) */
+#define LDR_F_IMAGEONLY 2u   /* map only: no imports, no DllMain (LOAD_LIBRARY_AS_DATAFILE / DONT_RESOLVE_DLL_REFERENCES) */
+typedef struct { uint32_t base_lo, base_hi, entry_lo, entry_hi; } ldrent_t;
+_Static_assert(sizeof(ldrent_t) == 16, "ldrent_t ABI");
+
 #define KEY_UP    256
 #define KEY_DOWN  257
 #define KEY_LEFT  258
diff -ruN pa2/include/wow64.h pb2/include/wow64.h
--- pa2/include/wow64.h	2026-12-10 11:30:58.381378149 +0000
+++ pb2/include/wow64.h	2026-12-10 11:30:58.386326618 +0000
@@ -109,6 +109,8 @@
                      const char *image_path, const char *command_line,
                      uint64_t *peb_out, uint64_t *teb_out);
 struct proc;
+/* i-th x86 DLL mapped while the current process image was loaded; 0 when i is out of range. */
+int Wow64StaticModule(int index, const char **name, uint32_t *base, uint32_t *size, uint32_t *entry);
 void Wow64CaptureTls(struct proc *process);
 void Wow64SetTebClientId(uint64_t cr3, uint32_t teb, uint32_t pid, uint32_t tid);
 int Wow64CreateThreadTeb(uint64_t cr3, uint32_t teb, uint32_t tls_vector,
diff -ruN pa2/kernel/kernel.h pb2/kernel/kernel.h
--- pa2/kernel/kernel.h	2026-12-10 11:30:58.380493589 +0000
+++ pb2/kernel/kernel.h	2026-12-10 11:30:58.383506432 +0000
@@ -157,6 +157,14 @@
 int  proc_count(void);
 int  proc_alive(int pid);
 const BootInfo *boot_info(void);
+/* run-time loader (kernel/ldr.c) */
+void LdrInitProcess(proc_t *p, int wow, uint64_t exe_base, const char *exe_name);
+int64_t LdrSysLoad(const char *name, uint32_t flags);
+int64_t LdrSysInit(uint64_t out, uint32_t max);
+int64_t LdrSysProc(uint64_t base, const char *name, uint32_t ord);
+int64_t LdrSysUnload(uint64_t base, uint32_t mode, uint64_t out, uint32_t max);
+int64_t LdrSysQuery(uint32_t mode, const char *name, uint64_t v, uint64_t buf, uint64_t cap);
+int ProcStaticDll64(int index, const char **name, uint64_t *base);   /* proc.c: DLLs bound at process creation */
 
 /* ---- file system: writable RAM disk populated from the boot volume ---- */
 void vfs_init_boot(const BootInfo *bi);
diff -ruN pa2/kernel/ldr.c pb2/kernel/ldr.c
--- pa2/kernel/ldr.c	1970-01-01 00:00:00.000000000 +0000
+++ pb2/kernel/ldr.c	2026-12-10 11:30:58.383190309 +0000
@@ -0,0 +1,595 @@
+/* Lumen run-time image loader (LoadLibrary back end).
+ *
+ * One implementation for both process flavours:
+ *   - native x64 processes map PE32+ DLLs from \Windows\System32
+ *   - SysWOW64 (x86) processes map PE32 DLLs from \Windows\SysWOW64
+ *
+ * The kernel maps the image, applies base relocations, resolves imports
+ * (recursively, with forwarded exports) and keeps a per-process module table.
+ * DllMain is NOT called here: user mode asks for the pending initialisation
+ * list (SYS_LDR_INIT) and calls DllMain itself, exactly like ntdll's loader.
+ *
+ * Not implemented (documented limitation): static TLS of run-time loaded DLLs,
+ * DLL_THREAD_ATTACH/DETACH notifications, delay-load/bound import directories,
+ * activation contexts / SxS, loader lock.
+ */
+#include "kernel.h"
+#include "../include/wow64.h"
+#include "../include/pe.h"
+
+#define LDR_MAX        32
+#define LDR_DEPTH      12
+#define LDR_FILE_MAX   (6u << 20)
+#define LDR_PAGE       4096ULL
+
+#define E_NOMEM    8
+#define E_INVAL    87
+#define E_NOMOD    126
+#define E_NOPROC   127
+#define E_BADEXE   193
+
+enum { LS_FREE = 0, LS_LOADING, LS_PENDING, LS_READY };
+
+typedef struct {
+    char name[64];                 /* normalised stem: lower case, no ".dll" */
+    char path[96];                 /* Windows path shown by GetModuleFileName */
+    uint64_t base, entry;
+    uint32_t size, seq, exp_rva, exp_size;
+    int32_t  ref;
+    uint32_t deps;                 /* bit i = this module holds one reference on module i */
+    uint8_t  state, is64, fixed, imageonly;
+} ldr_mod_t;
+
+typedef struct {
+    ldr_mod_t m[LDR_MAX];
+    uint64_t next_dyn;
+    uint32_t seq;
+    uint8_t  wow, active;
+} ldr_proc_t;
+
+static ldr_proc_t ldr_state[MAX_PROC];
+static uint8_t ldr_file[LDR_FILE_MAX];
+
+/* context of the process being served */
+static ldr_proc_t *S;
+static uint64_t L_cr3;
+
+/* ------------------------------------------------------------------ helpers */
+static int ldr_rd(uint64_t va, void *dst, uint64_t n) {
+    uint8_t *d = dst;
+    while (n) {
+        uint64_t pa = vmm_virt_to_phys(L_cr3, va), k = LDR_PAGE - (va & (LDR_PAGE - 1));
+        if (!pa) return -1;
+        if (k > n) k = n;
+        memcpy(d, P2V(pa), (size_t)k);
+        d += k; va += k; n -= k;
+    }
+    return 0;
+}
+static int ldr_wr(uint64_t va, const void *src, uint64_t n) {
+    const uint8_t *s = src;
+    while (n) {
+        uint64_t pa = vmm_virt_to_phys(L_cr3, va), k = LDR_PAGE - (va & (LDR_PAGE - 1));
+        if (!pa) return -1;
+        if (k > n) k = n;
+        memcpy(P2V(pa), s, (size_t)k);
+        s += k; va += k; n -= k;
+    }
+    return 0;
+}
+static int ldr_map_zero(uint64_t va, uint64_t size, uint64_t flags) {
+    uint64_t first = va & ~(LDR_PAGE - 1), end = (va + size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
+    if (end < va) return -1;
+    for (uint64_t p = first; p < end; p += LDR_PAGE) {
+        if (vmm_virt_to_phys(L_cr3, p)) continue;
+        uint64_t f = pmm_alloc();
+        if (!f) return -1;
+        memset(P2V(f), 0, LDR_PAGE);
+        if (vmm_map(L_cr3, p, f, flags)) { pmm_free(f); return -1; }
+    }
+    return 0;
+}
+static void ldr_unmap(uint64_t base, uint64_t size) {
+    uint64_t end = (base + size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
+    for (uint64_t p = base & ~(LDR_PAGE - 1); p < end; p += LDR_PAGE)
+        if (vmm_virt_to_phys(L_cr3, p)) vmm_unmap(L_cr3, p);
+}
+static int ldr_range_free(uint64_t base, uint64_t size) {
+    uint64_t end = (base + size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
+    for (uint64_t p = base & ~(LDR_PAGE - 1); p < end; p += LDR_PAGE)
+        if (vmm_virt_to_phys(L_cr3, p)) return 0;
+    return 1;
+}
+/* Where a DLL may live. x86 keeps clear of the sbrk heap (0x10000000-0x1F000000), the
+   framebuffer window (0x20000000) and thread stacks / TLS / PEB (0x6F000000 and up). */
+static int ldr_range_ok(int wow, uint64_t base, uint64_t size) {
+    uint64_t end = base + size;
+    if (end < base || (base & 0xFFF)) return 0;
+    if (wow) return (end <= 0x10000000ULL && base >= 0x10000ULL) || (base >= 0x24000000ULL && end <= 0x4C000000ULL);
+    return base >= 0x100000000ULL && end < 0x400000000000ULL;
+}
+
+static int ldr_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
+
+/* "C:\Windows\System32\Crypt32.DLL" / "crypt32" / "api-ms-win-core-x-l1-1-0.dll" -> "crypt32" / "kernel32" */
+static int ldr_norm(const char *in, char *out, size_t cap) {
+    const char *b = in;
+    for (const char *p = in; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
+    size_t n = 0;
+    for (; b[n]; n++) { if (n + 1 >= cap) return -1; out[n] = (char)ldr_lower((unsigned char)b[n]); }
+    out[n] = 0;
+    if (n > 4 && !strcmp(out + n - 4, ".dll")) { out[n - 4] = 0; n -= 4; }
+    if (!n) return -1;
+    if (!strcmp(out, "kernelbase") || !strncmp(out, "api-ms-win-core-", 16) || !strncmp(out, "ext-ms-win-core-", 16)) { memcpy(out, "kernel32", 9); }
+    else if (!strncmp(out, "api-ms-win-security-", 20)) { memcpy(out, "advapi32", 9); }
+    return 0;
+}
+static int ldr_find(const char *stem) {
+    for (int i = 0; i < LDR_MAX; i++)
+        if (S->m[i].state != LS_FREE && !strcmp(S->m[i].name, stem)) return i;
+    return -1;
+}
+static int ldr_find_base(uint64_t base) {
+    for (int i = 0; i < LDR_MAX; i++)
+        if (S->m[i].state != LS_FREE && S->m[i].base == base) return i;
+    return -1;
+}
+static int ldr_alloc(void) {
+    for (int i = 0; i < LDR_MAX; i++) if (S->m[i].state == LS_FREE) return i;
+    return -1;
+}
+
+/* ------------------------------------------------------------- PE parsing */
+typedef struct {
+    int is64, nsec;
+    uint64_t base;
+    uint32_t size, hsize, entry, chars, dllchars, align;
+    uint32_t dir_rva[16], dir_size[16];
+    uint64_t sh_off;
+} limg_t;
+
+static int ldr_parse(const uint8_t *b, uint64_t fsz, limg_t *o) {
+    wow64_dos_header_t dos; wow64_file_header_t fh; uint32_t sig;
+    if (fsz < sizeof dos) return -E_BADEXE;
+    memcpy(&dos, b, sizeof dos);
+    if (dos.magic != 0x5A4D || (uint64_t)dos.pe_offset + 4 + sizeof fh > fsz) return -E_BADEXE;
+    memcpy(&sig, b + dos.pe_offset, 4);
+    if (sig != 0x4550) return -E_BADEXE;
+    memcpy(&fh, b + dos.pe_offset + 4, sizeof fh);
+    memset(o, 0, sizeof *o);
+    uint64_t opt = (uint64_t)dos.pe_offset + 4 + sizeof fh;
+    if (fh.sections == 0 || fh.sections > 96 || opt + fh.optional_size > fsz) return -E_BADEXE;
+    uint32_t ndirs;
+    if (fh.machine == 0x8664) {
+        IMAGE_OPTIONAL_HEADER64 oh; memset(&oh, 0, sizeof oh);
+        if (fh.optional_size < 112) return -E_BADEXE;
+        memcpy(&oh, b + opt, fh.optional_size < sizeof oh ? fh.optional_size : sizeof oh);
+        if (oh.Magic != 0x20B) return -E_BADEXE;
+        o->is64 = 1; o->base = oh.ImageBase; o->size = oh.SizeOfImage; o->hsize = oh.SizeOfHeaders;
+        o->entry = oh.AddressOfEntryPoint; o->align = oh.SectionAlignment; o->dllchars = oh.DllCharacteristics;
+        ndirs = oh.NumberOfRvaAndSizes > 16 ? 16 : oh.NumberOfRvaAndSizes;
+        if (112 + 8 * ndirs > fh.optional_size) ndirs = (fh.optional_size - 112) / 8;
+        for (uint32_t i = 0; i < ndirs; i++) { o->dir_rva[i] = oh.DataDirectory[i].VirtualAddress; o->dir_size[i] = oh.DataDirectory[i].Size; }
+    } else if (fh.machine == 0x14c) {
+        wow64_optional_header_t oh; memset(&oh, 0, sizeof oh);
+        if (fh.optional_size < 96) return -E_BADEXE;
+        memcpy(&oh, b + opt, fh.optional_size < sizeof oh ? fh.optional_size : sizeof oh);
+        if (oh.magic != 0x10B) return -E_BADEXE;
+        o->is64 = 0; o->base = oh.image_base; o->size = oh.image_size; o->hsize = oh.headers_size;
+        o->entry = oh.entry_rva; o->align = oh.section_alignment; o->dllchars = oh.dll_characteristics;
+        ndirs = oh.directory_count > 16 ? 16 : oh.directory_count;
+        if (96 + 8 * ndirs > fh.optional_size) ndirs = (fh.optional_size - 96) / 8;
+        for (uint32_t i = 0; i < ndirs; i++) { o->dir_rva[i] = oh.directories[i].rva; o->dir_size[i] = oh.directories[i].size; }
+    } else return -E_BADEXE;
+    o->chars = fh.characteristics; o->nsec = fh.sections;
+    o->sh_off = opt + fh.optional_size;
+    if (o->size < LDR_PAGE || o->size > 0x20000000u || !o->hsize || o->hsize > o->size || o->hsize > fsz ||
+        o->entry >= o->size || (o->entry && !o->size)) return -E_BADEXE;
+    if (o->sh_off + (uint64_t)o->nsec * sizeof(wow64_section_header_t) > o->hsize) return -E_BADEXE;
+    const wow64_section_header_t *sh = (const void *)(b + o->sh_off);
+    for (int i = 0; i < o->nsec; i++) {
+        uint64_t span = sh[i].virtual_size > sh[i].raw_size ? sh[i].virtual_size : sh[i].raw_size;
+        if ((uint64_t)sh[i].virtual_address + span > o->size) return -E_BADEXE;
+        if (sh[i].raw_size && ((uint64_t)sh[i].raw_offset + sh[i].raw_size > fsz || sh[i].raw_offset < o->hsize)) return -E_BADEXE;
+    }
+    return 0;
+}
+
+static int ldr_map_sections(const uint8_t *b, uint64_t fsz, const limg_t *im, uint64_t base) {
+    (void)fsz;
+    if (ldr_map_zero(base, im->hsize, PTE_U | PTE_NX)) return -E_NOMEM;
+    if (ldr_wr(base, b, im->hsize)) return -E_NOMEM;
+    const wow64_section_header_t *sh = (const void *)(b + im->sh_off);
+    for (int i = 0; i < im->nsec; i++) {
+        uint64_t span = sh[i].virtual_size > sh[i].raw_size ? sh[i].virtual_size : sh[i].raw_size;
+        if (!span) continue;
+        uint64_t fl = PTE_U;
+        if (sh[i].characteristics & WOW64_IMAGE_SCN_MEM_WRITE) fl |= PTE_W;
+        if (!(sh[i].characteristics & WOW64_IMAGE_SCN_MEM_EXECUTE)) fl |= PTE_NX;
+        if (ldr_map_zero(base + sh[i].virtual_address, span, fl)) return -E_NOMEM;
+        if (sh[i].raw_size && ldr_wr(base + sh[i].virtual_address, b + sh[i].raw_offset, sh[i].raw_size)) return -E_NOMEM;
+    }
+    return 0;
+}
+
+/* An image may live at another base if it carries relocations, or if it is marked DYNAMICBASE
+   and not RELOCS_STRIPPED (a linker emits no .reloc for fully position independent code). */
+static int ldr_movable(const limg_t *im) {
+    return (im->dir_rva[5] && im->dir_size[5]) || ((im->dllchars & 0x40) && !(im->chars & 1));
+}
+
+static int ldr_relocate(uint64_t base, const limg_t *im) {
+    int64_t delta = (int64_t)(base - im->base);
+    if (!delta) return 0;
+    if (!im->dir_rva[5] || !im->dir_size[5]) return ldr_movable(im) ? 0 : -1;     /* position independent: nothing to fix */
+    uint64_t off = 0, end = im->dir_size[5];
+    while (off + 8 <= end) {
+        uint32_t hdr[2];
+        if (ldr_rd(base + im->dir_rva[5] + off, hdr, 8)) return -1;
+        uint32_t bs = hdr[1];
+        if (!hdr[0] && !bs) break;
+        if (bs < 8 || (bs & 1) || off + bs > end) return -1;
+        uint32_t cnt = (bs - 8) / 2;
+        for (uint32_t i = 0; i < cnt; i++) {
+            uint16_t e;
+            if (ldr_rd(base + im->dir_rva[5] + off + 8 + (uint64_t)i * 2, &e, 2)) return -1;
+            uint32_t type = e >> 12, ro = e & 0xFFF;
+            uint64_t va = base + hdr[0] + ro;
+            if (type == 0) continue;
+            if ((uint64_t)hdr[0] + ro + 2 > im->size) return -1;
+            if (type == 3) { uint32_t v; if (ldr_rd(va, &v, 4)) return -1; v += (uint32_t)delta; if (ldr_wr(va, &v, 4)) return -1; }
+            else if (type == 10 && im->is64) { uint64_t v; if (ldr_rd(va, &v, 8)) return -1; v += (uint64_t)delta; if (ldr_wr(va, &v, 8)) return -1; }
+            else if (type == 1) { uint16_t v; if (ldr_rd(va, &v, 2)) return -1; v += (uint16_t)((uint64_t)delta >> 16); if (ldr_wr(va, &v, 2)) return -1; }
+            else if (type == 2) { uint16_t v; if (ldr_rd(va, &v, 2)) return -1; v += (uint16_t)delta; if (ldr_wr(va, &v, 2)) return -1; }
+            else return -1;
+        }
+        off += bs;
+    }
+    return 0;
+}
+
+/* ------------------------------------------------------- module bookkeeping */
+static int  ldr_load_name(const char *name, uint32_t flags, int depth);
+static void ldr_deref(int idx);
+
+static void ldr_destroy(int idx) {
+    ldr_mod_t *m = &S->m[idx];
+    uint32_t deps = m->deps;
+    ldr_unmap(m->base, m->size);
+    DbgPrint("LDR: unloaded %s base=%lx\n", m->name, m->base);
+    memset(m, 0, sizeof *m);
+    for (int j = 0; j < LDR_MAX; j++) if (deps & (1u << j)) ldr_deref(j);
+}
+static void ldr_deref(int idx) {
+    ldr_mod_t *m = &S->m[idx];
+    if (m->state == LS_FREE || m->fixed) return;
+    if (--m->ref <= 0) ldr_destroy(idx);
+}
+/* take ownership of one reference (returned by ldr_load_name) as a dependency of `from` */
+static void ldr_add_dep(int from, int to) {
+    if (from == to || (S->m[from].deps & (1u << to))) { S->m[to].ref--; return; }
+    S->m[from].deps |= 1u << to;
+}
+
+/* ------------------------------------------------------------------ exports */
+static void ldr_read_dir0(uint64_t base, int is64, uint32_t *rva, uint32_t *size) {
+    uint32_t lf = 0, nd = 0, d[2] = {0, 0};
+    *rva = *size = 0;
+    if (ldr_rd(base + 0x3C, &lf, 4) || lf > 0x1000) return;
+    uint64_t opt = base + lf + 24;
+    if (ldr_rd(opt + (is64 ? 108 : 92), &nd, 4) || nd < 1) return;
+    if (ldr_rd(opt + (is64 ? 112 : 96), d, 8)) return;
+    *rva = d[0]; *size = d[1];
+}
+
+static uint64_t ldr_export(int mi, const char *name, uint32_t ord, int by_ord, int depth) {
+    ldr_mod_t *m = &S->m[mi];
+    if (depth > LDR_DEPTH || !m->exp_rva) return 0;
+    uint32_t ex[6];                                    /* IMAGE_EXPORT_DIRECTORY from Base on */
+    if (ldr_rd(m->base + m->exp_rva + 16, ex, sizeof ex)) return 0;
+    uint32_t ebase = ex[0], nfun = ex[1], nname = ex[2], funcs = ex[3], names = ex[4], ords = ex[5];
+    if (nfun > 65536 || nname > 65536 || funcs >= m->size || names >= m->size || ords >= m->size) return 0;
+    uint32_t idx = 0;
+    if (by_ord) {
+        if (ord < ebase || ord - ebase >= nfun) return 0;
+        idx = ord - ebase;
+    } else {
+        int found = 0;
+        size_t nl = strlen(name);
+        for (uint32_t i = 0; i < nname && !found; i++) {
+            uint32_t nr; uint16_t oi; char cand[130];
+            if (ldr_rd(m->base + names + (uint64_t)i * 4, &nr, 4) || ldr_rd(m->base + ords + (uint64_t)i * 2, &oi, 2)) return 0;
+            if (nr >= m->size) continue;
+            uint64_t avail = m->size - nr; if (avail > sizeof cand - 1) avail = sizeof cand - 1;
+            if (ldr_rd(m->base + nr, cand, avail)) continue;
+            cand[avail] = 0;
+            if (strlen(cand) == nl && !memcmp(cand, name, nl)) { idx = oi; found = 1; }
+        }
+        if (!found || idx >= nfun) return 0;
+    }
+    uint32_t frva;
+    if (ldr_rd(m->base + funcs + (uint64_t)idx * 4, &frva, 4) || !frva || frva >= m->size) return 0;
+    if (frva >= m->exp_rva && frva - m->exp_rva < m->exp_size) {          /* forwarder "DLL.Func" or "DLL.#ord" */
+        char fw[160]; uint64_t avail = m->size - frva; if (avail > sizeof fw - 1) avail = sizeof fw - 1;
+        if (ldr_rd(m->base + frva, fw, avail)) return 0;
+        fw[avail] = 0;
+        char *dot = 0; for (char *p = fw; *p; p++) if (*p == '.') dot = p;
+        if (!dot || !dot[1]) return 0;
+        *dot++ = 0;
+        int fi = ldr_load_name(fw, 0, depth + 1);
+        if (fi < 0) return 0;
+        ldr_add_dep(mi, fi);
+        if (*dot == '#') { uint32_t o = 0; for (dot++; *dot >= '0' && *dot <= '9'; dot++) o = o * 10 + (uint32_t)(*dot - '0'); return ldr_export(fi, 0, o, 1, depth + 1); }
+        return ldr_export(fi, dot, 0, 0, depth + 1);
+    }
+    return m->base + frva;
+}
+
+/* ------------------------------------------------------------------ imports */
+static int ldr_imports(int mi, uint32_t imp_rva, int depth) {
+    ldr_mod_t *m = &S->m[mi];
+    if (!imp_rva) return 0;
+    uint32_t esz = m->is64 ? 8 : 4;
+    for (uint32_t k = 0; k < 4096; k++) {
+        uint32_t d[5];
+        if (ldr_rd(m->base + imp_rva + (uint64_t)k * 20, d, 20)) return -E_BADEXE;
+        if (!d[0] && !d[1] && !d[2] && !d[3] && !d[4]) return 0;
+        if (!d[3] || !d[4] || d[3] >= m->size || d[4] >= m->size) return -E_BADEXE;
+        char dll[80]; uint64_t avail = m->size - d[3]; if (avail > sizeof dll - 1) avail = sizeof dll - 1;
+        if (ldr_rd(m->base + d[3], dll, avail)) return -E_BADEXE;
+        dll[avail] = 0;
+        int di = ldr_load_name(dll, 0, depth + 1);
+        if (di < 0) { DbgPrint("LDR: %s needs %s (error %d)\n", m->name, dll, -di); return di; }
+        ldr_add_dep(mi, di);
+        uint32_t lookup = d[0] ? d[0] : d[4];
+        for (uint32_t i = 0; i < 65536; i++) {
+            uint64_t ent = 0;
+            if (ldr_rd(m->base + lookup + (uint64_t)i * esz, &ent, esz)) return -E_BADEXE;
+            if (!ent) break;
+            uint64_t addr;
+            if (ent >> (esz * 8 - 1)) {
+                addr = ldr_export(di, 0, (uint32_t)(ent & 0xFFFF), 1, 0);
+                if (!addr) { DbgPrint("LDR: %s: unresolved import %s!#%u\n", m->name, dll, (unsigned)(ent & 0xFFFF)); return -E_NOPROC; }
+            } else {
+                char fn[130]; uint32_t nr = (uint32_t)(ent & 0x7FFFFFFF);
+                if (nr + 2 >= m->size) return -E_BADEXE;
+                uint64_t a2 = m->size - nr - 2; if (a2 > sizeof fn - 1) a2 = sizeof fn - 1;
+                if (ldr_rd(m->base + nr + 2, fn, a2)) return -E_BADEXE;
+                fn[a2] = 0;
+                addr = ldr_export(di, fn, 0, 0, 0);
+                if (!addr) { DbgPrint("LDR: %s: unresolved import %s!%s\n", m->name, dll, fn); return -E_NOPROC; }
+            }
+            if (ldr_wr(m->base + d[4] + (uint64_t)i * esz, &addr, esz)) return -E_BADEXE;
+        }
+    }
+    return -E_BADEXE;
+}
+
+/* -------------------------------------------------------------- the loader */
+static void ldr_set_path(ldr_mod_t *m, const char *dir, const char *file) {
+    size_t a = strlen(dir), b = strlen(file);
+    if (a + b >= sizeof m->path) { if (b >= sizeof m->path) b = sizeof m->path - 1; a = 0; }
+    memcpy(m->path, dir, a); memcpy(m->path + a, file, b); m->path[a + b] = 0;
+}
+
+static int ldr_load_name(const char *name, uint32_t flags, int depth) {
+    char stem[64];
+    if (!name || ldr_norm(name, stem, sizeof stem)) return -E_INVAL;
+    int idx = ldr_find(stem);
+    if (idx >= 0) { S->m[idx].ref++; return idx; }
+    if (flags & 1) return -E_NOMOD;                          /* LDR_F_NOLOAD */
+    if (depth > LDR_DEPTH) return -E_NOMOD;
+
+    /* file name: basename, ".dll" appended when there is no extension */
+    char file[64]; const char *bn = name;
+    for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') bn = p + 1;
+    size_t fl = strlen(bn);
+    if (!fl || fl + 5 >= sizeof file) return -E_INVAL;
+    memcpy(file, bn, fl + 1);
+    int has_ext = 0; for (size_t i = 0; i < fl; i++) if (file[i] == '.') has_ext = 1;
+    if (!has_ext) { memcpy(file + fl, ".dll", 5); }
+
+    char cand[3][128]; int nc = 0;
+    int has_dir = bn != name;
+    if (has_dir) {                                           /* explicit path: try it as given first */
+        size_t o = 0; const char *q = name;
+        if (q[0] && q[1] == ':') q += 2;
+        if (*q != '/' && *q != '\\') cand[nc][o++] = '/';
+        for (; *q && o < 110; q++) cand[nc][o++] = (*q == '\\') ? '/' : *q;
+        if (!has_ext) { for (const char *e = ".dll"; *e && o < 120; e++) cand[nc][o++] = *e; }
+        cand[nc][o] = 0; nc++;
+    }
+    const char *dir1 = S->wow ? "/Windows/SysWOW64/" : "/Windows/System32/";
+    { size_t a = strlen(dir1); memcpy(cand[nc], dir1, a); memcpy(cand[nc] + a, file, strlen(file) + 1); nc++; }
+    if (S->wow) { const char *d2 = "/Windows/System32/"; size_t a = strlen(d2); memcpy(cand[nc], d2, a); memcpy(cand[nc] + a, file, strlen(file) + 1); nc++; }
+
+    long long fsz = -1; int ci;
+    for (ci = 0; ci < nc && fsz < 0; ci++) fsz = vfs_read_all(cand[ci], ldr_file, LDR_FILE_MAX);
+    if (fsz < 0) { DbgPrint("LDR: %s not found\n", file); return -E_NOMOD; }
+    const char *found_path = cand[ci - 1];
+
+    limg_t im;
+    int rc = ldr_parse(ldr_file, (uint64_t)fsz, &im);
+    if (rc) { DbgPrint("LDR: %s is not a valid image\n", found_path); return rc; }
+    if (im.is64 == S->wow) { DbgPrint("LDR: %s has the wrong machine type for this process\n", found_path); return -E_BADEXE; }
+
+    int slot = ldr_alloc();
+    if (slot < 0) return -E_NOMEM;
+    uint64_t sz = (im.size + LDR_PAGE - 1) & ~(LDR_PAGE - 1);
+    uint64_t base = 0;
+    if (ldr_range_ok(S->wow, im.base, sz) && ldr_range_free(im.base, sz)) base = im.base;
+    else if (ldr_movable(&im)) {
+        uint64_t lo = S->wow ? 0x30000000ULL : 0x200000000ULL;
+        if (S->next_dyn < lo) S->next_dyn = lo;
+        for (int tries = 0; tries < 8192 && !base; tries++) {
+            uint64_t c = (S->next_dyn + 0xFFFF) & ~0xFFFFULL;
+            S->next_dyn = c + 0x10000;
+            if (ldr_range_ok(S->wow, c, sz) && ldr_range_free(c, sz)) { base = c; S->next_dyn = c + ((sz + 0xFFFF) & ~0xFFFFULL) + 0x10000; }
+        }
+    }
+    if (!base) { DbgPrint("LDR: no address range for %s (preferred %lx, size %x)\n", file, im.base, im.size); return -E_BADEXE; }
+
+    ldr_mod_t *m = &S->m[slot];
+    memset(m, 0, sizeof *m);
+    memcpy(m->name, stem, strlen(stem) + 1);
+    { /* Windows-style path */
+        char winp[128]; size_t o = 0; const char *q = found_path;
+        memcpy(winp, "C:", 2); o = 2;
+        for (; *q && o < sizeof winp - 1; q++) winp[o++] = (*q == '/') ? '\\' : *q;
+        winp[o] = 0; ldr_set_path(m, "", winp);
+    }
+    m->base = base; m->size = (uint32_t)sz; m->is64 = (uint8_t)im.is64; m->ref = 1; m->state = LS_LOADING;
+    m->imageonly = (flags & 2) ? 1 : 0;
+    if (!(im.chars & 0x2000)) m->imageonly = 1;              /* an EXE loaded as a library: map only */
+    m->entry = im.entry ? base + im.entry : 0;
+
+    rc = ldr_map_sections(ldr_file, (uint64_t)fsz, &im, base);
+    if (!rc && base != im.base && ldr_relocate(base, &im)) rc = -E_BADEXE;
+    if (rc) { ldr_unmap(base, sz); memset(m, 0, sizeof *m); DbgPrint("LDR: mapping %s failed (%d)\n", file, rc); return rc; }
+    ldr_read_dir0(base, im.is64, &m->exp_rva, &m->exp_size);
+    if (im.dir_rva[9] && im.dir_size[9]) DbgPrint("LDR: %s has a TLS directory; static TLS of run-time loaded DLLs is not supported\n", file);
+    DbgPrint("LDR: %s -> base=%lx size=%x entry=%lx%s\n", found_path, base, im.size, m->entry, base != im.base ? " (relocated)" : "");
+
+    if (!m->imageonly) {
+        rc = ldr_imports(slot, im.dir_rva[1], depth);
+        if (rc) { ldr_destroy(slot); return rc; }
+    }
+    m->seq = ++S->seq;
+    m->state = (m->imageonly || !m->entry) ? LS_READY : LS_PENDING;
+    return slot;
+}
+
+/* ------------------------------------------------------ process bring-up */
+static void ldr_register_static(const char *name, const char *dir, uint64_t base, int is64, int exe) {
+    int i = ldr_alloc();
+    if (i < 0) return;
+    ldr_mod_t *m = &S->m[i];
+    memset(m, 0, sizeof *m);
+    char stem[64];
+    if (exe) { size_t n = strlen(name); if (n > 63) n = 63; for (size_t k = 0; k < n; k++) stem[k] = (char)ldr_lower((unsigned char)name[k]); stem[n] = 0; }
+    else if (ldr_norm(name, stem, sizeof stem)) return;
+    memcpy(m->name, stem, strlen(stem) + 1);
+    { char winp[96]; const char *bn = name; for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') bn = p + 1;
+      size_t a = strlen(dir), b = strlen(bn); if (a + b >= sizeof winp) b = sizeof winp - a - 1;
+      memcpy(winp, dir, a); memcpy(winp + a, bn, b); winp[a + b] = 0; ldr_set_path(m, "", winp); }
+    m->base = base; m->is64 = (uint8_t)is64; m->fixed = 1; m->ref = 1; m->state = LS_READY;
+    uint32_t lf = 0, soi = 0;
+    if (!ldr_rd(base + 0x3C, &lf, 4) && lf <= 0x1000 && !ldr_rd(base + lf + 24 + 56, &soi, 4)) m->size = soi;
+    ldr_read_dir0(base, is64, &m->exp_rva, &m->exp_size);
+}
+
+void LdrInitProcess(proc_t *p, int wow, uint64_t exe_base, const char *exe_name) {
+    if (!p) return;
+    int pi = (int)(p - procs);
+    if (pi < 0 || pi >= MAX_PROC) return;
+    S = &ldr_state[pi]; L_cr3 = p->cr3;
+    memset(S, 0, sizeof *S);
+    S->wow = wow ? 1 : 0; S->active = 1;
+    const char *dir = wow ? "C:\\Windows\\SysWOW64\\" : "C:\\Windows\\System32\\";
+    if (wow && p->wow64_peb) { uint32_t pb = 0; if (!ldr_rd(p->wow64_peb + 8, &pb, 4) && pb) exe_base = pb; }
+    ldr_register_static(exe_name, "C:\\Windows\\System32\\", exe_base, wow ? 0 : 1, 1);
+    if (wow) {
+        const char *n; uint32_t b, s, e;
+        for (int i = 0; Wow64StaticModule(i, &n, &b, &s, &e); i++) ldr_register_static(n, dir, b, 0, 0);
+    } else {
+        const char *n; uint64_t b;
+        for (int i = 0; ProcStaticDll64(i, &n, &b); i++) ldr_register_static(n, dir, b, 1, 0);
+    }
+}
+
+static int ldr_enter(void) {
+    if (!current) return -1;
+    int pi = (int)(current - procs);
+    if (pi < 0 || pi >= MAX_PROC || !ldr_state[pi].active) return -1;
+    S = &ldr_state[pi]; L_cr3 = current->cr3;
+    return 0;
+}
+
+/* -------------------------------------------------------- syscall surface */
+int64_t LdrSysLoad(const char *name, uint32_t flags) {
+    if (ldr_enter()) return -E_INVAL;
+    int idx = ldr_load_name(name, flags, 0);
+    if (idx < 0) { if (!(flags & LDR_F_NOLOAD)) DbgPrint("LDR: LoadLibrary(%s) failed, error %d\n", name, -idx); return idx; }
+    return (int64_t)S->m[idx].base;
+}
+
+int64_t LdrSysInit(uint64_t out, uint32_t max) {
+    if (ldr_enter()) return -E_INVAL;
+    if (max > 32) max = 32;
+    if (!vmm_user_ok(L_cr3, out, (uint64_t)max * 16, 1)) return -E_INVAL;
+    uint32_t *o = (uint32_t *)out; uint32_t n = 0;
+    while (n < max) {
+        int best = -1;
+        for (int i = 0; i < LDR_MAX; i++)
+            if (S->m[i].state == LS_PENDING && (best < 0 || S->m[i].seq < S->m[best].seq)) best = i;
+        if (best < 0) break;
+        S->m[best].state = LS_READY;
+        o[n * 4 + 0] = (uint32_t)S->m[best].base; o[n * 4 + 1] = (uint32_t)(S->m[best].base >> 32);
+        o[n * 4 + 2] = (uint32_t)S->m[best].entry; o[n * 4 + 3] = (uint32_t)(S->m[best].entry >> 32);
+        n++;
+    }
+    return n;
+}
+
+int64_t LdrSysProc(uint64_t base, const char *name, uint32_t ord) {
+    if (ldr_enter()) return -E_INVAL;
+    int mi = ldr_find_base(base);
+    if (mi < 0) return -E_NOMOD;
+    uint64_t a = name ? ldr_export(mi, name, 0, 0, 0) : ldr_export(mi, 0, ord, 1, 0);
+    if (!a) { if (name) DbgPrint("LDR: GetProcAddress(%s!%s) not found\n", S->m[mi].name, name); else DbgPrint("LDR: GetProcAddress(%s!#%u) not found\n", S->m[mi].name, (unsigned)ord); }
+    return a ? (int64_t)a : -E_NOPROC;
+}
+
+/* mode 0: list the modules that releasing `base` once would free (dependents first) so user mode can
+   send DLL_PROCESS_DETACH; mode 1: really release. Static modules are never freed. */
+int64_t LdrSysUnload(uint64_t base, uint32_t mode, uint64_t out, uint32_t max) {
+    if (ldr_enter()) return -E_INVAL;
+    int mi = ldr_find_base(base);
+    if (mi < 0) return -E_INVAL;
+    if (S->m[mi].fixed) return 0;
+    if (mode == 1) { ldr_deref(mi); return 0; }
+    if (max > 32) max = 32;
+    if (!vmm_user_ok(L_cr3, out, (uint64_t)max * 16, 1)) return -E_INVAL;
+    int32_t tr[LDR_MAX]; int stack[LDR_MAX * 2], sp = 0; uint32_t n = 0; uint32_t *o = (uint32_t *)out;
+    for (int i = 0; i < LDR_MAX; i++) tr[i] = S->m[i].ref;
+    if (--tr[mi] <= 0) stack[sp++] = mi;
+    while (sp) {
+        int i = stack[--sp];
+        ldr_mod_t *m = &S->m[i];
+        if (m->state == LS_READY && m->entry && !m->imageonly && n < max) {
+            o[n * 4 + 0] = (uint32_t)m->base; o[n * 4 + 1] = (uint32_t)(m->base >> 32);
+            o[n * 4 + 2] = (uint32_t)m->entry; o[n * 4 + 3] = (uint32_t)(m->entry >> 32);
+            n++;
+        }
+        for (int j = 0; j < LDR_MAX; j++)
+            if ((m->deps & (1u << j)) && !S->m[j].fixed && --tr[j] <= 0 && sp < LDR_MAX * 2 - 1) stack[sp++] = j;
+    }
+    return n;
+}
+
+/* mode 0: by name (NULL = the executable)   1: module containing address `v`   2: path of module `v` into buf */
+int64_t LdrSysQuery(uint32_t mode, const char *name, uint64_t v, uint64_t buf, uint64_t cap) {
+    if (ldr_enter()) return -E_INVAL;
+    if (mode == 0) {
+        if (!name) return (int64_t)S->m[0].base;
+        char stem[64];
+        if (ldr_norm(name, stem, sizeof stem)) return -E_INVAL;
+        int i = ldr_find(stem);
+        return i < 0 ? -E_NOMOD : (int64_t)S->m[i].base;
+    }
+    if (mode == 1) {
+        for (int i = 0; i < LDR_MAX; i++)
+            if (S->m[i].state != LS_FREE && v >= S->m[i].base && v < S->m[i].base + S->m[i].size) return (int64_t)S->m[i].base;
+        return -E_NOMOD;
+    }
+    if (mode == 2) {
+        int i = ldr_find_base(v);
+        if (i < 0) return -E_NOMOD;
+        size_t n = strlen(S->m[i].path);
+        if (!cap || !vmm_user_ok(L_cr3, buf, cap, 1)) return -E_INVAL;
+        size_t take = n < cap - 1 ? n : cap - 1;
+        memcpy((void *)buf, S->m[i].path, take); ((char *)buf)[take] = 0;
+        return (int64_t)n;
+    }
+    return -E_INVAL;
+}
diff -ruN pa2/kernel/proc.c pb2/kernel/proc.c
--- pa2/kernel/proc.c	2026-12-10 11:30:58.380570767 +0000
+++ pb2/kernel/proc.c	2026-12-10 11:30:58.384142907 +0000
@@ -563,6 +563,12 @@
     return pe_resolve_imports(cr3, img, fsz, 0);
 }
 
+int ProcStaticDll64(int index, const char **name, uint64_t *base) {
+    if (index < 0 || index >= ldr_n) return 0;
+    *name = ldr_dll[index].name; *base = ldr_dll[index].base;
+    return 1;
+}
+
 static const char *base_name(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1; return b; }
 
 int proc_spawn(const char *cmdline, int parent) {
@@ -651,6 +657,11 @@
     memset(p, 0, sizeof *p);
     p->pid = next_pid++; p->parent = parent; p->cr3 = cr3; p->brk = 0x10000000ULL; p->wow64 = is_wow64; p->wow64_peb = wow_peb; p->wow64_teb = wow_teb;
     if (is_wow64) Wow64CaptureTls(p);
+    {   /* run-time loader bookkeeping: EXE + the DLLs bound at creation */
+        uint64_t exe_base = 0;
+        if (!is_wow64) { const IMAGE_NT_HEADERS64 *xnt = (const IMAGE_NT_HEADERS64 *)(spawn_buf + ((const IMAGE_DOS_HEADER *)spawn_buf)->e_lfanew); exe_base = xnt->OptionalHeader.ImageBase; }
+        LdrInitProcess(p, is_wow64, exe_base, base_name(path));
+    }
     const char *bn = base_name(path);
     size_t nl = strlen(bn); if (nl > 31) nl = 31;
     memcpy(p->name, bn, nl);
diff -ruN pa2/kernel/syscall.c pb2/kernel/syscall.c
--- pa2/kernel/syscall.c	2026-12-10 11:30:58.380597601 +0000
+++ pb2/kernel/syscall.c	2026-12-10 11:30:58.384237705 +0000
@@ -186,6 +186,19 @@
             if (DxgkRestoreBootMode() == DXGK_OK) ret = 0;
         }
         break; }
+    case SYS_LDR_LOAD: { char nm[128]; if (user_str(nm, a, sizeof nm)) break; ret = LdrSysLoad(nm, (uint32_t)b); break; }
+    case SYS_LDR_INIT: ret = LdrSysInit(a, (uint32_t)b); break;
+    case SYS_LDR_PROC:
+        if (b < 0x10000) ret = LdrSysProc(a, 0, (uint32_t)b);
+        else { char nm[128]; if (user_str(nm, b, sizeof nm)) break; ret = LdrSysProc(a, nm, 0); }
+        break;
+    case SYS_LDR_UNLOAD: ret = LdrSysUnload(a, (uint32_t)b, c, (uint32_t)d); break;
+    case SYS_LDR_QUERY:
+        if (a == 0) {
+            if (!b) ret = LdrSysQuery(0, 0, 0, 0, 0);
+            else { char nm[128]; if (user_str(nm, b, sizeof nm)) break; ret = LdrSysQuery(0, nm, 0, 0, 0); }
+        } else ret = LdrSysQuery((uint32_t)a, 0, b, c, d);
+        break;
     default: break;
     }
 done:
diff -ruN pa2/kernel/wow64.c pb2/kernel/wow64.c
--- pa2/kernel/wow64.c	2026-12-10 11:30:58.380612145 +0000
+++ pb2/kernel/wow64.c	2026-12-10 11:30:58.384283804 +0000
@@ -700,6 +700,12 @@
     return 0;
 }
 
+int Wow64StaticModule(int index, const char **name, uint32_t *base, uint32_t *size, uint32_t *entry) {
+    if (index < 0 || index >= wow_dll_count || wow_dlls[index].state != 2) return 0;
+    *name = wow_dlls[index].name; *base = wow_dlls[index].base; *size = wow_dlls[index].size; *entry = wow_dlls[index].entry;
+    return 1;
+}
+
 void Wow64CaptureTls(proc_t *process) {
     if (!process) return;
     process->wow_tls_count = wow_tls_next_index;
diff -ruN pa2/tools/mkiso.sh pb2/tools/mkiso.sh
--- pa2/tools/mkiso.sh	2026-12-10 11:30:58.381656418 +0000
+++ pb2/tools/mkiso.sh	2026-12-10 11:30:58.388585081 +0000
@@ -20,8 +20,10 @@
 mc $B/ntoskrnl.exe $B/hal.dll $B/bootvid.dll $S/
 mc $B/sys/i8042prt.sys $B/sys/basicdisplay.sys $B/sys/bochsvga.sys $B/sys/viogpudo.sys $B/sys/nvprobe.sys $S/drivers/
 mc $B/config/bootdrivers.txt $B/config/bootfiles.txt $S/config/
-for e in smss cmd explorer systeminfo hello plasma stars lspci dxdiag w32hello w32crt w32fs w32res w32adv w32bad w32thread w32eh w64unwind; do mc $B/user/$e.exe $S/; done
+for e in smss cmd explorer systeminfo hello plasma stars lspci dxdiag w32hello w32crt w32fs w32res w32adv w32bad w32thread w32eh w32ldr w32ldr32 w64unwind; do mc $B/user/$e.exe $S/; done
 mc $B/win32/kernel32.dll $B/win32/ntdll.dll $B/win32/advapi32.dll $B/win32/ole32.dll $B/win32/oleaut32.dll $B/win32/user32.dll $S/
+mc $B/win32/w32ldrdll.dll $B/win32/w32ldrdll2.dll $B/win32/w32ldrdll3.dll $S/
+mc $B/syswow/w32ldrdll.dll $B/syswow/w32ldrdll2.dll $B/syswow/w32ldrdll3.dll ::/Windows/SysWOW64/
 mc $B/syswow/ntdll.dll $B/syswow/kernel32.dll $B/syswow/advapi32.dll $B/syswow/ole32.dll $B/syswow/oleaut32.dll $B/syswow/user32.dll ::/Windows/SysWOW64/
 mc user/readme.txt ::/readme.txt
 for f in extras/*; do
diff -ruN pa2/user/w32ldr.c pb2/user/w32ldr.c
--- pa2/user/w32ldr.c	1970-01-01 00:00:00.000000000 +0000
+++ pb2/user/w32ldr.c	2026-12-10 11:30:58.387739716 +0000
@@ -0,0 +1,78 @@
+/* Run-time loader self-test (x64 and I386): LoadLibrary / GetProcAddress / FreeLibrary / GetModuleHandle,
+ * dependency loading, relocation, forwarded exports, DllMain order and failure. Run: w32ldr.exe */
+#include <stdint.h>
+#if defined(__i386__)
+#define CC __attribute__((stdcall))
+#else
+#define CC
+#endif
+typedef void *HANDLE;
+#define IMP __declspec(dllimport)
+IMP HANDLE CC GetStdHandle(uint32_t);
+IMP int CC WriteFile(HANDLE, const void *, uint32_t, uint32_t *, void *);
+IMP __attribute__((noreturn)) void CC ExitProcess(uint32_t);
+IMP HANDLE CC LoadLibraryA(const char *);
+IMP void *CC GetProcAddress(HANDLE, const char *);
+IMP int CC FreeLibrary(HANDLE);
+IMP HANDLE CC GetModuleHandleA(const char *);
+IMP uint32_t CC GetModuleFileNameA(HANDLE, char *, uint32_t);
+IMP uint32_t CC GetLastError(void);
+IMP uint32_t CC GetCurrentProcessId(void);
+
+#if defined(__i386__)
+__asm__(".text\n.globl _w32start\n_w32start:\n andl $-16,%esp\n subl $12,%esp\n call _w32main\n ud2\n");
+#else
+__asm__(".text\n.global w32start\nw32start:\n and $-16, %rsp\n sub $40, %rsp\n call w32main\n ud2\n");
+#endif
+
+static HANDLE out;
+static int failures;
+static void put(const char *s) { uint32_t n = 0, w; while (s[n]) n++; WriteFile(out, s, n, &w, 0); }
+static void check(int ok, const char *what) { put(ok ? "  ok   " : "  FAIL "); put(what); put("\n"); if (!ok) failures++; }
+static int contains(const char *h, const char *n) { for (; *h; h++) { const char *a = h, *b = n; while (*a && *b && *a == *b) { a++; b++; } if (!*b) return 1; } return 0; }
+
+typedef int (CC *add3_t)(int, int, int);
+typedef int (CC *attaches_t)(void);
+typedef uint32_t (CC *pid_t_)(void);
+
+void w32main(void) {
+    char path[160];
+    out = GetStdHandle((uint32_t)-11);
+    put("w32ldr: run-time loader test\n");
+
+    HANDLE k32 = GetModuleHandleA("kernel32.dll");
+    check(k32 != 0 && LoadLibraryA("KERNEL32") == k32, "LoadLibrary(kernel32) returns the loaded module");
+    check(GetModuleHandleA("w32ldrdll2.dll") == 0, "dll2 is not loaded yet");
+
+    HANDLE h2 = LoadLibraryA("w32ldrdll2.dll");
+    check(h2 != 0, "LoadLibrary(w32ldrdll2.dll)");
+    HANDLE h1 = GetModuleHandleA("w32ldrdll");
+    check(h1 != 0, "dependency w32ldrdll was loaded by its importer");
+    add3_t add3 = (add3_t)GetProcAddress(h2, "W32LdrAdd3");
+    check(add3 && add3(1, 2, 3) == 6, "W32LdrAdd3(1,2,3) == 6 (import from dll1 resolved, image relocated)");
+    attaches_t att = (attaches_t)GetProcAddress(h1, "W32LdrAttaches");
+    check(att && att() == 1, "DllMain(ATTACH) ran exactly once");
+    pid_t_ fwd = (pid_t_)GetProcAddress(h1, "W32LdrFwd");
+    check(fwd && fwd() == GetCurrentProcessId(), "forwarded export kernel32.GetCurrentProcessId");
+    check(GetProcAddress(h2, "NoSuchExport") == 0 && GetLastError() == 127, "GetProcAddress(missing) fails with 127");
+    check(LoadLibraryA("nosuchdll.dll") == 0 && GetLastError() == 126, "LoadLibrary(missing) fails with 126");
+    path[0] = 0;
+    check(GetModuleFileNameA(h2, path, sizeof path) > 0 && contains(path, "w32ldrdll2.dll"), "GetModuleFileName of a loaded DLL");
+    check(LoadLibraryA("w32ldrdll2.dll") == h2, "second LoadLibrary returns the same handle");
+
+    check(FreeLibrary(h2) != 0, "FreeLibrary #1 (reference count 2 -> 1)");
+    check(GetModuleHandleA("w32ldrdll2") == h2, "still loaded after the first FreeLibrary");
+    put("  (expect dll2 DETACH, then dll1 DETACH)\n");
+    check(FreeLibrary(h2) != 0, "FreeLibrary #2 unloads dll2 and its dependency");
+    check(GetModuleHandleA("w32ldrdll2") == 0 && GetModuleHandleA("w32ldrdll") == 0, "both modules are gone");
+
+    check(LoadLibraryA("w32ldrdll3.dll") == 0 && GetLastError() == 1114, "failing DllMain -> LoadLibrary fails with 1114");
+    check(GetModuleHandleA("w32ldrdll3") == 0, "failed DLL is unmapped again");
+
+    h2 = LoadLibraryA("w32ldrdll2.dll");
+    add3 = h2 ? (add3_t)GetProcAddress(h2, "W32LdrAdd3") : 0;
+    check(add3 && add3(10, 20, 30) == 60, "reload after unload works");
+
+    put(failures ? "W32LDR SELFTEST FAIL\n" : "W32LDR SELFTEST PASS\n");
+    ExitProcess(failures ? 1 : 0);
+}
diff -ruN pa2/user/w32ldrdll.c pb2/user/w32ldrdll.c
--- pa2/user/w32ldrdll.c	1970-01-01 00:00:00.000000000 +0000
+++ pb2/user/w32ldrdll.c	2026-12-10 11:30:58.386495010 +0000
@@ -0,0 +1,42 @@
+/* Run-time loader test DLL (x64 and I386). DLL_ID 1: base library; 2: imports DLL 1 (dependency + relocation test);
+ * 3: DllMain fails (LoadLibrary must fail with ERROR_DLL_INIT_FAILED). */
+#include <stdint.h>
+#if defined(__i386__)
+#define CC __attribute__((stdcall))
+#else
+#define CC
+#endif
+#ifndef DLL_ID
+#define DLL_ID 1
+#endif
+typedef void *HANDLE;
+#define IMP __declspec(dllimport)
+#define EXP __declspec(dllexport)
+IMP HANDLE CC GetStdHandle(uint32_t);
+IMP int CC WriteFile(HANDLE, const void *, uint32_t, uint32_t *, void *);
+#if DLL_ID == 2
+IMP int CC W32LdrAdd(int, int);
+#endif
+
+static int attaches;
+static void put(const char *s) { uint32_t n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle((uint32_t)-11), s, n, &w, 0); }
+
+int CC DllMain(void *h, uint32_t reason, void *reserved) {
+    (void)h; (void)reserved;
+    if (reason == 1) {
+        attaches++;
+        put(DLL_ID == 1 ? "  [dll1] DLL_PROCESS_ATTACH\n" : DLL_ID == 2 ? "  [dll2] DLL_PROCESS_ATTACH\n" : "  [dll3] DLL_PROCESS_ATTACH (failing)\n");
+#if DLL_ID == 3
+        return 0;
+#endif
+    } else if (reason == 0) {
+        put(DLL_ID == 1 ? "  [dll1] DLL_PROCESS_DETACH\n" : "  [dll2] DLL_PROCESS_DETACH\n");
+    }
+    return 1;
+}
+#if DLL_ID == 1
+EXP int CC W32LdrAdd(int a, int b) { return a + b; }
+EXP int CC W32LdrAttaches(void) { return attaches; }
+#elif DLL_ID == 2
+EXP int CC W32LdrAdd3(int a, int b, int c) { return W32LdrAdd(W32LdrAdd(a, b), c); }
+#endif
diff -ruN pa2/win32/kernel32.def pb2/win32/kernel32.def
--- pa2/win32/kernel32.def	2026-12-10 11:30:58.381176636 +0000
+++ pb2/win32/kernel32.def	2026-12-10 11:30:58.385057168 +0000
@@ -55,6 +55,8 @@
     GetModuleFileNameA
     GetModuleFileNameW
     GetModuleHandleA
+    GetModuleHandleExA
+    GetNativeSystemInfo
     GetModuleHandleExW
     GetModuleHandleW
     GetOEMCP
@@ -87,10 +89,14 @@
     InterlockedPushEntrySList
     IsDebuggerPresent
     IsProcessorFeaturePresent
+    IsWow64Process
+    IsWow64Process2
     IsValidCodePage
     LCMapStringW
     LeaveCriticalSection
+    LoadLibraryExA
     LoadLibraryExW
+    LoadLibraryA
     LoadLibraryW
     LoadResource
     LocalAlloc
@@ -131,6 +137,8 @@
     VerSetConditionMask
     VerifyVersionInfoW
     VirtualAlloc
+    Wow64DisableWow64FsRedirection
+    Wow64RevertWow64FsRedirection
     VirtualFree
     VirtualProtect
     WaitForSingleObject
diff -ruN pa2/win32/ldr_nt.inc pb2/win32/ldr_nt.inc
--- pa2/win32/ldr_nt.inc	1970-01-01 00:00:00.000000000 +0000
+++ pb2/win32/ldr_nt.inc	2026-12-10 11:30:58.384414006 +0000
@@ -0,0 +1,47 @@
+/* ntdll Ldr* entry points on top of ldr_user.inc. Includer defines LDRNT_EXPORT (calling convention + dllexport). */
+typedef struct { uint16_t Length, MaximumLength; uintptr_t Buffer; } LDRNT_STRING;     /* UNICODE_STRING / ANSI_STRING layout */
+static uint32_t ldrnt_status(uint32_t win32) {
+    switch (win32) {
+    case 126: return 0xC0000135u;           /* STATUS_DLL_NOT_FOUND */
+    case 127: return 0xC000007Au;           /* STATUS_PROCEDURE_NOT_FOUND */
+    case 193: return 0xC000007Bu;           /* STATUS_INVALID_IMAGE_FORMAT */
+    case 1114: return 0xC0000142u;          /* STATUS_DLL_INIT_FAILED */
+    case 8: return 0xC0000017u;             /* STATUS_NO_MEMORY */
+    default: return 0xC000000Du;            /* STATUS_INVALID_PARAMETER */
+    }
+}
+static int ldrnt_name(const LDRNT_STRING *s, char *out, unsigned cap) {
+    if (!s || !s->Buffer) return 0;
+    unsigned n = s->Length / 2;
+    if (!n || n + 1 > cap) return 0;
+    const uint16_t *w = (const uint16_t *)s->Buffer;
+    for (unsigned i = 0; i < n; i++) { if (w[i] > 0x7F) return 0; out[i] = (char)w[i]; }
+    out[n] = 0; return 1;
+}
+LDRNT_EXPORT uint32_t LdrLoadDll(const uint16_t *path, uint32_t *flags, const LDRNT_STRING *name, uintptr_t *out) {
+    char a[128]; uint32_t err = 0; (void)path; (void)flags;
+    if (!out || !ldrnt_name(name, a, sizeof a)) return 0xC000000Du;
+    uintptr_t b = ldru_load(a, 0, &err);
+    if (!b) return ldrnt_status(err);
+    *out = b; return 0;
+}
+LDRNT_EXPORT uint32_t LdrGetDllHandle(const uint16_t *path, uint32_t *flags, const LDRNT_STRING *name, uintptr_t *out) {
+    char a[128]; (void)path; (void)flags;
+    if (!out || !ldrnt_name(name, a, sizeof a)) return 0xC000000Du;
+    long long r = ldru_sc(SYS_LDR_QUERY, 0, (long long)(uintptr_t)a, 0, 0);
+    if (r <= 0) return 0xC0000135u;
+    *out = (uintptr_t)r; return 0;
+}
+LDRNT_EXPORT uint32_t LdrUnloadDll(uintptr_t module) { return ldru_free(module) ? 0 : 0xC0000008u; }
+LDRNT_EXPORT uint32_t LdrGetProcedureAddress(uintptr_t module, const LDRNT_STRING *name, uint32_t ordinal, void **out) {
+    char a[128]; uint32_t err = 0; const char *arg;
+    if (!module || !out) return 0xC000000Du;
+    if (name && name->Buffer && name->Length) {
+        if (name->Length + 1u > sizeof a) return 0xC000000Du;
+        for (unsigned i = 0; i < name->Length; i++) a[i] = ((const char *)name->Buffer)[i];
+        a[name->Length] = 0; arg = a;
+    } else { if (!ordinal || ordinal >= 0x10000) return 0xC000000Du; arg = (const char *)(uintptr_t)ordinal; }
+    void *p = ldru_proc(module, arg, &err);
+    if (!p) return ldrnt_status(err);
+    *out = p; return 0;
+}
diff -ruN pa2/win32/ldr_user.inc pb2/win32/ldr_user.inc
--- pa2/win32/ldr_user.inc	1970-01-01 00:00:00.000000000 +0000
+++ pb2/win32/ldr_user.inc	2026-12-10 11:30:58.384489890 +0000
@@ -0,0 +1,70 @@
+/* Shared user-mode half of Lumen's run-time loader (LoadLibrary & friends).
+ * Included by kernel32.c (x64 + x86), ntdll_x86.c and ntdll_x64.c.
+ * The kernel maps and links the image (SYS_LDR_*); DllMain runs here, in user mode.
+ * Needs <stdint.h> and ../include/abi.h; defines only static helpers. */
+#if defined(__i386__)
+#define LDRU_CALL __attribute__((stdcall))
+#else
+#define LDRU_CALL
+#endif
+typedef int (LDRU_CALL *ldru_dllmain_t)(void *, uint32_t, void *);
+
+static long long ldru_sc(long long n, long long a, long long b, long long c, long long d) {
+#if defined(__i386__)
+    uint32_t r;
+    __asm__ volatile("int $0x80" : "=a"(r) : "a"((uint32_t)n), "b"((uint32_t)a), "c"((uint32_t)b), "d"((uint32_t)c), "S"((uint32_t)d) : "memory", "cc");
+    return (int32_t)r;
+#else
+    long long r;
+    register long long r10 __asm__("r10") = d;
+    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
+    return r;
+#endif
+}
+static uintptr_t ldru_ent_base(const ldrent_t *e) { return (uintptr_t)(((uint64_t)e->base_hi << 32) | e->base_lo); }
+static uintptr_t ldru_ent_entry(const ldrent_t *e) { return (uintptr_t)(((uint64_t)e->entry_hi << 32) | e->entry_lo); }
+
+/* Run DllMain(DLL_PROCESS_ATTACH) for every module the kernel just linked, dependencies first.
+ * Returns 1 on success; 0 if a DllMain failed (already attached ones of this batch are detached). */
+static int ldru_init_pending(void) {
+    ldrent_t list[32];
+    for (;;) {
+        long long n = ldru_sc(SYS_LDR_INIT, (long long)(uintptr_t)list, 32, 0, 0);
+        if (n <= 0) return 1;
+        for (long long i = 0; i < n; i++) {
+            if (!((ldru_dllmain_t)ldru_ent_entry(&list[i]))((void *)ldru_ent_base(&list[i]), 1, 0)) {
+                for (long long j = i - 1; j >= 0; j--)
+                    ((ldru_dllmain_t)ldru_ent_entry(&list[j]))((void *)ldru_ent_base(&list[j]), 0, 0);
+                return 0;
+            }
+        }
+    }
+}
+/* LoadLibrary: returns the module base or 0 (+ *err = Win32 error). */
+static uintptr_t ldru_load(const char *name, uint32_t flags, uint32_t *err) {
+    long long r = ldru_sc(SYS_LDR_LOAD, (long long)(uintptr_t)name, flags, 0, 0);
+    if (r <= 0) { *err = r < 0 ? (uint32_t)(-r) : 126u; return 0; }
+    if (!(flags & LDR_F_IMAGEONLY) && !(flags & LDR_F_NOLOAD) && !ldru_init_pending()) {
+        ldru_sc(SYS_LDR_UNLOAD, r, 1, 0, 0);
+        *err = 1114u;                                             /* ERROR_DLL_INIT_FAILED */
+        return 0;
+    }
+    return (uintptr_t)r;
+}
+/* FreeLibrary: DLL_PROCESS_DETACH for what is about to go away, then the release. */
+static int ldru_free(uintptr_t base) {
+    ldrent_t list[32];
+    long long n = ldru_sc(SYS_LDR_UNLOAD, (long long)base, 0, (long long)(uintptr_t)list, 32);
+    if (n < 0) return 0;
+    for (long long i = 0; i < n; i++)
+        ((ldru_dllmain_t)ldru_ent_entry(&list[i]))((void *)ldru_ent_base(&list[i]), 0, 0);
+    ldru_sc(SYS_LDR_UNLOAD, (long long)base, 1, 0, 0);
+    return 1;
+}
+/* GetProcAddress: name pointer, or an ordinal (< 0x10000). Forwarded exports may load more DLLs. */
+static void *ldru_proc(uintptr_t base, const char *name_or_ord, uint32_t *err) {
+    long long r = ldru_sc(SYS_LDR_PROC, (long long)base, (long long)(uintptr_t)name_or_ord, 0, 0);
+    if (r <= 0) { *err = r < 0 ? (uint32_t)(-r) : 127u; return 0; }
+    ldru_init_pending();
+    return (void *)(uintptr_t)r;
+}
diff -ruN pa2/win32/ntdll_x64.c pb2/win32/ntdll_x64.c
--- pa2/win32/ntdll_x64.c	2026-12-10 11:30:58.381184513 +0000
+++ pb2/win32/ntdll_x64.c	2026-12-10 11:30:58.385104076 +0000
@@ -4,6 +4,7 @@
  */
 #include <stdint.h>
 #include <stddef.h>
+#include "../include/abi.h"
 
 typedef uint8_t U8;
 typedef uint16_t U16;
@@ -261,3 +262,8 @@
       "movw %ss,%ax; movw %ax,0x42(%rcx)\n"
       "ret\n");
 }
+
+/* run-time loader entry points (LdrLoadDll & co) */
+#define LDRNT_EXPORT __declspec(dllexport)
+#include "ldr_user.inc"
+#include "ldr_nt.inc"
diff -ruN pa2/win32/ntdll_x64.def pb2/win32/ntdll_x64.def
--- pa2/win32/ntdll_x64.def	2026-12-10 11:30:58.381193608 +0000
+++ pb2/win32/ntdll_x64.def	2026-12-10 11:30:58.385152193 +0000
@@ -5,3 +5,7 @@
     RtlDeleteFunctionTable
     RtlLookupFunctionEntry
     RtlVirtualUnwind
+    LdrGetDllHandle
+    LdrGetProcedureAddress
+    LdrLoadDll
+    LdrUnloadDll
diff -ruN pa2/win32/ntdll_x86.c pb2/win32/ntdll_x86.c
--- pa2/win32/ntdll_x86.c	2026-12-10 11:30:58.381200082 +0000
+++ pb2/win32/ntdll_x86.c	2026-12-10 11:30:58.385196758 +0000
@@ -263,44 +263,13 @@
 }
 static int wlower(WCHAR c){return c>='A'&&c<='Z'?c+32:c;}
 static int weq(const WCHAR *a,const WCHAR *b){if(!a||!b)return 0;while(*a&&*b&&wlower(*a)==wlower(*b)){a++;b++;}return !*a&&!*b;}
-EXPORT NTSTATUS LdrGetDllHandle(const WCHAR *path,ULONG *flags,const UNICODE_STRING *name,HANDLE *out){
-    (void)path;(void)flags;if(!name||!out||!name->Buffer)return STATUS_INVALID_PARAMETER;
-    uint32_t p=peb(),ldr=0,head,node;if(!p)return STATUS_INVALID_PARAMETER;
-    copy(&ldr,(const void *)(uintptr_t)(p+0x0C),4);if(!ldr)return STATUS_INVALID_PARAMETER;
-    head=ldr+0x0C;copy(&node,(const void *)(uintptr_t)head,4);
-    for(uint32_t guard=0;node&&node!=head&&guard<32;guard++){
-        uint32_t base=0,np=0;uint16_t len=0;
-        copy(&base,(const void *)(uintptr_t)(node+0x18),4);
-        copy(&len,(const void *)(uintptr_t)(node+0x2C),2);
-        copy(&np,(const void *)(uintptr_t)(node+0x30),4);
-        if(np&&len==name->Length&&len<256){WCHAR tmp[128];copy(tmp,(const void *)(uintptr_t)np,len);tmp[len/2]=0;
-            if(weq(tmp,(const WCHAR *)(uintptr_t)name->Buffer)){*out=base;return STATUS_SUCCESS;}}
-        copy(&node,(const void *)(uintptr_t)node,4);
-    }
-    return (NTSTATUS)0xC0000135u;
-}
-typedef struct { uint16_t Length, MaximumLength; uint32_t Buffer; } ANSI_STRING;
-typedef struct { uint32_t characteristics,timestamp;uint16_t major,minor;uint32_t name,base,nfunc,nname,funcs,names,ords; } NTDLL_EXPORTS;
-EXPORT NTSTATUS LdrGetProcedureAddress(HANDLE module,const ANSI_STRING *name,ULONG ordinal,void **out){
-    if(!module||!out)return STATUS_INVALID_PARAMETER;
-    uint32_t base=(uint32_t)module,lfanew=0,sig=0;
-    copy(&lfanew,(const void *)(uintptr_t)(base+0x3C),4);
-    if(lfanew>0x1000)return STATUS_INVALID_PARAMETER;
-    copy(&sig,(const void *)(uintptr_t)(base+lfanew),4);if(sig!=0x4550)return STATUS_INVALID_PARAMETER;
-    uint32_t erva=0;copy(&erva,(const void *)(uintptr_t)(base+lfanew+24+96),4);if(!erva)return (NTSTATUS)0xC0000139u;
-    NTDLL_EXPORTS ex;copy(&ex,(const void *)(uintptr_t)(base+erva),sizeof ex);
-    uint32_t idx=0;
-    if(name&&name->Buffer&&name->Length){uint32_t names=base+ex.names,ords=base+ex.ords,found=0;
-        for(uint32_t i=0;i<ex.nname&&i<65536;i++){uint32_t nr;uint16_t oi;copy(&nr,(const void *)(uintptr_t)(names+i*4),4);copy(&oi,(const void *)(uintptr_t)(ords+i*2),2);
-            const char *a=(const char *)(uintptr_t)(base+nr),*b=(const char *)(uintptr_t)name->Buffer;uint32_t j=0;
-            while(j<name->Length&&a[j]&&a[j]==b[j])j++;if(j==name->Length&&!a[j]){idx=oi;found=1;break;}}
-        if(!found)return (NTSTATUS)0xC0000139u;
-    }else{if(ordinal<ex.base||ordinal-ex.base>=ex.nfunc)return (NTSTATUS)0xC0000139u;idx=ordinal-ex.base;}
-    uint32_t rva;copy(&rva,(const void *)(uintptr_t)(base+ex.funcs+idx*4),4);
-    if(!rva)return (NTSTATUS)0xC0000139u;*out=(void *)(uintptr_t)(base+rva);return STATUS_SUCCESS;
-}
-EXPORT NTSTATUS LdrLoadDll(const WCHAR *path,ULONG *flags,const UNICODE_STRING *name,HANDLE *out){
-    (void)path;(void)flags;(void)name;(void)out;return STATUS_NOT_IMPLEMENTED;
+#define LDRNT_EXPORT __declspec(dllexport) __attribute__((stdcall))
+#include "ldr_user.inc"
+#include "ldr_nt.inc"
+/* Registry key handles are owned by advapi32's in-memory registry, which ntdll cannot see. Report that
+ * honestly instead of leaving the export missing (callers such as NVIDIA's setup.exe call it unchecked). */
+EXPORT NTSTATUS NtQueryKey(HANDLE key,ULONG cls,void *out,ULONG len,ULONG *retlen){
+    (void)key;(void)cls;(void)out;(void)len;if(retlen)*retlen=0;return STATUS_NOT_IMPLEMENTED;
 }
 EXPORT NTSTATUS NtQuerySystemInformation(ULONG cls,void *out,ULONG len,ULONG *retlen){
     (void)cls;(void)out;(void)len;if(retlen)*retlen=0;return STATUS_NOT_IMPLEMENTED;
diff -ruN pa2/win32/ntdll_x86.def pb2/win32/ntdll_x86.def
--- pa2/win32/ntdll_x86.def	2026-12-10 11:30:58.381210316 +0000
+++ pb2/win32/ntdll_x86.def	2026-12-10 11:30:58.385243512 +0000
@@ -3,12 +3,14 @@
     NtClose
     NtDelayExecution
     NtQueryInformationProcess
+    NtQueryKey
     NtQuerySystemInformation
     NtTerminateProcess
     NtWaitForSingleObject
     LdrGetDllHandle
     LdrGetProcedureAddress
     LdrLoadDll
+    LdrUnloadDll
     RtlAllocateHeap
     RtlEnterCriticalSection
     RtlFreeHeap
LUMEN_LDR_PATCH_EOF
cat > "$R" <<'LUMEN_K32_REGION_EOF'
#include "ldr_user.inc"
static int k32_w2a(const WCHAR *w, char *out, SIZE_T cap) {
    SIZE_T i = 0;
    for (; w[i]; i++) { if (i + 1 >= cap || w[i] > 0x7F) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; } out[i] = (char)w[i]; }
    out[i] = 0; return 1;
}
static HANDLE k32_module_a(const char *name) {
    long long r = ldru_sc(SYS_LDR_QUERY, 0, (long long)(uintptr_t)name, 0, 0);
    if (r <= 0) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; }
    return (HANDLE)(uintptr_t)r;
}
EXPORT HANDLE GetModuleHandleW(const WCHAR *name) {
    char a[128];
    if (!name) return k32_module_a(0);
    return k32_w2a(name, a, sizeof a) ? k32_module_a(a) : 0;
}
EXPORT HANDLE GetModuleHandleA(const char *name) { return name ? k32_module_a(name) : k32_module_a(0); }
static BOOL k32_module_ex(DWORD flags, HANDLE found, const char *name, HANDLE *out) {
    if (!found) return 0;
    if (!(flags & 1) && name) ldru_sc(SYS_LDR_LOAD, (long long)(uintptr_t)name, LDR_F_NOLOAD, 0, 0);   /* add a reference unless UNCHANGED_REFCOUNT */
    *out = found; return 1;
}
EXPORT BOOL GetModuleHandleExA(DWORD flags, const char *name, HANDLE *out) {
    if (!out) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    *out = 0;
    if (flags & 4) {
        long long r = ldru_sc(SYS_LDR_QUERY, 1, (long long)(uintptr_t)name, 0, 0);
        if (r <= 0) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; }
        *out = (HANDLE)(uintptr_t)r; return 1;
    }
    return k32_module_ex(flags, name ? k32_module_a(name) : k32_module_a(0), name, out);
}
EXPORT BOOL GetModuleHandleExW(DWORD flags, const WCHAR *name, HANDLE *out) {
    char a[128];
    if (!out) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    *out = 0;
    if (flags & 4) return GetModuleHandleExA(flags, (const char *)name, out);
    if (!name) return k32_module_ex(flags, k32_module_a(0), 0, out);
    if (!k32_w2a(name, a, sizeof a)) return 0;
    return k32_module_ex(flags, k32_module_a(a), a, out);
}
static DWORD k32_module_path(HANDLE mod, char *tmp, DWORD cap) {
    long long r = ldru_sc(SYS_LDR_QUERY, 2, (long long)(uintptr_t)(mod ? mod : k32_module_a(0)), (long long)(uintptr_t)tmp, cap);
    if (r <= 0) { g_last_error = ERROR_MOD_NOT_FOUND; return 0; }
    return (DWORD)r;
}
EXPORT DWORD GetModuleFileNameA(HANDLE mod, char *buf, DWORD size) {
    char tmp[128];
    if (!buf || !size) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    DWORD n = k32_module_path(mod, tmp, sizeof tmp);
    if (!n) return 0;
    if (size <= n) { memcpy(buf, tmp, size); buf[size - 1] = 0; g_last_error = ERROR_INSUFFICIENT_BUFFER; return size; }
    memcpy(buf, tmp, n + 1);
    return n;
}
EXPORT DWORD GetModuleFileNameW(HANDLE mod, WCHAR *buf, DWORD size) {
    char tmp[128];
    if (!buf || !size) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return 0; }
    DWORD n = k32_module_path(mod, tmp, sizeof tmp);
    if (!n) return 0;
    DWORD lim = size <= n ? size - 1 : n;
    for (DWORD i = 0; i < lim; i++) buf[i] = (BYTE)tmp[i];
    buf[lim] = 0;
    if (size <= n) { g_last_error = ERROR_INSUFFICIENT_BUFFER; return size; }
    return n;
}
EXPORT void *GetProcAddress(HANDLE mod, const char *name) {
    uint32_t err = 0;
    if (!mod || !name) { g_last_error = mod ? ERROR_INVALID_PARAMETER : ERROR_MOD_NOT_FOUND; return 0; }
    void *p = ldru_proc((uintptr_t)mod, name, &err);
    if (!p) g_last_error = err;
    return p;
}
static HANDLE k32_load_a(const char *name, DWORD flags) {
    uint32_t err = 0, lf = 0;
    if (!name || !*name) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    if (flags & (0x1u | 0x2u | 0x10u | 0x20u)) lf |= LDR_F_IMAGEONLY;      /* DONT_RESOLVE_DLL_REFERENCES, *_AS_DATAFILE, *_AS_IMAGE_RESOURCE */
    uintptr_t b = ldru_load(name, lf, &err);
    if (!b) g_last_error = err;
    return (HANDLE)b;
}
EXPORT HANDLE LoadLibraryA(const char *name) { return k32_load_a(name, 0); }
EXPORT HANDLE LoadLibraryExA(const char *name, HANDLE file, DWORD flags) { (void)file; return k32_load_a(name, flags); }
EXPORT HANDLE LoadLibraryW(const WCHAR *name) {
    char a[128];
    if (!name) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    return k32_w2a(name, a, sizeof a) ? k32_load_a(a, 0) : 0;
}
EXPORT HANDLE LoadLibraryExW(const WCHAR *name, HANDLE file, DWORD flags) {
    char a[128]; (void)file;
    if (!name) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
    return k32_w2a(name, a, sizeof a) ? k32_load_a(a, flags) : 0;
}
EXPORT BOOL FreeLibrary(HANDLE mod) {
    if (!mod || !ldru_free((uintptr_t)mod)) { g_last_error = ERROR_INVALID_HANDLE; return 0; }
    return 1;
}

/* ---- WOW64 identification (installers probe these with GetProcAddress) ---- */
EXPORT void GetNativeSystemInfo(SYSINFO *si) {
    GetSystemInfo(si);
    si->arch = 9; si->type = 8664;
#if defined(__i386__)
    si->max_addr = 0x7FFEFFFFu;
#endif
}
EXPORT BOOL IsWow64Process(HANDLE process, BOOL *wow64) {
    if (!wow64 || process != PSEUDO_PROCESS) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
#if defined(__i386__)
    *wow64 = 1;
#else
    *wow64 = 0;
#endif
    return 1;
}
EXPORT BOOL IsWow64Process2(HANDLE process, WORD *process_machine, WORD *native_machine) {
    if (!process_machine || !native_machine || process != PSEUDO_PROCESS) { g_last_error = ERROR_INVALID_PARAMETER; return 0; }
#if defined(__i386__)
    *process_machine = 0x014C;                  /* IMAGE_FILE_MACHINE_I386 */
#else
    *process_machine = 0;                       /* IMAGE_FILE_MACHINE_UNKNOWN: not running under WOW64 */
#endif
    *native_machine = 0x8664;                   /* IMAGE_FILE_MACHINE_AMD64 */
    return 1;
}
/* Lumen has no file-system redirection layer: SysWOW64 is addressed explicitly by the loader. */
EXPORT BOOL Wow64DisableWow64FsRedirection(LPVOID *old) { if (old) *old = 0; return 1; }
EXPORT BOOL Wow64RevertWow64FsRedirection(LPVOID old) { (void)old; return 1; }
LUMEN_K32_REGION_EOF
cat > "$A" <<'LUMEN_K32_PY_EOF'
import re,sys
p='win32/kernel32.c'; s=open(p).read(); new=open(sys.argv[1]).read()
if '#include "ldr_user.inc"' in s: print('kernel32.c: jo patchattu'); sys.exit(0)
m=s.index('static int wow_module_valid')
a=s.rfind('#if defined(__i386__)\n',0,m)
f=s.index('EXPORT BOOL FreeLibrary(HANDLE mod) {',m)
e=s.index('\n}\n',f)+3
old=s[a:e]
mine=set(re.findall(r'EXPORT [^\n(]*?(\w+)\(',new))
theirs=set(re.findall(r'EXPORT [^\n(]*?(\w+)\(',old))
extra=theirs-mine
if extra:
    print('kernel32.c: alueella on funktioita joita en korvaa:',', '.join(sorted(extra))); sys.exit(1)
dup=[n for n in ('GetNativeSystemInfo','IsWow64Process','IsWow64Process2','Wow64DisableWow64FsRedirection','Wow64RevertWow64FsRedirection') if re.search(r'EXPORT [^\n(]*?\b'+n+r'\(',s[:a]+s[e:])]
if dup:                                   # already defined elsewhere in this tree: drop my copy
    cut=new.index('/* ---- WOW64 identification'); new=new[:cut]
s=s[:a]+new+s[e:]
s=s.replace(' *   - LoadLibrary only "finds" kernel32.dll (already loaded); there is no run-time loader yet\n',' *   - LoadLibrary/GetProcAddress/FreeLibrary use the kernel run-time loader (SYS_LDR_*, see ldr_user.inc); DllMain runs here\n')
open(p,'w').write(s); print('kernel32.c: OK (korvattu',old.count('\n'),'rivia)')
LUMEN_K32_PY_EOF
tr -d '\r' < "$P" > "$P.c" && mv "$P.c" "$P"
if ! patch -p1 -l --dry-run < "$P" > "$P.log" 2>&1; then
  echo "Patch ei sovi tahan puuhun. Virheet:"; grep -iE "fail|reject|malformed|can't find|already|assume|unexpected|hunk|can't" "$P.log" | head -30
  echo "(lokit: $P.log)"; exit 1
fi
cp win32/kernel32.c win32/kernel32.c.orig_ldr
patch -p1 -l < "$P" > /dev/null
python3 "$A" "$R" || { echo "kernel32-muutos epaonnistui; palautan"; cp win32/kernel32.c.orig_ldr win32/kernel32.c; echo "HUOM: muut tiedostot on jo patchattu"; exit 1; }
rm -f "$P" "$P.log" "$R" "$A"
echo "OK. Seuraavaksi: sh build.sh   (varmuuskopio: win32/kernel32.c.orig_ldr)"
