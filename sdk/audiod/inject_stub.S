// inject_stub.S - the two pieces of code inject.c runs inside the target. Copied there, so no absolute addresses.
// PS5 syscalls only work from libkernel, so they are made through its own syscall instruction (fn / sys below).
// Copyright (C) 2026 hadobedo. GPL-3.0-or-later (see LICENSE).
    .text
// One call on a borrowed thread: fn(a0..a5) with rax = no. Every register comes back as it was, then on to rip.
// (the call runs on the thread's own stack, past its red zone; the fields after the code are struct borrow)
    .balign 16
    .globl inj_borrow, inj_borrow_data, inj_borrow_end
inj_borrow:
    movq %rsp, 80f+0x58(%rip)
    leaq -256(%rsp), %rsp
    pushfq
    pushq %rax; pushq %rcx; pushq %rdx; pushq %rbx; pushq %rbp; pushq %rsi; pushq %rdi
    pushq %r8; pushq %r9; pushq %r10; pushq %r11; pushq %r12; pushq %r13; pushq %r14; pushq %r15
    cld
    movq %rsp, %rbx
    andq $-64, %rsp
    subq $896, %rsp
    movq %rsp, %r12
    xorl %eax, %eax
    movq %rax, 512(%r12); movq %rax, 520(%r12); movq %rax, 528(%r12); movq %rax, 536(%r12)
    movq %rax, 544(%r12); movq %rax, 552(%r12); movq %rax, 560(%r12); movq %rax, 568(%r12)
    movl $7, %eax
    xorl %edx, %edx
    xsave64 (%r12)
    movq 80f+0x10(%rip), %rdi
    movq 80f+0x18(%rip), %rsi
    movq 80f+0x20(%rip), %rdx
    movq 80f+0x28(%rip), %rcx
    movq %rcx, %r10
    movq 80f+0x30(%rip), %r8
    movq 80f+0x38(%rip), %r9
    movq 80f+0x08(%rip), %rax
    callq *80f(%rip)
    movq %rax, 80f+0x40(%rip)
    movl $7, %eax
    xorl %edx, %edx
    xrstor64 (%r12)
    movl $1, 80f+0x48(%rip)
    movq %rbx, %rsp
    popq %r15; popq %r14; popq %r13; popq %r12; popq %r11; popq %r10; popq %r9; popq %r8
    popq %rdi; popq %rsi; popq %rbp; popq %rbx; popq %rdx; popq %rcx; popq %rax
    popfq
    movq 80f+0x58(%rip), %rsp
    jmpq *80f+0x50(%rip)
    .balign 16
inj_borrow_data:
80: .skip 0x60
inj_borrow_end:

// The helper thread: makes the calls it is given (struct rpc in rdi: state 1 = a call is in, 2 = done) and with state 3
// turns into the ELF's own thread. About 30 s with nothing to do: it ends.
    .balign 16
    .globl inj_rpc, inj_rpc_end
inj_rpc:
    pushq %rbx
    pushq %r12
    subq $8, %rsp
    movq %rdi, %rbx
    xorl %r12d, %r12d
1:  movl (%rbx), %eax
    cmpl $1, %eax
    je 2f
    cmpl $3, %eax
    je 3f
    incl %r12d
    cmpl $25000, %r12d
    ja 4f
    leaq 0x58(%rbx), %rdi
    xorl %esi, %esi
    movl $240, %eax
    callq *0x50(%rbx)
    jmp 1b
2:  xorl %r12d, %r12d
    movq 0x18(%rbx), %rdi
    movq 0x20(%rbx), %rsi
    movq 0x28(%rbx), %rdx
    movq 0x30(%rbx), %rcx
    movq %rcx, %r10
    movq 0x38(%rbx), %r8
    movq 0x40(%rbx), %r9
    movq 0x10(%rbx), %rax
    callq *0x08(%rbx)
    movq %rax, 0x48(%rbx)
    movl $2, (%rbx)
    jmp 1b
3:  movq 0x08(%rbx), %rax
    movq 0x18(%rbx), %rdi
    addq $8, %rsp
    popq %r12
    popq %rbx
    jmpq *%rax
4:  addq $8, %rsp
    popq %r12
    popq %rbx
    xorl %eax, %eax
    retq
// touch(rdi = address, rsi = length): writes a zero into every 4 KB, so new memory has pages (inject.c put)
    .balign 16
    .globl inj_touch
inj_touch:
    addq %rdi, %rsi
5:  cmpq %rsi, %rdi
    jae 6f
    movb $0, (%rdi)
    addq $4096, %rdi
    jmp 5b
6:  xorl %eax, %eax
    retq
inj_rpc_end:
    .section .note.GNU-stack,"",@progbits
