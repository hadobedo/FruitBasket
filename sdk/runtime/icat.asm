BITS 64
DEFAULT ABS
; fbstation.c's catalog cave (ICAT_CODE holds these bytes; tests/station_test.py assembles this file and compares).
; Called through the stations' call cave on the script thread: icat(rdi = entry, rsi = key) puts one entry into the
; game's asset catalog, sorted, under the catalog's write lock, so no lookup runs while the bucket moves.
; rax: 1 put in, 2 in already, -1 the catalog isn't built (a mount is rebuilding it), -2 the lock is busy (try later),
; -3 another record has the key, -4 no room in the bucket (its count is a multiple of 128), -5 no bucket.
; Game facts (01.002.001): lock word 0xE776BD0 (low byte readers, byte 1 waiting readers, byte 2 waiting writers,
; bit 24 the writer: 0x88E06A0 takes it so, 0x1BADE80 lets go and wakes the waiting); 0xE777BF8 = 1 once built
; (0x2D17E57); buckets 0xE779C10 (u64 *), counts 0xE777C00 (u16), entries sorted by their low 41 bits (= key >> 23),
; room for up to the next multiple of 128 entries (0x2D17863).
%define LOCKW   0xE776BD0
%define BUILT   0xE777BF8
%define BUCKETS 0xE779C10
%define COUNTS  0xE777C00
%define UNLOCK  0x1BADE80

icat:
    push rbp
    mov rbp, rsp
    push rbx
    push r12
    push r13
    push r14
    mov rbx, rdi
    mov r12, rsi
    mov r14, -2
    mov r8, LOCKW
    mov ecx, 200000
.try:
    mov eax, [r8]
    test eax, 0x1ffffff           ; no reader, no writer, nobody waiting
    jnz .wait
    mov edx, eax
    or edx, 0x1000000
    lock cmpxchg [r8], edx
    je .got
.wait:
    pause
    dec ecx
    jnz .try
    jmp .ret                      ; (busy: nothing taken)
.got:
    mov r14, -1
    mov rax, BUILT
    cmp byte [rax], 1
    jne .unlock
    mov r14, -5
    mov eax, r12d
    and eax, 0xfff
    mov rdx, BUCKETS
    mov r9, [rdx + rax*8]
    test r9, r9
    jz .unlock
    mov rdx, COUNTS
    lea r10, [rdx + rax*2]
    movzx ecx, word [r10]
    mov r11, r12
    shr r11, 23                   ; the entry's low 41 bits
    xor eax, eax
.scan:                            ; the first entry not below ours
    cmp eax, ecx
    jae .ins
    mov rdx, [r9 + rax*8]
    shl rdx, 23
    shr rdx, 23
    cmp rdx, r11
    jae .ge
    inc eax
    jmp .scan
.ge:
    jne .ins
    mov r14, 2
    cmp [r9 + rax*8], rbx
    je .unlock
    mov r14, -3
    jmp .unlock
.ins:
    mov r14, -4
    test ecx, 0x7f
    jz .unlock
    mov edx, ecx
.shift:
    cmp edx, eax
    jbe .put
    mov r13, [r9 + rdx*8 - 8]
    mov [r9 + rdx*8], r13
    dec edx
    jmp .shift
.put:
    mov [r9 + rax*8], rbx
    inc ecx
    mov [r10], cx
    mov r14, 1
.unlock:
    mov rdi, LOCKW
    mov rax, UNLOCK
    call rax
.ret:
    mov rax, r14
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret
