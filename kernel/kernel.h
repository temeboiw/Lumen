#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "../include/bootinfo.h"
#include "../include/abi.h"
#include "../include/ntio.h"

#define KERNEL_NAME "LUMEN NT prism 0.3"
#define USER_LIMIT  0x0000800000000000ULL
#define USER_STACK_TOP 0x7FFFF000ULL
#define USER_STACK_PAGES 16
#define MAX_PROC 16
#define MAX_THREADS 64
#define USER_THREAD_STACK_TOP 0x0000700000000000ULL
#define USER_THREAD_STACK_STRIDE 0x01000000ULL
#define USER_THREAD_TEB_TOP 0x00006F0000000000ULL
#define USER_THREAD_TEB_STRIDE 0x2000ULL

typedef struct regs {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t int_no, err, rip, cs, rflags, rsp, ss;
} regs_t;

/* ---- ntoskrnl: lib ---- */
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
int kstricmp(const char *, const char *);
void kprintf(const char *fmt, ...);
int DbgPrint(const char *fmt, ...);
int kvsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
void kpanic(const char *fmt, ...) __attribute__((noreturn));

/* ---- hal.dll ---- */
void HalInitializeSystem(void);
void HalEnableIrq(uint32_t irq);
void HalEndOfInterrupt(uint32_t irq);
void HalSerialWrite(char c);
void HalReadRtc(rtc_t *t);
void HalReboot(void);
void HalPowerOff(void);
uint8_t READ_PORT_UCHAR(uint16_t port);
void WRITE_PORT_UCHAR(uint16_t port, uint8_t v);
void WRITE_PORT_USHORT(uint16_t port, uint16_t v);

/* ---- bootvid.dll ---- */
void VidInitialize(const BootInfo *bi);
void VidWrite(const char *s, size_t n);
void VidClear(void);
void VidBootComplete(void);
void VidShowLogin(void);
void VidBlink(void);
void VidSetGfxOwner(int pid);
int  VidGetGfxOwner(void);
void VidGetSize(uint32_t *cols, uint32_t *rows);
void VidBigText(const char *s, int scale, uint32_t c0, uint32_t c1);
#define console_write VidWrite
#define console_clear VidClear
#define console_gfx_owner KeSetGfxOwner
#define console_gfx_owner_get VidGetGfxOwner
#define console_size VidGetSize

/* ---- ntoskrnl: arch / interrupts / input ---- */
void arch_init(void);
void tss_set_rsp0(uint64_t rsp0);
void isr_handler(regs_t *r);
void syscall_dispatch(regs_t *r);
void wow64_trace_dump(const char *reason);
extern uint64_t kernel_rsp0;
extern uint64_t user_fs_base, user_gs_base;
void syscall_entry(void);
void switch_context(uint64_t *old_sp, uint64_t new_sp);
void first_entry(void);
typedef void (*isr_fn)(void *);
int  IoConnectInterrupt(uint32_t irq, isr_fn fn, void *ctx);
void irq_dispatch(uint32_t irq);
void KbdInject(int key);
void MouseInject(int dx, int dy, int buttons);
void input_init(const BootInfo *bi);
int  kbd_available(void);
int  kbd_get(void);
void mouse_get(int32_t *x, int32_t *y, int32_t *b);
extern volatile uint64_t ticks;

/* ---- memory ---- */
void pmm_init(const BootInfo *bi);
uint64_t pmm_alloc(void);
void pmm_free(uint64_t phys);
uint64_t pmm_total_kb(void);
uint64_t pmm_free_kb(void);
#define P2V(p) ((void *)((uint64_t)(p) + HHDM_BASE))
#define PTE_P 1ULL
#define PTE_W 2ULL
#define PTE_U 4ULL
#define PTE_NOFREE (1ULL << 9)
#define PTE_PAT (1ULL << 7)
#define PTE_NX (1ULL << 63)
void vmm_init(void);
uint64_t vmm_new_space(void);
int vmm_map(uint64_t pml4, uint64_t va, uint64_t pa, uint64_t flags);
uint64_t vmm_virt_to_phys(uint64_t pml4, uint64_t va);
int vmm_user_ok(uint64_t pml4, uint64_t va, uint64_t len, int write);
int vmm_range_free(uint64_t pml4, uint64_t va, uint64_t len);
int vmm_unmap(uint64_t pml4, uint64_t va);
uint64_t vmm_unmap_phys(uint64_t pml4, uint64_t va);
void vmm_destroy(uint64_t pml4);
extern uint64_t kernel_pml4;

/* ---- processes ---- */
enum { P_FREE = 0, P_RUN, P_BLOCKED, P_ZOMBIE };
enum { W_NONE = 0, W_KEY, W_PID, W_SLEEP, W_TID };
typedef struct { int kind; int node; uint64_t size, pos; int flags; char path[96]; } fd_t;
#define MAX_FD 32
typedef struct nt_file_object nt_file_object_t;
typedef struct {
    uint32_t generation;
    uint8_t used;
    nt_file_object_t *object;
} nt_file_handle_t;
#define MAX_NT_HANDLES 32
typedef struct proc {
    int pid, parent, state, wait_kind, exit_code, wow64;
    uint64_t wait_arg, cr3, ksp, kstack_top, cpu_ticks;
    uint64_t wow64_peb, wow64_teb;
    uint32_t wow_tls_count, wow_tls_blocks[64], wow_tls_sizes[64];
    uint64_t brk;
    fd_t fds[MAX_FD];
    nt_file_handle_t nt_handles[MAX_NT_HANDLES];
    char name[32];
} proc_t;

/* A schedulable execution context is separate from its owning process.
 * Threads share the owner's address space and process resources, but have
 * independent kernel stacks, saved contexts, wait state and user FS base. */
enum { T_FREE = 0, T_RUN, T_BLOCKED, T_ZOMBIE, T_DEAD };
typedef struct thread {
    uint32_t tid, generation;
    int state, wait_kind;
    uint64_t wait_arg, wait_deadline, ksp, kstack_top, fs_base, start_arg, cpu_ticks;
    uint64_t user_stack_base, user_stack_size;
    uint64_t wow64_teb, wow64_tls_vector, native_teb, gs_base;
    uint32_t wow_tls_count, wow_tls_blocks[64], wow_tls_sizes[64];
    int exit_code, detached;
    proc_t *process;
} thread_t;
extern proc_t *current;
extern proc_t procs[MAX_PROC];
extern thread_t *current_thread;
extern thread_t threads[MAX_THREADS];
extern uint64_t user_thread_arg;
int proc_thread_create(uint64_t entry, uint64_t arg, uint64_t stack_size, uint64_t return_stub);
void proc_thread_reap_deferred(void);
void proc_boot_user_entry(void);
int proc_thread_wait(uint32_t tid, uint64_t timeout_ms);
int proc_thread_close(uint32_t tid);
int64_t proc_thread_query(uint32_t handle);
void proc_thread_exit(int code) __attribute__((noreturn));
void proc_init(void);
int  proc_spawn(const char *cmdline, int parent);
void proc_exit(int code) __attribute__((noreturn));
void schedule(void);
void proc_block(int kind, uint64_t arg);
int  proc_wait(int pid);
void proc_reap_orphans(void);
int  proc_count(void);
int  proc_alive(int pid);
int  proc_kill(int pid, int code);
const BootInfo *boot_info(void);
/* console capture (lib.c): output of the capture owner's descendants is queued for the owner instead of drawn */
#define CAP_SIZE 16384u
void CapBegin(int owner_pid);
void CapEnd(void);
int  CapOwnedBy(int pid);
int  CapWants(void);                       /* capture is on and the running process is a descendant of its owner */
void CapPut(const char *s, size_t n);
size_t CapRead(char *dst, size_t max);
unsigned CapStatus(void);
void CapNoteDisplay(void);
void CapNoteCtrlC(void);
/* run-time loader (kernel/ldr.c) */
void LdrInitProcess(proc_t *p, int wow, uint64_t exe_base, const char *exe_name);
int LdrMapProcessImage(proc_t *p, const uint8_t *image, uint64_t fsz, const char *exe_name, uint64_t *entry);
int64_t LdrSysLoad(const char *name, uint32_t flags);
int64_t LdrSysInit(uint64_t out, uint32_t max);
int64_t LdrSysProc(uint64_t base, const char *name, uint32_t ord);
int64_t LdrSysUnload(uint64_t base, uint32_t mode, uint64_t out, uint32_t max);
int64_t LdrSysQuery(uint32_t mode, const char *name, uint64_t v, uint64_t buf, uint64_t cap);
int ProcStaticDll64(int index, const char **name, uint64_t *base);   /* proc.c: DLLs bound at process creation */

/* ---- file system: writable RAM disk populated from the boot volume ---- */
void vfs_init_boot(const BootInfo *bi);
int NtfsInitializeVolumes(void);
int NtfsIsMounted(void);
int NtfsCreatePath(const char *path,int directory);
int NtfsDeletePath(const char *path);
int NtfsRenamePath(const char *old_path,const char *new_path,int replace);
int NtfsSetEndOfFile(const char *path,uint64_t size);
int vfs_rename(const char *old_path,const char *new_path,int replace);
int vfs_set_eof(const char *path,uint64_t size);
long long NtfsReadFile(const char *path, uint64_t offset, void *buffer, uint64_t length);
long long NtfsWriteFile(const char *path, uint64_t offset, const void *buffer, uint64_t length);
int NtfsGetFileInfo(const char *path, uint64_t *size, int *is_directory);
int NtfsReadDirectory(const char *path, int index, dirent_t *out);
int NtfsGetDirectoryCount(const char *path, int *count);
int NtfsInsertDirectoryEntry(const char *directory, const char *child);
int NtfsDeleteDirectoryEntry(const char *directory, const char *child);
int NtfsInsertDirectoryEntryRef(uint64_t directory_reference, uint64_t child_reference);
int NtfsDeleteDirectoryEntryRef(uint64_t directory_reference, uint64_t child_reference);
int NtfsRunIndexSelfTest(void);
int  vfs_open(proc_t *p, const char *path, int flags);
long long vfs_read(proc_t *p, int fd, void *buf, uint64_t n);
long long vfs_write(proc_t *p, int fd, const void *buf, uint64_t n);
int  vfs_close(proc_t *p, int fd);
int  vfs_unlink(const char *path);
int  vfs_mkdir(const char *path);
int  vfs_readdir(const char *path, int idx, dirent_t *out);
int  vfs_stat(const char *path, dirent_t *out);
long long vfs_read_all(const char *path, void *buf, uint64_t max);
long long vfs_seek(proc_t *p, int fd, long long off, int whence);   /* new file position, or -1 */
int64_t NtIoSystemService(uint64_t user_request);
void NtIoCloseProcess(proc_t *p);
int NtIoRunSelfTest(void);

/* ---- GPU stack phase 1: PCI, pool, I/O space (driver-facing part lives in include/ntddk.h) ---- */
#include "../include/ntddk.h"
uint32_t HalPciReadConfig(uint32_t bus, uint32_t dev, uint32_t fn, uint32_t off, uint32_t size);
void HalPciWriteConfig(uint32_t bus, uint32_t dev, uint32_t fn, uint32_t off, uint32_t size, uint32_t val);
#define PTE_PWT (1ULL << 3)
#define PTE_PCD (1ULL << 4)
uint64_t pmm_alloc_contig(uint64_t npages, uint64_t max_phys);
void pmm_free_contig(uint64_t phys, uint64_t npages);
void MmInitializeSystem(void);
void PciInitializeSystem(void);
#include "../include/dxgkrnl.h"      /* GPU stack phase 2: display port */
