// kwrap.c - one lock around the payload SDK's kernel read/write calls (from FruityMusic, same author).
// The SDK's kernel read/write primitive is process-global and not thread-safe: two threads using it at once left a
// payload stuck in the kernel (state LOCK, unkillable) and froze the console. Linked with -Wl,--wrap=<fn> for each
// function below (sdk/kwrap.mk), every call to them in the payload goes through one recursive mutex. The SDK's own
// calls between these functions are wrapped too (lld rewrites them as well), hence recursive.
//
// The SDK's start-up code uses the primitive before main, when pthread isn't usable yet, so locking stays off until
// main calls kwrap_enable() (the process has one thread until then). Apps: client.c calls it.
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include "copy_bounds.h"

static pthread_mutex_t g_km;
static volatile int g_on;
void kwrap_enable(void) {
    if (g_on) return;
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_km, &a);
    g_on = 1;
}
#define LOCK   int on_ = g_on; if (on_) pthread_mutex_lock(&g_km)
#define UNLOCK if (on_) pthread_mutex_unlock(&g_km)

int __real_kernel_copyin(const void *u, intptr_t k, size_t n);
int __real_kernel_copyout(intptr_t k, void *u, size_t n);
int __real_kernel_proc_copyin(pid_t p, const void *b, intptr_t a, size_t n);
int __real_kernel_proc_copyout(pid_t p, intptr_t a, void *b, size_t n);
uint64_t __real_kernel_getlong(intptr_t a);
intptr_t __real_kernel_get_proc(pid_t p);
int __real_kernel_get_vmem_protection(pid_t p, intptr_t a, size_t n);
int __real_kernel_set_vmem_protection(pid_t p, intptr_t a, size_t n, int prot);

int __wrap_kernel_copyin(const void *u, intptr_t k, size_t n) { LOCK; int r = __real_kernel_copyin(u, k, n); UNLOCK; return r; }
int __wrap_kernel_copyout(intptr_t k, void *u, size_t n) { LOCK; int r = __real_kernel_copyout(k, u, n); UNLOCK; return r; }
// Game memory in pieces that stay inside one 4 KB page on both sides (copy_bounds.h, as phoned's own copies): given
// more, the SDK's copy can fall back to its pipe with whole game pages, which waits on a reader and runs past the
// buffer's end on its last page (host.c, dw_pixels). FruityMusic's radio wrote whole audio chunks in one call: it
// stalled 524 ms and GTA VI died in its stream decoder, whose decode jobs sit 14 bytes after the ring (FruitBasket#15).
// GPU memory (copy_bounds.h fb_gpu_range) is refused: the SDK's copy there can bring down the whole console.
static int kw_proc_in(uint64_t a, void *b, size_t n, void *p) { if (fb_gpu_range(a, n)) return -1; return __real_kernel_proc_copyin(*(pid_t *)p, b, (intptr_t)a, n); }
static int kw_proc_out(uint64_t a, void *b, size_t n, void *p) { if (fb_gpu_range(a, n)) return -1; return __real_kernel_proc_copyout(*(pid_t *)p, (intptr_t)a, b, n); }
int __wrap_kernel_proc_copyin(pid_t p, const void *b, intptr_t a, size_t n) { LOCK; int r = fb_copy_bounded((uint64_t)a, (void *)b, n, kw_proc_in, &p); UNLOCK; return r; }
int __wrap_kernel_proc_copyout(pid_t p, intptr_t a, void *b, size_t n) { LOCK; int r = fb_copy_bounded((uint64_t)a, b, n, kw_proc_out, &p); UNLOCK; return r; }
uint64_t __wrap_kernel_getlong(intptr_t a) { LOCK; uint64_t r = __real_kernel_getlong(a); UNLOCK; return r; }
intptr_t __wrap_kernel_get_proc(pid_t p) { LOCK; intptr_t r = __real_kernel_get_proc(p); UNLOCK; return r; }
int __wrap_kernel_get_vmem_protection(pid_t p, intptr_t a, size_t n) { LOCK; int r = __real_kernel_get_vmem_protection(p, a, n); UNLOCK; return r; }
int __wrap_kernel_set_vmem_protection(pid_t p, intptr_t a, size_t n, int prot) { LOCK; int r = __real_kernel_set_vmem_protection(p, a, n, prot); UNLOCK; return r; }
