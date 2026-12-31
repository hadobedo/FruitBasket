"""audiod's load into ShellUI (sdk/audiod/inject.c, the console's code) into this process, with a fake kernel: it has to
end with the ELF's entry point running with whole arguments when mdbg's writes work, and when the PS5 refuses all of them
(errno 1, seen on 13.60) or only those into executable memory. Refused on every way, nothing is started.
Run from the repo root (clang, x86-64)"""
import os, platform, subprocess, sys
from pathlib import Path
if platform.machine() != 'x86_64': sys.exit(print('inject_refused: skipped (not x86-64)'))
root = Path(__file__).resolve().parents[1]; out = root / 'tests/build/inject_refused'; out.mkdir(parents=True, exist_ok=True)
for d in ('machine', 'ps5', 'sys', 'netinet'): (out / d).mkdir(exist_ok=True)
(out / 'machine/reg.h').write_text('#pragma once\nstruct reg { long r_rip, r_rsp, r_rax, r_rdi; };\n')
(out / 'sys/sysctl.h').write_text('''#pragma once
#include <stddef.h>
enum { CTL_KERN, KERN_PROC, KERN_PROC_PROC };
struct kinfo_proc { int ki_structsize, ki_pid; long ki_flag; char ki_comm[20]; };
static inline int sysctl(int *m, int n, void *o, size_t *s, void *a, size_t b) { (void)m; (void)n; (void)o; (void)s; (void)a; (void)b; return -1; }
''')
(out / 'sys/ptrace.h').write_text('''#pragma once
#include <stddef.h>
typedef int lwpid_t;
enum { PT_ATTACH = 900, PT_DETACH, PT_GETREGS, PT_SETREGS, PT_LWPINFO, PT_IO, PIOD_WRITE_D };
struct ptrace_lwpinfo { int pl_lwpid; };
struct ptrace_io_desc { int piod_op; void *piod_offs, *piod_addr; size_t piod_len; };
''')
(out / 'ps5/kernel.h').write_text('''#pragma once
#include <stdint.h>
#include <sys/types.h>
#define KERNEL_ADDRESS_DATA_BASE 0x1111000
uint64_t kernel_get_ucred_authid(pid_t p); int kernel_set_ucred_authid(pid_t p, uint64_t a);
intptr_t kernel_dynlib_resolve(pid_t p, uint32_t h, const char *nid);
int kernel_proc_copyout(pid_t p, intptr_t a, void *b, size_t n); int kernel_proc_copyin(pid_t p, const void *b, intptr_t a, size_t n);
int kernel_get_vmem_protection(pid_t p, intptr_t a, size_t n); int kernel_mprotect(pid_t p, intptr_t a, size_t n, int prot);
int kernel_overlap_sockets(pid_t p, int a, int b); intptr_t kernel_get_proc_file(pid_t p, int fd);
''')
(out / 'ps5/mdbg.h').write_text('''#pragma once
#include <sys/types.h>
#include <stdint.h>
int mdbg_copyin(pid_t p, const void *b, intptr_t a, size_t n); int mdbg_copyout(pid_t p, intptr_t a, void *b, size_t n);
''')
(out / 'elf.c').write_text('static int filled = 0x5a5a; static int *volatile at = &filled; static volatile int zero[3000];\n'
                           'void _start(void **args) { if (*at == 0x5a5a && !zero[2999]) ((void (*)(void *))args[0])(args); }\n')
(out / 'test.c').write_text(r'''
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <sched.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#define PAGE_SIZE 0x4000
#undef SYS_ptrace
#define SYS_ptrace 9999
long fake_ptrace(long no, ...);
#define syscall fake_ptrace
static pid_t fake_wait(pid_t p, int *st, int o) { (void)o; *st = 0x137f; return p; }
#define waitpid fake_wait
#define kill(p, s) ((void)(p), (void)(s))
#include "inject.c"
#undef syscall
#undef waitpid
/* the target is this process; one of its threads sleeps in a system call */
enum { ALL_WORK, REFUSED, REFUSED_X, NOTHING };
static int mode, ptrace_io_ok, tables, refused, stops, ios, nlog; static char logs[8192];
static uint8_t *stack_; static struct reg regs, set; static int have_set;
static volatile int entered; static void **got;
static void entry_seen(void *a) { got = a; entered = 1; }
__asm__(".text\nsleeping: syscall\nafter: movl $60, %eax\n xorl %edi, %edi\n syscall\n"
        "gate_pad: .skip 10\ngate: movq %rax, %r11\n subq $24, %rsp\n movq %r11, (%rsp)\n call gate_c\n addq $24, %rsp\n ret\n"
        "go: movq %rsi, %rsp\n jmpq *%rdi\n");
void after(void); void gate_pad(void); void go(long rip, long rsp);
static int prot_of(intptr_t a) { FILE *f = fopen("/proc/self/maps", "r"); unsigned long lo, hi; char p[8], l[512]; int r = -1;
    while (fgets(l, sizeof l, f)) if (sscanf(l, "%lx-%lx %7s", &lo, &hi, p) == 3 && (unsigned long)a >= lo && (unsigned long)a < hi) r = (p[0] == 'r') | (p[1] == 'w') << 1 | (p[2] == 'x') << 2;
    fclose(f); return r; }
static int present(intptr_t a) { unsigned char v = 0; return !mincore((void *)(a & ~0xfffL), 4096, &v) && (v & 1); }
long gate_c(long a, long b, long c, long d, long e, long f, long no) {   /* the PS5's system calls the injector makes */
    if (no == 240) { usleep(200); return 0; }
    if (no == SYS_setsockopt || no == SYS_msync || no == SYS_munmap) return 0;
    if (no == SYS_socket) return 40;
    assert(no == SYS_mmap || no == SYS_mprotect);
    if (no == SYS_mprotect) return mprotect((void *)(a & ~0x3fffL), b, c);
    long p = (long)mmap(0, b + 0x4000, c, d, e, f); return (p + 0x3fff) & ~0x3fffL; }   /* (16 KB pages there) */
static void *borrowed(void *p) { (void)p; go(set.r_rip, set.r_rsp); return 0; }
long fake_ptrace(long no, ...) { va_list v; va_start(v, no); int req = va_arg(v, int); va_arg(v, int); void *addr = va_arg(v, void *); va_end(v); assert(no == SYS_ptrace);
    if (req == PT_ATTACH) { stops++; ios = 0; have_set = 0; regs = (struct reg){ .r_rip = (long)after, .r_rsp = (long)stack_ + 0x40000 - 0x100 }; }
    if (req == PT_LWPINFO) ((struct ptrace_lwpinfo *)addr)->pl_lwpid = 7;
    if (req == PT_GETREGS) *(struct reg *)addr = regs;
    if (req == PT_SETREGS) { set = *(struct reg *)addr; have_set = 1; }
    if (req == PT_IO) { struct ptrace_io_desc *d = addr; if (++ios > 1 && !ptrace_io_ok) return -1; memcpy(d->piod_offs, d->piod_addr, d->piod_len); }
    if (req == PT_DETACH && have_set) { pthread_t t; pthread_create(&t, 0, borrowed, 0); pthread_detach(t); }
    return 0; }
uint64_t kernel_get_ucred_authid(pid_t p) { (void)p; return 1; } int kernel_set_ucred_authid(pid_t p, uint64_t a) { (void)p; (void)a; return 0; }
static int fake_pipe(int *p) { p[0] = 50; p[1] = 51; return 0; }
intptr_t kernel_dynlib_resolve(pid_t p, uint32_t h, const char *n) { (void)p; (void)h;
    return !strcmp(n, "HoLVWNanBBc") ? (intptr_t)gate_pad : !strcmp(n, "OxhIB8LB-PQ") ? (intptr_t)pthread_create : (intptr_t)fake_pipe; }
int kernel_proc_copyout(pid_t p, intptr_t a, void *b, size_t n) { (void)p; memcpy(b, (void *)a, n); return 0; }
int kernel_proc_copyin(pid_t p, const void *b, intptr_t a, size_t n) { (void)p; assert(n <= 4096 && (a & 0xfff) + (long)n <= 4096);
    if (mode == NOTHING || !present(a)) return -1; tables++; memcpy((void *)a, b, n); return 0; }
int mdbg_copyout(pid_t p, intptr_t a, void *b, size_t n) { (void)p; memcpy(b, (void *)a, n); return 0; }
int mdbg_copyin(pid_t p, const void *b, intptr_t a, size_t n) { (void)p;
    if (mode == REFUSED || mode == NOTHING || (mode == REFUSED_X && (prot_of(a) & 4))) { refused++; errno = EPERM; return -1; } memcpy((void *)a, b, n); return 0; }
int kernel_get_vmem_protection(pid_t p, intptr_t a, size_t n) { (void)p; (void)n; return prot_of(a); }
int kernel_mprotect(pid_t p, intptr_t a, size_t n, int prot) { (void)p; return mprotect((void *)(a & ~0x3fffL), n + (a & 0x3fff), prot); }
int kernel_overlap_sockets(pid_t p, int a, int b) { (void)p; return a != b; } intptr_t kernel_get_proc_file(pid_t p, int fd) { (void)p; return 0x7000 + fd; }
void kwrap_lock(void) {} void kwrap_unlock(void) {}
static void say(const char *f, ...) { va_list v; va_start(v, f); nlog += vsnprintf(logs + nlog, sizeof logs - (size_t)nlog, f, v); va_end(v); logs[nlog++] = '\n'; logs[nlog] = 0; }
static int run(int m, int io, const uint8_t *elf) { mode = m; ptrace_io_ok = io; entered = tables = refused = stops = nlog = 0; got = 0;
    stack_ = mmap(0, 0x40000, 3, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); int rc = inj_run(getpid(), elf, say);
    for (int i = 0; i < 300 && !entered; i++) usleep(1000);
    return rc; }
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d mode %d: %s\n%s", __LINE__, mode, #x, logs); return 1; } } while (0)
static void died(int g, siginfo_t *i, void *u) { (void)g; printf("died at %p (gate %p, got %p) mode %d\n%s", i->si_addr, (void *)gate_pad, (void *)got, mode, logs); (void)u; fflush(stdout); _exit(1); }
int main(int c, char **v) { (void)c; struct sigaction sa = { .sa_sigaction = died, .sa_flags = SA_SIGINFO }; sigaction(SIGSEGV, &sa, 0); static uint8_t elf[1 << 20]; FILE *f = fopen(v[1], "rb"); assert(fread(elf, 1, sizeof elf, f) > 0); fclose(f);
    for (int m = ALL_WORK; m <= REFUSED_X; m++) {
        /* the entry point calls args[0] (getpid on the PS5): entry_seen, put there through the gate's address */
        int rc = run(m, 1, elf); CHECK(!rc && entered && stops == 2);
        CHECK(((int *)got[1])[0] == 50 && ((int *)got[1])[1] == 51 && ((int *)got[2])[0] == 40 && (long)got[3] == 0x7000 + 50 && (long)got[4] == KERNEL_ADDRESS_DATA_BASE);
        CHECK(m == ALL_WORK ? !tables && !refused : tables && refused); }
    CHECK(run(NOTHING, 1, elf) && !entered && strstr(logs, "injection failed"));
    CHECK(run(ALL_WORK, 0, elf) && !entered && stops == 2 && strstr(logs, "the helper can't be written"));
    puts("inject: mdbg's writes working, refused, refused for code: started with whole arguments; nothing writable: not started: ok"); return 0; }
''')
t = (out / 'test.c').read_text()
# args[0] is getpid's address for the payload: here the ELF calls it, so it is entry_seen's jump, right before the gate
t = t.replace('gate_pad: .skip 10\\ngate:', 'gate_pad: jmp entry_seen_go\\n .org gate_pad + 10, 0x90\\ngate:').replace(
    'static void entry_seen(void *a)', 'void entry_seen_go(void *a)')
(out / 'test.c').write_text(t)
cc = os.environ.get('CC', 'clang')
subprocess.run([cc, '-O1', '-fPIC', '-shared', '-nostdlib', '-fno-stack-protector', '-Wl,-e,_start,-z,separate-code,-z,max-page-size=0x4000,-z,common-page-size=0x4000,-z,norelro', '-o', str(out / 'elf.so'), str(out / 'elf.c')], check=True)
subprocess.run([cc, '-std=gnu11', '-O1', '-Wall', '-Wno-unused-function', '-D_GNU_SOURCE', '-I', str(out), '-I', str(root / 'sdk/audiod'), '-I', str(root / 'sdk/runtime'),
                '-o', str(out / 'test'), str(out / 'test.c'), str(root / 'sdk/audiod/inject_stub.S'), '-lpthread'], check=True)
subprocess.run([str(out / 'test'), str(out / 'elf.so')], check=True, timeout=60)
