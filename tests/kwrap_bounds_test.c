// kwrap.c's game copies (FruitBasket#15): every piece that reaches the SDK's copy stays inside one 4 KB page on both
// sides, all of it arrives in order, and a failing piece stops the copy. Built by kwrap_bounds_test.py.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
int __wrap_kernel_proc_copyin(pid_t p, const void *b, intptr_t a, size_t n);
int __wrap_kernel_proc_copyout(pid_t p, intptr_t a, void *b, size_t n);
static uint8_t game[64 * 1024];   // the "game": addresses 0x10000000 + offset
#define BASE 0x10000000ull
static int calls, fail_at = -1;
static void one_page(uint64_t a, const void *l, size_t n) {
    assert(n && (a & ~0xfffull) == ((a + n - 1) & ~0xfffull));
    assert(((uintptr_t)l & ~(uintptr_t)0xfff) == (((uintptr_t)l + n - 1) & ~(uintptr_t)0xfff));
}
int __real_kernel_proc_copyin(pid_t p, const void *b, intptr_t a, size_t n) {
    (void)p; one_page((uint64_t)a, b, n); if (calls++ == fail_at) return -1;
    memcpy(game + ((uint64_t)a - BASE), b, n); return 0;
}
int __real_kernel_proc_copyout(pid_t p, intptr_t a, void *b, size_t n) {
    (void)p; one_page((uint64_t)a, b, n); if (calls++ == fail_at) return -1;
    memcpy(b, game + ((uint64_t)a - BASE), n); return 0;
}
// (the rest of kwrap.c's wrapped calls: not used here)
int __real_kernel_copyin(const void *u, intptr_t k, size_t n) { (void)u; (void)k; (void)n; return -1; }
int __real_kernel_copyout(intptr_t k, void *u, size_t n) { (void)k; (void)u; (void)n; return -1; }
uint64_t __real_kernel_getlong(intptr_t a) { (void)a; return 0; }
intptr_t __real_kernel_get_proc(pid_t p) { (void)p; return 0; }
int __real_kernel_get_vmem_protection(pid_t p, intptr_t a, size_t n) { (void)p; (void)a; (void)n; return -1; }
int __real_kernel_set_vmem_protection(pid_t p, intptr_t a, size_t n, int r) { (void)p; (void)a; (void)n; (void)r; return -1; }
static uint8_t src[40 * 1024 + 64] __attribute__((aligned(4096))), dst[40 * 1024 + 64] __attribute__((aligned(4096)));
int main(void) {
    for (size_t i = 0; i < sizeof src; i++) src[i] = (uint8_t)(i * 7 + 3);
    // a ring-sized write (30,720 B) at an odd place, from an odd local address: the radio's shape
    calls = 0;
    assert(!__wrap_kernel_proc_copyin(1, src + 5, (intptr_t)(BASE + 0x152), 30720));
    assert(!memcmp(game + 0x152, src + 5, 30720) && calls >= 8);
    assert(game[0x151] == 0 && game[0x152 + 30720] == 0);   // nothing outside it
    calls = 0;
    assert(!__wrap_kernel_proc_copyout(1, (intptr_t)(BASE + 0x152), dst + 9, 30720));
    assert(!memcmp(dst + 9, src + 5, 30720));
    // small and zero-length copies
    assert(!__wrap_kernel_proc_copyout(1, (intptr_t)(BASE + 0xFFC), dst, 8));   // across a page: two pieces
    assert(!__wrap_kernel_proc_copyin(1, src, (intptr_t)BASE, 0));
    // a failing piece stops the copy and says so
    calls = 0; fail_at = 2;
    assert(__wrap_kernel_proc_copyin(1, src, (intptr_t)(BASE + 0x8000), 16384) == -1 && calls == 3);
    // the game's GPU memory (copy_bounds.h): refused, the SDK's copy is never asked
    calls = 0; fail_at = -1;
    assert(__wrap_kernel_proc_copyout(1, (intptr_t)0x804309b8000, dst, 16) == -1);
    assert(__wrap_kernel_proc_copyin(1, src, (intptr_t)0x804309b8000, 16384) == -1 && !calls);
    puts("kwrap bounds: passed");
    return 0;
}
