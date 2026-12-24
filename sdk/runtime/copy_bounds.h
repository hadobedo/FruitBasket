// Bounded transfer helpers. No platform calls or target-address assumptions.
// GPL-3.0-or-later; see the repository LICENSE.
#pragma once
#include <stddef.h>
#include <stdint.h>

static inline int fb_copy_range_ok(uint64_t remote, uintptr_t local, size_t length) {
    return !length || (remote && local && length - 1 <= UINT64_MAX - remote &&
                       length - 1 <= UINTPTR_MAX - local);
}

static inline size_t fb_copy_piece(uint64_t remote, uintptr_t local, size_t remaining) {
    size_t rp = (size_t)(UINT64_C(0x1000) - (remote & UINT64_C(0xfff)));
    size_t lp = (size_t)((uintptr_t)0x1000 - (local & (uintptr_t)0xfff));
    if (remaining > rp) remaining = rp;
    if (remaining > lp) remaining = lp;
    return remaining;
}

typedef int (*fb_copy_fn)(uint64_t remote, void *local, size_t length, void *context);

static inline int fb_copy_bounded(uint64_t remote, void *local, size_t length,
                                  fb_copy_fn copy, void *context) {
    uintptr_t address = (uintptr_t)local;
    if (!fb_copy_range_ok(remote, address, length) || (length && !copy)) return -1;
    while (length) {
        size_t piece = fb_copy_piece(remote, address, length);
        int result = copy(remote, (void *)address, piece, context);
        if (result) return result;
        length -= piece;
        if (length) { remote += piece; address += piece; }
    }
    return 0;
}

// Memory a game maps through the GPU's memory mapper (firmware module a53mm): texture pixels and other GPU buffers. The
// debugger call (mdbg_copyin / mdbg_copyout, which kernel_proc_copyin / copyout try first) must never touch it. A game
// reserves gigabytes of it and puts memory in piece by piece; a 2 MB block that is reserved with nothing in it yet has an
// entry with address 0, and for any page of it but the first the kernel stops the whole console instead of returning an
// error ("[A53MM] assertion failed ... pa == 0 || is_app_pa(sc, pa)"). GTA VI has 8,000 to 12,000 such blocks while it
// loads (firmware 4.51, 2026-12-24). In the page tables they are plainly not present (entry 0xe4).
#define FB_GPU_LO UINT64_C(0x80000000000)
#define FB_GPU_HI UINT64_C(0xF0000000000)
static inline int fb_gpu_range(uint64_t remote, size_t length) {   // does any of it lie there?
    return length && remote < FB_GPU_HI && (remote >= FB_GPU_LO || length > FB_GPU_LO - remote);
}
