// inject.c - start an ELF payload as a new thread inside a running process (here: SceShellUI).
// The ptrace helpers and the ELF loading / payload-args code are from John Törnblom's ps5-payload-elfldr
// (pt.c, elfldr.c; Copyright (C) 2024 John Törnblom, GPL-3.0-or-later), trimmed. Changes: no privilege changes
// in the target, and nothing is single-stepped: the entry point runs on a new thread (below).
// Copyright (C) 2026 hadobedo. GPL-3.0-or-later (see LICENSE).
//
// ShellUI draws the PS5's menus, so it may not stand still. It is stopped twice, about a millisecond each: one of its
// threads, asleep in a system call, is sent through inj_borrow (inject_stub.S), which makes one call and goes on where the
// thread was: first mmap (a page), then pthread_create (inj_rpc, a helper thread, in that page). Everything else is done
// by the helper with ShellUI running: we write its memory through mdbg and hand it calls. Then it becomes the ELF's thread.
// (Before 0.3.8 every call was single-stepped by ptrace, all of ShellUI stopping at each step: 4-14 s with the menus near
// frozen, and once a step never came back: 3 minutes, until the system restarted ShellUI.)
#include <elf.h>
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/syscall.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <machine/reg.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
#include "inject.h"
#include "copy_bounds.h"

#ifndef IPV6_2292PKTOPTIONS
#define IPV6_2292PKTOPTIONS 25
#endif
#define TRUNC_PG(x) ((x) & ~(PAGE_SIZE - 1))
#define ROUND_PG(x) TRUNC_PG((x) + (PAGE_SIZE - 1))
#define PFLAGS(x)   ((((x) & PF_R) ? PROT_READ : 0) | (((x) & PF_W) ? PROT_WRITE : 0) | (((x) & PF_X) ? PROT_EXEC : 0))

static void (*L)(const char *fmt, ...);
static int g_dbg;                      // 1 while inj_run holds the debugger authid for the whole injection
static int sys_ptrace(int req, pid_t pid, caddr_t addr, int data) {
    if (g_dbg) return (int)syscall(SYS_ptrace, req, pid, addr, data);
    pid_t me = getpid();
    uint64_t authid = kernel_get_ucred_authid(me);
    if (!authid || kernel_set_ucred_authid(me, 0x4800000000010003l)) return -1;   // the debugger's authid, only around the call
    int ret = (int)syscall(SYS_ptrace, req, pid, addr, data);
    int e = errno;
    kernel_set_ucred_authid(me, authid);
    errno = e;
    return ret;
}
static intptr_t pt_resolve(pid_t pid, const char *nid) {
    intptr_t a = kernel_dynlib_resolve(pid, 0x1, nid);
    return a ? a : kernel_dynlib_resolve(pid, 0x2001, nid);
}
static long now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000L + t.tv_nsec / 1000; }

// ---- the target's memory, with it running (mdbg) ----
// On a 13.60 PS5 every load failed at its first mdbg write (errno 1), while mdbg's reads and ptrace's writes worked. So a
// refused write goes through the target's page tables (the SDK's kernel_proc_copyin, in pieces within one page), which
// needs the page to be there: what we map is touched first (inj_touch). g_bad: a write got through neither way
static int g_bad, g_tables;
static int put_piece(uint64_t a, void *b, size_t n, void *pid) { return kernel_proc_copyin(*(pid_t *)pid, b, (intptr_t)a, n); }
static int put(pid_t pid, intptr_t a, const void *b, size_t n) {
    if (!g_tables && !mdbg_copyin(pid, b, a, n)) return 0;
    if (!g_tables) { g_tables = 1; L("spk: mdbg write refused (errno %d): writing through the page tables", errno); }
    if (fb_copy_bounded((uint64_t)a, (void *)b, n, put_piece, &pid)) { g_bad = 1; return -1; }
    return 0;
}
static int get(pid_t pid, intptr_t a, void *b, size_t n) { return mdbg_copyout(pid, a, b, n); }
static int putint(pid_t pid, intptr_t a, int v) { return put(pid, a, &v, sizeof v); }
static int putlong(pid_t pid, intptr_t a, long v) { return put(pid, a, &v, sizeof v); }
static int getint(pid_t pid, intptr_t a) { int v = 0; return get(pid, a, &v, sizeof v) ? 0 : v; }

// ---- one call on a borrowed thread (inj_borrow) ----
extern const uint8_t inj_borrow[], inj_borrow_data[], inj_borrow_end[], inj_rpc[], inj_touch[], inj_rpc_end[];
struct borrow { long fn, no, a[6], ret; int done, pad; long rip, rsp; };   // (inject_stub.S has these offsets)
_Static_assert(sizeof(struct borrow) == 0x60, "inject_stub.S");
struct wr { intptr_t at; const void *b; size_t n; };   // written while the target is stopped (ptrace)
static intptr_t g_stuck;               // a borrowed thread that never said done: nothing more is tried in this process
static int borrow_once(pid_t pid, long fn, long no, const long a[6], long *ret, int last, const struct wr *w, int nw) {   // 0 done, 1 bad moment (nothing changed), -1 failed
    const size_t size = (size_t)(inj_borrow_end - inj_borrow), off = (size_t)(inj_borrow_data - inj_borrow);
    long t0 = now_us(), t1;
    if (sys_ptrace(PT_ATTACH, pid, 0, 0) == -1) { L("spk: attach to %d failed (%d)", (int)pid, errno); return -1; }
    // (everything up to the detach is quick, and nothing is written to the log: ShellUI stands still)
    int st = 0, rc = -1, prot = -1, stopped = 0; const char *why = "no attach stop"; intptr_t at = 0; lwpid_t tid = 0; uint8_t op[4] = {0};
    for (int i = 0; now_us() - t0 < 500000; i++) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) { stopped = WIFSTOPPED(st); break; }
        if (r < 0) break;
        if (i < 5000) sched_yield(); else usleep(200);
    }
    struct reg r; struct ptrace_lwpinfo li; memset(&li, 0, sizeof li); memset(&r, 0, sizeof r);
    if (!stopped) goto out;
    why = "its registers can't be read";
    if (sys_ptrace(PT_LWPINFO, pid, (caddr_t)&li, sizeof li) || (tid = li.pl_lwpid) <= 0 || sys_ptrace(PT_GETREGS, tid, (caddr_t)&r, 0)) goto out;
    // only a thread asleep in a system call (its next instruction, or the one before, is the syscall): one in the middle of
    // something else may hold a lock our call needs
    // (system code is execute-only: read through the kernel, not ptrace)
    why = "its code can't be read";
    if (kernel_proc_copyout(pid, r.r_rip - 2, op, sizeof op)) goto out;
    if (!(op[0] == 0x0f && op[1] == 0x05) && !(op[2] == 0x0f && op[3] == 0x05)) { rc = 1; why = "not in a system call"; goto out; }
    // the code goes far below the thread's stack pointer, where neither the call nor a signal handler gets to
    why = "no room on its stack";
    for (long d = 0x10000; d >= 0x4000 && !at; d >>= 1) { intptr_t p = (r.r_rsp - d) & ~0xfffL;
        prot = kernel_get_vmem_protection(pid, p, size); if (prot >= 0 && (prot & 3) == 3) at = p; }
    if (!at) goto out;
    uint8_t code[1024]; struct borrow b = { .fn = fn, .no = no, .rip = r.r_rip };
    if (size > sizeof code) goto out;
    memcpy(b.a, a, sizeof b.a); memcpy(code, inj_borrow, size); memcpy(code + off, &b, sizeof b);
    struct ptrace_io_desc io = { .piod_op = PIOD_WRITE_D, .piod_offs = (void *)at, .piod_addr = code, .piod_len = size };
    why = "its stack can't be written";
    if (kernel_mprotect(pid, at, size, PROT_READ | PROT_WRITE | PROT_EXEC) || sys_ptrace(PT_IO, pid, (caddr_t)&io, 0)) goto out;
    why = "the helper can't be written";
    for (int i = 0; i < nw; i++) {
        struct ptrace_io_desc d = { .piod_op = PIOD_WRITE_D, .piod_offs = (void *)w[i].at, .piod_addr = (void *)w[i].b, .piod_len = w[i].n };
        if (sys_ptrace(PT_IO, pid, (caddr_t)&d, 0) || d.piod_len != w[i].n) goto out;
    }
    r.r_rip = at;
    why = "its registers can't be set";
    if (sys_ptrace(PT_SETREGS, tid, (caddr_t)&r, 0)) goto out;
    rc = 0;
out:
    if (sys_ptrace(PT_DETACH, pid, 0, 0) == -1 && rc >= 0) { L("spk: detach failed (%d)", errno); rc = -1; }
    if (!stopped) kill(pid, SIGCONT);   // (the attach's stop may still come)
    t1 = now_us();
    if (rc) { if (rc < 0 || last) L("spk: thread %d: %s (rip %lx: %02x %02x %02x %02x), held %ld us", (int)tid, why, (long)r.r_rip, op[0], op[1], op[2], op[3], t1 - t0);
        if (at) kernel_mprotect(pid, at, size, prot);
        return rc; }
    struct borrow b2; memset(&b2, 0, sizeof b2);
    for (int i = 0; i < 2000 && !b2.done; i++) { usleep(1000); if (get(pid, at + (long)off, &b2, sizeof b2)) { L("spk: the target is gone"); return -1; } }
    if (!b2.done) { L("spk: thread %d never finished its call", (int)tid); g_stuck = pid; return -1; }
    usleep(20000);                     // (done is set a few instructions before the thread leaves our code)
    kernel_mprotect(pid, at, size, prot);
    *ret = b2.ret;
    L("spk: thread %d: call done, held %ld us", (int)tid, t1 - t0);
    return 0;
}
static int borrow(pid_t pid, long fn, long no, const long a[6], long *ret, const struct wr *w, int nw) {
    for (int i = 0; i < 40; i++) { int r = borrow_once(pid, fn, no, a, ret, i == 39, w, nw); if (r <= 0) return r; usleep(25000); }
    return -1;
}

// ---- calls by the helper thread (inj_rpc) ----
struct rpc { int state, pad; long fn, no, a[6], ret, sys, ts[2]; };   // (inject_stub.S has these offsets)
_Static_assert(offsetof(struct rpc, ts) == 0x58, "inject_stub.S");
static intptr_t g_rpc, g_sys; static int g_lost;
static long rpc_run(pid_t pid, long fn, long no, const long a[6]) {
    struct rpc q = { .fn = fn, .no = no };
    if (g_lost) return -1;
    memcpy(q.a, a, sizeof q.a);
    if (put(pid, g_rpc + 8, &q.fn, offsetof(struct rpc, ret) - 8) || putint(pid, g_rpc, 1)) { g_lost = 1; return -1; }
    for (int i = 0; i < 5000; i++) { usleep(500); if (getint(pid, g_rpc) != 2) continue;
        long v = -1; return get(pid, g_rpc + (long)offsetof(struct rpc, ret), &v, sizeof v) ? -1 : v; }
    L("spk: the helper thread doesn't answer"); g_lost = 1; return -1;
}
static long rpc_syscall(pid_t pid, int no, long a0, long a1, long a2, long a3, long a4, long a5) { long a[6] = { a0, a1, a2, a3, a4, a5 }; return rpc_run(pid, g_sys, no, a); }
static long rpc_call(pid_t pid, intptr_t fn, long a0) { long a[6] = { a0 }; return fn ? rpc_run(pid, fn, 0, a) : -1; }
static intptr_t rpc_mmap(pid_t pid, size_t len) {   // (touched: put may need its pages)
    intptr_t p = rpc_syscall(pid, SYS_mmap, 0, (long)len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    long a[6] = { p, (long)len };
    return p == -1 || !p || rpc_run(pid, g_rpc + PAGE_SIZE + (inj_touch - inj_rpc), 0, a) ? -1 : p;
}
static int helper_start(pid_t pid) {
    intptr_t getpid_fn = pt_resolve(pid, "HoLVWNanBBc"), create = pt_resolve(pid, "OxhIB8LB-PQ");   // getpid: its syscall instruction at +0xa; pthread_create
    if (!getpid_fn || !create) { L("spk: libkernel's functions not found in the target"); return -1; }
    g_sys = getpid_fn + 0xa; g_lost = 0;
    // data in the first page, code in the next (its own mapping's protection is one for both)
    long m[6] = { 0, 2 * PAGE_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 }, page = -1, rc = -1;
    if (borrow(pid, g_sys, SYS_mmap, m, &page, NULL, 0)) return -1;
    if (page == -1 || !page || (page & (PAGE_SIZE - 1))) { L("spk: mmap in the target failed (%lx)", page); return -1; }
    struct rpc q = { .sys = g_sys, .ts = { 0, 1000000 } };
    g_rpc = page;
    if (kernel_mprotect(pid, page, 2 * PAGE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC)) { L("spk: the helper's page can't be made executable"); return -1; }
    // written by ptrace in the second stop, as the borrowed code is: that also puts both pages there
    const struct wr w[2] = { { page, &q, sizeof q }, { page + PAGE_SIZE, inj_rpc, (size_t)(inj_rpc_end - inj_rpc) } };
    long c[6] = { page + 0x800, 0, page + PAGE_SIZE, page, 0, 0 };
    if (borrow(pid, create, 0, c, &rc, w, 2)) return -1;
    if (rc) { L("spk: pthread_create in the target: %ld", rc); return -1; }
    return 0;
}

// ---- ELF loading (elfldr.c elfldr_load) ----
static intptr_t load(pid_t pid, const uint8_t *elf) {
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)elf;
    const Elf64_Phdr *ph = (const Elf64_Phdr *)(elf + eh->e_phoff);
    const Elf64_Shdr *sh = (const Elf64_Shdr *)(elf + eh->e_shoff);
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) || eh->e_type != ET_DYN) { L("spk: not a PIE ELF"); return 0; }
    size_t lo = (size_t)-1, hi = 0;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_vaddr < lo) lo = ph[i].p_vaddr;
        if (hi < ph[i].p_vaddr + ph[i].p_memsz) hi = ph[i].p_vaddr + ph[i].p_memsz;
    }
    size_t size = ROUND_PG(hi) - TRUNC_PG(lo);
    uint8_t *mirror = calloc(1, size);
    if (!mirror) return 0;
    intptr_t base = rpc_mmap(pid, size);
    if (base == -1 || base == 0) { L("spk: mmap in the target failed"); free(mirror); return 0; }
    for (int i = 0; i < eh->e_phnum; i++)
        if (ph[i].p_type == PT_LOAD && ph[i].p_memsz && ph[i].p_filesz) memcpy(mirror + ph[i].p_vaddr, elf + ph[i].p_offset, ph[i].p_filesz);
    for (int i = 0; i < eh->e_shnum; i++) {
        if (sh[i].sh_type != SHT_RELA) continue;
        const Elf64_Rela *r = (const Elf64_Rela *)(elf + sh[i].sh_offset);
        for (size_t j = 0; j < sh[i].sh_size / sizeof *r; j++)
            if ((r[j].r_info & 0xffffffffl) == R_X86_64_RELATIVE) *(intptr_t *)(mirror + r[j].r_offset) = base + r[j].r_addend;
    }
    int err = put(pid, base, mirror, size) != 0;
    if (!err && g_tables) {            // (read back before anything runs from it)
        uint8_t *back = malloc(size);
        err = !back || get(pid, base, back, size) || memcmp(back, mirror, size);
        if (err) L("spk: what was written doesn't read back");
        free(back);
    }
    free(mirror);
    for (int i = 0; i < eh->e_phnum && !err; i++) {
        if (ph[i].p_type != PT_LOAD || !ph[i].p_memsz) continue;
        if (ph[i].p_flags & PF_X) err = kernel_mprotect(pid, base + ph[i].p_vaddr, ROUND_PG(ph[i].p_memsz), PFLAGS(ph[i].p_flags)) != 0;
        else err = rpc_syscall(pid, SYS_mprotect, base + ph[i].p_vaddr, ROUND_PG(ph[i].p_memsz), PFLAGS(ph[i].p_flags), 0, 0, 0) != 0;
    }
    if (!err) err = rpc_syscall(pid, SYS_msync, base, (long)size, MS_SYNC, 0, 0, 0) != 0;
    if (err) { L("spk: loading into the target failed"); rpc_syscall(pid, SYS_munmap, base, (long)size, 0, 0, 0, 0); return 0; }
    return base + eh->e_entry;
}

// ---- payload args: the kernel r/w the SDK's start-up code expects (elfldr.c elfldr_payload_args) ----
static intptr_t payload_args(pid_t pid) {
    intptr_t buf = rpc_mmap(pid, PAGE_SIZE);
    if (buf == -1 || !buf) return 0;
    int master = (int)rpc_syscall(pid, SYS_socket, AF_INET6, SOCK_DGRAM, IPPROTO_UDP, 0, 0, 0);
    if (master < 0) return 0;
    putint(pid, buf + 0x00, 20); putint(pid, buf + 0x04, IPPROTO_IPV6); putint(pid, buf + 0x08, IPV6_TCLASS);
    putint(pid, buf + 0x0c, 0); putint(pid, buf + 0x10, 0); putint(pid, buf + 0x14, 0);
    if (rpc_syscall(pid, SYS_setsockopt, master, IPPROTO_IPV6, IPV6_2292PKTOPTIONS, buf, 24, 0)) return 0;
    int victim = (int)rpc_syscall(pid, SYS_socket, AF_INET6, SOCK_DGRAM, IPPROTO_UDP, 0, 0, 0);
    if (victim < 0) return 0;
    for (int o = 0; o < 0x14; o += 4) putint(pid, buf + o, 0);
    if (rpc_syscall(pid, SYS_setsockopt, victim, IPPROTO_IPV6, IPV6_PKTINFO, buf, 20, 0)) return 0;
    if (kernel_overlap_sockets(pid, master, victim)) return 0;
    if (rpc_call(pid, pt_resolve(pid, "-Jp7F+pXxNg"), buf)) return 0;   // pipe(buf)
    int p0 = getint(pid, buf), p1 = getint(pid, buf + 4);
    intptr_t args = buf, rwpipe = buf + 0x100, rwpair = buf + 0x200, out = buf + 0x300;
    putlong(pid, args + 0x00, pt_resolve(pid, "HoLVWNanBBc"));
    putlong(pid, args + 0x08, rwpipe);
    putlong(pid, args + 0x10, rwpair);
    putlong(pid, args + 0x18, kernel_get_proc_file(pid, p0));
    putlong(pid, args + 0x20, KERNEL_ADDRESS_DATA_BASE);
    putlong(pid, args + 0x28, out);
    putint(pid, rwpipe, p0); putint(pid, rwpipe + 4, p1);
    putint(pid, rwpair, master); putint(pid, rwpair + 4, victim);
    putint(pid, out, 0);
    if (g_bad) return 0;               // (never start it with half its arguments)
    return args;
}

static pid_t find(const char *comm, long *flags) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0)) return -1;
    sz += 16 * sizeof(struct kinfo_proc);
    uint8_t *buf = malloc(sz);
    pid_t found = -1;
    if (buf && !sysctl(mib, 4, buf, &sz, NULL, 0))
        for (uint8_t *p = buf; p + sizeof(struct kinfo_proc) <= buf + sz; ) {
            struct kinfo_proc *k = (struct kinfo_proc *)p;
            if (k->ki_structsize <= 0) break;
            p += k->ki_structsize;
            if (k->ki_pid > 0 && !strcmp(k->ki_comm, comm)) { found = k->ki_pid; if (flags) *flags = k->ki_flag; break; }
        }
    free(buf);
    return found;
}
pid_t inj_find(const char *comm) { return find(comm, NULL); }
#ifndef P_TRACED
#define P_TRACED 0x800                 // (sys/proc.h)
#endif
int inj_traced(const char *comm) { long f = 0; return find(comm, &f) > 0 && (f & P_TRACED); }

void kwrap_lock(void);
void kwrap_unlock(void);

int inj_run(pid_t pid, const uint8_t *elf, void (*log)(const char *fmt, ...)) {
    L = log;
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    kwrap_lock();                       // the kernel r/w primitive is not thread-safe: hold it for the whole injection
    int rc = -1; g_bad = g_tables = 0;
    if (g_stuck == pid) { L("spk: a call in this ShellUI never finished: left alone"); goto out; }
    uint64_t my_authid = kernel_get_ucred_authid(getpid());
    if (!my_authid || kernel_set_ucred_authid(getpid(), 0x4800000000010003l)) { L("spk: could not take the debugger authid"); goto out; }
    g_dbg = 1;
    rc = helper_start(pid);
    g_dbg = 0; kernel_set_ucred_authid(getpid(), my_authid);
    if (rc) goto out;
    rc = -1;
    intptr_t entry = load(pid, elf), args = entry ? payload_args(pid) : 0;
    if (!args) L("spk: preparing the target failed");   // (the helper ends by itself)
    else rc = putlong(pid, g_rpc + 0x08, entry) || putlong(pid, g_rpc + 0x18, args) || putint(pid, g_rpc, 3) ? -1 : 0;
out:
    kwrap_unlock();
    clock_gettime(CLOCK_MONOTONIC, &t1);
    L("spk: injection %s in %ld ms", rc ? "failed" : "done", (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000));
    return rc;
}
