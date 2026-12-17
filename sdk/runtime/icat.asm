BITS 64
DEFAULT ABS
; fbstation.c's catalog cave (ICAT_CODE holds these bytes; tests/station_test.py assembles this file and compares).
; Called through the stations' call cave on the script thread: icat(rdi = entry, rsi = key) puts one entry into the
; game's asset catalog, sorted, under the catalog's write lock, so no lookup runs while the bucket changes.
; rax: 1 put in, 2 in already, -1 the catalog isn't built (a mount is rebuilding it), -2 the lock is busy or the bucket
; grew meanwhile (try later), -3 another record has the key, -4 no memory (or a bucket too big to be one), -5 no bucket.
; Never into the bucket as it is: the build ends by giving every bucket a block of exactly its count (0x2D17D39; the
; room up to the next multiple of 128 is there only while it builds), so one more entry lands on the next heap block's
; header, and the game stops at int 0x41 (0x7A4E36) when the next rebuild - a save load - frees that block. The entries
; go into a new block from the game's allocator instead, ours among them, and the old block is freed, as the build does.
; Both calls are made with the lock let go.
; Game facts (01.002.001): lock word 0xE776BD0 (low byte readers, byte 1 waiting readers, byte 2 waiting writers,
; bit 24 the writer: 0x88E06A0 takes it so, 0x1BADE80 lets go and wakes the waiting); 0xE777BF8 = 1 once built
; (0x2D17E57); buckets 0xE779C10 (u64 *), counts 0xE777C00 (u16), entries sorted by their low 41 bits (= key >> 23);
; operator new 0x46B700(bytes), its free 0x7A4CA0 (finds the block's allocator; the build frees old buckets with it).
%define LOCKW   0xE776BD0
%define BUILT   0xE777BF8
%define BUCKETS 0xE779C10
%define COUNTS  0xE777C00
%define UNLOCK  0x1BADE80
%define NEW     0x46B700
%define FREE    0x7A4CA0

icat:
    push rbp
    mov rbp, rsp
    push rbx
    push r12
    push r13
    push r14
    push r15
    sub rsp, 8
    mov rbx, rdi
    mov r12, rsi
    mov r14, -4
    mov eax, r12d
    and eax, 0xfff
    mov rdx, COUNTS
    movzx r15d, word [rdx + rax*2]   ; (read without the lock: checked again under it)
    cmp r15d, 512
    jae .ret
    add r15d, 128
    and r15d, -128                ; r15: the new block's entries, at least count + 1
    mov edi, r15d
    shl edi, 3
    mov rax, NEW
    call rax
    test rax, rax
    jz .ret
    mov r13, rax                  ; r13: the block to free at the end (the new one, the old one once it's replaced)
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
    jmp .free                     ; (busy: nothing taken)
.got:
    mov r14, -1
    mov rax, BUILT
    cmp byte [rax], 1
    jne .unlock
    mov r14, -5
    mov eax, r12d
    and eax, 0xfff
    mov rdx, BUCKETS
    lea r8, [rdx + rax*8]
    mov r9, [r8]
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
    mov r14, -2
    cmp ecx, r15d
    jae .unlock                   ; (grew since: no room in the new block)
    xor edx, edx
.below:
    cmp edx, eax
    jae .put
    mov rsi, [r9 + rdx*8]
    mov [r13 + rdx*8], rsi
    inc edx
    jmp .below
.put:
    mov [r13 + rax*8], rbx
.above:
    cmp edx, ecx
    jae .swap
    mov rsi, [r9 + rdx*8]
    mov [r13 + rdx*8 + 8], rsi
    inc edx
    jmp .above
.swap:
    mov [r8], r13                 ; the block first, then the count: never a count past the block
    inc ecx
    mov [r10], cx
    mov r13, r9
    mov r14, 1
.unlock:
    mov rdi, LOCKW
    mov rax, UNLOCK
    call rax
.free:
    mov rdi, r13
    mov rax, FREE
    call rax
.ret:
    mov rax, r14
    add rsp, 8
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret
