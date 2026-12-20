#include "kernel.h"

#define WOW64_TRACE_CAP 64u
typedef struct { uint64_t seq,rip,rsp,number,a,b,c; int64_t result; } wow64_trace_entry_t;
static wow64_trace_entry_t wow64_trace[WOW64_TRACE_CAP];
static uint64_t wow64_trace_seq;
static int wow64_trace_pid=-1;
void wow64_trace_dump(const char *reason) {
    if(!current||!current->wow64)return;
    DbgPrint("\nWOW64 TRACE: %s pid=%d image=%s count=%u\n",reason?reason:"event",
             current->pid,current->name,(unsigned)(wow64_trace_seq<WOW64_TRACE_CAP?wow64_trace_seq:WOW64_TRACE_CAP));
    uint64_t first=wow64_trace_seq>WOW64_TRACE_CAP?wow64_trace_seq-WOW64_TRACE_CAP:0;
    for(uint64_t n=first;n<wow64_trace_seq;n++){
        const wow64_trace_entry_t *e=&wow64_trace[n%WOW64_TRACE_CAP];
        DbgPrint("TRACE #%lu RIP=%08lx RSP=%08lx NR=%08lx A=%08lx B=%08lx C=%08lx RET=%ld\n",
                 e->seq,e->rip,e->rsp,e->number,e->a,e->b,e->c,e->result);
    }
    DbgPrint("WOW64 TRACE END\n");
}

static int user_str(char *dst, uint64_t uva, size_t max) {
    for (size_t i = 0; i < max; i++) {
        if (i == 0 || ((uva + i) & 0xFFF) == 0)
            if (!vmm_user_ok(current->cr3, uva + i, 1, 0)) return -1;
        dst[i] = *(const char *)(uva + i);
        if (!dst[i]) return 0;
    }
    dst[max - 1] = 0;
    return 0;
}

void syscall_dispatch(regs_t *r) {
    int compat32 = current && current->wow64;
    uint64_t a = compat32 ? (uint32_t)r->rbx : r->rdi;
    uint64_t b = compat32 ? (uint32_t)r->rcx : r->rsi;
    uint64_t c = compat32 ? (uint32_t)r->rdx : r->rdx;
    uint64_t d = compat32 ? (uint32_t)r->rsi : r->r10;
    uint64_t number = compat32 ? (uint32_t)r->rax : r->rax;
    int64_t ret = -1;
    uint64_t trace_id=0;
    if(compat32){
        if(wow64_trace_pid!=current->pid){memset(wow64_trace,0,sizeof wow64_trace);wow64_trace_seq=0;wow64_trace_pid=current->pid;}
        trace_id=wow64_trace_seq++;
        wow64_trace_entry_t *e=&wow64_trace[trace_id%WOW64_TRACE_CAP];
        e->seq=trace_id;e->rip=r->rip;e->rsp=r->rsp;
        e->number=number;e->a=a;e->b=b;e->c=c;e->result=INT64_MIN;
    }
    switch (number) {
    case SYS_EXIT: proc_exit((int)a);
    case SYS_WRITE:
        if (b > 65536) b = 65536;
        if (!vmm_user_ok(current->cr3, a, b, 0)) break;
        if (CapWants()) CapPut((const char *)a, b);       /* started from the desktop's Command Prompt: queue it for the desktop */
        else console_write((const char *)a, b);
        ret = (int64_t)b; break;
    case SYS_READKEY:
        while (!kbd_available()) proc_block(W_KEY, 0);
        ret = kbd_get(); break;
    case SYS_POLLKEY: ret = kbd_available() ? kbd_get() : -1; break;
    case SYS_SLEEP:
        if (a) proc_block(W_SLEEP, ticks + (a + 9) / 10); else schedule();
        ret = 0; break;
    case SYS_TICKS: ret = (int64_t)(ticks * 10); break;
    case SYS_YIELD: schedule(); ret = 0; break;
    case SYS_SPAWN: {
        char buf[256];
        if (user_str(buf, a, sizeof buf)) break;
        ret = proc_spawn(buf, current->pid); break; }
    case SYS_WAIT: ret = proc_wait((int)a); break;
    case SYS_GETPID: ret = current->pid; break;
    case SYS_GETTID:
        ret = current_thread ? ((uint64_t)current_thread->generation << 6) | current_thread->tid : 0;
        break;
    case SYS_THREAD_CREATE:
        ret = proc_thread_create(a, b, c, d);
        break;
    case SYS_THREAD_EXIT:
        proc_thread_exit((int)a);
    case SYS_THREAD_WAIT:
        ret = proc_thread_wait((uint32_t)a, b);
        break;
    case SYS_THREAD_CLOSE:
        ret = proc_thread_close((uint32_t)a);
        break;
    case SYS_THREAD_QUERY:
        ret = proc_thread_query((uint32_t)a);
        break;
    case SYS_MAPFB: {
        CapNoteDisplay();
        const BootInfo *bi = boot_info();
        if (!vmm_user_ok(current->cr3, a, sizeof(fbinfo_t), 1)) break;
        uint64_t bytes = (uint64_t)bi->fb_pitch * bi->fb_height, off = bi->fb_phys & 0xFFF;
        if (!vmm_virt_to_phys(current->cr3, USER_FB_BASE))
            for (uint64_t o = 0; o < bytes + off; o += 4096)
                if (vmm_map(current->cr3, USER_FB_BASE + o, (bi->fb_phys & ~0xFFFULL) + o, PTE_U | PTE_W | PTE_NX | PTE_NOFREE | PTE_PAT)) goto done;
        fbinfo_t *fi = (fbinfo_t *)a;
        fi->addr = USER_FB_BASE + off; fi->width = bi->fb_width; fi->height = bi->fb_height;
        fi->pitch = bi->fb_pitch; fi->format = bi->fb_format;
        console_gfx_owner(current->pid); ret = 0; break; }
    case SYS_SYSINFO: {
        if (!vmm_user_ok(current->cr3, a, sizeof(sysinfo_t), 1)) break;
        sysinfo_t *s = (sysinfo_t *)a; memset(s, 0, sizeof *s);
        s->mem_total_kb = pmm_total_kb(); s->mem_free_kb = pmm_free_kb(); s->uptime_ms = ticks * 10;
        s->nprocs = (uint32_t)proc_count(); console_size(&s->cols, &s->rows);
        s->fb_w = boot_info()->fb_width; s->fb_h = boot_info()->fb_height;
        memcpy(s->kernel, KERNEL_NAME, sizeof KERNEL_NAME); ret = 0; break; }
    case SYS_CLEAR:
        if (CapWants()) CapPut("\x1b[2J", 4);               /* the desktop's terminal clears its own window */
        else if (console_gfx_owner_get() == current->pid) console_gfx_owner(0); else console_clear();
        ret = 0; break;
    case SYS_PS: {
        if (!vmm_user_ok(current->cr3, b, sizeof(psinfo_t), 1)) break;
        int n = 0;
        for (int i = 0; i < MAX_PROC; i++) {
            if (procs[i].state == P_FREE) continue;
            if (n++ != (int)a) continue;
            psinfo_t *p = (psinfo_t *)b;
            p->pid = procs[i].pid; p->parent = procs[i].parent; p->state = (uint32_t)procs[i].state;
            p->cpu_ticks = procs[i].cpu_ticks; memcpy(p->name, procs[i].name, 32); ret = 0; break;
        }
        break; }
    case SYS_REBOOT: HalReboot();
    case SYS_SHUTDOWN: HalPowerOff(); kprintf("\n\x1b[93mIt is now safe to turn off your computer.\x1b[0m\n"); for (;;) __asm__ volatile("cli; hlt");
    case SYS_GETTIME:
        if (!vmm_user_ok(current->cr3, a, sizeof(rtc_t), 1)) break;
        HalReadRtc((rtc_t *)a); ret = 0; break;
    case SYS_SBRK: {
        uint64_t old = current->brk, limit = 0x1F000000ULL;
        if ((int64_t)a < 0 || old > limit || a > limit - old) break;
        uint64_t nw = old + a, first = (old + 4095ULL) & ~4095ULL, pg = first;
        for (; pg < nw; pg += 4096ULL) {
            uint64_t frame = pmm_alloc();
            if (!frame) goto sbrk_rollback;
            if (vmm_map(current->cr3, pg, frame, PTE_U | PTE_W | PTE_NX)) {
                pmm_free(frame);
                goto sbrk_rollback;
            }
        }
        current->brk = nw; ret = (int64_t)old; break;
sbrk_rollback:
        for (uint64_t undo = first; undo < pg; undo += 4096ULL) vmm_unmap(current->cr3, undo);
        break; }
    case SYS_MOUSE: {
        if (!vmm_user_ok(current->cr3, a, sizeof(mouse_t), 1)) break;
        mouse_t *m = (mouse_t *)a; mouse_get(&m->x, &m->y, &m->buttons); ret = 0; break; }
    case SYS_OPEN: { char p[128]; if (user_str(p, a, sizeof p)) break; ret = vfs_open(current, p, (int)b); break; }
    case SYS_READ:
        if (!vmm_user_ok(current->cr3, b, c, 1)) break;
        ret = vfs_read(current, (int)a, (void *)b, c); break;
    case SYS_FWRITE:
        if (!vmm_user_ok(current->cr3, b, c, 0)) break;
        ret = vfs_write(current, (int)a, (const void *)b, c); break;
    case SYS_CLOSE: ret = vfs_close(current, (int)a); break;
    case SYS_SEEK: ret = vfs_seek(current, (int)a, (long long)b, (int)c); break;
    case SYS_UNLINK: { char p[128]; if (user_str(p, a, sizeof p)) break; ret = vfs_unlink(p); break; }
    case SYS_MKDIR: { char p[128]; if (user_str(p, a, sizeof p)) break; ret = vfs_mkdir(p); break; }
    case SYS_READDIR: { char p[128]; if (user_str(p, a, sizeof p) || !vmm_user_ok(current->cr3, c, sizeof(dirent_t), 1)) break;
        ret = vfs_readdir(p, (int)b, (dirent_t *)c); break; }
    case SYS_STAT: { char p[128]; if (user_str(p, a, sizeof p) || !vmm_user_ok(current->cr3, b, sizeof(dirent_t), 1)) break;
        ret = vfs_stat(p, (dirent_t *)b); break; }
    case SYS_PCIINFO: {
        if (!vmm_user_ok(current->cr3, b, sizeof(pci_info_t), 1)) break;
        const pci_info_t *pi = PciGetDevice((int)a);
        if (!pi) break;
        memcpy((void *)b, pi, sizeof *pi); ret = PciGetDeviceCount(); break; }
    case SYS_GFXINFO: {
        gfxinfo_t gi;
        if (!vmm_user_ok(current->cr3, b, sizeof gi, 1)) break;
        if (DxgkQueryAdapterStatus((int)a, &gi) != DXGK_OK) break;
        memcpy((void *)b, &gi, sizeof gi); ret = DxgkGetAdapterCount(); break; }
    case SYS_GFXPRESENT: {
        gfxpresent_t gp;
        if (!vmm_user_ok(current->cr3, a, sizeof gp, 0)) break;
        memcpy(&gp, (const void *)a, sizeof gp);
        if (gp.w <= 0 || gp.h <= 0 || gp.w > 16384 || gp.h > 16384) break;
        if (gp.x < -16384 || gp.x > 16384 || gp.y < -16384 || gp.y > 16384) break;
        if (gp.pitch < (uint32_t)gp.w * 4 || gp.pitch > (1u << 20)) break;
        if (!vmm_user_ok(current->cr3, gp.src, (uint64_t)(gp.h - 1) * gp.pitch + (uint64_t)gp.w * 4, 0)) break;
        CapNoteDisplay();
        if (console_gfx_owner_get() != current->pid) console_gfx_owner(current->pid);
        if (DxgkPresent((const void *)gp.src, gp.pitch, gp.x, gp.y, gp.w, gp.h) == DXGK_OK) ret = 0;
        break; }
    case SYS_GFXMODE: {
        gfxmode_t gm;
        DXGK_MODE dm;
        if (!vmm_user_ok(current->cr3, a, sizeof gm, 1)) break;
        memcpy(&gm, (const void *)a, sizeof gm);
        if (gm.op == GFXMODE_ENUM) {
            if (DxgkEnumDisplayModes((int)gm.adapter, gm.index, &dm) != DXGK_OK) break;
            gm.width = dm.Width; gm.height = dm.Height; gm.format = dm.Format; gm.refresh = dm.RefreshRate;
            memcpy((void *)a, &gm, sizeof gm); ret = 0;
        } else if (gm.op == GFXMODE_SET) {
            if (gm.width > 16384 || gm.height > 16384) break;
            dm.Width = gm.width; dm.Height = gm.height; dm.Format = 0; dm.RefreshRate = 0;
            if (DxgkSetDisplayMode((int)gm.adapter, &dm) != DXGK_OK) break;
            CapNoteDisplay();
            if (console_gfx_owner_get() != current->pid) console_gfx_owner(current->pid);
            ret = 0;
        } else if (gm.op == GFXMODE_RESTORE) {
            if (DxgkRestoreBootMode() == DXGK_OK) ret = 0;
        }
        break; }
    case SYS_LDR_LOAD: { char nm[128]; if (user_str(nm, a, sizeof nm)) break; ret = LdrSysLoad(nm, (uint32_t)b); break; }
    case SYS_LDR_INIT: ret = LdrSysInit(a, (uint32_t)b); break;
    case SYS_LDR_PROC:
        if (b < 0x10000) ret = LdrSysProc(a, 0, (uint32_t)b);
        else { char nm[128]; if (user_str(nm, b, sizeof nm)) break; ret = LdrSysProc(a, nm, 0); }
        break;
    case SYS_LDR_UNLOAD: ret = LdrSysUnload(a, (uint32_t)b, c, (uint32_t)d); break;
    case SYS_LDR_QUERY:
        if (a == 0) {
            if (!b) ret = LdrSysQuery(0, 0, 0, 0, 0);
            else { char nm[128]; if (user_str(nm, b, sizeof nm)) break; ret = LdrSysQuery(0, nm, 0, 0, 0); }
        } else ret = LdrSysQuery((uint32_t)a, 0, b, c, d);
        break;
    case SYS_CONCAP:
        switch (a) {
        case CONCAP_BEGIN: CapBegin(current->pid); ret = 0; break;
        case CONCAP_END:    if (CapOwnedBy(current->pid)) { CapEnd(); ret = 0; } break;
        case CONCAP_STATUS: if (CapOwnedBy(current->pid)) ret = (int64_t)CapStatus(); break;
        case CONCAP_READ:
            if (!CapOwnedBy(current->pid) || c > CAP_SIZE || !vmm_user_ok(current->cr3, b, c, 1)) break;
            ret = (int64_t)CapRead((char *)b, (size_t)c); break;
        default: break;
        }
        break;
    case SYS_KILL: ret = proc_kill((int)a, (int)b); break;
    case SYS_NTFS_INDEX_TEST: ret = NtfsRunIndexSelfTest(); break;
    case SYS_NT_IO: ret = NtIoSystemService(a); break;
    case SYS_VM_FREE: {
        if (!a || (a & 4095ULL) || !b || b > USER_LIMIT || a >= USER_LIMIT || b > USER_LIMIT - a) break;
        uint64_t span = (b + 4095ULL) & ~4095ULL;
        if (span < b || span > USER_LIMIT - a || !vmm_user_ok(current->cr3, a, span, 0)) break;
        for (uint64_t off = 0; off < span; off += 4096ULL)
            if (vmm_unmap(current->cr3, a + off)) { ret = -1; goto done; }
        ret = 0; break;
    }
    default: break;
    }
done:
    if(compat32)wow64_trace[trace_id%WOW64_TRACE_CAP].result=ret;
    r->rax = (uint64_t)ret;
}
