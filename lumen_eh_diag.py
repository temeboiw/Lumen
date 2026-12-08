#!/usr/bin/env python3
"""Lumen patch: C++ throw decoder, failing-API ring, null-call decoder. Run from project root."""
import sys, os

def patch(path, old, new, count=1):
    s = open(path, encoding='utf-8').read()
    if s.count(old) != count:
        sys.exit("anchor not found exactly %d time(s) in %s:\n%s" % (count, path, old[:80]))
    open(path, 'w', encoding='utf-8', newline='\n').write(s.replace(old, new))

K = 'win32/kernel32.c'
A = 'kernel/arch.c'
for p in (K, A):
    if not os.path.exists(p):
        sys.exit("run this from the Lumen project root (missing %s)" % p)
if 'k32_err_ring' in open(K).read():
    sys.exit("already applied")

# 1. ring of functions that touched the per-thread last-error slot
patch(K,
'''#define g_last_error (*last_error_slot())
EXPORT DWORD GetLastError(void) { return g_last_error; }
EXPORT void SetLastError(DWORD e) { g_last_error = e; }
''',
'''/* LUMEN_DIAG_MARK: remember which API last touched the error slot, so a C++ throw can say what failed just before it. */
static const char *k32_err_ring[12];
static DWORD k32_err_pos;
static DWORD *last_error_slot_tr(const char *fn) {
    if (!k32_err_pos || k32_err_ring[(k32_err_pos - 1) % 12] != fn) k32_err_ring[k32_err_pos++ % 12] = fn;
    return last_error_slot();
}
#define g_last_error (*last_error_slot_tr(__func__))
EXPORT DWORD GetLastError(void) { return *last_error_slot(); }
EXPORT void SetLastError(DWORD e) { *last_error_slot() = e; }
''')

# 2. C++ throw decoder, called from RaiseException
patch(K,
'''static int x86_dispatch_exception(LUMEN_EXCEPTION_RECORD *rec,LUMEN_X86_CONTEXT *ctx) {''',
'''static int x86_rd_ok(DWORD p,DWORD n,DWORD lim,DWORD base) {
    if(p+n<p) return 0;
    if(p>=0x10000u && p+n<=0x70000000u) return 1;
    return p>=lim && p+n<=base;
}
static DWORD x86_rd(DWORD p) { return *(volatile DWORD *)(uintptr_t)p; }
static void x86_say_str(DWORD p,DWORD max,DWORD lim,DWORD base) {
    char b[2];
    for(DWORD i=0;i<max && x86_rd_ok(p+i,1,lim,base);i++){
        BYTE c=*(volatile BYTE *)(uintptr_t)(p+i);
        if(c<32||c>126) break;
        b[0]=(char)c; out_bytes(b,1);
    }
}
static void x86_dump_cpp_throw(LUMEN_EXCEPTION_RECORD *rec,LUMEN_X86_CONTEXT *ctx) {
    DWORD lim=x86_fs_dword(8),base=x86_fs_dword(4);
    DWORD obj=(DWORD)rec->information[1],ti=(DWORD)rec->information[2];
    say("CXXTHROW: object=");say_hex(obj);say(" throwinfo=");say_hex(ti);say("\\n");
    if(x86_rd_ok(ti,16,lim,base)){
        DWORD cta=x86_rd(ti+12);
        if(x86_rd_ok(cta,4,lim,base)){
            DWORD n=x86_rd(cta); if(n>8)n=8;
            for(DWORD i=0;i<n && x86_rd_ok(cta+4+4*i,4,lim,base);i++){
                DWORD ct=x86_rd(cta+4+4*i);
                if(!x86_rd_ok(ct,8,lim,base)) break;
                DWORD td=x86_rd(ct+4);
                say("CXXTHROW: type[");say_hex(i);say("]=");
                if(x86_rd_ok(td,8,lim,base)) x86_say_str(td+8,120,lim,base);
                say("\\n");
            }
        }
    }
    if(x86_rd_ok(obj,64,lim,base)){
        say("CXXTHROW: obj dwords:");
        for(DWORD i=0;i<16;i++){say(" ");say_hex(x86_rd(obj+4*i));}
        say("\\n");
        for(DWORD i=1;i<6;i++){
            DWORD p=x86_rd(obj+4*i);
            if(x86_rd_ok(p,4,lim,base)){
                BYTE c=*(volatile BYTE *)(uintptr_t)p;
                if(c>=32&&c<=126){
                    say("CXXTHROW: obj+");say_hex(4*i);say(" -> \\"");x86_say_str(p,200,lim,base);say("\\"\\n");
                }
            }
        }
    }
    say("CXXTHROW: stack:");say(" ");say_hex(ctx->eip);
    DWORD ebp=ctx->ebp,last=0;
    for(DWORD d=0;d<14;d++){
        if((ebp&3u)||ebp<lim||ebp+8u>base||ebp<=last) break;
        say(" ");say_hex(x86_rd(ebp+4u));
        last=ebp; ebp=x86_rd(ebp);
    }
    say("\\n");
    say("CXXTHROW: recent APIs touching last-error (oldest first):");
    for(DWORD i=0;i<12;i++){
        DWORD idx=k32_err_pos>=12?(k32_err_pos+i)%12:i;
        if(k32_err_pos<12 && i>=k32_err_pos) break;
        const char *fn=k32_err_ring[idx];
        if(fn){say(" ");say(fn);}
    }
    say(" lasterr=");say_hex(*last_error_slot());say("\\n");
}
static int x86_dispatch_exception(LUMEN_EXCEPTION_RECORD *rec,LUMEN_X86_CONTEXT *ctx) {''')

patch(K,
'''    x86_capture_context(&ctx);
    pointers.record=&rec; pointers.context=&ctx;
    if (x86_dispatch_exception(&rec,&ctx)) {''',
'''    x86_capture_context(&ctx);
    pointers.record=&rec; pointers.context=&ctx;
    if (code==0xE06D7363u && nargs>=3 && rec.information[0]==0x19930520u) x86_dump_cpp_throw(&rec,&ctx);
    if (x86_dispatch_exception(&rec,&ctx)) {''')

# 3. null / bad indirect call decoder in the page-fault dump
patch(A,
'''                kprintf("\\n  INDIRECT:");''',
'''                {
                    /* Decode the CALL that was just executed: [esp] is its return address. */
                    uint32_t ret = 0;
                    uint64_t rpa = vmm_virt_to_phys(current->cr3, (uint32_t)r->rsp);
                    if (rpa) memcpy(&ret, P2V(rpa), 4);
                    kprintf("\\n  CALLSITE ret=%08x bytes-before:", ret);
                    uint8_t cb[16]; int have = 0;
                    for (int i = 0; i < 16; i++) {
                        uint64_t bpa = ret ? vmm_virt_to_phys(current->cr3, (uint64_t)ret - 16 + i) : 0;
                        if (!bpa) { cb[i] = 0; kprintf(" ??"); continue; }
                        cb[i] = *(const uint8_t *)P2V(bpa); have = 1;
                        kprintf(" %02x", cb[i]);
                    }
                    if (have) {
                        uint32_t slot = 0; int kind = 0;
                        if (cb[10] == 0xFF && cb[11] == 0x15) { memcpy(&slot, cb + 12, 4); kind = 1; }              /* call [abs32] (IAT / global fn ptr) */
                        else if (cb[14] == 0xFF && cb[15] >= 0xD0 && cb[15] <= 0xD7) kind = 2;                      /* call reg */
                        else if (cb[13] == 0xFF && (cb[14] & 0xF8) == 0x50) {                                       /* call [reg+disp8] */
                            const uint64_t rv[] = { r->rax, r->rcx, r->rdx, r->rbx, 0, r->rbp, r->rsi, r->rdi };
                            slot = (uint32_t)rv[cb[14] & 7] + (int32_t)(int8_t)cb[15]; kind = 3;
                        } else if (cb[10] == 0xFF && (cb[11] & 0xF8) == 0x90) {                                     /* call [reg+disp32] */
                            const uint64_t rv[] = { r->rax, r->rcx, r->rdx, r->rbx, 0, r->rbp, r->rsi, r->rdi };
                            int32_t d32; memcpy(&d32, cb + 12, 4);
                            slot = (uint32_t)rv[cb[11] & 7] + d32; kind = 3;
                        }
                        if (kind == 1 || kind == 3) {
                            uint32_t val = 0xDEADBEEF;
                            uint64_t spa = vmm_virt_to_phys(current->cr3, slot);
                            if (spa) memcpy(&val, P2V(spa), 4);
                            kprintf("\\n  CALLSITE target-slot=%08x value=%08x kind=%d", slot, val, kind);
                        } else kprintf("\\n  CALLSITE kind=%d (reg call or unrecognised; use the bytes above)", kind);
                    }
                }
                kprintf("\\n  INDIRECT:");''')
print("patched OK")
