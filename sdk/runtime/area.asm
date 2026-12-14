; Area names on every entry (FruitBasket 0.2.10), 01.002.001. The district logic (0x5f266b0) shows an area's title card
; only when its unlock setter (0x5873f90) newly unlocks it: a known area got nothing. phoned points that one call
; (0x5f2795f, its rel32) here and makes the visited check (0x5f27881) see every area as new, so a known area comes this
; way too. The real setter runs first (unchanged: a known area's call is a no-op, it returns 0); then an area shown
; within AP_WIN TSC ticks stays quiet (driving along a border flips between two areas every few seconds), and so does
; the area the last call was for (leaving one: an outer level changes first and the old area came back). Returns 1:
; show the card. Position independent; code space is execute-only, so the control block's address is an immediate
; (AP_CTL in host.c; tests/area_test.py checks they agree). AP_ON 0 (a reset control block): the setter's own answer.
; At the call: rsi = the area's unlock entry + 8 (its hash at entry + 0), rsp = 8 mod 16. rax, rcx, rdx, rsi, rdi,
; r8-r11 are free after it (the caller only reads al).
bits 64
    push rbx
    mov rbx, rsi
    mov rax, strict qword 0x5873f90
    call rax                      ; the game's setter, as it was called
    movzx r8d, al                 ; 1: newly unlocked (the game's first-visit card)
    mov rcx, strict qword 0x8073fb00   ; AP_CTL (CTL + 0x1b00, ctl.inc CTL_VA): movabs
    cmp dword [rcx], 1            ; AP_ON
    jne .game
    rdtsc
    shl rdx, 32
    or rax, rdx                   ; now
    mov edx, [rbx-8]              ; the area's hash
    mov r9d, [rcx+0x18]           ; AP_LAST: the area the last call was for
    mov [rcx+0x18], edx
    cmp r9d, edx                  ; the same area again: the top area changed through a level without a card (e.g. a
    jne .look                     ; region with no logo came and went) and the neighbourhood hasn't moved yet: no card
    test r8d, r8d
    jz .quiet
.look:
    lea r10, [rcx+0x20]           ; AP_SEEN: 8 x {u32 hash, u32 0, u64 tsc shown}
    mov r11d, 8
.find:
    cmp [r10], edx
    je .found
    add r10, 16
    dec r11d
    jnz .find
    mov r9d, [rcx+0x10]           ; AP_NEXT: not seen lately, take the oldest slot
    lea r11d, [r9+1]
    mov [rcx+0x10], r11d
    and r9d, 7
    shl r9d, 4
    lea r10, [rcx+r9+0x20]
    mov [r10], edx
    jmp .show
.found:
    mov r9, rax
    sub r9, [r10+8]
    cmp r9, [rcx+8]               ; AP_WIN
    jae .show
    test r8d, r8d                 ; shown lately: quiet, unless the game just unlocked it
    jz .quiet
.show:
    mov [r10+8], rax
    inc dword [rcx+4]             ; AP_SHOWN
    mov eax, 1
    pop rbx
    ret
.quiet:
    inc dword [rcx+0x14]          ; AP_QUIET
    xor eax, eax
    pop rbx
    ret
.game:
    mov eax, r8d
    pop rbx
    ret
