#include "kernel.h"
#include "../include/pe.h"
#include "../include/wow64.h"

proc_t procs[MAX_PROC];
thread_t threads[MAX_THREADS];
proc_t *current;
thread_t *current_thread;
uint64_t user_fs_base, user_gs_base;
#define KSTACK_BASE 0xFFFFB00000000000ULL
#define KSTACK_STRIDE 0x10000ULL
#define KSTACK_PAGES 4ULL
static uint64_t kstack_tops[MAX_THREADS];
static int next_pid = 1;
static uint32_t thread_generation[MAX_THREADS];
static uint8_t thread_stack_reap_pending[MAX_THREADS];
static int boot_handoff_done;
void proc_boot_user_entry(void) {
    if (boot_handoff_done || !current) return;
    if (!kstricmp(current->name, "winlogon.exe")) {
        boot_handoff_done = 1;
        VidBootComplete();
    }
}

static int kernel_stack_reserve_slot(void) {
    uint32_t index = (uint32_t)((KSTACK_BASE >> 39) & 511);
    uint64_t *root = (uint64_t *)P2V(kernel_pml4);
    if (root[index] & PTE_P) return (root[index] & PTE_PAT) ? -1 : 0;
    uint64_t page = pmm_alloc();
    if (!page) return -1;
    root[index] = page | PTE_P | PTE_W;
    return 0;
}

/* Each kernel thread gets four mapped stack pages bracketed by unmapped guard pages.
   The PML4 slot is primed before the first process is created so every process
   address space shares the same supervisor-only kernel-stack mapping. */
static uint64_t kernel_stack_allocate(uint32_t slot) {
    if (slot >= MAX_THREADS) return 0;
    if (kstack_tops[slot]) return kstack_tops[slot];
    uint64_t base = KSTACK_BASE + (uint64_t)slot * KSTACK_STRIDE;
    uint64_t stack = base + 4096;
    uint64_t top = stack + KSTACK_PAGES * 4096;
    if (!vmm_range_free(kernel_pml4, base, (KSTACK_PAGES + 2) * 4096)) return 0;
    uint64_t mapped = 0;
    for (; mapped < KSTACK_PAGES * 4096; mapped += 4096) {
        uint64_t frame = pmm_alloc();
        if (!frame) break;
        if (vmm_map(kernel_pml4, stack + mapped, frame, PTE_W | PTE_NX)) {
            pmm_free(frame);
            break;
        }
    }
    if (mapped != KSTACK_PAGES * 4096) {
        while (mapped) { mapped -= 4096; vmm_unmap(kernel_pml4, stack + mapped); }
        return 0;
    }
    kstack_tops[slot] = top;
    return top;
}

typedef struct {
    uint64_t exception_list, stack_base, stack_limit, subsystem_tib;
    uint64_t fiber_data, arbitrary_user, self, environment;
    uint64_t client_process, client_thread, active_rpc, tls_pointer, peb;
    uint32_t last_error;
} native_teb_prefix_t;

static int native_teb_create(uint64_t cr3, uint64_t teb, uint64_t stack_base,
                             uint64_t stack_top, uint32_t pid, uint32_t tid) {
    if (!teb || teb >= USER_LIMIT || vmm_virt_to_phys(cr3, teb) ||
        vmm_virt_to_phys(cr3, teb + 4096)) return -1;
    if (!vmm_range_free(cr3, teb, 0x2000)) return -1;
    uint64_t frames[2] = {0, 0};
    for (int i = 0; i < 2; i++) {
        frames[i] = pmm_alloc();
        if (!frames[i] || vmm_map(cr3, teb + (uint64_t)i * 4096,
                                  frames[i], PTE_U | PTE_W | PTE_NX)) {
            if (frames[i]) pmm_free(frames[i]);
            for (int j = 0; j < i; j++) vmm_unmap(cr3, teb + (uint64_t)j * 4096);
            return -1;
        }
        memset(P2V(frames[i]), 0, 4096);
    }
    native_teb_prefix_t t;
    memset(&t, 0, sizeof t);
    t.exception_list = UINT64_MAX;
    t.stack_base = stack_top;
    t.stack_limit = stack_base;
    t.self = teb;
    t.client_process = pid;
    t.client_thread = tid;
    memcpy(P2V(frames[0]), &t, sizeof t);
    return 0;
}

static void thread_release_user_resources(thread_t *t) {
    if (!t || !t->process) return;
    uint64_t cr3 = t->process->cr3;
    if (t->user_stack_size)
        for (uint64_t off = 0; off < t->user_stack_size; off += 4096)
            vmm_unmap(cr3, t->user_stack_base + off);
    if (t->wow64_teb)
        for (uint64_t off = 0; off < 0x2000; off += 4096) vmm_unmap(cr3, t->wow64_teb + off);
    if (t->wow64_tls_vector) vmm_unmap(cr3, t->wow64_tls_vector);
    if (t->native_teb)
        for (uint64_t off = 0; off < 0x2000; off += 4096) vmm_unmap(cr3, t->native_teb + off);
    for (uint32_t i = 0; i < t->wow_tls_count && i < 64; i++)
        if (t->wow_tls_blocks[i])
            for (uint32_t off = 0; off < t->wow_tls_sizes[i]; off += 4096)
                vmm_unmap(cr3, (uint64_t)t->wow_tls_blocks[i] + off);
    t->user_stack_base = t->user_stack_size = 0;
    t->wow64_teb = t->wow64_tls_vector = t->native_teb = t->gs_base = 0;
    t->wow_tls_count = 0;
    memset(t->wow_tls_blocks, 0, sizeof t->wow_tls_blocks);
    memset(t->wow_tls_sizes, 0, sizeof t->wow_tls_sizes);
}

static void idle_thread_entry(void) {
    proc_thread_reap_deferred();
    for (;;) {
        __asm__ volatile("sti; hlt" ::: "memory");
        schedule();
    }
}
void proc_thread_reap_deferred(void) {
    for (int i = 1; i < MAX_THREADS; i++) {
        thread_t *t = &threads[i];
        if (!thread_stack_reap_pending[i] || t == current_thread) continue;
        thread_stack_reap_pending[i] = 0;
        thread_release_user_resources(t);
        t->process = 0;
        t->state = T_FREE;
        t->detached = 0;
    }
}

static int thread_runnable(thread_t *t) {
    if (!t || !t->process || t->process->state == P_ZOMBIE) return 0;
    switch (t->state) {
    case T_RUN: return 1;
    case T_BLOCKED:
        if (t->wait_kind == W_KEY) return kbd_available();
        if (t->wait_kind == W_SLEEP) return ticks >= t->wait_arg;
        if (t->wait_kind == W_PID) {
            for (int i = 1; i < MAX_PROC; i++)
                if (procs[i].state != P_FREE && procs[i].pid == (int)t->wait_arg)
                    return procs[i].state == P_ZOMBIE;
            return 1;
        }
        if (t->wait_kind == W_TID) {
            uint32_t handle = (uint32_t)t->wait_arg;
            uint32_t id = handle & 63u, generation = handle >> 6;
            if (id && id < MAX_THREADS && threads[id].generation == generation &&
                (threads[id].state == T_FREE || threads[id].state == T_DEAD ||
                 (threads[id].process == t->process && threads[id].state == T_ZOMBIE))) return 1;
            return t->wait_deadline && ticks >= t->wait_deadline;
        }
        return 1;
    default: return 0;
    }
}

void proc_init(void) {
    memset(procs, 0, sizeof procs);
    memset(threads, 0, sizeof threads);
    procs[0].pid = 0; procs[0].state = P_RUN; procs[0].cr3 = kernel_pml4;
    memcpy(procs[0].name, "idle", 5);
    thread_t *t = &threads[0];
    t->tid = 0; t->state = T_RUN; t->process = &procs[0];
    if (kernel_stack_reserve_slot() || !kernel_stack_allocate(0)) kpanic("Ps: cannot allocate guarded idle kernel stack");
    t->kstack_top = kstack_tops[0];
    uint64_t *ik = (uint64_t *)t->kstack_top;
    --ik;                                      /* keep the initial C entry stack 8 mod 16 */
    *--ik = (uint64_t)idle_thread_entry;
    for (int i = 0; i < 8; i++) *--ik = 0;
    t->ksp = (uint64_t)ik;
    procs[0].kstack_top = t->kstack_top;
    current = &procs[0]; current_thread = t;
    user_fs_base = user_gs_base = 0;
    tss_set_rsp0(t->kstack_top);
}

int proc_alive(int pid) {
    for (int i = 1; i < MAX_PROC; i++) if (procs[i].state != P_FREE && procs[i].pid == pid) return 1;
    return 0;
}
int proc_count(void) { int n = 0; for (int i = 0; i < MAX_PROC; i++) if (procs[i].state != P_FREE) n++; return n; }

void schedule(void) {
    thread_t *prev = current_thread, *next = &threads[0];
    int start = prev ? (int)(prev - threads) : 0;
    for (int k = 1; k <= MAX_THREADS; k++) {
        int i = (start + k) % MAX_THREADS;
        if (i == 0) continue;
        if (thread_runnable(&threads[i])) { next = &threads[i]; break; }
    }
    if (next == prev) return;
    if (next->state == T_BLOCKED) { next->state = T_RUN; next->wait_kind = W_NONE; next->wait_deadline = 0; }
    current_thread = next;
    current = next->process;
    if (next->process->cr3 != prev->process->cr3)
        __asm__ volatile("mov %0,%%cr3" :: "r"(next->process->cr3) : "memory");
    tss_set_rsp0(next->kstack_top);
    user_fs_base = next->fs_base;
    user_gs_base = next->gs_base;
    user_thread_arg = next->start_arg;
    __asm__ volatile("wrmsr" :: "c"(0xC0000100u), "a"((uint32_t)next->fs_base), "d"((uint32_t)(next->fs_base >> 32)));
    __asm__ volatile("wrmsr" :: "c"(0xC0000101u), "a"((uint32_t)next->gs_base), "d"((uint32_t)(next->gs_base >> 32)));
    switch_context(&prev->ksp, next->ksp);
    proc_thread_reap_deferred();
}

void proc_block(int kind, uint64_t arg) {
    current_thread->wait_kind = kind;
    current_thread->wait_arg = arg;
    current_thread->state = T_BLOCKED;
    schedule();
}

static void reap(proc_t *p) {
    NtIoCloseProcess(p);
    for (int i = 1; i < MAX_THREADS; i++)
        if (threads[i].process == p) memset(&threads[i], 0, sizeof threads[i]);
    vmm_destroy(p->cr3);
    memset(p, 0, sizeof *p);
}
void proc_reap_orphans(void) {
    for (int i = 1; i < MAX_PROC; i++)
        if (procs[i].state == P_ZOMBIE && procs[i].parent == 0) reap(&procs[i]);
}
int proc_wait(int pid) {
    proc_t *p = 0;
    for (int i = 1; i < MAX_PROC; i++)
        if (procs[i].state != P_FREE && procs[i].pid == pid && procs[i].parent == current->pid) p = &procs[i];
    if (!p) return -1;
    while (p->state != P_ZOMBIE) proc_block(W_PID, (uint64_t)pid);
    int code = p->exit_code;
    reap(p);
    return code;
}

void proc_exit(int code) {
    NtIoCloseProcess(current);
    if(current&&current->wow64){
        DbgPrint("\nWOW64 EXIT: pid=%d image=%s code=%d hex=%x caller=%lx\n",
                 current->pid,current->name,code,(uint32_t)code,
                 (uint64_t)(uintptr_t)__builtin_return_address(0));
        wow64_trace_dump("process exit");
    }
    if (console_gfx_owner_get() == current->pid) console_gfx_owner(0);
    current->exit_code = code; current->state = P_ZOMBIE;
    for (int i = 1; i < MAX_THREADS; i++)
        if (threads[i].process == current) threads[i].state = T_DEAD;
    for (int i = 1; i < MAX_PROC; i++) if (procs[i].state != P_FREE && procs[i].parent == current->pid) procs[i].parent = 0;
    schedule();
    for (;;) __asm__ volatile("hlt");
}

/* Terminate another process (taskkill / Ctrl+C in the desktop's Command Prompt). Safe without an IPI because there
 * is one CPU and the victim is not the running process: marking it a zombie is enough, thread_runnable() never
 * schedules a zombie's threads again, and the parent's wait (or the orphan reaper) frees its address space. */
int proc_kill(int pid, int code) {
    proc_t *p = 0;
    for (int i = 1; i < MAX_PROC; i++)
        if (procs[i].state != P_FREE && procs[i].pid == pid) { p = &procs[i]; break; }
    if (!p || p == current || p->state == P_ZOMBIE) return -1;
    if (!strcmp(p->name, "smss.exe")) return -1;              /* the session manager restarts the desktop; keep it alive */
    if (console_gfx_owner_get() == p->pid) console_gfx_owner(0);
    NtIoCloseProcess(p);
    for (int i = 1; i < MAX_THREADS; i++)
        if (threads[i].process == p) threads[i].state = T_DEAD;
    for (int i = 1; i < MAX_PROC; i++) if (procs[i].state != P_FREE && procs[i].parent == p->pid) procs[i].parent = 0;
    p->exit_code = code; p->state = P_ZOMBIE;
    return 0;
}

int proc_thread_create(uint64_t entry, uint64_t arg, uint64_t stack_size, uint64_t return_stub) {
    if (!current || current->state != P_RUN) return -1;
    int wow = current->wow64 != 0;
    uint64_t user_limit = wow ? 0x80000000ULL : USER_LIMIT;
    if (!entry || !return_stub || entry >= user_limit || return_stub >= user_limit ||
        (wow && arg > UINT32_MAX)) return -1;
    if (stack_size < 16384 || stack_size > 8u * 1024u * 1024u) return -1;
    stack_size = (stack_size + 4095) & ~4095ULL;
    if (!vmm_user_ok(current->cr3, entry, 1, 0) ||
        !vmm_user_ok(current->cr3, return_stub, 1, 0)) return -1;
    int slot = -1;
    for (int i = 1; i < MAX_THREADS; i++)
        if ((threads[i].state == T_FREE || threads[i].state == T_DEAD) &&
            !thread_stack_reap_pending[i]) { slot = i; break; }
    if (slot < 0) return -2;
    if (!kernel_stack_allocate((uint32_t)slot)) return -2;
    uint64_t stack_top = wow
        ? (uint64_t)WOW64_THREAD_STACK_TOP - (uint64_t)slot * WOW64_THREAD_STACK_STRIDE
        : USER_THREAD_STACK_TOP - (uint64_t)slot * USER_THREAD_STACK_STRIDE;
    uint64_t stack_base = stack_top - stack_size;
    if (stack_base < 4096 || !vmm_range_free(current->cr3, stack_base - 4096, stack_size + 4096)) return -3;
    uint64_t mapped = 0;
    for (; mapped < stack_size; mapped += 4096) {
        uint64_t page = pmm_alloc();
        if (!page || vmm_map(current->cr3, stack_base + mapped, page, PTE_U | PTE_W | PTE_NX)) {
            if (page) pmm_free(page);
            while (mapped) { mapped -= 4096; vmm_unmap(current->cr3, stack_base + mapped); }
            return -3;
        }
        memset(P2V(page), 0, 4096);
    }
    uint64_t user_sp = wow ? stack_top - 8 : stack_top - 40;
    if (!vmm_user_ok(current->cr3, user_sp, wow ? 8 : 40, 1)) {
        for (uint64_t off = 0; off < stack_size; off += 4096) vmm_unmap(current->cr3, stack_base + off);
        return -3;
    }
    uint32_t generation = (thread_generation[slot] + 1) & 0x003FFFFFu;
    if (!generation) generation = 1;
    uint64_t teb = 0;
    uint32_t tls_vector = 0, thread_tls_blocks[64] = {0}, thread_tls_sizes[64] = {0};
    uint64_t native_teb = 0;
    if (wow) {
        teb = (uint64_t)WOW64_THREAD_TEB_BASE - (uint64_t)slot * WOW64_THREAD_TEB_STRIDE;
        tls_vector = WOW64_THREAD_TLS_BASE - (uint32_t)slot * 4096;
        uint32_t thread_id = (generation << 6) | (uint32_t)slot;
        if (Wow64CreateThreadTeb(current->cr3, (uint32_t)teb, tls_vector,
                                 (uint32_t)stack_base, (uint32_t)stack_top, current, thread_id,
                                 thread_tls_blocks, thread_tls_sizes)) {
            for (uint64_t off = 0; off < stack_size; off += 4096) vmm_unmap(current->cr3, stack_base + off);
            return -3;
        }
    } else {
        native_teb = USER_THREAD_TEB_TOP - (uint64_t)slot * USER_THREAD_TEB_STRIDE;
        uint32_t thread_id = (generation << 6) | (uint32_t)slot;
        if (native_teb_create(current->cr3, native_teb, stack_base, stack_top,
                              (uint32_t)current->pid, thread_id)) {
            for (uint64_t off = 0; off < stack_size; off += 4096) vmm_unmap(current->cr3, stack_base + off);
            return -3;
        }
    }
    thread_t *t = &threads[slot];
    thread_generation[slot] = generation;
    memset(t, 0, sizeof *t);
    t->tid = (uint32_t)slot;
    t->generation = generation;
    t->state = T_RUN;
    t->process = current;
    t->start_arg = arg;
    t->fs_base = teb;
    t->user_stack_base = stack_base;
    t->user_stack_size = stack_size;
    t->wow64_teb = teb;
    t->wow64_tls_vector = tls_vector;
    t->native_teb = native_teb;
    t->gs_base = native_teb;
    if (wow) {
        t->wow_tls_count = current->wow_tls_count;
        memcpy(t->wow_tls_blocks, thread_tls_blocks, sizeof thread_tls_blocks);
        memcpy(t->wow_tls_sizes, thread_tls_sizes, sizeof thread_tls_sizes);
    }
    t->kstack_top = kstack_tops[slot];
    if (wow) {
        uint32_t ret32 = (uint32_t)return_stub, arg32 = (uint32_t)arg;
        memcpy((void *)(uintptr_t)user_sp, &ret32, 4);
        memcpy((void *)(uintptr_t)(user_sp + 4), &arg32, 4);
    } else memcpy((void *)(uintptr_t)user_sp, &return_stub, 8);
    uint64_t *k = (uint64_t *)t->kstack_top;
    *--k = wow ? 0x3B : 0x1B;
    *--k = user_sp;
    *--k = 0x202;
    *--k = wow ? 0x43 : 0x23;
    *--k = entry;
    *--k = (uint64_t)first_entry;
    for (int i = 0; i < 8; i++) *--k = 0;
    t->ksp = (uint64_t)k;
    return (int)((generation << 6) | (uint32_t)slot);
}

static thread_t *thread_from_handle(uint32_t handle) {
    uint32_t slot = handle & 63u, generation = handle >> 6;
    if (!slot || slot >= MAX_THREADS || !generation) return 0;
    thread_t *t = &threads[slot];
    if (t->generation != generation || t->process != current || t->detached ||
        t->state == T_FREE || t->state == T_DEAD) return 0;
    return t;
}

int proc_thread_wait(uint32_t handle, uint64_t timeout_ms) {
    thread_t *target = thread_from_handle(handle);
    if (!target || target == current_thread) return -1;
    if (target->state == T_DEAD || target->state == T_FREE) return -1;
    if (target->state != T_ZOMBIE && timeout_ms == 0) return -2;
    uint64_t deadline = (timeout_ms == UINT64_MAX || timeout_ms == 0xFFFFFFFFu) ? 0 : ticks + (timeout_ms + 9) / 10;
    while (target->state != T_ZOMBIE) {
        if (target->state == T_FREE || target->state == T_DEAD ||
            target->generation != (handle >> 6)) return -1;
        current_thread->wait_kind = W_TID;
        current_thread->wait_arg = handle;
        current_thread->wait_deadline = deadline;
        current_thread->state = T_BLOCKED;
        schedule();
        if (deadline && ticks >= deadline && target->state != T_ZOMBIE) return -2;
    }
    return 0;
}

int proc_thread_close(uint32_t handle) {
    thread_t *t = thread_from_handle(handle);
    if (!t || t == current_thread) return -1;
    if (t->state == T_ZOMBIE) {
        t->state = T_DEAD;
        thread_release_user_resources(t);
        t->process = 0;
        t->state = T_FREE;
        return 0;
    }
    if (t->state == T_RUN || t->state == T_BLOCKED) { t->detached = 1; return 0; }
    return -1;
}
int64_t proc_thread_query(uint32_t handle) {
    thread_t *t = thread_from_handle(handle);
    if (!t) return -1;
    return (t->state == T_ZOMBIE || t->state == T_DEAD) ? (uint32_t)t->exit_code : 259;
}

void proc_thread_exit(int code) {
    thread_t *t = current_thread;
    proc_t *owner = current;
    if (!t || !owner || t == &threads[0]) for (;;) __asm__ volatile("cli; hlt");
    t->exit_code = code;
    t->state = t->detached ? T_DEAD : T_ZOMBIE;
    if (t->detached) thread_stack_reap_pending[t->tid] = 1;
    int live = 0;
    for (int i = 1; i < MAX_THREADS; i++)
        if (threads[i].process == owner &&
            (threads[i].state == T_RUN || threads[i].state == T_BLOCKED)) { live = 1; break; }
    if (!live) {
        owner->exit_code = code;
        owner->state = P_ZOMBIE;
        for (int i = 1; i < MAX_PROC; i++)
            if (procs[i].state != P_FREE && procs[i].parent == owner->pid) procs[i].parent = 0;
        if (console_gfx_owner_get() == owner->pid) console_gfx_owner(0);
    }
    schedule();
    for (;;) __asm__ volatile("cli; hlt");
}

static void copy_to_space(uint64_t pml4, uint64_t va, const void *src, uint64_t n) {
    const uint8_t *s = src;
    while (n) {
        uint64_t pa = vmm_virt_to_phys(pml4, va), chunk = 4096 - (va & 0xFFF);
        if (chunk > n) chunk = n;
        memcpy((uint8_t *)P2V(pa), s, chunk);
        va += chunk; s += chunk; n -= chunk;
    }
}

static uint8_t spawn_buf[8 << 20];   /* scratch for reading an executable (syscalls are not preemptible) */

static const char *base_name(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1; return b; }

int proc_spawn(const char *cmdline, int parent) {
    char buf[256]; char *argv[9]; int argc = 0;
    size_t len = strlen(cmdline); if (len > 255) len = 255;
    memcpy(buf, cmdline, len); buf[len] = 0;
    for(char*p=buf;*p&&argc<8;){
        while(*p==' '||*p=='\t')p++;
        if(!*p)break;
        if(*p=='"'){
            p++;argv[argc++]=p;
            while(*p&&*p!='"')p++;
            if(*p)*p++=0;
        }else{
            argv[argc++]=p;
            while(*p&&*p!=' '&&*p!='\t')p++;
            if(*p)*p++=0;
        }
    }
    if (!argc) return -1;

    /* program lookup like CreateProcess: as given, + ".exe", then C:\Windows\System32 */
    char path[128]; long long fsz = -1;
    for (int attempt = 0; attempt < 4 && fsz < 0; attempt++) {
        const char *pre = attempt >= 2 ? "/Windows/System32/" : "", *suf = (attempt & 1) ? ".exe" : "";
        if (strlen(pre) + strlen(argv[0]) + strlen(suf) >= sizeof path) continue;
        size_t o = 0; for (const char *q = pre; *q; q++) path[o++] = *q;
        for (const char *q = argv[0]; *q; q++) path[o++] = *q;
        for (const char *q = suf; *q; q++) path[o++] = *q;
        path[o] = 0;
        fsz = vfs_read_all(path, spawn_buf, sizeof spawn_buf);
    }
    if (fsz < 0) return -1;

    /* Detect x86 PE32 explicitly before the PE32+ loader sees the file.
     * This keeps 32-bit Windows images on the SysWOW64 path and avoids
     * interpreting 32-bit headers/thunks as 64-bit structures. */
    wow64_image_info_t wow_info;
    wow64_image_kind_t image_kind = Wow64InspectImage(spawn_buf, (uint64_t)fsz, &wow_info);
    if (image_kind == WOW64_IMAGE_INVALID) return -2;
    int is_wow64 = (image_kind == WOW64_IMAGE_PE32);

    int slot = -1;
    for (int i = 1; i < MAX_PROC; i++) if (procs[i].state == P_FREE) { slot = i; break; }
    if (slot < 0) return -3;
    uint64_t cr3 = vmm_new_space();
    if (!cr3) return -4;
    uint64_t entry;
    int rc;
    uint64_t wow_peb = 0, wow_teb = 0;
    procs[slot].cr3 = cr3; /* unified loader needs the target address space before process publication */
    if (is_wow64) {
        char win_path[160] = "C:\\Windows\\System32\\";
        size_t wp = strlen(win_path), wn = strlen(base_name(path));
        if (wp + wn >= sizeof win_path) { vmm_destroy(cr3); return -2; }
        memcpy(win_path + wp, base_name(path), wn + 1);
        rc = Wow64LoadProcess(cr3, spawn_buf, (uint64_t)fsz, &wow_info, &entry, win_path, cmdline, &wow_peb, &wow_teb);
    } else {
        rc = LdrMapProcessImage(&procs[slot], spawn_buf, (uint64_t)fsz, base_name(path), &entry);
    }
    if (rc) { if (is_wow64 && rc == -5) DbgPrint("SysWOW64: process image or one of its x86 DLL imports could not be loaded\n"); vmm_destroy(cr3); return rc == -4 ? -4 : (rc == -5 ? -6 : -2); }
    uint64_t user_stack_base = USER_STACK_TOP - USER_STACK_PAGES * 4096ULL;
    uint64_t user_stack_guard = user_stack_base - 4096ULL;
    if (!vmm_range_free(cr3, user_stack_guard, (USER_STACK_PAGES + 1ULL) * 4096ULL)) { vmm_destroy(cr3); return -4; }
    for (int i = 1; i <= USER_STACK_PAGES; i++) {
        uint64_t f = pmm_alloc();
        if (!f) { vmm_destroy(cr3); return -4; }
        if (vmm_map(cr3, USER_STACK_TOP - (uint64_t)i * 4096ULL, f, PTE_U | PTE_W | PTE_NX)) {
            pmm_free(f); vmm_destroy(cr3); return -4;
        }
    }
    /* argv on the user stack: [argc][argv...][NULL], strings above */
    uint64_t sp = USER_STACK_TOP - 16;
    if (is_wow64) {
        /* PE32 Windows entrypoints are entered without argc/argv. */
        uint32_t startup[2] = {0, 0};
        sp = USER_STACK_TOP - sizeof startup;
        copy_to_space(cr3, sp, startup, sizeof startup);
    } else {
        uint64_t av[9];
        for (int i = argc - 1; i >= 0; i--) {
            size_t l = strlen(argv[i]) + 1; sp -= l;
            copy_to_space(cr3, sp, argv[i], l); av[i] = sp;
        }
        av[argc] = 0;
        sp &= ~15ULL;
        sp -= 8 * (uint64_t)(argc + 1);
        copy_to_space(cr3, sp, av, 8 * (uint64_t)(argc + 1));
        sp -= 8; uint64_t ac = (uint64_t)argc;
        copy_to_space(cr3, sp, &ac, 8);
    }

    int ti = -1;
    for (int i = 1; i < MAX_THREADS; i++)
        if ((threads[i].state == T_FREE || threads[i].state == T_DEAD) &&
            !thread_stack_reap_pending[i]) { ti = i; break; }
    if (ti < 0) { vmm_destroy(cr3); return -3; }
    uint64_t kernel_stack_top = kernel_stack_allocate((uint32_t)ti);
    if (!kernel_stack_top) { vmm_destroy(cr3); return -3; }
    proc_t *p = &procs[slot];
    memset(p, 0, sizeof *p);
    p->pid = next_pid++; p->parent = parent; p->cr3 = cr3; p->brk = 0x10000000ULL; p->wow64 = is_wow64; p->wow64_peb = wow_peb; p->wow64_teb = wow_teb;
    if (is_wow64) Wow64CaptureTls(p);
    {   /* run-time loader bookkeeping: EXE + the DLLs bound at creation */
        uint64_t exe_base = 0;
        if (!is_wow64) { const IMAGE_NT_HEADERS64 *xnt = (const IMAGE_NT_HEADERS64 *)(spawn_buf + ((const IMAGE_DOS_HEADER *)spawn_buf)->e_lfanew); exe_base = xnt->OptionalHeader.ImageBase; }
        LdrInitProcess(p, is_wow64, exe_base, base_name(path));
    }
    const char *bn = base_name(path);
    size_t nl = strlen(bn); if (nl > 31) nl = 31;
    memcpy(p->name, bn, nl);
    thread_t *t = &threads[ti];
    uint32_t generation = (thread_generation[ti] + 1) & 0x003FFFFFu;
    if (!generation) generation = 1;
    thread_generation[ti] = generation;
    uint64_t native_teb = 0;
    if (!is_wow64) {
        native_teb = USER_THREAD_TEB_TOP - (uint64_t)ti * USER_THREAD_TEB_STRIDE;
        if (native_teb_create(cr3, native_teb,
                USER_STACK_TOP - USER_STACK_PAGES * 4096ULL, USER_STACK_TOP,
                (uint32_t)p->pid, (generation << 6) | (uint32_t)ti)) {
            vmm_destroy(cr3); memset(p, 0, sizeof *p); return -4;
        }
    }
    memset(t, 0, sizeof *t);
    t->tid = (uint32_t)ti; t->generation = generation;
    t->state = T_RUN; t->process = p;
    t->kstack_top = kernel_stack_top;
    t->fs_base = is_wow64 ? wow_teb : 0;
    t->native_teb = native_teb; t->gs_base = native_teb;
    if (is_wow64) Wow64SetTebClientId(cr3, (uint32_t)wow_teb, (uint32_t)p->pid,
                                      (generation << 6) | (uint32_t)ti);
    uint64_t *k = (uint64_t *)t->kstack_top;
    *--k = is_wow64 ? 0x3B : 0x1B; *--k = sp; *--k = 0x202; *--k = is_wow64 ? 0x43 : 0x23; *--k = entry;
    *--k = (uint64_t)first_entry;
    for (int i = 0; i < 8; i++) *--k = 0;      /* rbp rbx rdi rsi r12-r15 (see switch_context) */
    t->ksp = (uint64_t)k;
    p->kstack_top = t->kstack_top;
    p->ksp = t->ksp;
    p->state = P_RUN;
    return p->pid;
}
