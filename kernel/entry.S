.intel_syntax noprefix
/* ntoskrnl.exe low-level code (Microsoft x64 calling convention: rcx, rdx, r8, r9 + 32 bytes shadow space). */
.text

.global KiSystemStartup
KiSystemStartup:
    cli
    lea rsp, [rip + boot_stack_top]
    xor ebp, ebp
    sub rsp, 32
    call KiMain            /* rcx = BootInfo* from the boot manager */
1:  hlt
    jmp 1b

.macro ISR_NOERR n
isr\n:
    push 0
    push \n
    jmp isr_common
.endm
.macro ISR_ERR n
isr\n:
    push \n
    jmp isr_common
.endm

.irp n,0,1,2,3,4,5,6,7,9,15,16,18,19,20,22,23,24,25,26,27,28,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47
ISR_NOERR \n
.endr
.irp n,8,10,11,12,13,14,17,21,29,30
ISR_ERR \n
.endr

isr_common:
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rcx, rsp
    cld
    sub rsp, 32
    call isr_handler
    add rsp, 32
isr_return:
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16
    iretq

/* SYSCALL entry: build an interrupt-style frame on the process kernel stack. */
.global isr128
.global syscall_entry
ISR_NOERR 128
syscall_entry:
    mov [rip + user_rsp_save], rsp
    mov rsp, [rip + kernel_rsp0]
    push 0x1B
    push qword ptr [rip + user_rsp_save]
    push r11
    push 0x23
    push rcx
    push 0
    push 0x80
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rcx, rsp
    cld
    sub rsp, 32
    call syscall_dispatch
    add rsp, 32
    jmp isr_return

/* switch_context(old_sp in rcx, new_sp in rdx): saves the Win64 callee-saved registers */
.global switch_context
switch_context:
    push rbp
    push rbx
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15
    mov [rcx], rsp
    mov rsp, rdx
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbx
    pop rbp
    ret

.global first_entry
first_entry:
    mov ax, 0x1B
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    /* Loading FS above resets its descriptor base; restore the selected WOW64 TEB base. */
    mov ecx, 0xC0000100
    mov rax, qword ptr [rip + user_fs_base]
    mov rdx, rax
    shr rdx, 32
    wrmsr
    mov ecx, 0xC0000101
    mov rax, qword ptr [rip + user_gs_base]
    mov rdx, rax
    shr rdx, 32
    wrmsr
    xor eax, eax
    xor ebx, ebx
    xor ecx, ecx
    xor edx, edx
    xor esi, esi
    xor edi, edi
    xor ebp, ebp
    xor r8d, r8d
    xor r9d, r9d
    xor r10d, r10d
    xor r11d, r11d
    xor r12d, r12d
    xor r13d, r13d
    xor r14d, r14d
    xor r15d, r15d
    sub rsp, 40
    call proc_thread_reap_deferred
    add rsp, 40
    sub rsp, 40
    call proc_boot_user_entry
    add rsp, 40
    /* New native threads enter their Win64 start routine with RCX=parameter. */
    mov rcx, qword ptr [rip + user_thread_arg]
    iretq

.data
.global isr_table
.balign 8
isr_table:
.irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47
    .quad isr\n
.endr

.bss
.balign 16
user_rsp_save: .skip 8
.global kernel_rsp0
kernel_rsp0: .skip 8
.global user_thread_arg
user_thread_arg: .skip 8
.balign 4096
boot_stack: .skip 65536
boot_stack_top:
