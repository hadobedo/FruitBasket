#!/usr/bin/env python3
"""audiod's code that runs inside ShellUI (sdk/audiod/inject_stub.S), on this PC: a busy thread is sent through inj_borrow
20000 times and must find every register, the flags, its red zone and its stack pointer as they were; the helper thread
(inj_rpc) makes the calls it is given, turns into the entry point on state 3; inj_touch puts pages in what it is given, and no further. Run from the repo root (clang, x86-64)"""
import os, platform, subprocess, sys
if platform.machine() != 'x86_64': sys.exit(print('inject_stub: skipped (not x86-64)'))
out = os.path.abspath('tests/build'); os.makedirs(out, exist_ok=True)
c = r'''
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
extern const uint8_t inj_borrow[], inj_borrow_data[], inj_borrow_end[], inj_rpc[], inj_touch[], inj_rpc_end[];
struct borrow { long fn, no, a[6], ret; int done, pad; long rip, rsp; };
struct rpc { int state, pad; long fn, no, a[6], ret, sys, ts[2]; };
long sysgate(void); long spin(volatile int *stop);
__asm__(".text\nsysgate: cmpq $240,%rax\n jne 1f\n movl $35,%eax\n1: syscall\n ret\n"   /* (240: nanosleep there, 35 here) */
"spin: pushq %rbx; pushq %rbp; pushq %r12; pushq %r13; pushq %r14; pushq %r15\n movq %rdi,%rbx\n"
" movq $0x1111,%rcx; movq $0x2222,%rdx; movq $0x3333,%rsi; movq $0x4444,%rdi; movq $0x5555,%r8; movq $0x6666,%r9; movq $0x7777,%r10; movq $0x8888,%r11\n"
" movq $0x9999,%r12; movq $0xaaaa,%r13; movq $0xbbbb,%r14; movq %rsp,%r15; movq $0xcccc,%rbp\n"
" movq $0x5a5a5a5a,%rax; vmovq %rax,%xmm0; vpbroadcastq %xmm0,%ymm15; vpbroadcastq %xmm0,%ymm1; movq %rax,-8(%rsp); movq %rax,-128(%rsp)\n"
"2: stc\n nop; nop; nop; nop; jnc 9f\n cmpq $0x1111,%rcx; jne 9f; cmpq $0x2222,%rdx; jne 9f; cmpq $0x3333,%rsi; jne 9f; cmpq $0x4444,%rdi; jne 9f\n"
" cmpq $0x5555,%r8; jne 9f; cmpq $0x6666,%r9; jne 9f; cmpq $0x7777,%r10; jne 9f; cmpq $0x8888,%r11; jne 9f; cmpq $0x9999,%r12; jne 9f\n"
" cmpq $0xaaaa,%r13; jne 9f; cmpq $0xbbbb,%r14; jne 9f; cmpq %rsp,%r15; jne 9f; cmpq $0xcccc,%rbp; jne 9f; cmpq $0x5a5a5a5a,%rax; jne 9f\n"
" cmpq %rax,-8(%rsp); jne 9f; cmpq %rax,-128(%rsp); jne 9f; vpcmpeqq %ymm1,%ymm15,%ymm2; vpmovmskb %ymm2,%r11d; cmpl $-1,%r11d; jne 9f; movq $0x8888,%r11\n"
" vmovq %xmm15,%rax; cmpq $0x5a5a5a5a,%rax; jne 9f; cmpl $0,(%rbx); je 2b\n xorl %eax,%eax; jmp 3f\n9: movl $1,%eax\n3: movq %r15,%rsp; vzeroupper\n popq %r15; popq %r14; popq %r13; popq %r12; popq %rbp; popq %rbx; ret\n");
static uint8_t *g_code; static struct borrow *g_b; static volatile int g_stop, g_went; static long g_bad;
static long dirty(long a, long b, long c, long d, long e, long f) {   // a call that uses up every register it may
    __asm__ volatile("vpcmpeqd %%ymm0,%%ymm0,%%ymm0; vmovdqa %%ymm0,%%ymm1; vmovdqa %%ymm0,%%ymm15; vmovdqa %%ymm0,%%ymm2" ::: "xmm0", "xmm1", "xmm2", "xmm15");
    if (((uintptr_t)__builtin_frame_address(0) & 15) != 0) g_bad++;
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f; }
static void on(int s, siginfo_t *i, void *u) { (void)s; (void)i; ucontext_t *c = u; long rip = c->uc_mcontext.gregs[REG_RIP];
    if (rip >= (long)g_code && rip < (long)g_code + 4096) return;
    if (!g_b->done) return;
    *g_b = (struct borrow){ .fn = (long)dirty, .a = {1, 2, 3, 4, 5, 6}, .rip = rip }; c->uc_mcontext.gregs[REG_RIP] = (long)g_code; g_went++; }
static void *run(void *p) { (void)p; return (void *)spin(&g_stop); }
static int g_entered; static void *g_arg; static void entry(void *a) { g_arg = a; g_entered = 1; pthread_exit((void *)7); }
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void) {
    g_code = mmap(0, 4096, 7, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); memcpy(g_code, inj_borrow, inj_borrow_end - inj_borrow); g_b = (void *)(g_code + (inj_borrow_data - inj_borrow));
    CHECK(inj_borrow_end - inj_borrow_data == sizeof(struct borrow) && inj_borrow_end - inj_borrow < 1024 && !((uintptr_t)g_b & 15)); g_b->done = 1;
    struct sigaction sa = { .sa_sigaction = on, .sa_flags = SA_SIGINFO | SA_RESTART }; sigaction(SIGUSR1, &sa, 0);
    pthread_t t; pthread_create(&t, 0, run, 0); usleep(20000);
    for (int i = 0; i < 200000 && g_went < 20000; i++) { pthread_kill(t, SIGUSR1); for (int k = 0; k < 200 && !g_b->done; k++) __asm__("pause"); usleep(5); }
    usleep(1000); CHECK(g_b->done == 1 && g_b->ret == 1 + 4 + 9 + 16 + 25 + 36); CHECK(g_went > 5000); g_stop = 1; void *r; pthread_join(t, &r); CHECK(r == NULL && !g_bad);
    uint8_t *h = mmap(0, 8192, 7, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); memcpy(h + 4096, inj_rpc, inj_rpc_end - inj_rpc); volatile struct rpc *q = (void *)h; q->sys = (long)sysgate; q->ts[1] = 100000;
    pthread_create(&t, 0, (void *(*)(void *))(h + 4096), h);
    for (int n = 0; n < 50; n++) { q->fn = (long)dirty; q->a[0] = n; q->a[3] = 10; q->a[5] = 1; q->state = 1; for (int i = 0; i < 5000 && q->state != 2; i++) usleep(100); CHECK(q->state == 2 && q->ret == n + 46); }
    q->fn = (long)sysgate; q->no = SYS_getpid; q->state = 1; for (int i = 0; i < 5000 && q->state != 2; i++) usleep(100); CHECK(q->ret == getpid() && !g_bad);
    uint8_t *m = mmap(0, 9 * 4096, 3, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); unsigned char in[9]; memset(m + 8 * 4096, 0xaa, 4096); munmap(m, 4096);
    q->fn = (long)(h + 4096 + (inj_touch - inj_rpc)); q->a[0] = (long)m + 4096; q->a[1] = 7 * 4096; q->ret = 1; q->state = 1; for (int i = 0; i < 5000 && q->state != 2; i++) usleep(100);
    CHECK(q->state == 2 && !q->ret && !mincore(m + 4096, 8 * 4096, in) && m[8 * 4096] == 0xaa); for (int i = 0; i < 7; i++) CHECK(in[i] & 1);   /* exactly the pages it was given */
    q->fn = (long)entry; q->a[0] = 0x1234; q->state = 3; pthread_join(t, &r); CHECK(g_entered && g_arg == (void *)0x1234 && r == (void *)7);
    printf("inject_stub: %d borrowed calls, every register back; the helper thread: ok\n", g_went); return 0; }
'''
src = out + '/inject_stub_test.c'; open(src, 'w').write(c)
subprocess.run(['clang', '-O1', '-Wall', '-Wno-unused-function', '-o', out + '/inject_stub_test', src, 'sdk/audiod/inject_stub.S', '-lpthread'], check=True)
subprocess.run([out + '/inject_stub_test'], check=True)
