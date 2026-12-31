// host.c - phoned: the GTA VI (PPSA38500) phone app host. The resident payload that puts custom apps into the phone.
// Send it once (before the game loads the phone: at boot or before starting the game); it stays resident and follows
// game restarts. Apps are separate payloads (client.c + the app's app.c) that register with the host over UDP
// (proto.h) at any time: they appear on the home grid at the next phone open and disappear when they stop.
//
//  * load hook 0x209de30 (LOAD cave): the phone launcher, home screen and app tile are edited as the game loads them
//    (once per session): the cave finds each by a name it holds and hands the original to the host, which runs the
//    file's edit program on it (edit.c; files.h from phonekit/framework.py: none of the game's bytes are in this
//    payload); the game's unused dev-app screen (app_sandbox_main, loaded on every app open) is swapped for the focused app's screen.
//  * event hook 0x33ae110 (EV cave): CELLPHONE events -> grid focus (which app is active) and app button events.
//  * walker hook 0x25ca33c (WK cave): learns the hint-widget class (our models' class) and the home screen's app list.
//  * notify hook 0x71604f0 (NT cave, script thread): allocates + registers the two models PhoneApp / PhoneAppUI,
//    writes ints and RawTexts the game's way; calls the G cave, which appends the apps to the home grid's list.
// Control block CTL (ctl.inc: the free end of libSceNpCppWebApi.prx's data page) is shared with the caves and apps
// (phoned/ctl): see docs/internals.md.
// Triggers in /data/fruitbasket/phoned: stop (remove the hooks + exit), killgame (end the game: test restarts).
// The FruitBasket app (the store) is built into phoned: at start phoned installs it when it is missing, older than
// the built-in copy, or damaged (its app.elf doesn't match the SHA-256 in its app.json or of the built-in copy).
// Installed apps (/data/fruitbasket/apps/<slug>/app.elf): started through the ELF loader (127.0.0.1:9021) when phoned
// starts and again when one dies (no heartbeat), up to LAUNCH_TRIES times. Not: apps that stopped themselves (stop
// trigger: FruitBasket's Stop, or App(close_on_exit=True) left by the player) until FruitBasket's Start (<dir>/start),
// and apps with a file named "disabled" in their folder.
#include <stdint.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <stdarg.h>
#include <stddef.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <dirent.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
#include "copy_bounds.h"
#include "proto.h"
#include "audio_settings.h"
#include "audio_host.h"        // which audio state version audiod reads (4: eight slots, 5: a count)
#include "capacity.h"          // how many apps at once, and where each goes (pure: tests/capacity_test.py)
#define NAPPS CAP_TABLE        // the app table (PH_MAXAPPS stays 8: older apps, hosts and mixers)
#include "files.h"           // framework edit programs (launcher, home, tile) + the needles the load cave finds files by
#include "caves.h"
#ifndef FB_WAKE_COPY
#include "store.h"           // the FruitBasket app (STORE_ELF, STORE_JSON): phoned installs / repairs it
#include "rest.h"            // waker.c and the slim phoned it brings back after Rest Mode (WAKER_ELF, WAKE_ELF)
#endif
#include "sha256.h"
#include "fbutil.h"
#define FB_GAME_NO_KERNEL     // (fbgame.h: ps5/kernel.h declares the kernel calls)
#include "fbgame.h"          // fb_game_version
#include "gamesyms.h"        // the game address tables (sdk/game/*.txt, tools/gametable.py): sym_tick checks them

#define TITLE "PPSA38500"
#define ROOT  FB_ROOT
#define PDIR   ROOT "/phoned"
#define OWNER PDIR "/owner"            // single instance: the newest host wins
#define ICON_OFF PDIR "/no_owned_icons"
static int g_icons, g_build_known, g_icon_tile, g_icon_edit;
#define HOST_ID 0x50484f4eu           // 'PHON': CTL APPID of the host's models
#define MODEL0 "PhoneApp"
#define MODEL1 "PhoneAppUI"
#define MODEL2 "PhoneCard"             // the home-screen card's models
#define MODEL3 "PhoneCardUI"
#define MENT  (CTL + 0x3d0)   // 2 x u64 handle entries of models 2, 3
#define MSLOT (CTL + 0x3e0)   // 3 x {u32 handle, u32 owner} (ASEL 4, 5, 6)
#define MODEL4 "PhoneNav"              // the active app's page (single-screen apps: panels bound to it)
#define MENT4 (CTL + 0x3f8)   // u64 handle entry of model 4
#define MODEL5 "PhoneExt"              // more app values (PH_CAP_EXT): the page again (slot 10), app int 4, texts 6, 7
#define MODEL6 "PhoneExt2"             // app ints 5, 6, texts 8, 9
#define MENT5 (CTL + 0x400)   // 2 x u64 handle entries of models 5, 6 (MENT4 + 8 * (k - 4))
#define MSLOT5 (CTL + 0x410)  // 2 x {u32 handle, u32 owner} of models 5, 6 (ASEL 7, 8)
#define NMODEL 7
#define LOAD_MAX 0x3c0                // the load cave's room (the event cave is 0x400 after it)
#define APPAREA (4u << 20)            // buffer room for app screens (append-only: a screen the game parsed is never overwritten)
_Static_assert(NFILES == 3, "framework files: launcher, home, tile");

// ---- eboot sites / caves ----
#define SITE  0x209de30ull   // load
#define CAVE  0x805af100ull
#define ESITE 0x33ae110ull   // event
#define ECAVE 0x805af500ull
#define WSITE 0x25ca33cull   // walker
#define WCAVE 0x805af600ull
#define NSITE 0x71604f0ull   // notify (script thread)
#define NCAVE 0x805ae200ull
#define GCAVE 0x805aea00ull   // grid (called from NCAVE)
#define PSITE 0x6f5d2e0ull   // always-on (GET_ENTITY_COORDS, pp.asm)
#define PSITE_025 0x707c1d0ull   // PLAYER_PED_ID: only adopt a previous host's jump, never install one here
#define PCAVE 0x805af700ull
#define RCAVE 0x805afc00ull   // list rows (r.asm), called by the always-on hook: written and compared with it
#define R_MAX 0x300
#define FCAVE 0x805afa00ull   // game toasts / help text (fs.asm), called by the always-on hook: written and compared with it
#define F_MAX 0x200
static const uint8_t ORIG[8]  = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56};
static const uint8_t EORIG[8] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56};
static const uint8_t WORIG[8] = {0xc6, 0x85, 0x5b, 0xfd, 0xff, 0xff, 0x01, 0xc7};
static const uint8_t NORIG[8] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56};
static const uint8_t PORIG[8] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56};

// ---- control block (see docs/internals.md) ----
#define CTL   CTL_VA        // caves.h, from ctl.inc: 0x8073e000 (0.2.2 and older: 0xE7C2000, the game's own table - issue #8)
#define CTL_N 0x1080
#define READY (CTL + 0x00)
#define CALLS (CTL + 0x04)
#define BUF   (CTL + 0x08)
#define ALLOC (CTL + 0x10)
#define CLAIM (CTL + 0x14)
#define NTAB  (CTL + 0x18)
#define WAITS (CTL + 0x1c)
#define TAB   (CTL + 0x40)    // 4 x 0x40 file entries
#define LIDX  (CTL + 0x540)   // load cave: loads recorded; LRING 8 x 0x20 {u32 size, 0, head[16], tail[8]} (diagnostics)
#define LRING (CTL + 0x550)
#define TXT   (CTL + 0x140)   // 4 x 0x80 UTF-8 text buffers
#define TREQ  (CTL + 0x500)
#define WCNT  (CTL + 0x510)
#define WIDX  (CTL + 0x518)
#define GFOFF (CTL + 0x514)   // u32 UiHomeScreenApp._focusedIndex's offset (+8) for the G cave's notice (0: none)
#define FOCIDX 0x0992be21u    // joaat_cs _focusedIndex
#define WHINT (CTL + 0x51c)   // u32 1: wk.asm stops logging the hint-widget texts (g_htype known)
#define TDST  (CTL + 0x520)   // 4 x u32 object << 16 | offset
#define GREQ  (CTL + 0x700)
#define SBIN  (CTL + 0xee0)   // 4 x u32 threads inside hook i's code (spring.inc: nt, load, ev, wk)        FROZEN
#define SBEN  (CTL + 0xef0)   // 4 x u32 1 = hook i's code runs (0: the site runs the game's own code)       FROZEN
#define SBIN2 (CTL + 0xe98)   // u32 SBIN of the always-on hook (its own springboard block, spring.inc)       FROZEN
#define SBEN2 (CTL + 0xe9c)   // u32 SBEN of the always-on hook                                                FROZEN
#define CTLVER (CTL + 0x7f0)  // u32 CTL_LAYOUT (caves.h) of the host that set the control block up        FROZEN
#define SESSION (CTL + 0x7f4) // u32 this game session's id: phoned/seen (screens the game showed) is for it FROZEN
#define NCREQ (CTL + 0xe40)   // u32 native call (nt.asm): 1 = call, 2 busy, 3 done; block NCREQ..+0x9c, args 16 x u64 at CTL + 0x650 (apps write it)
#define GCNT  (CTL + 0x704)
#define GOBJ  (CTL + 0x708)
#define GLTY  (CTL + 0x720)
#define GENT3 (CTL + 0x728)
#define GENT4 (CTL + 0x730)
#define GITY  (CTL + 0x738)
#define GLAST (CTL + 0x748)
#define GDIAG (CTL + 0x74c)
#define HSLOT3 (CTL + 0x750)  // +8: HSLOT4
#define APPID (CTL + 0x760)   // u32 owner of the registered models (HOST_ID)
#define GTAB  (CTL + 0x340)   // 8 x {item handle entry, box handle entry} (G cave)
#define GN    (CTL + 0x3c0)
#define GROWN (CTL + 0x3c4)
#define GGEN  (CTL + 0x3c8)   // u32: GTAB / GN changed (the G cave applies it to an open phone's list too)
#define EIDX  (CTL + 0x800)
#define EENT  (CTL + 0x840)   // 64 x 16 event ring
#define WENT  (CTL + 0xc40)   // 16 x 32 walker ring
#define AREQ  (CTL + 0xf80)
#define ATYPE (CTL + 0xf88)
#define ANAME (CTL + 0xf90)
#define AOBJ  (CTL + 0xf98)
#define AHEAP (CTL + 0xfa0)
#define AZERO (CTL + 0xfa8)
#define AHIDX (CTL + 0xfac)
#define AINIT (CTL + 0xfb0)
#define AENT  (CTL + 0xfd8)
#define TCOPY (CTL + 0x1000)
#define ASEL  (CTL + 0x1058)
#define VS1   (CTL + 0x420)   // the values (nt.asm vsvc): seq at the start of a write
#define VS2   (CTL + 0x424)   // seq at its end
#define VDONE (CTL + 0x428)   // (cave) the seq applied in full
#define VDATA (CTL + 0x440)   // {u32 mask, u32 gen, 14 x u32 value}
#define AENT2 (CTL + 0x1060)
#define CELLPHONE 0xc44a10d7u
#define EV_FOCUS  0x984750e7u  // CELLPHONE {app id, index}: an app on the home grid got focus
#define HINT_HDR_RAW 0x2e28dfdcu   // _widgetHeaderRawText / _widgetSubheaderRawText: walker hits that show the
#define HINT_SUB_RAW 0xb0eb3848u   // hint-widget class (the class our models are made of)
#define APP_LIST  0x5bb4c195u  // UiHomeScreenApp._homeScreenDynamicAppList
#define HEAP_LO 0xf000000000ull
#define HEAP_HI 0xf100000000ull
static int heap(uint64_t p) { return p >= HEAP_LO && p < HEAP_HI; }

int sceKernelGetAppInfo(int pid, void *info);
#define FB_LOG_PATH PDIR "/phoned.log"
#include "fblog.h"
#include "power_state.h"
static double phone_now(void) { struct timeval tv; gettimeofday(&tv, NULL); return tv.tv_sec + tv.tv_usec / 1e6; }
static void phone_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); log_line(fmt, ap); va_end(ap);
}
#define L phone_log
static int phone_trigger(const char *name) {
    char p[256]; struct stat st; snprintf(p, sizeof p, "%s/%s", PDIR, name);
    if (stat(p, &st)) return 0; unlink(p); return 1;
}

// ---- the game process and its memory ----
static int title_of_pid(pid_t pid, char out[16]) {
    uint8_t info[0x100]; memset(info, 0, sizeof info);
    if (sceKernelGetAppInfo(pid, info)) return -1;
    for (size_t i = 0; i + 9 <= sizeof info; i++) {
        size_t k;
        for (k = 0; k < 9; k++) { uint8_t c = info[i + k]; if (k < 4 ? (c < 'A' || c > 'Z') : (c < '0' || c > '9')) break; }
        if (k == 9) { memcpy(out, info + i, 9); out[9] = 0; return 0; }
    }
    return -1;
}
static pid_t find_gta(void) {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t sz = 0; uint8_t *buf, *p; pid_t found = -1; char tid[16];
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) || !(buf = malloc(sz))) return -1;
    if (sysctl(mib, 4, buf, &sz, NULL, 0)) { free(buf); return -1; }
    for (p = buf; p < buf + sz;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)p;
        if (ki->ki_structsize <= 0) break;
        p += ki->ki_structsize;
        if (ki->ki_pid <= 0 || strncmp(ki->ki_comm, "eboot.bin", 9)) continue;
        if (!title_of_pid(ki->ki_pid, tid) && !strcmp(tid, TITLE)) { found = ki->ki_pid; break; }
    }
    free(buf); return found;
}
// code (read-only pages too): through the game's page tables
static pid_t g_pid = -1; static uint64_t g_dmap, g_cr3;
// Rest Mode (store #19, found by bemfavivaEC807E52): the PS5 stops the game about 10 s before it sleeps and while it
// wakes. Touching its memory then, or sending an ELF to the loader right after the wake, hangs the wake (a cold boot).
static int g_gsusp;          // the game is stopped: no reads or writes of it (rest_tick)
static double g_quiet;       // until then: nothing to the ELF loader (just woke, or the game just resumed)
static uint64_t proc_cr3(pid_t pid) {
    if (g_gsusp) return 0;
    intptr_t proc = kernel_get_proc(pid); if (!proc || !KERNEL_OFFSET_VMSPACE_VM_PMAP) return 0;
    uint64_t vms = (uint64_t)kernel_getlong(proc + KERNEL_OFFSET_PROC_P_VMSPACE), d[2];
    if (!vms || kernel_copyout((intptr_t)(vms + KERNEL_OFFSET_VMSPACE_VM_PMAP + 32), d, sizeof d)) return 0;
    g_dmap = d[0] - d[1]; return d[1];
}
static uint64_t g_noent;     // v2p: the last entry it found without memory
static uint64_t v2p(uint64_t va, uint64_t *lim) {
    uint64_t e = g_cr3 & 0x000ffffffffff000ull;
    for (int sh = 39; sh >= 12; sh -= 9) {
        e = (uint64_t)kernel_getlong((intptr_t)(g_dmap + e + ((va >> sh) & 0x1ff) * 8));
        if (!(e & 1)) { g_noent = e; return (uint64_t)-1; }
        if ((e & 0x80) || sh == 12) {
            e &= (1ull << 52) - (1ull << sh); e |= va & ((1ull << sh) - 1);
            if (lim) *lim = (e | ((1ull << sh) - 1)) + 1; return e;
        }
        e &= 0x000ffffffffff000ull;
    }
    return (uint64_t)-1;
}
static int prw(uint64_t va, void *buf, size_t len, int w) {
    uintptr_t local = (uintptr_t)buf;
    if (g_gsusp) return -1;
    if (!fb_copy_range_ok(va, local, len)) return -1;
    while (len) {
        uint64_t lim = 0, pa = v2p(va, &lim); if (pa == (uint64_t)-1) return -1;
        if (lim <= pa || pa > UINT64_MAX - g_dmap) return -1;
        uint64_t target = g_dmap + pa;
        size_t c = len;
        if ((uint64_t)c > lim - pa) c = (size_t)(lim - pa);
        c = fb_copy_piece(va, local, c);
        c = fb_copy_piece(target, local, c);
        if (!fb_copy_range_ok(target, local, c)) return -1;
        if (w ? kernel_copyin((void *)local, (intptr_t)target, c) : kernel_copyout((intptr_t)target, (void *)local, c)) return -1;
        len -= c;
        if (len) { va += c; local += c; }
    }
    return 0;
}
// The game's GPU memory (its textures' pixels, copy_bounds.h fb_gpu_range): only ever through its page tables. The
// debugger call works there too, until it meets a block the game has reserved but not filled: that stops the whole
// console. A texture made while the game loads can point into one for a moment, and phoned painted its apps' pictures
// right then: the kernel panics on the loading screen. Here such a page is not present, an error, and the picture's next
// pass (0.5 s) tries again. A game on its way out is left alone: its page tables go away under it.
static int game_leaving(void) {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)g_pid}; static uint8_t b[8192]; size_t len = sizeof b;
    if (sysctl(mib, 4, b, &len, NULL, 0) || len < sizeof(struct kinfo_proc)) return 1;
    const struct kinfo_proc *k = (const struct kinfo_proc *)b;
    return k->ki_pid != g_pid || k->ki_stat == 5 || (k->ki_flag & 0x2000);   // (SZOMB, P_WEXIT)
}
static int gpu_copy(uint64_t a, void *b, size_t n, int w) {
    static pid_t said; static unsigned nskip;
    for (size_t o = 0; o < n; ) {
        size_t c = n - o < 0x4000 ? n - o : 0x4000;
        if (g_gsusp || game_leaving()) return -1;
        if (prw(a + o, (uint8_t *)b + o, c, w)) {
            if (said != g_pid) { said = g_pid; nskip = 0; }
            if (++nskip <= 5) L("gpu memory %lx: not there yet (entry %lx), left for the next pass", (unsigned long)(a + o), (unsigned long)g_noent);
            return -1; }
        o += c;
    }
    return 0;
}
// data (bss/heap): through the process first, which also pages in memory the game has not touched yet
static int data_piece(uint64_t a, void *b, size_t n, void *context) {
    int w = *(const int *)context;
    if (g_gsusp) return -1;
    if (fb_gpu_range(a, n)) return gpu_copy(a, b, n, w);
    int result = w ? kernel_proc_copyin(g_pid, b, (intptr_t)a, n) : kernel_proc_copyout(g_pid, (intptr_t)a, b, n);
    // Keep the existing fallback, limited to this one piece. A failed piece
    // never causes the complete logical transfer to be replayed.
    return result ? prw(a, b, n, w) : 0;
}
static int dw(uint64_t a, const void *b, size_t n) { int w = 1; if (fb_gpu_range(a, n)) return gpu_copy(a, (void *)b, n, 1); return fb_copy_bounded(a, (void *)b, n, data_piece, &w); }
static int dr(uint64_t a, void *b, size_t n) { int w = 0; if (fb_gpu_range(a, n)) return gpu_copy(a, b, n, 0); return fb_copy_bounded(a, b, n, data_piece, &w); }
// a picture's pixels. In the game's GPU memory: gpu_copy. In ours (gm_get: plain memory of the game's) in one go (~8 ms
// for 64 KB; 4 KB pieces took ~40), pieces only if that fails.
// The one go is mdbg's alone, never kernel_proc_copyin / copyout: when mdbg fails those fall back to the SDK's pipe with
// whole game pages (16 KB and up), and a pipe write of 8 KB or more waits for a reader that never comes. phoned hung there
// for good (wait channel pipdwt) while it made a home icon, and the icons after it were never drawn. That fallback also
// runs past the buffer's end on its last page. A piece (copy_bounds.h: 4 KB at most, within one page) does neither.
static int dw_pixels(uint64_t a, const void *b, size_t n) { if (g_gsusp) return -1; return fb_gpu_range(a, n) || mdbg_copyin(g_pid, b, (intptr_t)a, n) ? dw(a, b, n) : 0; }
static int dr_pixels(uint64_t a, void *b, size_t n) { if (g_gsusp) return -1; return fb_gpu_range(a, n) || mdbg_copyout(g_pid, (intptr_t)a, b, n) ? dr(a, b, n) : 0; }
static uint32_t rdw(uint64_t a) { uint32_t v = 0; dr(a, &v, 4); return v; }
static uint64_t rq(uint64_t a) { uint64_t v = 0; dr(a, &v, 8); return v; }
static int w32(uint64_t a, uint32_t v) { return dw(a, &v, 4); }
static int w64(uint64_t a, uint64_t v) { return dw(a, &v, 8); }
static int allz(const uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) if (b[i]) return 0; return 1; }
static int hexb(const char *h, uint8_t *o, int max) {   // -1 if the code does not fit (never install a truncated cave)
    int n = 0; for (; h[0] && h[1]; h += 2) { if (n >= max) return -1; unsigned v; sscanf(h, "%2x", &v); o[n++] = (uint8_t)v; } return n; }
static uint32_t joaat(const char *s) { uint32_t h = 0; for (; *s; s++) { uint8_t c = (uint8_t)*s; if (c >= 'A' && c <= 'Z') c += 32; h += c; h += h << 10; h ^= h >> 6; } h += h << 3; h ^= h >> 11; h += h << 15; return h; }
static uint32_t joaat_cs(const char *s) { uint32_t h = 0; for (; *s; s++) { h += (uint8_t)*s; h += h << 10; h ^= h >> 6; } h += h << 3; h ^= h >> 11; h += h << 15; return h; }
static void jmp_at(uint8_t j[8], const uint8_t orig[8], uint64_t site, uint64_t cave, int nops) {   // jmp cave + nop padding
    memcpy(j, orig, 8); int32_t r = (int32_t)(cave - (site + 5)); j[0] = 0xe9; memcpy(j + 1, &r, 4); memset(j + 5, 0x90, nops);
}

// ---- hooks: springboards (sb.asm, spring.inc) and the hooks' code behind them ----
// Each site jumps to its springboard entry, written once per game and never changed. The entry counts the threads in
// the hook's code (SBIN) and runs it only while SBEN is set; the code goes back to the entry's tail, which runs the
// site's displaced instructions. So a host replaces a hook's code while the game runs: SBEN 0, wait for SBIN 0, rewrite,
// SBEN 1. A thread counts itself in (a locked add) before it reads SBEN: once the host has cleared SBEN and then reads
// SBIN 0, no thread is in the code and none can enter it. Meanwhile the site runs the game's own code.
#define SPRING 0x805ae000ull   // 4 entries of 0x40 (spring.inc)
#define SB_N   0x100
#define SPRING2 0x805ae100ull  // the always-on hook's entry (sb2.asm; FruitBasket 0.2: a game hooked by a pre-0.2.0 test build gets it added)
#define SB2_N  0x40
// The code space (fbcode.h, cp_*): the free end of the game module mapped at 0x801a0000; its top 8 KB is phoned's own
// code (spring.inc), the rest is handed out
#define CP_END 0x805ac04eull
#define CP_LO  0x805ac0c0ull
#define CP_HI  0x805ae000ull   // (above: phoned's own code, spring.inc: 0x805ae000..0x805b0000)
#define CP_N   64
#define CODEF  PDIR "/code"
#define HKF    PDIR "/hooks"     // per game process, like CODEF: only read after cp_session, which removes an earlier game's
#define ROF    PDIR "/rodata"
#define GMF    PDIR "/gpumem"
#define CP_SETTLE 15.0   // seconds a code space mismatch must stay before it counts (cp_module)
static const uint8_t CP_SIG[16] = {0x48,0x83,0x3d,0xc2,0xe0,0x18,0x00,0x00,0x75,0xac,0xeb,0xb6,0x31,0xdb,0xeb,0xe7};   // its last code bytes
static int cp_module(void) {   // 1 the module is the known build, 0 another, -1 not loaded yet (unreadable, or still zero)
    uint8_t sig[16], m[16]; if (dr(CP_END - 16, sig, 16) || dr(0x801a0010ull, m, 16)) return -1;
    if (!memcmp(sig, CP_SIG, 16)) return 1;
    // at the game's start the module's place may be mapped before its code is in: no prologue at its first function
    // yet, or the tail still zero - not loaded yet (asked again), not another build
    if (allz(sig, 16) || allz(m, 16) || m[0] != 0x55) return -1;
    // another payload can hold the game still while it loads (an fps unlock that patches it at boot): the tail may
    // still be half in then. Only a mismatch that stays for CP_SETTLE seconds of this process means another build.
    static pid_t mpid; static double mt0; double now = phone_now();
    if (mpid != g_pid) { mpid = g_pid; mt0 = now; }
    if (now - mt0 < CP_SETTLE) return -1;
    static pid_t said; if (said != g_pid) { said = g_pid; L("code space module: last code bytes %02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x, first %02x%02x%02x%02x",
        sig[0], sig[1], sig[2], sig[3], sig[4], sig[5], sig[6], sig[7], sig[8], sig[9], sig[10], sig[11], sig[12], sig[13], sig[14], sig[15], m[0], m[1], m[2], m[3]); }
    return 0;
}
#define G_MAX  0x640
enum { H_NT, H_LOAD, H_EV, H_WK, H_PP, NHOOK };
#define NCORE 4               // hooks 0..3: one springboard block, all or none; H_PP: on its own
#define HALL ((1u << NHOOK) - 1)
#define HCORE ((1u << NCORE) - 1)
static const struct hook { const char *name; uint64_t site; const uint8_t *orig; int nops; uint64_t code; int max; const char *hex; const char *const *old; } HK[NHOOK] = {
    { "notify", NSITE, NORIG, 1, NCAVE, 0x770, NT_HEX, (const char *const[]){ "\x50\x51\x48\x8b\x07", "\x83\x3c\x25", "\xF0\xFF\x04\x25", 0 } },
    { "load", SITE, ORIG, 1, CAVE, LOAD_MAX, LOAD_HEX, (const char *const[]){ 0 } },
    { "event", ESITE, EORIG, 1, ECAVE, 100, EV_HEX, (const char *const[]){ 0 } },
    { "walker", WSITE, WORIG, 2, WCAVE, 0xc0, WK_HEX, (const char *const[]){ "\xc6\x85\x5b\xfd", 0 } },   // (old: earlier builds' first bytes)
    { "always-on", PSITE, PORIG, 1, PCAVE, 0x1c0, PP_HEX, (const char *const[]){ 0 } } };
static uint8_t g_hc[NHOOK][0x770], g_gc[G_MAX], g_sb[SB_N], g_sb2[SB2_N]; static int g_hn[NHOOK], g_gn;   // this build's code
static uint8_t g_rc[R_MAX]; static int g_rn;   // the list rows' code (r.asm)
static uint8_t g_fc[F_MAX]; static int g_fn;   // the game toasts' code (fs.asm)
static unsigned g_hmask = HCORE;   // the hooks this phoned runs (H_PP: once its site is ours, with this build's springboard)
static uint64_t sbin(int h) { return h == H_PP ? SBIN2 : SBIN + 4 * h; }
static uint64_t sben(int h) { return h == H_PP ? SBEN2 : SBEN + 4 * h; }
static int g_nt;      // notify + grid code are this build's and on: models and grid entry available
static int g_legacy;  // the game has hooks this phoned can't take over (an older FruitBasket's): until the game restarts
static void stale_write(void);
static int hooks_decode(void) {
    memset(g_hc, 0, sizeof g_hc); memset(g_gc, 0, sizeof g_gc);   // (the areas' zero padding)
    if (hexb(SB_HEX, g_sb, sizeof g_sb) != SB_N || hexb(SB2_HEX, g_sb2, sizeof g_sb2) != SB2_N) { L("springboards: not %d bytes", SB_N); return -1; }
    for (int h = 0; h < NHOOK; h++) if ((g_hn[h] = hexb(HK[h].hex, g_hc[h], HK[h].max)) < 0) { L("%s code too big for its area", HK[h].name); return -1; }
    if ((g_gn = hexb(G_HEX, g_gc, G_MAX)) < 0) { L("grid code too big for its area"); return -1; }
    memset(g_rc, 0, sizeof g_rc); if ((g_rn = hexb(R_HEX, g_rc, R_MAX)) < 0) { L("list rows code too big for its area"); return -1; }
    memset(g_fc, 0, sizeof g_fc); if ((g_fn = hexb(FS_HEX, g_fc, F_MAX)) < 0) { L("game toasts code too big for its area"); return -1; }
    return 0;
}
static uint64_t sb_entry(int h) { return h == H_PP ? SPRING2 : SPRING + 0x40ull * h; }
// A hook's code is compared and written as its whole area (HK max, G_MAX), zero-padded after the code: an update
// to a shorter build clears the old tail, and an old build with extra bytes still counts as different.
static int hook_same(int h) {   // 1: the game has this build's code for hook h (notify: and the grid code it calls)
    uint8_t cur[0x770]; if (prw(HK[h].code, cur, HK[h].max, 0) || memcmp(cur, g_hc[h], HK[h].max)) return 0;
    if (h == H_NT) { uint8_t g[G_MAX]; if (prw(GCAVE, g, G_MAX, 0) || memcmp(g, g_gc, G_MAX)) return 0; }
    if (h == H_PP) { uint8_t r[R_MAX]; if (prw(RCAVE, r, R_MAX, 0) || memcmp(r, g_rc, R_MAX)) return 0; }   // (the code it calls)
    if (h == H_PP) { uint8_t f[F_MAX]; if (prw(FCAVE, f, F_MAX, 0) || memcmp(f, g_fc, F_MAX)) return 0; }
    return 1;
}
static int area_free(uint64_t a, int n, const uint8_t *mine, const char *const *old) {   // zero, or our code (this or an earlier build)
    uint8_t cur[0x770]; if (prw(a, cur, n, 0)) return 0;
    if (allz(cur, n) || !memcmp(cur, mine, 4)) return 1;
    for (; old && *old; old++) if (!memcmp(cur, *old, strlen(*old))) return 1;
    return 0;
}
static int hooks_drain(unsigned mask) {   // the hooks in mask off, then wait (<= 5 s) until no thread is inside them: 1 drained
    for (int h = 0; h < NHOOK; h++) if ((mask >> h & 1) && w32(sben(h), 0)) return 0;
    for (int i = 0; i < 500; i++) {
        usleep(10000); int busy = 0;
        for (int h = 0; h < NHOOK; h++) if (mask >> h & 1) { uint32_t in = 1; if (dr(sbin(h), &in, 4)) return 0; busy |= in != 0; }
        if (!busy) return 1;
    }
    return 0;
}
// After a rewrite, a hook stays off for SETTLE before it is on again: a thread can fetch the code's old bytes ahead of
// counting itself in; it then reads SBEN 0 and takes the tail, as long as SBEN stays 0 for longer than it runs ahead
// (the springboard test shows a crash without this wait)
#define SETTLE_US 20000
static int hooks_on(unsigned mask) { int e = 0; for (int h = 0; h < NHOOK; h++) if (mask >> h & 1) e |= w32(sben(h), 1); return e; }
static int hook_write(int h) {   // only while hook h is off and drained, or not reachable yet (the whole area: see hook_same)
    if (h == H_NT && prw(GCAVE, g_gc, G_MAX, 1)) return -1;
    if (h == H_PP && (prw(RCAVE, g_rc, R_MAX, 1) || prw(FCAVE, g_fc, F_MAX, 1))) return -1;   // (before the hook that calls them)
    return prw(HK[h].code, g_hc[h], HK[h].max, 1);
}
static uint32_t session_new(void) { uint32_t v = (uint32_t)(phone_now() * 1000.0) ^ ((uint32_t)getpid() << 16); return v ? v : 1; }

// ---- the app registry ----
struct app {
    int used, ready;                       // ready: the whole screen file arrived
    int hidden;                            // registered, but no place on the home screen now: why (capacity.h CAP_WHY_*)
    int shown;                             // its screen is on the phone (shown_tick: PH_EV_SHOWN / PH_EV_HIDDEN sent)
    char slug[24], name[48]; uint32_t token; struct sockaddr_in addr; double heard;
    char version[16];                      // (from 0.2.0 clients; else empty)
    uint8_t glyph, nev, card, card_art, card_hotkey, card_off; uint32_t ev[PH_MAXEV_ALL], id;   // nev: with the extension
    uint32_t ssize, sgot; uint8_t *screen, *got;   // screen files (pages, concatenated) + which chunks arrived
    int npages, tabs, single; uint32_t poff[PH_MAXPAGES], psz[PH_MAXPAGES];
    uint64_t soff; uint64_t sbuf;          // where its screen is in the game's buffer (sbuf = that buffer)
    uint64_t full_buf;                     // the buffer its screen did not fit in (said once)
    int32_t iv[PH_INTS]; char tv[PH_TEXTS][PH_TEXTLEN];
    struct ph_commit commit; double waiting;   // newest snapshot still awaiting its pictures
    uint32_t flip, primed, at; double since, vdt; int published, forced;   // submitted, waiting for VDONE
    uint32_t build; int stale, tagged;   // tagged: PH_REG_TAGGED             // build: proto.h; stale: shows the build the game saw first this session
    uint8_t *own; uint32_t osize; int onp; uint32_t opoff[PH_MAXPAGES], opsz[PH_MAXPAGES];   // (stale: its own screen, back for the next game)
    uint8_t live_picture, live_page, live_visible, live_pad, live_options, legacy_page;
    uint32_t fallback;   // original tile id while the owned icon isn't ready
                         // the home screen was built (an image looked up before its texture exists stays blank)
    int ghost;                             // stopped, kept on the home screen: tile, icon, last screen and values, no process (ghost_keep)
    int close_exit, tab_keys; double left, idle;   // PH_REG2_CLOSE_ON_EXIT; when the player left it (close_tick: capacity.h cap_close_due); idle: left, kept running while no app waits (cap_idle_close)
    int npics; struct pic {
        uint32_t crc; uint8_t icon, legacy;   // static home icon: no borrowed texture when key is zero
        uint8_t *still;   // live page: the registered image while data holds frames (orig is the game's)
        uint8_t sync, staged, accepted, *queued;   // staged for a commit, complete gen, last submitted gen, its pixels until VDONE
        uint8_t dgen, sgen, sok;   // the generation in data; the one painted in the texture (sok: it's there now: PH_PICS_SHOWN)
        uint64_t key; uint32_t size, ngot; uint16_t w, h; uint8_t fmt, done, gen, clash, repaint, live, lnew; uint8_t *data, *got, *orig, *stage; uint64_t tex, mem, owned; uint16_t nre; double tre, tlive; char painted[65]; } pic[PH_MAXPICS];   // owned: the texture painted at mem; painted: sha256 of what the last good write put there; repaint: the last write failed   // nre, tre: repaints of this texture memory (pic_tick)   // stage: a new generation arriving   // live: moving pictures (phone_frame), lnew: a frame not shown yet
};
static struct app A[NAPPS];
static struct app g_stage[NAPPS];   // (registrations staged to replace A[k] in place: below)
static int g_sock = -1, g_active = -1, g_focus, g_gdirty = 1, g_card = -1;   // g_focus: 0, 1 custom app focused, 2 card app active
static uint64_t g_abump;                   // next free byte of the app area (offset from BUF)

// ---- load + event hooks, file swap ----
#define NTABMAX 4
// a load-cave entry (load.asm): the file it serves holds the needle (at BUF + needle); the cave swaps in the file at
// BUF + off (an app screen: as written), or, for edit entries (the framework files), the one the host makes from the
// original the game is loading (edit_poll). BUF: the framework files (EDIT_CAP each), the needles, then the app area.
#define NEEDLES (NFILES * (uint64_t)EDIT_CAP)
#define NEEDLE_MAX 0x40
#define NEEDLE_SB (NEEDLES + NEEDLE_MAX * NFILES)
#define NEEDLE_PAGE(i) (NEEDLE_SB + NEEDLE_MAX * (uint64_t)(i))
#define TOTAL (NEEDLE_PAGE(NPAGES))
static void tab_entry(uint8_t *e, const char *needle, uint32_t ns, uint64_t off, uint64_t needle_off, uint32_t edit) {
    uint32_t nl = needle ? (uint32_t)strlen(needle) + 1 : 0;   // with its NUL: the whole string, not a prefix of a longer one
    memset(e, 0, 0x40); memcpy(e, &nl, 4); memcpy(e + 4, &ns, 4); memcpy(e + 8, &off, 8); memcpy(e + 0x10, &needle_off, 8); memcpy(e + 0x18, &edit, 4); }
static void file_table(uint8_t tab[0x40 * NFILES]) {
    for (int i = 0; i < NFILES; i++) tab_entry(tab + 0x40 * i, FILES[i].needle, 0, i * (uint64_t)EDIT_CAP, NEEDLES + NEEDLE_MAX * i, 1);
}
static void apps_unplace(void) { g_abump = TOTAL; for (int k = 0; k < NAPPS; k++) A[k].sbuf = 0; }
// ---- is this the game build the hooks are for? ----
// The title's content version (its param.json) and a CRC-32C of 64 code bytes after each hook site (never patched:
// the jmp is the 8 bytes before them). Another build: the session is refused with one log line. A site CRC of 0 here
// is not pinned yet: logged, not checked.
#define GAME_VERSION "01.002.001"
#define PARAM "/system_data/priv/appmeta/" TITLE "/param.json"
static const struct { const char *name; uint64_t site; uint32_t crc; } SITES[] = {
    {"load", SITE, 0xe396e7eb}, {"event", ESITE, 0x70acf1b9}, {"walker", WSITE, 0xc46425f2}, {"notify", NSITE, 0x61d0b7da},
    {"always-on", PSITE, 0xac022ff6}};
static uint32_t crc32c(const uint8_t *b, size_t n) {
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) { c ^= b[i]; for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0x82f63b78u : c >> 1; }
    return ~c;
}
static int game_build_ok(void) {   // 1 ok, 0 another build, -1 code not readable yet
    char b[4096] = "", v[32] = ""; FILE *f = fopen(PARAM, "r");
    if (f) { size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f); }
    const char *k = strstr(b, "\"contentVersion\"");
    if (k && (k = strchr(k + 16, '"'))) { size_t n = strcspn(k + 1, "\""); if (n < sizeof v) { memcpy(v, k + 1, n); v[n] = 0; } }
    g_build_known = v[0] && !strcmp(v, GAME_VERSION);
    if (v[0] && strcmp(v, GAME_VERSION)) { L("game version %s: this phoned is for %s - off for this session", v, GAME_VERSION); return 0; }
    for (size_t i = 0; i < sizeof SITES / sizeof SITES[0]; i++) {
        uint8_t c[64]; if (prw(SITES[i].site + 8, c, sizeof c, 0)) return -1;
        uint32_t x = crc32c(c, sizeof c);
        if (!SITES[i].crc) { static int said[8]; if (!said[i]++) L("%s site code crc %08x (not pinned)", SITES[i].name, x); }
        else if (x != SITES[i].crc) { L("%s site code is not this build's (crc %08x, expected %08x) - off for this session", SITES[i].name, x, SITES[i].crc); return 0; }
    }
    if (!v[0]) { static int said; if (!said++) L("game version not readable (%s): going by the site code only", PARAM); }
    return 1;
}
// The control block's page (ctl.inc): the module's own data page, past its data, so the game can write it like that data.
// Checked before phoned first writes there: the whole block readable (mapped), the page writable for the game in its
// VM map (when the kernel lists it: a layout we can't read only skips this check), and zero or our own (APPID). Not
// mapped or not writable yet: asked again (a game that is starting); not zero and not ours: off for the session.
static int ctl_vm_writable(uint64_t a, size_t n) {   // 1 yes, 0 no, -1 can't tell (no VM map, one we can't read, or not in it)
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)g_pid}; size_t len = 0;
    if (sysctl(mib, 4, NULL, &len, NULL, 0) || !len) return -1;
    len += len / 4; char *b = malloc(len); if (!b) return -1;
    if (sysctl(mib, 4, b, &len, NULL, 0)) { free(b); return -1; }
    int r = -1, code = 0;   // (code: the map also holds a hook site as executable - else its layout isn't the one we know)
    // (records are packed at kve_structsize - 0x90 on the PS5, the path cut short - far less than the struct: read
    // only the fields up to kve_protection)
    for (size_t o = 0; o + offsetof(struct kinfo_vmentry, kve_protection) + sizeof(int) <= len; ) {
        const struct kinfo_vmentry *e = (const void *)(b + o);
        if (e->kve_structsize < (int)(offsetof(struct kinfo_vmentry, kve_protection) + sizeof(int)) || o + (size_t)e->kve_structsize > len) break;
        if (e->kve_start <= SITE && SITE < e->kve_end && (e->kve_protection & KVME_PROT_EXEC)) code = 1;
        if (e->kve_start <= a && a + n <= e->kve_end) r = (e->kve_protection & KVME_PROT_WRITE) ? 1 : 0;
        o += (size_t)e->kve_structsize;
    }
    free(b); return code ? r : -1;
}
static int ctl_place(void) {   // 0 ok, -1 not yet (asked again), -2 not for this session
    // (a starting game maps the module's data before it's writable: seen at 1 s, writable later - so "not yet")
    static uint8_t b[CTL_N]; static pid_t said;
    if (dr(CTL, b, CTL_N)) { if (said != g_pid) { said = g_pid; L("control block %#llx: not mapped yet - waiting", (unsigned long long)CTL); } return -1; }
    int w = ctl_vm_writable(CTL, CTL_N);
    if (!w) { if (said != g_pid) { said = g_pid; L("control block %#llx: not writable for the game yet - waiting", (unsigned long long)CTL); } return -1; }
    if (w < 0) { static int said; if (!said++) L("control block: VM map not readable, going by the module's layout"); }
    uint32_t app; memcpy(&app, b + (APPID - CTL), 4);
    if (!allz(b, CTL_N) && app != HOST_ID) { L("control block %#llx: not zero and not ours (another payload's?) - off for this session", (unsigned long long)CTL); return -2; }
    return 0;
}
static int ctl_reset(uint32_t session) {   // zeroed but for the springboard cells and our registered models (root names can't be registered twice per session)
    static uint8_t z[CTL_N], keep[0x100], keep2[0x50]; int kept = 0;
    if (!dr(CTL + 0xf80, keep, sizeof keep) && *(uint32_t *)keep == 9 && *(uint64_t *)(keep + 0x58) && rdw(APPID) == HOST_ID) kept = 1;
    if (kept) dr(MENT, keep2, sizeof keep2);
    // (never SBIN / SBEN, SBIN2 / SBEN2: a thread between its count in and out would leave SBIN wrapped)
    if (dw(CTL, z, SBIN2 - CTL) || dw(SBEN2 + 4, z, SBIN - (SBEN2 + 4)) || dw(SBEN + 16, z, CTL + CTL_N - (SBEN + 16))) { L("control block not writable"); return -1; }
    if (kept) { dw(CTL + 0xf80, keep, sizeof keep); dw(MENT, keep2, sizeof keep2); L("kept the registered models across the reset"); }
    uint8_t tab[0x40 * NFILES]; file_table(tab);
    if (w32(APPID, HOST_ID) || dw(TAB, tab, sizeof tab) || w32(NTAB, NFILES) || w32(ALLOC, TOTAL + APPAREA) || w32(CTLVER, CTL_LAYOUT) || w32(SESSION, session)) return -1;
    return 0;
}
// Both handlers have the same prologue. Their springboards differ only in where the tail jumps back.
static uint64_t g_ppsite;
static int pp_site(uint64_t site) {   // 1 our jump, 0 original, -1 other code, -2 unreadable
    uint8_t s[8], j[8]; jmp_at(j, PORIG, site, SPRING2, HK[H_PP].nops);
    if (prw(site, s, 8, 0)) return -2;
    return !memcmp(s, j, 8) ? 1 : !memcmp(s, PORIG, 8) ? 0 : -1;
}
// Never rewrite a live springboard. On handover a 0.2.5 jump and its exact tail can keep running until the next game.
// Include it in drains before changing NT_SVC or the control block. Refuse crossed jumps before changing either.
static int pp_check(int adopting) {   // 1 adopt, 0 add, -1 optional hook off, -2 incompatible
    int ps = pp_site(PSITE);
    g_ppsite = PSITE;
    if (adopting || ps == 1) {
        uint8_t c[SB2_N];
        if (prw(SPRING2, c, SB2_N, 0) || ps == -2) return -2;
        if (adopting) {
            int old = pp_site(PSITE_025);
            if (old == -2) return -2;
            if (old == 1) {
                if (ps == 1 || crc32c(c, SB2_N) != 0xc7e89af7) return -2;   // 0.2.5 sb2.bin
                g_ppsite = PSITE_025;
                L("always-on hook: keeping PLAYER_PED_ID from the previous host until the game restarts");
                return 1;
            }
        }
        if (ps == 1 && memcmp(c, g_sb2, SB2_N)) return -2;
    }
    if (ps < 0) { L("always-on hook: GET_ENTITY_COORDS unavailable, leaving PLAYER_PED_ID alone: off"); return -1; }
    return ps;
}
static int pp_add(void) {   // its site is the game's own (unreachable code and counters): code, springboard, then the site (off)
    uint8_t cur[SB2_N], j[8];
    if (prw(SPRING2, cur, SB2_N, 0) || !(allz(cur, SB2_N) || !memcmp(cur, g_sb2, SB2_N))) { L("always-on hook: springboard area not free: off"); return -1; }
    if (!area_free(PCAVE, g_hn[H_PP], g_hc[H_PP], HK[H_PP].old)) { L("always-on hook: code area not free: off"); return -1; }
    if (!area_free(RCAVE, g_rn, g_rc, (const char *const[]){ 0 })) { L("always-on hook: list rows code area not free: off"); return -1; }
    if (!area_free(FCAVE, g_fn, g_fc, (const char *const[]){ 0 })) { L("always-on hook: game toasts code area not free: off"); return -1; }
    if (w32(SBEN2, 0) || w32(SBIN2, 0) || hook_write(H_PP)) { L("always-on hook: code write failed: off"); return -1; }
    if (prw(SPRING2, g_sb2, SB2_N, 1) || prw(SPRING2, cur, SB2_N, 0) || memcmp(cur, g_sb2, SB2_N)) { L("always-on hook: springboard write failed: off"); return -1; }
    jmp_at(j, PORIG, PSITE, SPRING2, HK[H_PP].nops);
    if (prw(PSITE, j, 8, 1)) { L("always-on hook: site write failed: off"); return -1; }
    L("always-on hook added at GET_ENTITY_COORDS (native calls with the phone closed: NCREQ 4)"); return 0;
}
// The app screen the earlier phoned had in TAB[3] (the app the phone shows, or showed last): matched with phoned/seen to
// the app's slug (onscr_match), which is made the active app again once it registers with this phoned. An older phoned
// (0.2.0) hands nothing over: FruitBasket's own update page stayed on screen with no active app here, so its values
// (Circle greyed while it installed) and page changes went nowhere and the phone was stuck in it
static uint8_t *g_onscr; static uint32_t g_onscrn;
static void onscr_keep(void) {
    free(g_onscr); g_onscr = NULL; g_onscrn = 0;
    uint8_t e[0x40]; uint64_t b = rq(BUF); if (rdw(NTAB) != 4 || !b || dr(TAB + 0x40 * 3, e, sizeof e)) return;
    uint32_t ns; uint64_t off; memcpy(&ns, e + 4, 4); memcpy(&off, e + 8, 8);
    if (!ns || ns > 512 * 1024 || !(g_onscr = malloc(ns))) return;
    if (dr(b + off, g_onscr, ns)) { free(g_onscr); g_onscr = NULL; return; }
    g_onscrn = ns;
}
static int adopt(void) {   // every site jumps to our springboards: an earlier phoned's hooks this session
    uint8_t cur[SB_N]; static int tries;
    if (prw(SPRING, cur, SB_N, 0)) return -1;
    onscr_keep();
    if (memcmp(cur, g_sb, SB_N)) { L("the game's hook springboards are another build's: this phoned's hooks wait for a game restart"); g_legacy = 1; stale_write(); return -2; }
    int ps = pp_check(1);
    if (ps == -2) { L("always-on hook: incompatible site or springboard, waiting for a game restart"); g_legacy = 1; stale_write(); return -2; }
    unsigned mask = ps == 1 ? HALL : HCORE;
    unsigned upd = 0; int relayout = rdw(CTLVER) != CTL_LAYOUT;
    for (int h = 0; h < NHOOK; h++) if ((mask >> h & 1) && (relayout || !hook_same(h))) upd |= 1u << h;
    if (upd) {
        // the always-on hook calls into the notify code (NT_SVC): replacing either, both stay off until no thread is in them
        unsigned dm = upd; if ((upd & (1u << H_NT | 1u << H_PP)) && (mask >> H_PP & 1)) dm |= 1u << H_NT | 1u << H_PP;
        if (!hooks_drain(relayout ? mask : dm)) {
            L("hot update: a game thread was still inside the old code after 5 s (hooks %x off, the game's own code runs): %s", upd, ++tries < 3 ? "trying again" : "left off until the game restarts");
            if (tries < 3) return -1;
            g_legacy = 1; stale_write(); return -2; }
        tries = 0;
        if (relayout) { uint32_t was = rdw(CTLVER), sess = rdw(SESSION); L("control block layout %08x -> %08x: reset (every hook off)", was, CTL_LAYOUT); if (ctl_reset(sess ? sess : session_new())) return -1; }
        for (int h = 0; h < NHOOK; h++) if (upd >> h & 1) { if (hook_write(h)) { L("hot update: %s code write failed (left off)", HK[h].name); return -1; } L("hot update: %s code replaced while the game runs", HK[h].name); }
        usleep(SETTLE_US);
    }
    if (ps == 0 && !pp_add()) { mask |= 1u << H_PP; usleep(SETTLE_US); }
    g_hmask = mask;
    L("adopted the hooks of an earlier run: re-arming with this build's files");
    uint8_t tab[0x40 * NFILES]; file_table(tab);
    // a fresh allocation on the next load (the old buffer is leaked: a swap in flight may still be reading it)
    if (w32(NTAB, 0) || w32(READY, 0) || w32(ALLOC, TOTAL + APPAREA) || w64(BUF, 0) || w32(CLAIM, 0) || dw(TAB, tab, sizeof tab) || w32(NTAB, NFILES)) { L("re-arm failed"); return -1; }
    uint32_t prev = rdw(APPID);
    if (prev != HOST_ID) {        // an older single-app runtime ran in this session: drop its models and grid entry
        if (w32(GREQ, 0) || w32(GN, 0) || w32(AREQ, 0) || w64(AENT, 0) || w64(AENT2, 0) || w64(MENT, 0) || w64(MENT + 8, 0) || w64(MENT4, 0) || w64(MENT5, 0) || w64(MENT5 + 8, 0) || w32(APPID, HOST_ID)) return -1;
        L("took over from app %x: its models and grid entry are dropped", prev); }
    w32(GREQ, 0); w32(GN, 0);
    if (!rdw(SESSION)) w32(SESSION, session_new());
    if (hooks_on(g_hmask)) { L("hooks: could not turn them on"); return -1; }
    g_nt = 1; return 0;
}
static int install(void) {   // into one game session; 0 = hooks in (or adopted), -1 = retry, -2 = refused this session
    { int ok = game_build_ok(); if (ok < 0) return -1; if (!ok) return -2; }
    if (hooks_decode()) return -2;
    { int m = cp_module(); if (m < 0) return -1; if (!m) { L("the game module phoned's code goes in (at 0x801a0000) isn't the known build - off for this session"); return -2; } }
    uint8_t s[NHOOK][8], j[NHOOK][8], cur[SB_N]; int ours = 0, orig = 0;
    for (int h = 0; h < NCORE; h++) {
        jmp_at(j[h], HK[h].orig, HK[h].site, sb_entry(h), HK[h].nops);
        if (prw(HK[h].site, s[h], 8, 0)) return -1;
        ours += !memcmp(s[h], j[h], 8); orig += !memcmp(s[h], HK[h].orig, 8);
    }
    g_nt = 0; apps_unplace();
    if (ours == NCORE) return adopt();
    if (ours || orig != NCORE) {
        L("the game has hooks from an older FruitBasket (before 0.2.0: hooks at other addresses) or another payload (%d of %d sites ours, %d original): restart the game once", ours, NCORE, orig);
        g_legacy = 1; stale_write(); return -2; }
    // fresh: every site is original, so our areas are unreferenced: free, or earlier builds of our code
    if (prw(SPRING, cur, SB_N, 0) || !(allz(cur, SB_N) || !memcmp(cur, g_sb, SB_N))) { L("springboard area not free: off"); return -2; }
    for (int h = 0; h < NCORE; h++) if (!area_free(HK[h].code, g_hn[h], g_hc[h], HK[h].old)) { L("%s code area not free: off", HK[h].name); return -2; }
    if (!area_free(GCAVE, g_gn, g_gc, (const char *const[]){ "\x48\x83\xec\x08", 0 })) { L("grid code area not free: off"); return -2; }
    { uint8_t pre[0x40]; if (prw(CAVE - 0x40, pre, sizeof pre, 0) || !allz(pre, sizeof pre)) { L("load code area not free: off"); return -2; } }
    static const uint8_t z[0x20];
    { int p = ctl_place(); if (p) return p; }
    if (ctl_reset(session_new()) || dw(SBIN, z, sizeof z)) return -1;          // every hook off, no thread counted
    for (int h = 0; h < NCORE; h++) if (hook_write(h)) { L("%s code write failed", HK[h].name); return -1; }
    if (prw(SPRING, g_sb, SB_N, 1) || prw(SPRING, cur, SB_N, 0) || memcmp(cur, g_sb, SB_N)) { L("springboard write failed"); return -1; }
    int e = 0; for (int h = 0; h < NCORE; h++) e |= prw(HK[h].site, j[h], 8, 1);
    if (e) { L("hook site write failed: off (the sites written run the game's own code)"); return -2; }
    { int ps = pp_check(0); g_hmask = ps == 1 || (ps == 0 && !pp_add()) ? HALL : HCORE; }
    usleep(SETTLE_US);
    if (hooks_on(g_hmask)) { L("hooks: could not turn them on"); return -1; }   // (the retry adopts them)
    g_nt = 1; L("hooks in (springboards %s, layout %08x): %d framework files, %u bytes to allocate", SB_ID, CTL_LAYOUT, NFILES, TOTAL + APPAREA);
    return 0;
}
static int fill(void) {          // BUF comes from the game's operator new on the next file load
    uint64_t b = rq(BUF); if (!b) return 1;
    if (rdw(READY) == 1) return 0;
    static char nd[TOTAL - NEEDLES], chk[sizeof nd];   // the needles the cave finds files by (BUF + NEEDLES .. TOTAL)
    memset(nd, 0, sizeof nd);
    for (int i = 0; i < NFILES; i++) strncpy(nd + NEEDLE_MAX * i, FILES[i].needle, NEEDLE_MAX - 1);
    strncpy(nd + (NEEDLE_SB - NEEDLES), SB_NEEDLE, NEEDLE_MAX - 1);
    for (int i = 1; i < NPAGES; i++) strncpy(nd + (NEEDLE_PAGE(i) - NEEDLES), PAGE_NEEDLE[i], NEEDLE_MAX - 1);   // (page 0: SB)
    if (dw(b + NEEDLES, nd, sizeof nd) || dr(b + NEEDLES, chk, sizeof chk) || memcmp(nd, chk, sizeof nd)) { L("buffer write failed"); return -1; }
    w32(READY, 1); L("buffer %lx filled, swaps armed", (unsigned long)b); return 0;
}
static void uninstall(void) {   // the four core sites and all springboards stay for the next phoned
    if (!hooks_drain(g_hmask)) { L("hooks off (a game thread was still inside one)"); return; }
    if (g_hmask & (1u << H_PP)) {
        if (pp_site(g_ppsite) != 1 || prw(g_ppsite, (void *)PORIG, 8, 1) || pp_site(g_ppsite) != 0)
            L("always-on hook: could not confirm site restored");
        else L("always-on hook: original bytes restored at %#lx", (unsigned long)g_ppsite);
    }
    L("hooks off");
}
// the game keeps the first screen of a name it showed this session: a different build of it (an update) later made it
// exit (0x8b). Per game: the build each app showed first and its latest bytes; a later build is shown those until a restart
static void stale_write(void);
static struct app *app_find(const char *slug), *app_run(const char *slug);
static int ghost_keep(struct app *a, int k);   // (stopped apps' icons: after app_drop)
static char g_seenfull[24];   // the last app the full history turned away (said once)
static int g_capdirty = 1;     // phoned/capacity to write again (capacity, below)
#define APP_FB "fruitbasket"
// Up to 18 apps (0.3.7: by default) unless phoned/eight_apps exists (an empty file: back to 8; running apps stay,
// new ones wait). phoned/more_apps (0.3.6's opt-in) is no longer needed. Not the old switch (phoned/apps16), which also
// asked for the three-page home screen: that trial panicked during game load, and pages_want() below never asks for
// three pages.
#define WIDEF PDIR "/eight_apps"
static int g_wide;
static void wide_tick(double t) {   // checked once a second
    static double tw = -10; if (t - tw < 1 && t >= tw) return;
    tw = t; int w = access(WIDEF, F_OK) != 0;
    if (w != g_wide) { g_wide = w; g_capdirty = 1; L("capacity: more apps %s", w ? "on: up to " CAP_TABLE_S " once the game's home screen has its pages" : "off: 8 (" WIDEF " exists)"); }
}
static struct seen { char slug[24]; uint32_t build, ssize; int npages; uint32_t poff[PH_MAXPAGES], psz[PH_MAXPAGES]; uint8_t *screen; } g_seen[CAP_SEEN];   // (per distinct app this game: more than run at once)
// phoned/seen: g_seen for this game session (SESSION in the control block), so a phoned that takes over mid-game keeps
// showing the screen builds the game already showed (another build of one made the game exit)
#define SEENF PDIR "/seen"
static uint32_t g_session;
static void seen_save(void) {
    if (!g_session) return;
    FILE *f = fopen(SEENF ".new", "wb"); if (!f) return;
    uint32_t hs = offsetof(struct seen, screen); fwrite("FBSEEN1", 8, 1, f); fwrite(&g_session, 4, 1, f); fwrite(&hs, 4, 1, f);
    // the apps registered now first: a phoned before 0.3.0 taking over reads the first PH_MAXAPPS (8) entries only
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < CAP_SEEN; i++) if (g_seen[i].screen && (app_find(g_seen[i].slug) != NULL) == !pass) {
        fwrite(&g_seen[i], hs, 1, f); fwrite(g_seen[i].screen, g_seen[i].ssize, 1, f); }
    fclose(f); rename(SEENF ".new", SEENF);
}
static void seen_load(void) {   // after install: this session's id; the screens an earlier phoned saw the game show in it
    g_session = rdw(SESSION); if (!g_session) return;
    size_t n = 0; char *b = fb_slurp(SEENF, 64 << 20, &n); uint32_t hs = offsetof(struct seen, screen);
    if (!b || n < 16 || memcmp(b, "FBSEEN1", 8) || *(uint32_t *)(b + 8) != g_session || *(uint32_t *)(b + 12) != hs) { free(b); return; }
    size_t o = 16; int k = 0;
    while (k < CAP_SEEN && o + hs <= n) {
        struct seen e; memcpy(&e, b + o, hs); o += hs; if (e.ssize > n - o) break;
        if (!(e.screen = malloc(e.ssize))) break; memcpy(e.screen, b + o, e.ssize); o += e.ssize; free(g_seen[k].screen); g_seen[k++] = e; }
    free(b); if (k) L("%d app screen build(s) the game already showed this session (from the phoned before)", k);
}
static void seen_reset(void) {   // a new game: nothing shown yet, apps kept on an old build get their own screen back
    for (int i = 0; i < CAP_SEEN; i++) free(g_seen[i].screen); memset(g_seen, 0, sizeof g_seen); g_session = 0; g_legacy = 0; g_seenfull[0] = 0;
    for (int k = 0; k < NAPPS; k++) { struct app *a = &A[k]; if (!a->used || !a->stale || !a->own) continue;
        free(a->screen); a->screen = a->own; a->own = NULL; a->ssize = a->sgot = a->osize; a->npages = a->onp;
        memcpy(a->poff, a->opoff, sizeof a->poff); memcpy(a->psz, a->opsz, sizeof a->psz); a->stale = 0; a->sbuf = 0;
        L("app %s: its own screen again (a new game)", a->slug); }
    stale_write();
}
static int seen_check(struct app *a) {   // -1: the history is full and has no entry for a: its screen waits for the next game
    if (a->stale) return 0;
    if (!a->build) return 0;   // no build id: a Needs screen (a requirement missing: client.c), or an app from before build ids - not tracked (FruityFish's Needs screen and its app are one build)
    struct seen *s = NULL, *e = NULL;
    for (int i = 0; i < CAP_SEEN; i++) { if (g_seen[i].screen && !strncmp(g_seen[i].slug, a->slug, 24)) s = &g_seen[i]; else if (!g_seen[i].screen && !e) e = &g_seen[i]; }
    if (s && s->build != a->build && a->tagged) L("app %s: a new build this session (its own root name: shown at once)", a->slug);
    else if (s && s->build != a->build) {
        uint8_t *c = malloc(s->ssize); if (!c) return 0;
        memcpy(c, s->screen, s->ssize); a->own = a->screen; a->osize = a->ssize; a->onp = a->npages; memcpy(a->opoff, a->poff, sizeof a->opoff); memcpy(a->opsz, a->psz, sizeof a->opsz);
        a->screen = c; a->ssize = a->sgot = s->ssize; a->npages = s->npages;
        memcpy(a->poff, s->poff, sizeof a->poff); memcpy(a->psz, s->psz, sizeof a->psz); a->stale = 1; stale_write();
        L("app %s: updated, but the game showed its old build this session: that one stays until the game restarts", a->slug); return 0;
    }
    if (!s && !e) {   // (never evicted: the game may still hold any screen it showed; a later build of one made it exit)
        if (strncmp(g_seenfull, a->slug, sizeof g_seenfull)) { memcpy(g_seenfull, a->slug, sizeof g_seenfull);
            L("app %s: the game showed %d other apps this session: not shown until the game restarts", a->slug, CAP_SEEN); g_capdirty = 1; }
        return -1;
    }
    if (!s) s = e;
    uint8_t *c = malloc(a->ssize); if (!c) return 0;
    memcpy(c, a->screen, a->ssize); free(s->screen); s->screen = c;
    memcpy(s->slug, a->slug, 24); s->build = a->build; s->ssize = a->ssize; s->npages = a->npages; memcpy(s->poff, a->poff, sizeof s->poff); memcpy(s->psz, a->psz, sizeof s->psz);
    seen_save(); return 0;
}
// app screens: copied into the app area once per buffer; the dev-app screen entry (TAB[3]) points at the active app's
// The app area is append-only: the game may still read a screen it parsed, so placed bytes are never overwritten. Each
// new build of an app (its own root name) takes new room, so a few updates in one session filled it ("app area full",
// a blank app until the game restarted). When the screens of the apps registered now still fit, a full area moves to a
// new buffer instead: the next file load allocates it, as when a phoned takes over (adopt), and the screens are placed
// in it again as they are shown. The old buffer is left as it is (never freed: whatever the game still reads in it
// stays valid), so each move costs the game TOTAL + APPAREA of heap.
static int g_rollreq, g_rolls;
static int place_screen(struct app *a) {
    uint64_t b = rq(BUF); if (!b || !a->ready) return -1;
    if (a->sbuf == b) return 0;
    if (seen_check(a) < 0) { if (a->hidden != CAP_WHY_HISTORY) { a->hidden = CAP_WHY_HISTORY; g_capdirty = 1; } return -1; }
    if (a->hidden == CAP_WHY_HISTORY) { a->hidden = 0; g_capdirty = 1; }
    if (g_abump + a->ssize > TOTAL + APPAREA) {
        uint64_t live = (a->ssize + 63) & ~63ull;   // the screens of the apps registered now: what a new buffer would hold
        for (int k = 0; k < NAPPS; k++) if (A[k].used && A[k].ready && &A[k] != a) live += (A[k].ssize + 63) & ~63ull;
        if (live <= APPAREA) {
            if (!g_rollreq) { g_rollreq = 1; L("app area full: %s needs %u bytes, %lu left (old builds' screens hold the rest): moving to a new buffer", a->slug, a->ssize, (unsigned long)(TOTAL + APPAREA - g_abump)); }
        } else if (a->full_buf != b) { a->full_buf = b; L("app area full: the apps' screens together (%lu bytes) are more than it holds: %s not shown", (unsigned long)live, a->slug); }
        return -1;
    }
    if (dw(b + g_abump, a->screen, a->ssize)) return -1;
    a->soff = g_abump; a->sbuf = b; g_abump = (g_abump + a->ssize + 63) & ~63ull;
    L("screen of %s at +%lx (%u bytes)", a->slug, (unsigned long)a->soff, a->ssize); return 0;
}
static int g_tab3 = -2;           // app * 16 + page whose screen TAB[3] holds (-1: none)
static int g_page;                // the page about to open (its tab / About has focus: ui.page_link focus events)
// Pages (framework launcher): app_sandbox_main is page 0, loaded when the app opens and kept under the others; page
// i >= 1 has a screen of its own (framework.PAGE_SCENES: a spare game screen; the game caches a screen until the app
// is left, so a shared one came back as the old page). TAB[3] matches app_sandbox_main and holds the active app's
// page 0; TAB[0], free once the launcher is in (loaded once per session, at boot: g_alt), is armed for page i's screen
// with page i when its tab gets focus, and disarmed after that screen loads.
static int g_alt, g_armed = -1;
// L1 / R1 (App tab_hotkey): page p's hotkey opens p + 1 (page 0 after the last tab, or from a page that isn't a tab), with
// no focus first, so that page is armed ahead: after a load of page p, its next; after going home, page 1.
static int tab_next(int k, int p) { if (k < 0 || !A[k].tabs || A[k].single) return -1; int n = p + 1 < A[k].tabs ? p + 1 : 0; return n ? n : 1; }
static void screen_switch(int k) {
    int want = k >= 0 ? k * 16 : -1;
    if (want == g_tab3 || rdw(READY) != 1) return;
    uint8_t e[0x40];
    if (k >= 0 && !place_screen(&A[k])) {
        tab_entry(e, SB_NEEDLE, A[k].psz[0], A[k].soff + A[k].poff[0], NEEDLE_SB, 0);
        w32(READY, 0);                    // a matching load waits meanwhile (bounded) instead of reading a half-written entry
        dw(TAB + 0x40 * 3, e, 0x30); w32(NTAB, 4); w32(READY, 1);
        g_tab3 = want; L("app screen -> %s", A[k].slug);
    } else if (k < 0) { w32(NTAB, 3); g_tab3 = -1; }
}
static int area_roll(void) {   // a new buffer on the next file load (place_screen); 0 = asked for
    uint8_t tab[0x40 * NFILES]; file_table(tab);
    if (w32(NTAB, 0) || w32(READY, 0) || w32(ALLOC, TOTAL + APPAREA) || w64(BUF, 0) || w32(CLAIM, 0) || dw(TAB, tab, sizeof tab) || w32(NTAB, NFILES)) { L("app area: moving to a new buffer failed"); return -1; }
    apps_unplace(); g_tab3 = -2; g_armed = -1; g_rolls++;
    L("app area: a new buffer comes with the next file load (move %d this game; the old one stays as it is)", g_rolls); return 0;
}
static void page_arm(int k, int i) {     // TAB[0] <- page i of app k for page i's screen (i = 0: disarm)
    if (!g_alt || rdw(READY) != 1) return;
    uint8_t e[0x40]; int ok = k >= 0 && i > 0 && i < A[k].npages && A[k].sbuf == rq(BUF);
    if (ok) tab_entry(e, PAGE_NEEDLE[i], A[k].psz[i], A[k].soff + A[k].poff[i], NEEDLE_PAGE(i), 0);
    else memset(e, 0, sizeof e);          // no needle: matches nothing
    w32(READY, 0); dw(TAB, e, 0x30); w32(READY, 1);
    g_armed = ok ? i : -1; if (ok) L("page %d of %s armed", i, A[k].slug);
}
// The framework files: the cave posts the original the game is loading (state 4) and waits; the host runs the file's
// edit program on a copy (edit.c) and answers 1 (made, at BUF + off) or 2 (failed: the game keeps its own file).
#include "edit.c"
#define ORIG_MAX (1u << 20)
#define EDIT_WORK (24u << 20)
static uint8_t *edit_workspace(void) {
    static uint8_t *work;
    if (!work) work = malloc(EDIT_WORK);
    return work;
}
static int pages_want(void); static void pages_served(int pages); static int pages_take(const int *ord, int no);   // (home screen pages, below)
static void edit_poll(void) {
    static uint8_t *orig, *out;
    uint8_t *work = edit_workspace();
    if (!work || (!orig && !(orig = malloc(ORIG_MAX), out = malloc(EDIT_CAP), orig && out))) { L("no memory for edits"); return; }
    uint64_t b = rq(BUF); if (!b) return;
    for (int i = 0; i < NFILES && i < (int)rdw(NTAB); i++) {
        uint64_t te = TAB + 0x40 * i; uint8_t e[0x40];
        if (dr(te, e, sizeof e)) return;
        uint32_t edit = *(uint32_t *)(e + 0x18), st = *(uint32_t *)(e + 0x20), req = *(uint32_t *)(e + 0x1c), os = *(uint32_t *)(e + 0x24);
        uint64_t op = *(uint64_t *)(e + 0x38), off = *(uint64_t *)(e + 8);
        if (!edit || st != 4) continue;
        double t0 = phone_now();
        if (os > ORIG_MAX || dr(op, orig, os)) { L("%s: the original (%u bytes) could not be read", FILES[i].name, os); w32(te + 0x20, 2); continue; }
        if (rdw(te + 0x20) != 4 || rdw(te + 0x1c) != req) { L("%s: the load gave up while it was read", FILES[i].name); continue; }   // copy not trusted
        int icons = g_icons && !strcmp(FILES[i].name, "app_tile");
        int pages = !strcmp(FILES[i].name, "homescreen_main") ? pages_want() : 0;   // (the home screen with pages unless phoned/no_pages)
        int n = pages == 3 ? edit_run(PROG_home_pages3, sizeof PROG_home_pages3, orig, os, out, EDIT_CAP, work, EDIT_WORK) :
                pages ? edit_run(PROG_home_pages, sizeof PROG_home_pages, orig, os, out, EDIT_CAP, work, EDIT_WORK) :
                edit_run(icons ? PROG_tile_icons : FILES[i].prog, icons ? sizeof PROG_tile_icons : FILES[i].proglen, orig, os, out, EDIT_CAP, work, EDIT_WORK);
        if (n < 0) { L("%s: not edited (%s): the game keeps its own", FILES[i].name, edit_why()); w32(te + 0x20, 2); continue; }
        if (dw(b + off, out, n) || w32(te + 4, n)) { L("%s: buffer write failed", FILES[i].name); w32(te + 0x20, 2); continue; }
        if (!w32(te + 0x20, 1) && !strcmp(FILES[i].name, "app_tile")) g_icon_edit = icons ? 1 : -1;
        if (pages) pages_served(pages);
        L("made %s from the game's own (%u -> %d bytes, %.1f ms)", FILES[i].name, os, n, (phone_now() - t0) * 1000);
    }
}

// ---- the two models: objects of the home screen's hint-widget class, registered as binding roots ----
// fields (offsets from the object): +8 int _widgetHeaderText, +0x10 RawText _widgetHeaderRawText,
//                                   +0x18 int _widgetSubheaderText, +0x20 RawText _widgetSubheaderRawText
// app ints 0..2 = PhoneApp +8, PhoneApp +0x18, PhoneAppUI +8; int 3 (PhoneAppUI +0x18) = a custom app has grid focus
// app texts 0..2 = PhoneApp +0x10, PhoneApp +0x20, PhoneAppUI +0x10; text 3 (PhoneAppUI +0x20) = the focused app's name
static uint64_t g_htype;
#include "look_again.h"
static int g_mstate, g_mreg; static double g_mt;   // model 0: 0 idle, 1 class read, 2 alloc requested, 4 ready, 9 failed
static int g_ust[NMODEL]; static double g_ut[NMODEL];   // models 1..6: 0 idle, 2 allocating, 4 ready, 9 failed
// A request the cave hasn't taken yet (AREQ still 1 or 5) is not a failure: the cave runs on the script thread, which
// can be quiet for a while as the game starts (it was, for over 10 s: no apps that session). Failures before a model's
// name is registered are retried (MRETRY times, MRETRY_S apart); after that a name can't be registered again.
#define MRETRY 5
#define MRETRY_S 5.0
static int g_mlost; static int g_mretry, g_mcan, g_uretry[NMODEL], g_ucan[NMODEL], g_gretry; static double g_gfail;
static int areq_idle(void) { uint32_t r = rdw(AREQ); return r != 1 && r != 2 && r != 5 && r != 8; }
static void waiting(const char *what, double since, double t) {   // logged at 10 s, then every minute
    static double last; if (t - since > 10 && t - last > 60) { last = t; L("%s: still waiting for the game's script thread (%.0f s)", what, t - since); } }
static int g_gbusy;                        // grid objects being allocated: ATYPE is not the model class meanwhile
// ty = the model class: g_htype once known (ATYPE is switched to the grid item/box types while g_gbusy, so checking
// against it then reported a live model as gone - and disabled every app - when an app registered mid-session)
static int ent_ok(uint64_t e) { uint64_t cur = e ? rq(e) : 0, p = cur & ((1ull << 56) - 1), ty = g_htype ? g_htype : rq(ATYPE);
    return (cur >> 56) && heap(p) && ty >> 40 == 0x8 && rq(p) == ty; }
static void sync_reset(void);
static uint64_t ment(int k);
static void model_tick(double t) {
    if (!g_nt) return;
    if (g_mstate == 0) {
        if (rdw(AREQ) == 9 && rdw(APPID) == HOST_ID && ent_ok(rq(AENT))) {
            g_mstate = 4; g_mreg = 1; sync_reset(); L("model: adopted %s", MODEL0);
            // a phoned that took over: the class is the adopted model's own. Waiting for the walker to see a hint text
            // left the page models unchecked for seconds (the first list went out without page 2, 5 rows on page 1)
            uint64_t ty = rq(rq(rq(AENT)) & ((1ull << 56) - 1));
            if (!g_htype && ty >> 40 == 0x8) { g_htype = ty; L("hint-widget class %lx (the adopted model's)", (unsigned long)ty); }
            return; }
        if (!g_htype) return;
        if (dw(ATYPE, &g_htype, 8)) return;
        w32(AREQ, 5); g_mstate = 1; g_mt = t; L("model: reading class %lx", (unsigned long)g_htype); return;
    }
    if (g_mstate == 9) {
        if (g_mcan && g_mretry < MRETRY && t - g_mt > MRETRY_S && areq_idle()) {
            g_mretry++; g_mcan = 0; g_mstate = 0; L("model: retrying (%d of %d)", g_mretry, MRETRY); }
        return;
    }
    if (g_mstate == 1) {
        uint32_t r = rdw(AREQ);
        if (r == 5) { waiting("model: class read", g_mt, t); return; }
        if (r != 6) { if (t - g_mt > 10) { L("model: class read timed out (%u)", r); g_mstate = 9; g_mcan = 1; g_mt = t; } return; }
        uint8_t ty[0x80]; dr(TCOPY, ty, sizeof ty);
        uint16_t size = ty[0x70] | ty[0x71] << 8;
        if (size != 0x20 && size != 0x28) { L("model: unexpected class size %u", size); g_mstate = 9; w32(AREQ, 0); return; }
        uint64_t init[4] = {0, 0, 0, 0}, z3[3] = {0, 0, 0};
        if (w64(TCOPY + 0x70, 0) || w32(ASEL, 0) || dw(AENT2, z3, sizeof z3)) return;
        if (dw(AINIT, init, sizeof init) || w32(AZERO, 0x20) || w32(ANAME, 0)) return;
        w32(AREQ, 1); g_mstate = 2; g_mt = t; L("model: allocation requested"); return;
    }
    if (g_mstate == 2) {
        uint32_t r = rdw(AREQ);
        if (r == 4) { L("model: allocation failed"); g_mstate = 9; g_mcan = 1; g_mt = t; w32(AREQ, 9); return; }
        if (r == 1) { waiting("model: allocation", g_mt, t); return; }
        if (r != 3) { if (t - g_mt > 10) { L("model: allocation timed out (%u)", r); g_mstate = 9; } return; }   // stuck in the cave: no retry
        uint64_t hp = rq(AHEAP), base = rq(hp + 0x1620 + 8); uint32_t stride = rdw(hp + 0x1620 + 0x14), cnt = rdw(hp + 0x1620 + 0x38);
        if ((stride != 8 || cnt > 4000000 || !base) && look_again(t)) return;
        if (stride != 8 || cnt > 4000000 || !base) { L("model: unexpected handle table"); g_mstate = 9; g_mcan = 1; g_mt = t; w32(AREQ, 9); return; }
        uint64_t e = base + (uint64_t)(rdw(AHIDX) & 0xffff) * 8;
        if (!(rq(e) >> 56)) { if (look_again(t)) return; L("model: handle entry not live"); g_mstate = 9; g_mcan = 1; g_mt = t; w32(AREQ, 9); return; }
        look_done(); w64(AENT, e); g_mstate = 4; return;
    }
    if (g_mstate == 4 && !g_mreg) {
        uint32_t r = rdw(AREQ);
        if (r == 3) { w32(ANAME, joaat_cs(MODEL0)); w32(AREQ, 8); return; }
        if (r == 9) { g_mreg = 1; sync_reset(); L("model: %s registered", MODEL0); }
        return;
    }
    static double tc; if (g_mstate == 4 && t - tc > 1) { tc = t;
        if (!g_gbusy && !ent_ok(rq(AENT))) { L("model: object gone (the game reloaded the phone): making it again"); w64(AENT, 0);
            // every model went with it: forget their handle cells too, or one whose old handle the game has given to one of
            // the new models (same class) gets adopted and its values land in that other model (Gully Bird's bird column)
            for (int k = 1; k < NMODEL; k++) w64(ment(k), 0);
            g_mstate = 9; g_mlost = 1; } }
}
static const char *const MNAME[NMODEL] = {MODEL0, MODEL1, MODEL2, MODEL3, MODEL4, MODEL5, MODEL6};
static uint64_t ment(int k) { return k == 0 ? AENT : k == 1 ? AENT2 : k >= 4 ? MENT4 + (k - 4) * 8 : MENT + (k - 2) * 8; }   // handle-entry cell of model k
static void ui_tick(double t) {            // models 1..6 (one at a time), once model 0 is registered
    if (g_gbusy || g_mstate != 4 || !g_mreg) return;
    for (int k = 1; k < NMODEL; k++) {
        if (g_ust[k] == 9 && g_ucan[k] && g_uretry[k] < MRETRY && t - g_ut[k] > MRETRY_S && rdw(AREQ) == 9) {
            g_uretry[k]++; g_ucan[k] = 0; g_ust[k] = 0; L("model: %s retrying (%d of %d)", MNAME[k], g_uretry[k], MRETRY); }
        if (g_ust[k] == 4 || g_ust[k] == 9) continue;
        if (g_ust[k] == 0) {
            if (rdw(APPID) == HOST_ID && ent_ok(rq(ment(k)))) { g_ust[k] = 4; sync_reset(); L("model: adopted %s", MNAME[k]); return; }
            if (rdw(AREQ) != 9 || rdw(TREQ)) return;
            uint64_t init[4] = {0, 0, 0, 0};
            uint64_t slot = k == 1 ? AENT2 + 8 : k >= 5 ? MSLOT5 + (k - 5) * 8 : MSLOT + (k - 2) * 8;   // (AENT2 + 8 = HSLOT2)
            if (w64(ment(k), 0) || w64(slot, 0) || dw(AINIT, init, sizeof init) || w32(AZERO, 0x20) || w32(ANAME, joaat_cs(MNAME[k]))
                || w32(ASEL, k == 1 ? 1 : k + 2)) return;
            w32(AREQ, 1); g_ust[k] = 2; g_ut[k] = t; return;
        }
        uint32_t r = rdw(AREQ);           // g_ust[k] == 2
        if (r == 3) {
            uint64_t hp = rq(AHEAP), base = rq(hp + 0x1620 + 8); uint32_t stride = rdw(hp + 0x1620 + 0x14);
            uint64_t e = base + (uint64_t)(rdw(AHIDX) & 0xffff) * 8;
            if (stride == 8 && base && ent_ok(e)) { look_done(); w64(ment(k), e); g_ust[k] = 4; sync_reset(); L("model: %s registered", MNAME[k]); }
            else if (look_again(t)) return;
            else { L("model: %s handle entry not live", MNAME[k]); g_ust[k] = 9; }
            w32(ASEL, 0); w32(AREQ, 9); return;
        }
        if (r == 1) { waiting(MNAME[k], g_ut[k], t); return; }
        if (r == 4 || t - g_ut[k] > 10) {    // 4: failed before its name was registered (retried); else stuck in the cave
            L("model: %s allocation failed (%u)", MNAME[k], r); g_ust[k] = 9; g_ucan[k] = r == 4; g_ut[k] = t; w32(ASEL, 0); w32(AREQ, 9); }
        return;
    }
    static double tc; if (t - tc > 1) { tc = t;
        for (int k = 1; k < NMODEL; k++) if (g_ust[k] == 4 && !ent_ok(rq(ment(k)))) { L("model: %s gone", MNAME[k]); w64(ment(k), 0); g_ust[k] = 9; } }
}
static int live(void) { return g_mstate == 4 && g_mreg && g_ust[1] == 4; }
static int mready(int m) { return m < 2 ? live() : live() && g_ust[m] == 4; }

// ---- the values: ints/texts 0..3 = PhoneApp, PhoneAppUI (the active app's + focus flag and name),
//      4..7 = PhoneCard, PhoneCardUI (the card app's: progress, max, glyph + 1, art + 1 / title, subtitle, name, -);
//      8, 9 = PhoneNav (the active app's page: single-screen apps show the panel of that page; the focus page);
//      10..13 = PhoneExt, PhoneExt2 (int 10: the page again (ui.PAGE2: a second value to bind pages to, as the game
//      takes 32 bindings per value); the rest: app ints 4..6, texts 6..9).
//      value i is model i / 2 at offset (ints) 8 / 0x18, (texts) 0x10 / 0x20. Sent when the cave is idle.
#define NV (2 * NMODEL)
#define VMOD(i) ((i) >> 1)
#define ISLOT(i) ((i) < 3 ? (i) : (i) == 3 ? 9 : (i) + 7)   // app int i -> value slot (int 3: PhoneNav's second int; 4..6: 11..13)
#define TSLOT(i) ((i) < 3 ? (i) : (i) == 3 ? 7 : (i) + 4)   // app text i -> value slot (text 3: the card UI model's spare subheader)
#define IOFF(i) ((i) & 1 ? 0x18 : 0x08)
#define TOFF(i) ((i) & 1 ? 0x20 : 0x10)
static int32_t g_iv[NV]; static uint8_t g_iset[NV], g_isent[NV];
static char g_tv[NV][PH_TEXTLEN]; static uint8_t g_tset[NV], g_tsent[NV];
static uint32_t g_vseq, g_vgen, g_vmask, g_vat[NV]; static pid_t g_vpid;   // the last write's seq, gen, mask; the seq that wrote slot i
static void set_int(int i, int32_t v) { if (g_iset[i] && g_iv[i] == v) return; g_iv[i] = v; g_iset[i] = 1; g_isent[i] = 0; }
static void set_text(int i, const char *s) {
    char b[PH_TEXTLEN]; memset(b, 0, sizeof b); strncpy(b, s, sizeof b - 1);
    if (g_tset[i] && !strcmp(b, g_tv[i])) return;
    memcpy(g_tv[i], b, sizeof b); g_tset[i] = 1; g_tsent[i] = 0;
}
static void sync_reset(void) { memset(g_isent, 0, sizeof g_isent); memset(g_tsent, 0, sizeof g_tsent); g_vgen++; }   // (gen: the cave applies every slot again)
static int applied(int i) { return g_isent[i] && g_vpid == g_pid && (int32_t)(rdw(VDONE) - g_vat[i]) >= 0; }   // slot i's value is in the game
// input lag (DEV): a button press sent to an app -> its first value back -> that value written for the game. Summed
// over 10 s in the loop log; "pass" is the gap between the two loop passes around the press (how late it was seen, at most)
static double g_lev, g_lrx, g_passt, g_passprev, g_lag[6]; static unsigned g_nlag;
static void lag_sent(void) { double n = phone_now(); if (g_lev && n - g_lev < 1) return; g_lev = n; g_lrx = 0;   // (no int reply in 1 s: measure the next one)
    double gp = g_passt - g_passprev; g_lag[4] += gp; if (gp > g_lag[5]) g_lag[5] = gp; }
static void lag_rx(void) { if (!g_lev || g_lrx) return; g_lrx = phone_now(); double d = g_lrx - g_lev; g_lag[0] += d; if (d > g_lag[1]) g_lag[1] = d; }
static void lag_pub(void) { if (!g_lrx) return; double d = phone_now() - g_lrx; g_lag[2] += d; if (d > g_lag[3]) g_lag[3] = d; g_nlag++; g_lev = g_lrx = 0; }
static void values_sync(void) {
    if (!live()) return;
    // the latest of every value at VDATA (one write: VS1, the data, VS2); the cave applies what changed on its next
    // run, so a value never waits for the one before it to be taken. Written when a value or a model's readiness changed.
    uint32_t mask = 0; int pend = 0;
    for (int i = 0; i < NV; i++) if (g_iset[i] && mready(VMOD(i))) { mask |= 1u << i; pend |= !g_isent[i]; }
    if (g_vpid != g_pid) { g_vpid = g_pid; g_vseq = rdw(VS2); pend = 1; }   // (a new game, or another phoned wrote before us)
    if (pend || mask != g_vmask) {
        uint32_t d[2 + NV], s = g_vseq + 1; d[0] = mask; d[1] = g_vgen; for (int i = 0; i < NV; i++) d[2 + i] = (uint32_t)g_iv[i];
        if (!w32(VS1, s) && !dw(VDATA, d, sizeof d) && !w32(VS2, s)) {
            g_vseq = s; g_vmask = mask; for (int i = 0; i < NV; i++) if (mask >> i & 1 && !g_isent[i]) { g_isent[i] = 1; g_vat[i] = s; } lag_pub(); }
    }
    if (!g_gbusy && !rdw(TREQ)) {           // up to 4 short texts per request (4 TXT buffers of 0x80); a long one goes
        uint32_t dst[4] = {0}; int n = 0, idx[4];   // alone, across all 4 (they are contiguous: the cave reads to the NUL)
        for (int i = 0; i < NV && n < 4; i++) if (g_tset[i] && !g_tsent[i] && mready(VMOD(i))) {
            int lng = strlen(g_tv[i]) >= 0x80;
            if (lng && n) continue;         // the next request
            if (dw(TXT + n * 0x80, g_tv[i], lng ? 4 * 0x80 : 0x80)) return;
            dst[n] = (uint32_t)VMOD(i) << 16 | TOFF(i); idx[n++] = i;
            if (lng) break; }
        if (n && !dw(TDST, dst, sizeof dst) && !w32(TREQ, 1)) for (int k = 0; k < n; k++) g_tsent[idx[k]] = 1;
    }
}
static int g_picnow;                       // a picture pass now, not in up to 0.5 s
static void set_active(int k) {            // app k's values become the shared ones (its screen opens next)
    if (k == g_active) return;
    g_active = k; g_picnow = 1;           // (its pictures: painted over another app's in the same texture right away)
    if (k < 0) return;
    for (int i = 0; i < PH_INTS; i++) if (!(A[k].single && ISLOT(i) == 9)) set_int(ISLOT(i), A[k].iv[i]);   // (single: slot 9 is the focus page)
    for (int i = 0; i < PH_TEXTS; i++) set_text(TSLOT(i), A[k].tv[i]);
    set_text(3, A[k].name);
}
static void card_update(void) {            // the card shows the first ready app that asked for it
    if (g_card >= 0 && !(A[g_card].used && A[g_card].ready && A[g_card].card && !A[g_card].card_off)) g_card = -1;
    if (g_card < 0) for (int k = 0; k < NAPPS && g_card < 0; k++) if (A[k].used && A[k].ready && A[k].card && !A[k].card_off) { g_card = k; L("card: %s", A[k].slug); }
    if (g_card < 0) { set_int(6, 0); if (g_focus == 2) { g_focus = 0; set_int(3, 0); } return; }
    struct app *a = &A[g_card]; char up[48]; size_t i = 0;
    for (; a->name[i] && i < sizeof up - 1; i++) up[i] = a->name[i] >= 'a' && a->name[i] <= 'z' ? a->name[i] - 32 : a->name[i];
    up[i] = 0;
    set_int(4, a->iv[0]); set_int(5, a->iv[1]); set_int(6, a->glyph + 1 + (a->card_hotkey ? CARD_HOTKEY : 0));   // + Triangle opens it
    set_int(7, a->card_art | (a->card & 2 ? CARD_CONTROLS | (a->iv[2] & 1 ? CARD_PLAYING : 0) : 0));   // + transport button state
    set_text(4, a->tv[0]); set_text(5, a->tv[1]); set_text(6, up);
}

// ---- home grid entries: one item + box per app (made once per session and id), appended by the G cave ----
static uint64_t g_gobj, g_goff, g_gity, g_gbty;
struct gobj { uint32_t id; uint64_t item_e, box_e; };
static struct gobj GO[CAP_GOBJ]; static int g_ngo; static int g_gofull;   // (full: said once a game)
static void grid_seen(uint64_t o, uint64_t off) {
    // A takeover can replay a closed phone's list. GTA may reuse its address on reopen.
    static uint64_t last_type;
    if (!heap(o) || off > 0x400) return;
    uint64_t type = rq(o);
    if (type >> 40 != 0x8 || (o == g_gobj && off == g_goff && type == last_type)) return;
    uint64_t go[3] = {o, off + 8, type};
    if (dw(GOBJ, go, sizeof go)) return;
    last_type = type; g_gobj = o; g_goff = off; L("grid: app list on %lx +%lx", (unsigned long)o, (unsigned long)off);
}
#define GAME_MAX 32           // the game's own apps change through the story: g.asm counts them in each list (GGAME, CTL+0x764)
// First phone open of a game (first_open.h, docs/internals.md "First phone open"): the game's own apps as phoned counted
// them in the list it learnt (the G cave's GGAME only comes with the first list we publish, and the page split needs
// it); the first list waits for page 2 and icons on their way (FO_HOLD_MAX at most); 1 ms polls while the setup moves.
// phoned/no_fast_setup: none of this (the lazy path as before 0.2.9).
#include "first_open.h"
#define FASTOFF PDIR "/no_fast_setup"
static int g_glgame;                       // the game's apps in the list grid_learn read (0: not learnt this game)
static int g_fastoff;                      // phoned/no_fast_setup
static struct fo_hold g_ghold; static int g_gheld, g_gshown; static double g_open_t;   // the grid's hold; a list shown this game; the phone's first event
static struct fo_fast g_ffast;             // AREQ's last change (the setup chain moving)
static void grid_learn(double t) {
    static double tg; static uint64_t said; static uint32_t saidn, saidwhy;
    if (!g_gobj || g_gity || t - tg < 1) return; tg = t;
    uint64_t l = rq(g_gobj + g_goff + 8); if (!heap(l)) return;   // look again every second until it reads right: a list the game is still filling fails the checks below
    uint64_t lo[3]; if (dr(l, lo, sizeof lo)) return;
    uint32_t n = (uint32_t)lo[2], why = 0; uint64_t d = lo[1], dq[5 + GAME_MAX] = {0};
    #define GFAIL(w) do { why = (w); goto fail; } while (0)
    if (!heap(d)) GFAIL(1);
    if (n < 4 || n > GAME_MAX) GFAIL(2);
    if (dr(d, dq, (5 + n) * 8)) GFAIL(3);
    if ((uint32_t)dq[1] < n) GFAIL(4);
    if (dq[4] >> 40 != 0x8) GFAIL(5);
    uint64_t b0 = dq[5], it0 = heap(b0) ? rq(b0 + 8) : 0;
    if (!heap(it0) || rq(it0) >> 40 != 0x8) GFAIL(6);
    for (uint32_t i = 0; i < n; i++) {        // the game's own apps end where ours start (a list we already added to)
        uint64_t b = dq[5 + i], it = heap(b) ? rq(b + 8) : 0; if (!heap(it)) GFAIL(7);
        uint32_t id = rdw(it + 8); if (id - 0x1000u < 0x1000u) { n = i; break; }   // ours (0x1000..0x1fff, as g.asm's ourbox): apps may not have registered yet
    }
    if (n < 4) GFAIL(8);
    uint64_t itl = rq(dq[5 + n - 1] + 8);
    uint64_t ty[2] = {rq(it0), dq[4]}; uint32_t last = rdw(itl + 8);
    g_gity = ty[0]; g_gbty = ty[1]; g_glgame = (int)n;
    w64(GLTY, lo[0]); dw(GITY, ty, 16); w32(GLAST, last);
    L("grid: types list %lx item %lx box %lx, %u game apps now, last app %08x", (unsigned long)lo[0], (unsigned long)g_gity, (unsigned long)g_gbty, n, last);
    return;
fail:
    if (l != said || n != saidn || why != saidwhy) { said = l; saidn = n; saidwhy = why;
        L("grid: app list %lx not usable yet (check %u, %u entries, array %u)", (unsigned long)l, why, n, (unsigned)dq[1]); }
    #undef GFAIL
}
static uint64_t handle_entry(uint64_t slot) {
    uint64_t hp = rq(AHEAP), base = rq(hp + 0x1620 + 8); uint32_t stride = rdw(hp + 0x1620 + 0x14), cnt = rdw(hp + 0x1620 + 0x38);
    uint32_t idx = (rdw(slot) >> 4) & 0xffff; if (stride != 8 || !base || idx >= cnt) return 0;
    uint64_t e = base + (uint64_t)idx * 8; return (rq(e) >> 56) ? e : 0; }
// the grid's order: FruitBasket first, then by name (apps register in whatever order they start: a stable order)
static int grid_before(int a, int b) {
    int fa = !strcmp(A[a].slug, "fruitbasket"), fb = !strcmp(A[b].slug, "fruitbasket");
    if (fa != fb) return fa;
    int c = strcasecmp(A[a].name, A[b].name); return c ? c < 0 : strcmp(A[a].slug, A[b].slug) < 0;
}
static struct gobj *gobj_of(uint32_t id) { for (int i = 0; i < g_ngo; i++) if (GO[i].id == id) return &GO[i]; return NULL; }
static struct fo_hold g_nhold;            // page 2's icon names go in before the other apps' objects (grid_tick)
static int pages_naming(void);             // names of page 2's painted icons are still to go in
static int pages_writing(void);            // a write into our models is in the row block (r.asm checks them against ATYPE)
static int g_gpend, g_inapp;   // GTAB changed: GGEN (an open phone's list) once no app is on screen (its icons would draw over it)
static int g_gstate; static double g_gt; static uint64_t g_gsavety; static uint32_t g_gid; static uint64_t g_gitem;
static int ot_icon_coming(int k);
static int ot_icon_pending(int k);         // owntex.c: app k's home icon isn't in yet (game toasts wait for it)          // owntex.c: app k's painted icon is on its way (its tile id changes when it's in)
static int pages_pending(void);            // page 2 is wanted this game but its objects or the game's count aren't there yet
static struct cap_place pages_split(int no, int soon);   // how `no` apps spread over the home screen's pages (soon: as if page 2 were there)
static int grid_order(int *ord) {          // the apps that are up, in the grid's order
    int no = 0;
    for (int k = 0; k < NAPPS; k++) if (A[k].used && A[k].ready) ord[no++] = k;
    for (int i = 1; i < no; i++) for (int j = i; j > 0 && grid_before(ord[j], ord[j - 1]); j--) { int x = ord[j]; ord[j] = ord[j - 1]; ord[j - 1] = x; }
    return no;
}
static int grid_publish(const uint64_t *tab, int n) {
    if (n < 0 || n > CAP_GRID) return -1;
    // Rebuilding an unchanged first page resets the game's selection to WhatUp
    // while the second page can still show the old focus. pages_take already
    // updated the other pages. Only reuse a successful list from this game.
    static uint64_t last[CAP_GRID * 2];
    static int count;
    if (g_gshown && n && n == count && !memcmp(last, tab, (size_t)n * 16)) {
        g_gdirty = 0; return 0;
    }
    count = 0;   // retry even if a partial write is followed by the old list
    if (!n) {
        uint32_t previous = 0, appended = 0;
        if (dr(GN, &previous, sizeof previous) || dr(GCNT, &appended, sizeof appended)) return -1;
        // Fresh control block: there are no custom tiles to publish or remove.
        // GN preserves a pending list; GCNT also covers an adopted host's list.
        if (!previous && !appended) { g_gdirty = 0; return 0; }
    }
    if (w32(GREQ, 0) || (n && dw(GTAB, tab, (size_t)n * 16)) || w32(GN, (uint32_t)n) || w32(GREQ, 1)) return -1;
    if (n) memcpy(last, tab, (size_t)n * 16);
    count = n;
    g_gdirty = 0; g_gpend = 1;
    return 1;
}
static void grid_tick(double t) {          // make the objects apps still lack (one request at a time), then publish GTAB/GN
    if (!g_gity || !g_gbty || !live()) return;
    if (g_gstate == 9) {                     // grid objects are unnamed: a failure can always be retried
        if (g_gretry < MRETRY && t - g_gfail > MRETRY_S && rdw(AREQ) == 9) { g_gretry++; g_gstate = 0; L("grid: retrying (%d of %d)", g_gretry, MRETRY); }
        return;
    }
    if (g_gstate == 1 || g_gstate == 2) {   // waiting for the item (1) or the box (2) of app id g_gid
        uint32_t r = rdw(AREQ); int box = g_gstate == 2;
        if (r == 1) { waiting("grid", g_gt, t); return; }
        if (r != 3 && r != 4 && t - g_gt < 10) return;
        uint64_t e = r == 3 ? handle_entry(HSLOT3 + (box ? 8 : 0)) : 0;
        if (r == 3 && !e && look_again(t)) return;
        look_done();
        w64(ATYPE, g_gsavety); w32(ASEL, 0); w32(AREQ, 9); g_gbusy = 0;
        if (!e) { L("grid: %s allocation failed (AREQ %u)", box ? "box" : "item", r); g_gstate = 9; g_gfail = t; return; }
        if (!box) { g_gitem = e; g_gstate = 0; goto request_box; }
        if (g_ngo < CAP_GOBJ) { GO[g_ngo].id = g_gid; GO[g_ngo].item_e = g_gitem; GO[g_ngo].box_e = e; g_ngo++; }
        g_gstate = 0; g_gdirty = 1; L("grid: entry objects for app %x", g_gid); return;
    }
    // the game's first list waits (FO_HOLD_MAX at most) for page 2 and for icons on their way: one list with the final
    // split and the painted icons, not one per step; an app whose icon is coming gets no objects for its glyph's id
    // meanwhile. Once a list is in, every change is listed at once as before (an app that left goes at once).
    // The first list only needs page 1's apps: only their icons are waited for and only their objects are made before
    // it (page 2's tiles are models of their own); the others' objects follow, for when an app moves to page 1. With 17
    // apps making all of them first took 4.5 s, and a phone closed before that showed none of ours.
    int first = !g_fastoff && !g_gshown, icons = 0, pages = first && pages_pending();
    int ord[CAP_TABLE], no = grid_order(ord); uint8_t p1[NAPPS] = {0};
    int keep = pages_split(no, pages).keep;   // (page 2 too late: these go in at once, then the rest beside them)
    for (int i = 0; i < no && i < keep; i++) p1[ord[i]] = 1;
    // (the objects are of other types: ATYPE is theirs meanwhile, so page 2's icon names can't go in, and its first
    // look had no icons while 16 apps' objects were made: seen 2026-12-31. The names first, FO_HOLD_MAX at most)
    int later = first || fo_hold(&g_nhold, !g_fastoff && pages_naming(), t, FO_HOLD_MAX);
    for (int k = 0; k < NAPPS && first; k++) icons |= p1[k] && ot_icon_coming(k);
    int hold = !g_fastoff && fo_hold(&g_ghold, icons || pages, t, FO_HOLD_MAX);
    if (hold && !g_gheld) { g_gheld = 1; L("grid: the list waits for%s%s", pages ? " page 2" : "", icons ? pages ? " and icons" : " icons" : ""); }
    if (!hold && g_gheld && g_ghold.expired) { g_gheld = 0; L("grid: stopped waiting after %.0f s (%s%s%s): shown as it is", FO_HOLD_MAX, pages ? "page 2" : "", pages && icons ? ", " : "", icons ? "icons" : ""); }
    else if (!hold) g_gheld = 0;
    if (g_gpend && !g_inapp) {
        uint32_t generation = 0;
        if (dr(GGEN, &generation, sizeof generation) || w32(GGEN, generation + 1)) return;
        g_gpend = 0; L("grid: the home screen's list updated");
    }
    for (int k = 0; k < NAPPS; k++) {
        if (!A[k].used || !A[k].ready || gobj_of(A[k].id)) continue;
        if (later && !p1[k]) continue;
        if (hold && ot_icon_coming(k)) continue;   // (its icon's id gets the objects)
        if (g_ngo >= CAP_GOBJ) {   // (made objects are never freed: the open home screen may still list them)
            if (!g_gofull) { g_gofull = 1; L("grid: %d entries made this game, the most it keeps: %s gets no tile until the game restarts", CAP_GOBJ, A[k].slug); }
            if (A[k].hidden != CAP_WHY_GRID) { A[k].hidden = CAP_WHY_GRID; g_capdirty = 1; }
            continue; }
        if (rdw(AREQ) != 9 || rdw(TREQ) || pages_writing()) return;
        g_gid = A[k].id; g_gitem = 0;
        uint64_t init[4] = {8, A[k].id, 0x18, 0x100}, ty = g_gity;     // item: {id, label 0}, enabled
        g_gsavety = rq(ATYPE); g_gbusy = 1;
        // a fresh slot every time: the game's strong-handle call may reuse the handle a slot already holds
        if (w64(HSLOT3, 0) || dw(ATYPE, &ty, 8) || dw(AINIT, init, sizeof init) || w32(AZERO, 0x18) || w32(ANAME, 0) || w32(ASEL, 2)) {
            w64(ATYPE, g_gsavety); g_gbusy = 0; g_gstate = 9; g_gfail = t; return; }
        w32(AREQ, 1); g_gstate = 1; g_gt = t; return;
    }
    if (!g_gdirty || hold) return;
    uint64_t tab[CAP_GRID * 2]; int n = 0, m = 0;
    for (int i = 0; i < no; i++) if (gobj_of(A[ord[i]].id) || (later && !p1[ord[i]])) ord[m++] = ord[i];   // (no objects: no tile, or not yet)
    no = m;
    no = pages_take(ord, no);   // (home screen pages: the rest go to pages 2 and 3)
    if (no > CAP_GRID) no = CAP_GRID;   // (GTAB holds CAP_GRID: past it are the card's handles)
    for (int i = 0; i < no; i++) { struct gobj *g = gobj_of(A[ord[i]].id); if (!g) continue; tab[n * 2] = g->item_e; tab[n * 2 + 1] = g->box_e; n++; }
    if (grid_publish(tab, n) > 0) {
        L("grid: %d app%s", n, n == 1 ? "" : "s");
        if (!g_gshown && no) { g_gshown = 1; if (g_open_t > 0) L("grid: the first list of this game, %.2f s after the phone opened", t - g_open_t); }
    }
    return;
request_box: {
        if (rdw(AREQ) != 9 || rdw(TREQ)) { g_gstate = 9; g_gfail = t; L("grid: busy between item and box"); return; }
        uint64_t init[4] = {0, 0, 0, 0}, ty = g_gbty;
        g_gsavety = rq(ATYPE); g_gbusy = 1;
        if (w64(HSLOT3 + 8, 0) || dw(ATYPE, &ty, 8) || dw(AINIT, init, sizeof init) || w32(AZERO, 0x10) || w32(ANAME, 0) || w32(ASEL, 3)) {
            w64(ATYPE, g_gsavety); g_gbusy = 0; g_gstate = 9; g_gfail = t; return; }
        w32(AREQ, 1); g_gstate = 2; g_gt = t;
    }
}

// ---- list rows (PH_ROW / PH_ROWS, ui.list_view): row models shared by every app, the shown app's rows written ----
// 33 objects of the models' class, made (one AREQ at a time, through the grid's GC root slot HSLOT3) and named the first
// time an app with a list registers: PhoneRow0..31 (+8 int: 0 hidden, 1 shown, 1 + i icon i; +0x18 int: the value;
// +0x10 title, +0x20 second line) and PhoneList (+8 int: the selector's row, RFOCUS_NONE between moves; +0x18 int:
// how many rows show). Writes go through the always-on hook (r.asm, RREQ), never the notify cave: phoned waits for it
// to take each request (nothing blocks), and an entry the cave skipped (object not live) is sent again. phoned/no_rows
// at start, an object that can't be made or a block that isn't usable turn PH_CAP_ROWS off: apps with a list show their
// Needs screen (or their own text: ui.list_view(required=False)).
#define NOROWS PDIR "/no_rows"
#define RREQ  (CTL + 0x1100)   // u32 1 = apply RDST (r.asm; 2 busy, 0 done)
#define RDONE (CTL + 0x1104)   // u32 (cave) requests applied
#define RMISS (CTL + 0x1108)   // u32 (cave) entries skipped
#define RID   (CTL + 0x110c)   // u32 HOST_ID: phoned made this game's row objects (RENT)
#define RDST  (CTL + 0x1110)   // 16 x {u32 object << 16 | field, u32 int value / RTXT buffer}
#define RENT  (CTL + 0x1190)   // 33 x u64 handle-table entries
#define RTXT  (CTL + 0x1300)   // 8 x 0x80 text buffers
#define RBLK_N 0x700           // the row block: CTL + 0x1100 .. + 0x1800 (past CTL_N, in the same free mapping: ctl.inc)
#define NRO   (PH_ROWS_MAX + 1)
#define RO_LIST PH_ROWS_MAX
#define RFOCUS_NONE 63         // the list's setFocus index between moves (past the rows: nothing to take)
#define RMISS_MAX 20           // requests in a row with skipped entries: the row objects count as gone
#include "look_again.h"
static int g_rows_off;                     // phoned/no_rows
static int g_rwant;                        // an app has a list: make the row objects
static int g_rfail;                        // the rows can't work this game: no PH_CAP_ROWS until the game changes
static int g_rblk;                         // the row block this game: 0 not checked, 1 ok, -1 not usable
static int g_rst[NRO], g_rk = -1, g_rretry, g_rmisses; static double g_rt;   // per object: 0 none, 2 making, 4 ready, 9 failed
static int32_t g_rv[NRO][2]; static uint8_t g_rvset[NRO][2], g_rvsent[NRO][2];   // the shared row values: sent 1 posted, 2 in
static char g_rtv[NRO][2][PH_ROWTEXT]; static uint8_t g_rtset[NRO][2], g_rtsent[NRO][2];
static int g_rpend, g_rpn; static uint32_t g_rpmiss; static double g_rpt; static uint16_t g_rpidx[16];   // the request in RREQ: its entries (object << 2 | text << 1 | j)
static struct approws { uint32_t token; int has, dirty, fnew; int32_t icon[PH_ROWS_MAX], value[PH_ROWS_MAX], focus; uint32_t count, fseq;
                        char text[PH_ROWS_MAX][2][PH_ROWTEXT]; } g_ar[NAPPS];   // each app's rows, as its run (token) sent them
static uint32_t g_rshown;                  // the token whose rows the models hold
static int g_rfphase, g_rfrow;             // a selector move: 1 RFOCUS_NONE going in, 2 the row going in, 3 RFOCUS_NONE again
static int rows_cap(void) { return !g_rows_off && !g_rfail && g_rblk >= 0 && (!g_nt || (g_hmask >> H_PP & 1)); }
static void rows_set_int(int o, int j, int32_t v) { if (g_rvset[o][j] && g_rv[o][j] == v) return; g_rv[o][j] = v; g_rvset[o][j] = 1; g_rvsent[o][j] = 0; }
static void rows_set_text(int o, int j, const char *s) {
    char b[PH_ROWTEXT]; memset(b, 0, sizeof b); strncpy(b, s, sizeof b - 1);
    if (g_rtset[o][j] && !strcmp(b, g_rtv[o][j])) return;
    memcpy(g_rtv[o][j], b, sizeof b); g_rtset[o][j] = 1; g_rtsent[o][j] = 0;
}
static int rows_applied(int o, int j) { return g_rvset[o][j] && g_rvsent[o][j] == 2; }
static int g_rforget;                      // the game freed the row objects: their handle cells are still to be cleared
static int rows_forget(void) { static const uint64_t none[NRO]; if (g_rforget && !dw(RENT, none, sizeof none)) g_rforget = 0; return g_rforget; }
static void rows_game_reset(void) {        // a new game, or the game freed the models: every object and value again
    memset(g_rst, 0, sizeof g_rst); g_rk = -1; g_rretry = g_rmisses = 0; g_rfail = 0; g_rblk = 0; g_rpend = 0;
    memset(g_rvset, 0, sizeof g_rvset); memset(g_rtset, 0, sizeof g_rtset); g_rshown = 0; g_rfphase = 0; g_rforget = 0;
}
// The game reloaded the phone (a save load): the row objects went with the models. Their handle cells are cleared, or one
// whose old handle the game has given to one of the new models (same class) gets adopted, and a row's text lands in that
// model (FruitDabs' status line in its battery card) while the row itself stays blank.
static void rows_lost(void) { rows_game_reset(); g_rforget = 1; rows_forget(); }
static void rows_receive(struct app *a, int k, ssize_t n, const void *msg) {   // PH_ROW / PH_ROWS of app slot k (its run or the staged one)
    const struct ph_hdr *h = msg; struct approws *r = &g_ar[k];
    if (r->token != h->token) { memset(r, 0, sizeof *r); r->token = h->token; }
    if (!r->has) { r->has = 1; L("app %s has a list%s", a->slug, rows_cap() ? "" : " (lists are off: it shows its Needs screen)"); }
    g_rwant = 1;
    if (h->type == PH_ROWS && n >= (ssize_t)sizeof(struct ph_rows)) {
        const struct ph_rows *m = msg; if (m->list) return;
        uint32_t c = m->count < PH_ROWS_MAX ? m->count : PH_ROWS_MAX; if (c != r->count) { r->count = c; r->dirty = 1; }
        if (m->focus_seq != r->fseq) { r->fseq = m->focus_seq; r->focus = m->focus; r->fnew = r->focus >= 0 && r->focus < PH_ROWS_MAX; r->dirty = 1; }
    } else if (h->type == PH_ROW && n >= (ssize_t)sizeof(struct ph_row)) {
        const struct ph_row *m = msg; if (m->list || m->row >= PH_ROWS_MAX) return;
        int i = m->row; char t[2][PH_ROWTEXT]; memcpy(t, m->text, sizeof t); t[0][PH_ROWTEXT - 1] = t[1][PH_ROWTEXT - 1] = 0;
        if (r->icon[i] != m->icon || r->value[i] != m->value || strcmp(t[0], r->text[i][0]) || strcmp(t[1], r->text[i][1])) {
            r->icon[i] = m->icon; r->value[i] = m->value; memcpy(r->text[i], t, sizeof t); r->dirty = 1; }
    }
}
static void rows_show(int k) {             // app k's rows into the shared values (texts of hidden rows stay as they are)
    struct approws *r = &g_ar[k];
    for (int i = 0; i < PH_ROWS_MAX; i++) {
        int on = (uint32_t)i < r->count, ic = r->icon[i] < 0 || r->icon[i] > 250 ? 0 : r->icon[i];
        if (on) { rows_set_text(i, 0, r->text[i][0]); rows_set_text(i, 1, r->text[i][1]); }
        rows_set_int(i, 0, on ? 1 + ic : 0); rows_set_int(i, 1, r->value[i]);
    }
    rows_set_int(RO_LIST, 1, (int32_t)r->count);
    if (!g_rvset[RO_LIST][0]) { rows_set_int(RO_LIST, 0, RFOCUS_NONE); }
    if (r->fnew) { r->fnew = 0; g_rfrow = r->focus; g_rfphase = 1; rows_set_int(RO_LIST, 0, RFOCUS_NONE); }
    r->dirty = 0; g_rshown = r->token;
}
static int rows_block(void) {             // the row block, checked once a game (the lists' and page 2's icon names)
    if (!g_rblk) {
        int w = ctl_vm_writable(RREQ, RBLK_N); static uint8_t b[RBLK_N];
        if (!w || dr(RREQ, b, RBLK_N)) { L("list rows: the row block %#llx isn't writable game memory: lists off this game", (unsigned long long)RREQ); return g_rblk = -1; }
        uint32_t id; memcpy(&id, b + (RID - RREQ), 4);
        if (id != HOST_ID && !allz(b, RBLK_N)) { L("list rows: the row block isn't zero and isn't ours: lists off this game"); return g_rblk = -1; }
        if (id == HOST_ID && rdw(RREQ) == 1) w32(RREQ, 0);   // (an earlier phoned's request: its values are sent again)
        if (w32(RID, HOST_ID)) return 0;   // (ours from now: a later phoned keeps it)
        g_rblk = 1;
    }
    return g_rblk;
}
static int g_pgtpend;                      // page 2's icon names: a request of ours in the row block (pages_texts)
static void rows_make(double t) {          // the row objects, one at a time, once an app has a list
    if (!g_rwant || !rows_cap() || !g_nt || !(g_hmask >> H_PP & 1) || g_gbusy || !live() || g_gstate == 1 || g_gstate == 2) return;
    for (int k = 2; k < NMODEL; k++) if (g_ust[k] != 4 && g_ust[k] != 9) return;   // the app models first (ui_tick)
    if (rows_block() != 1 || rows_forget()) return;
    if (g_rk >= 0) {                       // waiting for object g_rk (AREQ 1, ASEL 2: as a grid item)
        uint32_t r = rdw(AREQ); int o = g_rk;
        if (r == 1) { waiting("list rows", g_rt, t); return; }
        if (r == 3) {
            uint64_t e = handle_entry(HSLOT3);
            if (e && ent_ok(e) && !w64(RENT + 8 * o, e)) { look_done(); g_rst[o] = 4; if (o == RO_LIST) L("list rows: %d row models made", NRO); }
            else if (look_again(t)) return;
            else {   // (what the check saw: no entry, a dead one, or an object of another class; for the next time it happens)
                uint64_t cur = e ? rq(e) : 0, p = cur & ((1ull << 56) - 1);
                L("list rows: object %d's handle entry not live: lists off this game (slot %#x, entry %#llx = %#llx, object class %#llx, want %#llx)",
                  o, rdw(HSLOT3), (unsigned long long)e, (unsigned long long)cur, (unsigned long long)(p && heap(p) ? rq(p) : 0), (unsigned long long)g_htype);
                g_rst[o] = 9; g_rfail = 1; }
            g_rk = -1; w32(ASEL, 0); w32(AREQ, 9); return;
        }
        if (r == 4 || t - g_rt > 10) {     // 4: failed before its name was registered (retried); else stuck in the cave
            L("list rows: object %d failed (AREQ %u)", o, r); g_rk = -1; w32(ASEL, 0); w32(AREQ, 9);
            if (r == 4 && g_rretry++ < MRETRY) { g_rst[o] = 0; g_rt = t; return; }
            g_rst[o] = 9; g_rfail = 1; L("list rows: off this game (apps with a list show their Needs screen)"); return;
        }
        return;
    }
    int o = 0; while (o < NRO && g_rst[o]) o++;
    if (o == NRO) {                        // all made: check now and then that they still are
        static double tc; static int was; if (t - tc > 1) { tc = t; int i = 0; while (i < NRO && (g_rst[i] != 4 || ent_ok(rq(RENT + 8 * i)))) i++;
            if (i == NRO) was = 0; else if (!was++) return;   // (one look may be the game's collector at work: two in a row count)
            else { was = 0; L("list rows: object %d gone: lists off this game", i); g_rst[i] = 9; g_rfail = 1; } }
        return;
    }
    if (rdw(RID) == HOST_ID && ent_ok(rq(RENT + 8 * o))) {   // (an earlier phoned made it this game: its name is taken)
        g_rst[o] = 4; if (o == RO_LIST) L("list rows: adopted the row models"); return; }
    if (g_rretry && t - g_rt < MRETRY_S) return;
    if (rdw(AREQ) != 9 || rdw(TREQ) || !g_htype || rq(ATYPE) != g_htype) return;
    char nm[16]; if (o == RO_LIST) snprintf(nm, sizeof nm, "PhoneList"); else snprintf(nm, sizeof nm, "PhoneRow%d", o);
    uint64_t init[4] = {o == RO_LIST ? 8 : 0, o == RO_LIST ? RFOCUS_NONE : 0, 0, 0};   // (the list: no selector move at its first load)
    if (w32(RID, HOST_ID) || w64(RENT + 8 * o, 0) || w64(HSLOT3, 0) || dw(AINIT, init, sizeof init) || w32(AZERO, 0x20) || w32(ANAME, joaat_cs(nm)) || w32(ASEL, 2)) return;
    if (w32(AREQ, 1)) return;
    g_rk = o; g_rst[o] = 2; g_rt = t;
}
static void rows_sync(double t) {          // changed row values -> RDST / RTXT, one request at a time (r.asm)
    if (g_rblk != 1) return;
    uint32_t q = rdw(RREQ);
    if (g_rpend) {
        if (q) { static double said; if (t - g_rpt > 5 && t - said > 60) { said = t; L("list rows: the always-on hook hasn't taken a request for %.0f s", t - g_rpt); } return; }
        uint32_t miss = rdw(RMISS); int bad = miss != g_rpmiss;
        for (int i = 0; i < g_rpn; i++) { int o = g_rpidx[i] >> 2, tx = g_rpidx[i] >> 1 & 1, j = g_rpidx[i] & 1;
            uint8_t *st = tx ? &g_rtsent[o][j] : &g_rvsent[o][j]; if (*st == 1) *st = bad ? 0 : 2; }
        g_rpend = 0; g_rmisses = bad ? g_rmisses + 1 : 0;
        if (g_rmisses >= RMISS_MAX) { L("list rows: the row objects keep missing: lists off this game"); g_rfail = 1; return; }
    }
    if (q || g_gbusy || g_pgtpend) return;
    uint32_t dst[32] = {0}; int n = 0, nb = 0; uint16_t idx[16];
    for (int o = 0; o < NRO && n < 16; o++) {
        if (g_rst[o] != 4) continue;
        int full = 0;
        for (int j = 0; j < 2 && !full; j++) if (g_rtset[o][j] && !g_rtsent[o][j]) {
            size_t len = strlen(g_rtv[o][j]); int need = (int)((len + 1 + 0x7f) / 0x80);
            if (n == 16 || nb + need > 8) { full = 1; break; }
            if (dw(RTXT + nb * 0x80, g_rtv[o][j], (size_t)need * 0x80)) return;
            dst[2 * n] = (uint32_t)o << 16 | (j ? 0x20 : 0x10); dst[2 * n + 1] = (uint32_t)nb; idx[n++] = (uint16_t)(o << 2 | 2 | j); nb += need;
        }
        if (full) break;                   // (a row's ints never go in before its texts)
        for (int j = 0; j < 2 && n < 16; j++) if (g_rvset[o][j] && !g_rvsent[o][j]) {
            dst[2 * n] = (uint32_t)o << 16 | (j ? 0x18 : 0x08); dst[2 * n + 1] = (uint32_t)g_rv[o][j]; idx[n++] = (uint16_t)(o << 2 | j); }
    }
    if (!n) return;
    g_rpmiss = rdw(RMISS);
    if (dw(RDST, dst, sizeof dst) || w32(RREQ, 1)) return;
    for (int i = 0; i < n; i++) { int o = idx[i] >> 2, j = idx[i] & 1; if (idx[i] & 2) g_rtsent[o][j] = 1; else g_rvsent[o][j] = 1; g_rpidx[i] = idx[i]; }
    g_rpn = n; g_rpend = 1; g_rpt = t;
}
static void rows_tick(double t) {
    if (g_rows_off) return;
    rows_make(t);
    if (g_active >= 0 && A[g_active].used && g_ar[g_active].has && g_ar[g_active].token == A[g_active].token &&
        (g_ar[g_active].dirty || g_rshown != A[g_active].token)) rows_show(g_active);
    // a selector move: setFocus acts on a change of its index, so RFOCUS_NONE first, then the row, then RFOCUS_NONE (a
    // later screen load then moves nothing)
    if (g_rfphase == 1 && rows_applied(RO_LIST, 0)) { rows_set_int(RO_LIST, 0, g_rfrow); g_rfphase = 2; }
    else if (g_rfphase == 2 && rows_applied(RO_LIST, 0)) { rows_set_int(RO_LIST, 0, RFOCUS_NONE); g_rfphase = 0; }
    rows_sync(t);
}
static uint32_t g_rowh[PH_ROWS_MAX], g_rowfh[PH_ROWS_MAX];   // the rows' events: PHONE_ROW_<i> (Cross), PHONE_ROWF_<i> (focus)
static void row_event_send(struct app *a, int ev, int row) {
    struct ph_event m; memset(&m, 0, sizeof m);
    m.h.type = PH_EVENT; m.h.ver = PH_VER; m.h.len = sizeof m; m.h.token = a->token; strncpy(m.h.slug, a->slug, sizeof m.h.slug - 1); m.ev = (uint8_t)ev; m.pad[0] = (uint8_t)row;
    sendto(g_sock, &m, sizeof m, 0, (const struct sockaddr *)&a->addr, sizeof a->addr);
    if (ev == PH_EV_ROW) lag_sent();
}
static int rows_event(const uint32_t e4[4]) {   // a list row's Cross or focus: 1 if it was one (the shown app's, if it has a list)
    if (!g_rowh[0]) for (int i = 0; i < PH_ROWS_MAX; i++) { char b[24]; snprintf(b, sizeof b, "phone_row_%d", i); g_rowh[i] = joaat(b); snprintf(b, sizeof b, "phone_rowf_%d", i); g_rowfh[i] = joaat(b); }
    int ev = -1, row = 0;
    for (int i = 0; i < PH_ROWS_MAX && ev < 0; i++) {
        if (e4[1] == EV_FOCUS && e4[2] == g_rowfh[i]) { ev = PH_EV_ROW_FOCUS; row = i; }
        else if (e4[1] == g_rowh[i] || e4[2] == g_rowh[i] || e4[3] == g_rowh[i]) {
            // list_view(adjust=True): Left / Right post the row's event with the step in another word (as ui.adjustable
            // buttons, below): a negative step is Left; Right and Cross are the row's Cross
            int neg = 0; for (int w = 1; w < 4; w++) if (e4[w] != g_rowh[i] && (int32_t)e4[w] < 0 && (int32_t)e4[w] >= -16) neg = 1;
            ev = neg ? PH_EV_ROW_LEFT : PH_EV_ROW; row = i; }
    }
    if (ev < 0) return 0;
    struct app *a = g_active >= 0 && A[g_active].used ? &A[g_active] : NULL;
    if (a && g_ar[g_active].has && g_ar[g_active].token == a->token) {
        L("list row %d %s %s", row, ev == PH_EV_ROW ? "->" : ev == PH_EV_ROW_LEFT ? "left ->" : "focused:", a->slug);
        row_event_send(a, ev, row);
    }
    return 1;
}

// ---- home screen pages (0.2.9, on unless phoned/no_pages exists): our apps past what page 1 holds go to page 2 ----
// Page 1 is the game's list as always (its apps, then as many of ours as fit: pages_take). Page 2 is the framework's
// own tiles (framework.py _pages), bound to nine objects of the models' class that phoned makes and names: PhoneHome
// (the page, the focus) and PhoneTiles0..7 (two tiles' icons each). The G cave writes their values (g.asm pgsvc), checked
// against our class first. L1 / R1 (our tab control) switch; the game's page dots follow PhoneHome. Nothing of the game's
// own (its list, _tabCount, _currentTab) is written.
#include "home_pages.h"
#define PG_ON    PDIR "/pages"         // (on by default since 0.2.9) a number in it: the icons page 1 holds (else HP_CAP / _NOCARD)
#define PG_OFF   PDIR "/no_pages"      // off, whatever else says (no page 2; the next game gets the game's own home screen)
#define PG_STATE PDIR "/pages.state"   // "<session> <layout> <entries>": a phoned taking over in the same game keeps them
#define PGREQ  (CTL + 0x770)   // u32 our generation (g.asm pgsvc applies the values when PGDONE isn't it)
#define PGDONE (CTL + 0x774)   // u32 (cave) the generation applied
#define PGTY   (CTL + 0x778)   // u64 the objects' class (the models' class)
#define PGENT  (CTL + 0x1c00)  // 9 x u64 handle-table entries (past AP_CTL, in the same free mapping: ctl.inc)
#define PGVAL  (CTL + 0x1c80)  // 18 x u32: value 2i -> object i +8, 2i + 1 -> +0x18
#define GWANT  (CTL + 0x76c)   // u32 the game's own apps a fresh list must have before ours go in (g.asm; 0: any)
#define GGAME  (CTL + 0x764)   // u32 (G cave) the game's own apps in the list
#define PG_NOBJ 9
#define PG_NOBJ8 5              // what an 8-tile host made and saved (pages.state)
static int g_pglayout, g_pgloaded, g_pgcheck;   // this game's home screen has the page edits (1: two pages with 8 tiles, an older host's; 3: three; 4: two with 16); pages.state read; its entries to check
static int g_pgst;              // our objects: 0 make the next (or adopt), PG_ASKED + i object i requested, 6 ready, 9 none this game
#define PG_ASKED 16             // (past 6 and 9: there are nine objects)
static int pg_nobj(void) { return g_pglayout == 4 ? PG_NOBJ : PG_NOBJ8; }   // the ones this game's home screen binds
static uint64_t g_pgent[PG_NOBJ]; static double g_pgt;
static int g_pgrun, g_pgcap = HP_CAP;   // on (no phoned/no_pages); the icons page 1 holds
static int g_pgpage = 1, g_pgn2, g_pgslot[HP_SLOTS] = {[0 ... HP_SLOTS - 1] = -1}, g_pggame;   // page shown; page 2's apps (A index)
static int g_pgn3, g_pgslot3[HP_SLOTS] = {[0 ... HP_SLOTS - 1] = -1};   // page 3's (three-page home screen: page 2's tiles again)
static int pg_count(void) { return g_pglayout == 3 ? hp_count(g_pgn2, g_pgn3) : g_pgn2 > 0 ? 2 : 1; }   // pages with something on them
static const int *pg_tiles(void) { return g_pgpage == 3 ? g_pgslot3 : g_pgslot; }   // the apps on the tiles now
static int pg_ntiles(void) { return g_pgpage == 3 ? g_pgn3 : g_pgn2; }
static uint32_t g_pgval[HP_NVAL], g_pggen, g_pgcnt; static int g_pgsent;   // the values written, their generation; GCNT seen
#define PG_FOCUS_WAIT 0.05   // allow the first index to apply before selecting the landing icon
static int g_pgfocus = HP_FOCUS_NONE, g_pgfst; static double g_pgft;   // after a page change: focus 0 for a moment (its first icon)
static uint64_t g_gfobj; static uint32_t g_gfoff;   // where the game keeps UiHomeScreenApp._focusedIndex (walker)
static int g_homeup;   // the home screen is up: set by a home grid focus, cleared once _focusedIndex reads < 0 (the phone
                       // closed; it reads 0 or more again a few seconds later with the phone still away)
// D-pad past a page's end (home_pages.h hp_wrap): where the focus is on its page, from the grid's focus events (page 1:
// the icon's place in the game's list; page 2: the tile's slot), and the controller (read only, as foreground_pad.h)
static int g_pgland;                       // the icon a page change lands on (-1: that page's last)
static int g_pgpos, g_pgpos0; static double g_pgpost;   // the focus's HP_POS_*, the one before it, when it changed
#define PG_POS_LATE 0.15   // s: a press seen this soon after the focus moved is the press that moved it (the focus before counts)
#define PG_PAD UINT64_C(0xE463660)   // the controller word (foreground_pad.h)
#define PG_PAD_RIGHT 0x20
#define PG_PAD_LEFT 0x80
static void pg_pos_set(int pos) { if (pos == g_pgpos) return; g_pgpos0 = g_pgpos; g_pgpos = pos; g_pgpost = phone_now(); }
static int pg_list(uint32_t *ids, int max) {   // the home screen list's item ids now (page 1): its count, or -1
    if (!g_gobj) return -1;
    uint64_t l = rq(g_gobj + g_goff + 8), lt = rq(GLTY); if (!heap(l) || !lt || rq(l) != lt) return -1;
    uint64_t lo[3]; if (dr(l, lo, sizeof lo)) return -1;
    uint32_t n = (uint32_t)lo[2]; uint64_t d = lo[1], b[64]; if (!heap(d) || !n || n > 64) return -1;
    if (!ids) return (int)n;
    if (dr(d + 5 * 8, b, n * 8)) return -1;
    for (uint32_t i = 0; i < n && (int)i < max; i++) { uint64_t it = heap(b[i]) ? rq(b[i] + 8) : 0; ids[i] = heap(it) ? rdw(it + 8) : 0; }
    return (int)n;
}
static void pages_focus_seen(uint32_t id) {   // a grid focus on page 1 (page 2's tiles: pages_event)
    if (g_pgpage >= 2) return;
    uint32_t ids[64]; int n = pg_list(ids, 64), i = 0;
    while (i < n && ids[i] != id) i++;
    pg_pos_set(hp_pos(i, n));
}
static int g_held;
static void pages_go(int d, int land, const char *why) {   // to the next (d +1) / previous (-1) page; land: its icon to focus (-1: its last)
    g_pgpage = g_pglayout == 3 ? hp_step(g_pgpage, d, pg_count()) : hp_flip(g_pgpage); g_pgland = land; g_pgfst = 1; g_pgft = phone_now() + PG_FOCUS_WAIT; g_pgfocus = HP_FOCUS_NONE; pg_pos_set(0);
    // A page can keep its previous ring without sending a focus event. Drop
    // the old Cross route, then give the destination a real index change.
    g_held = g_focus = 0; set_int(3, 0);
    int n = g_pgpage >= 2 ? pg_ntiles() : pg_list(NULL, 0);
    // One icon (#22): through the empty tile next to it, as with two or more. Through the rest value instead (no other
    // icon to step on), the grid went to the background and back to page 2 in one update, and after the phone was put
    // away once the page's icon often never got the focus: Cross did nothing.
    if (n > 1) g_pgfocus = hp_focus_value(g_pgpage, land < 0 ? n - 2 : 1);
    else if (n == 1 && g_pgpage >= 2) g_pgfocus = hp_focus_value(g_pgpage, 1);
    L("pages: %s -> page %d", why, g_pgpage);
}
static void pages_pad(double t) {
    static uint16_t was; uint32_t raw;
    if (!g_pgrun || pg_count() < 2 || g_pgst != 6 || dr(PG_PAD, &raw, 4)) { was = 0; return; }
    uint16_t held = (uint16_t)(((raw >> 8) & 0xffu) | ((raw & 0xffu) << 8)), down = held & ~was; was = held;
    if (g_gfobj && (int32_t)rdw(g_gfobj + g_gfoff) < 0) g_homeup = 0;
    if (!(down & (PG_PAD_RIGHT | PG_PAD_LEFT)) || g_pgfst || g_inapp || !g_homeup || !g_gfobj || (int32_t)rdw(g_gfobj + g_gfoff) < 0) return;   // (on the home screen, phone out)
    int pos = t - g_pgpost < PG_POS_LATE ? g_pgpos0 : g_pgpos;
    int d = hp_wrap(pos, down & PG_PAD_RIGHT, down & PG_PAD_LEFT);
    if (d) pages_go(d, d > 0 ? 0 : -1, d > 0 ? "D-pad right off the last icon" : "D-pad left off the first icon");
}
static void pages_save(void) {
    char b[200]; int n = snprintf(b, sizeof b, "%08x %d", rdw(SESSION), g_pglayout);
    for (int i = 0; i < PG_NOBJ; i++) n += snprintf(b + n, sizeof b - n, " %lx", (unsigned long)g_pgent[i]);
    b[n++] = '\n'; fb_put(PG_STATE, b, (size_t)n);
}
static void pages_load(void) {     // (entries are checked once the models' class is known: pages_tick)
    g_pgloaded = 1;
    FILE *f = fopen(PG_STATE, "r"); if (!f) return;
    unsigned s = 0; int lay = 0; unsigned long e[PG_NOBJ] = {0};
    int got = fscanf(f, "%x %d", &s, &lay);
    for (int i = 0; got == 2 + i && i < PG_NOBJ; i++) got += fscanf(f, "%lx", &e[i]) == 1;
    fclose(f);
    if ((got != 2 + PG_NOBJ && got != 2 + PG_NOBJ8) || s != rdw(SESSION)) return;   // another game's
    if (lay) g_pglayout = lay == 3 || lay == 4 ? lay : 1;   // (1: two pages of 8 tiles, as 0.3.1 and older wrote it; 3: three; 4: two, 16 tiles. An older phoned reads 4 as 1)
    for (int i = 0; i < PG_NOBJ; i++) if (e[i]) { g_pgent[i] = e[i]; g_pgcheck = 1; }
    if (lay) L("pages: this game's home screen has %d pages (pages.state)", g_pglayout == 3 ? 3 : 2);
}
static int pages_want(void) {      // serve the home screen with pages? 0 no, 2 pages (when the game loads it: once a game)
    if (access(PG_OFF, F_OK) == 0) return 0;   // on unless phoned/no_pages
    return 2;
}
static int g_cardctl;   // this game's home screen posts the card controls' focus (framework CARD_CTL_FOCUS: paged home
                        // screens this phoned served, or one seen posting it): only then may their Cross be held back
static void pages_served(int pages) {
    if (!g_pgloaded) pages_load();
    g_cardctl = 1;
    g_pglayout = pages == 3 ? 3 : 4; pages_save(); g_capdirty = 1; L("pages: the home screen has %d pages; page 1 holds %d icons", pages == 3 ? 3 : 2, g_pgcap);
}
static void pages_lost(int game) { // the models went (a loading change), or the game: ours with them
    memset(g_pgent, 0, sizeof g_pgent); g_pgst = g_pgsent = g_pgn2 = g_pgn3 = g_pgfst = g_pgcheck = 0; g_pgpage = 1; g_pgfocus = HP_FOCUS_NONE;
    for (int i = 0; i < HP_SLOTS; i++) g_pgslot[i] = g_pgslot3[i] = -1;
    g_capdirty = 1;
    if (game) { g_pglayout = 0; g_pgloaded = 0; g_pggame = 0; g_cardctl = 0; }
    else if (g_pglayout) pages_save();
}
static int pages_take(const int *ord, int no) {   // grid_tick: how many of the ordered apps stay on page 1 (capacity.h cap_place)
    int ready = g_pgst == 6 && g_pgrun, pages = ready ? (g_pglayout == 3 ? 3 : 2) : 1, was = g_pgn2, was3 = g_pgn3;
    int game = g_pggame ? g_pggame : g_fastoff ? 0 : g_glgame;
    struct cap_place pl = pages_split(no, 0);
    g_pgn2 = g_pgn3 = 0; for (int i = 0; i < HP_SLOTS; i++) g_pgslot[i] = g_pgslot3[i] = -1;
    for (int i = 0; i < pl.n2; i++) g_pgslot[g_pgn2++] = ord[pl.keep + i];
    for (int i = 0; i < pl.n3; i++) g_pgslot3[g_pgn3++] = ord[pl.keep + pl.n2 + i];
    for (int i = 0; i < no; i++) { int h = i >= pl.keep + pl.n2 + pl.n3 ? CAP_WHY_PLACE : 0;   // (each app has one place, or is told why not)
        if (A[ord[i]].hidden != h && (A[ord[i]].hidden == CAP_WHY_PLACE || !A[ord[i]].hidden)) { A[ord[i]].hidden = h; g_capdirty = 1;
            if (h) L("pages: %s has no place on the home screen (%d apps, %d page%s)", A[ord[i]].slug, no, pages, pages == 1 ? "" : "s"); } }
    if (g_pgpage > pg_count()) g_pgpage = 1;
    if (g_pgn2 != was || g_pgn3 != was3) L("pages: %d app%s on page 2, %d on page 3 (%d game apps, page 1 holds %d)", g_pgn2, g_pgn2 == 1 ? "" : "s", g_pgn3, game, g_pgcap);
    return pl.keep;
}
static struct cap_place pages_split(int no, int soon) {
    int game = g_pggame ? g_pggame : g_fastoff ? 0 : g_glgame;   // (the G cave's count; before our first list, the one phoned read)
    return cap_place_tiles(no, game, g_pgcap, soon || (g_pgst == 6 && g_pgrun) ? (g_pglayout == 3 ? 3 : 2) : 1, g_pglayout == 4 ? CAP_TILES : CAP_TILES3);   // (the tiles this game's home screen has)
}
static int pages_pending(void) {   // grid_tick: hold the first list for page 2 (the split is only right with it)
    return g_pglayout && g_pgrun && g_pgst != 9 && (g_pgst != 6 || !(g_pggame ? g_pggame : g_glgame));
}
static void pages_alloc(double t) {   // one object at a time, through the models' allocation (AREQ, handle slot HSLOT3)
    if (g_pgst >= PG_ASKED) {
        int i = g_pgst - PG_ASKED; uint32_t r = rdw(AREQ);
        if (r == 1) { waiting("pages", g_pgt, t); return; }
        if (r != 3 && r != 4 && t - g_pgt < 10) return;
        uint64_t e = r == 3 ? handle_entry(HSLOT3) : 0; int ok = e && ent_ok(e);
        if (r == 3 && !ok && look_again(t)) return;
        int looks = look_done(); w32(ASEL, 0); w32(AREQ, 9);
        // (no retry: a name may be registered even if the rest failed, and a name can't be registered twice)
        if (!ok) { L("pages: %s allocation failed (AREQ %u): no pages this game", PG_NAMES[i], r); g_pgst = 9; return; }
        g_pgent[i] = e; g_pgst = 0; if (looks) L("pages: %s looked dead %d time%s first", PG_NAMES[i], looks, looks == 1 ? "" : "s");
        L("pages: %s registered", PG_NAMES[i]); pages_save(); return;
    }
    int i = 0; while (i < pg_nobj() && g_pgent[i]) i++;
    if (i == pg_nobj()) { g_pgst = 6; g_pgsent = 0; g_gdirty = 1; g_pgcnt = rdw(GCNT); L("pages: ready"); return; }
    if (!live() || !g_htype || g_gbusy || g_gstate == 1 || g_gstate == 2 || rdw(AREQ) != 9 || rdw(TREQ)) return;
    for (int k = 1; k < NMODEL; k++) if (g_ust[k] != 4 && g_ust[k] != 9) return;   // the models first (they share AREQ)
    uint64_t init[4] = {i ? 0 : 0x18, i ? 0 : HP_FOCUS_NONE, 0, 0}, ty = g_htype;   // (PhoneHome's focus starts at rest: a first value of 0 moved the focus)
    if (w64(HSLOT3, 0) || dw(ATYPE, &ty, 8) || dw(AINIT, init, sizeof init) || w32(AZERO, 0x20) || w32(ANAME, joaat_cs(PG_NAMES[i])) || w32(ASEL, 2)) return;
    w32(AREQ, 1); g_pgst = PG_ASKED + i; g_pgt = t;
}
static int pages_applied(void) { return (int32_t)(rdw(PGDONE) - g_pggen) >= 0; }
// Page 2's painted icons: each tile's image takes its texture's name from its model's RawText (PhoneTiles<i / 2>
// +0x10 / +0x20), so an icon that came in after the home screen was built still shows (an image made before its
// texture existed stays blank; one whose name changes looks it up again). Written through the row block (r.asm:
// objects NRO + i are the pages' objects), one request at a time, never while a list's request is in it.
static char g_pgtx[HP_SLOTS][16], g_pgtxs[HP_SLOTS][16]; static uint8_t g_pgtxok[HP_SLOTS];   // the name in the game (ok), being sent
static uint64_t g_pgtxent; static uint32_t g_pgtmiss; static double g_pgtt;
static int pg_painted(int i, int k) { return k < CAP_ICONS && A[k].id == ICON_BASE + (uint32_t)k && g_pgtxok[i] && !strcmp(g_pgtx[i], ICONS[k].name); }
static void pages_texts(double t) {
    if (g_pgtpend) {
        if (rdw(RREQ)) return;
        int bad = rdw(RMISS) != g_pgtmiss; g_pgtpend = 0;
        if (bad) { static double said; if (t - said > 60) { said = t; L("pages: an icon name missed its tile model (sent again)"); } g_pgtt = t + 1; return; }
        for (int i = 0; i < HP_SLOTS; i++) if (g_pgtxs[i][15] == 1) { memcpy(g_pgtx[i], g_pgtxs[i], 15); g_pgtx[i][15] = 0; g_pgtxok[i] = 1; g_gdirty = 1; }
    }
    if (g_pgent[1] != g_pgtxent) { g_pgtxent = g_pgent[1]; memset(g_pgtxok, 0, sizeof g_pgtxok); }   // (new objects: every name again)
    if (g_pgst != 6 || !g_pgtxent || t < g_pgtt || !live() || g_gbusy || !(g_hmask >> H_PP & 1) || rows_block() != 1 || g_rpend || rdw(RREQ)) return;
    uint32_t dst[32] = {0}; int n = 0;
    memset(g_pgtxs, 0, sizeof g_pgtxs);
    for (int i = 0; i < HP_SLOTS && n < 8; i++) {   // (RTXT holds 8 names: the rest with the next request)
        int k = pg_tiles()[i]; const char *want = k >= 0 && k < CAP_ICONS && A[k].used && A[k].id == ICON_BASE + (uint32_t)k ? ICONS[k].name : "";
        if (g_pgtxok[i] && !strcmp(g_pgtx[i], want)) continue;
        if (!*want && !g_pgtxok[i]) { g_pgtx[i][0] = 0; g_pgtxok[i] = 1; continue; }   // (a new object's name is empty already)
        char b[0x80] = {0}; strncpy(b, want, 15);
        if (dw(RTXT + n * 0x80, b, sizeof b)) return;
        memcpy(g_pgtxs[i], b, 15); g_pgtxs[i][15] = 1;
        dst[2 * n] = (uint32_t)(NRO + 1 + i / 2) << 16 | (i & 1 ? 0x20 : 0x10); dst[2 * n + 1] = (uint32_t)n; n++;
    }
    if (!n) return;
    g_pgtmiss = rdw(RMISS);
    if (dw(RDST, dst, sizeof dst) || w32(RREQ, 1)) return;
    g_pgtpend = 1;
}
static int pages_writing(void) { return (g_pgtpend || g_rpend) && rdw(RREQ); }
static int pages_naming(void) {
    if (g_pgst != 6 || !g_pgrun || !g_pgent[1] || !(g_hmask >> H_PP & 1) || g_rblk < 0) return 0;
    if (g_pgtpend) return 1;
    for (int i = 0; i < HP_SLOTS; i++) {
        int k = pg_tiles()[i]; if (k < 0 || k >= CAP_ICONS || !A[k].used) continue;
        if (ot_icon_coming(k)) return 1;
        if (A[k].id == ICON_BASE + (uint32_t)k && (g_pgent[1] != g_pgtxent || !g_pgtxok[i] || strcmp(g_pgtx[i], ICONS[k].name))) return 1;
    }
    return 0;
}
// Are our texts still in the game? Seen 2026-12-24 (one game start of two): each text object still in its place, its text
// record gone, so page 2's icons and most app texts were blank, and nothing sent them again (phoned only sends changes).
// Every text that went in is looked up about twice a second, 4 a pass (a look is 0.3 ms); one found without its text on
// two looks in a row is sent again.
#define RAWTEXT_TY 0xeab69a0ull            // (nt.asm RAWTY) +0x18: its text record, 0 = no text
static int text_lost(uint64_t e, uint32_t off) {   // 1: the object at handle entry e holds no text at off
    uint64_t m = (1ull << 56) - 1, o = e ? rq(e) & m : 0; if (!heap(o) || !g_htype || rq(o) != g_htype) return 0;   // (no object: the models' own checks)
    uint64_t x = rq(o + off) & m; return !heap(x) || rq(x) != RAWTEXT_TY || !rq(x + 0x18);
}
static void texts_check(double t) {
    enum { N = HP_SLOTS + NV + 2 * NRO }; static double tc, tl; static uint8_t was[N]; static pid_t pid; static unsigned lost; static int at;
    if (pid != g_pid) { pid = g_pid; memset(was, 0, sizeof was); lost = 0; at = 0; }
    if ((!at && t - tc < 0.5 && t >= tc) || !live() || g_gbusy || g_pgtpend || g_rpend || rdw(TREQ) || rdw(RREQ)) return;
    if (!at) tc = t;
    int n = 0, looks = 0; char first[40] = "";
    for (; at < N && looks < 4; at++) {
        int k = at;
        int i = k, bad = 0; const char *s = "";
        if (i < HP_SLOTS) { if (g_pgst == 6 && g_pgtxok[i] && *(s = g_pgtx[i])) looks++, bad = text_lost(g_pgent[1 + i / 2], i & 1 ? 0x20 : 0x10); }
        else if ((i -= HP_SLOTS) < NV) { if (g_tset[i] && g_tsent[i] && *(s = g_tv[i]) && mready(VMOD(i))) looks++, bad = text_lost(rq(ment(VMOD(i))), TOFF(i)); }
        else { i -= NV; int o = i >> 1, j = i & 1; if (g_rblk == 1 && g_rst[o] == 4 && g_rtset[o][j] && g_rtsent[o][j] == 2 && *(s = g_rtv[o][j])) looks++, bad = text_lost(rq(RENT + 8 * o), j ? 0x20 : 0x10); }
        if (!bad || !was[k]) { was[k] = (uint8_t)bad; continue; }
        was[k] = 0; if (!n++) snprintf(first, sizeof first, "%s", s);
        if (k < HP_SLOTS) g_pgtxok[k] = 0; else if (k < HP_SLOTS + NV) g_tsent[i] = 0; else g_rtsent[i >> 1][i & 1] = 0;
    }
    if (at == N) at = 0;
    if (!n) return;
    lost += (unsigned)n; if (!tl || t - tl > 10 || t < tl) { tl = t; L("texts: %d of ours went blank in the game (first: \"%s\"), sent again; %u so far", n, first, lost); }
}
static void pages_sync(void) {     // the values, when they changed: one generation for the G cave
    int icon[HP_SLOTS]; uint32_t v[HP_NVAL];
    const int *tiles = pg_tiles();
    for (int i = 0; i < HP_SLOTS; i++) { int k = tiles[i]; icon[i] = k < 0 || !A[k].used ? 0 : pg_painted(i, k) ? NGLYPHS + 1 + k : A[k].glyph + 1; }
    // (its painted icon, as on page 1, once its tile's image has the icon's name: else its glyph)
    if (g_pglayout == 3) { int c = g_pgrun ? pg_count() : 1; hp_values(v, hp_page_value3(c, g_pgpage), hp_focus3(g_pgfocus, c), icon); }   // (+ HP_FOCUS_3: its third dot)
    else hp_values(v, hp_page_value(g_pgrun && g_pgn2 > 0, g_pgpage), g_pgfocus, icon);
    if (g_pgsent && !memcmp(v, g_pgval, sizeof v)) return;
    uint64_t ty = g_htype; if (!ty) return;
    if (dw(PGTY, &ty, 8) || dw(PGENT, g_pgent, sizeof g_pgent) || dw(PGVAL, v, sizeof v)) return;
    uint32_t gen = rdw(PGREQ) + 1; if (gen == rdw(PGDONE)) gen++;
    if (w32(PGREQ, gen)) return;
    memcpy(g_pgval, v, sizeof v); g_pgsent = 1; g_pggen = gen;
}
// GWANT: a fresh list gets ours only once it has the game's own apps (the game fills it over a few frames; later phone
// opens found it with 1 and put ours in the middle). The count phoned knows (grid_learn's, then the G cave's); lowered
// when the open phone's list stays short of it 3 s (the story took an app away), so ours never wait for good.
static int g_gwant;   // (reset with each game: g_glgame's resets)
static void gwant_tick(double t) {
    static double tc, tshort; int want = g_gwant;
    if (!g_gobj || t - tc < 0.25) return; tc = t;
    int game = (int)rdw(GGAME), w = game > 0 && game <= GAME_MAX ? game : g_glgame;
    if (w > want) { g_gwant = want = w; w32(GWANT, (uint32_t)want); }
    if (rdw(GWANT) != (uint32_t)want) w32(GWANT, (uint32_t)want);   // (a new control block, a phoned that took over)
    uint64_t l = rq(g_gobj + g_goff + 8), lt = rq(GLTY); uint32_t n = l && lt && rq(l) == lt ? rdw(l + 0x10) : 0;   // (the list's own type: not a stale object)
    if (!want || !n || n >= (uint32_t)want) { tshort = 0; return; }
    if (!tshort) { tshort = t; return; }
    if (t - tshort < 3) return;
    L("grid: the game's list stays at %u of its apps (%d before): ours go in after %u now", n, want, n);
    g_gwant = (int)n; w32(GWANT, n); tshort = 0;
}
static void pages_tick(double t) {
    static double tf;
    if (!g_pgloaded) pages_load();
    if (t - tf > 1) { tf = t;   // the switch files (and page 1's size), once a second
        char *c = fb_slurp(PG_ON, 32, NULL); int run = access(PG_OFF, F_OK) != 0, cap = hp_cap(c, g_card >= 0 ? HP_CAP : HP_CAP_NOCARD); free(c);   // (the card takes ~1.5 icon rows)
        if (run != g_pgrun || cap != g_pgcap) { if (run != g_pgrun) L("pages: %s", run ? "on" : "off"); g_pgrun = run; g_pgcap = cap; g_gdirty = 1; } }
    if (!g_pglayout || g_pgst == 9) return;
    if (g_pgcheck && live() && g_htype) {   // a phoned before us made them: they must still be ours (names can't be made twice)
        g_pgcheck = 0;
        for (int i = 0; i < PG_NOBJ; i++) if (g_pgent[i] && !ent_ok(g_pgent[i])) { L("pages: %s from before is gone: no pages this game", PG_NAMES[i]); g_pgst = 9; return; }
        L("pages: adopted the page models");
    }
    if (g_pgcheck) return;
    if (g_pgst != 6) { pages_alloc(t); return; }
    uint32_t game = rdw(GGAME), c = rdw(GCNT);
    if ((int)game != g_pggame && game > 0 && game <= 64) { g_pggame = (int)game; g_gdirty = 1; }   // (the story changes the game's apps)
    if (c != g_pgcnt) {   // ours went into the list (a phone open, an app came or went): page 1, its top-left icon focused again
        g_pgcnt = c;        // (the game had focused it before ours went in; the list's new items dropped the focus)
        if (g_pgpage != 1) L("pages: the home screen's list was made again: page 1");
        g_pgpage = 1; g_pgland = 0; g_pgfst = 1; g_pgft = t + 0.05; g_pgfocus = HP_FOCUS_NONE; pg_pos_set(0);
    }
    pages_pad(t);
    if (g_pgfst == 1 && pages_applied() && t >= g_pgft) {   // the page is in: its icon (the first, or the last)
        int n = g_pgpage >= 2 ? pg_ntiles() : pg_list(NULL, 0), idx = g_pgland < 0 ? n - 1 : g_pgland;
        g_pgfocus = hp_focus_value(g_pgpage, idx); g_pgfst = 2; g_pgft = t + 0.05; }
    else if (g_pgfst == 2 && (g_pgval[1] & ~(uint32_t)HP_FOCUS_3) == (uint32_t)g_pgfocus && pages_applied()) g_pgfst = 0;   // (the value stays 0 till the next page change: going
                                    // back to none right away left the D-pad dead on page 2 until the focus left the page)
    pages_texts(t);
    pages_sync();
}

// ---- capacity (capacity.h): how many apps run at once, why not more, and what the store is told ----
// Admission is 18 on the two-page home screen unless phoned/eight_apps exists (wide_tick): then 8 (capacity.h cap_limit).
// A lower limit never ends a running app: it only turns new ones away. phoned/capacity tells FruitBasket what happened to each one.
#define CAPF   PDIR "/capacity"
#define CAP_NOTE_S 6.0          // a refusal counts this long after the app's last try (it tries every second)
static struct capnote { struct cap_note n; double t; } g_capn[32]; static int g_ncapn;
static int apps_used(void) { int n = 0; for (int k = 0; k < NAPPS; k++) n += A[k].used && !A[k].ghost; return n; }   // (a stopped app's kept icon isn't a running app)
static int cap_pages(void) { return g_pglayout == 3 ? 3 : g_pglayout ? 2 : 0; }
static struct cap_limit cap_now(double t) {
    wide_tick(t);
    int game = g_pggame ? g_pggame : g_fastoff ? 0 : g_glgame;   // (as pages_take)
    struct cap_in in = { g_wide, g_pgrun, g_pgst == 9, cap_pages(), audio_host_version(t), (int)audio_host_slots(t), game, g_pgcap };
    return cap_limit(&in);
}
static void cap_note(const char *slug, const char *state, int why, double t) {   // refused / waiting (kept CAP_NOTE_S)
    int i = 0; while (i < g_ncapn && strncmp(g_capn[i].n.slug, slug, 24)) i++;
    if (i == g_ncapn) { if (g_ncapn == 32) return; g_ncapn++; memset(&g_capn[i], 0, sizeof g_capn[i]); strncpy(g_capn[i].n.slug, slug, 23); }
    else if (!strcmp(g_capn[i].n.state, state) && g_capn[i].n.why == why) { g_capn[i].t = t; return; }
    else g_capdirty = 1;
    if (strcmp(g_capn[i].n.state, state) || g_capn[i].n.why != why) {   // (once per change, not every second)
        if (!strcmp(state, "refused")) L("app %s refused: %s (%d of %d in use)", slug, cap_why_word(why), apps_used(), cap_now(t).limit);
        else L("app %s: not started: %s (%d of %d in use)", slug, cap_why_word(why), apps_used(), cap_now(t).limit);
        g_capdirty = 1; }
    strncpy(g_capn[i].n.state, state, sizeof g_capn[i].n.state - 1); g_capn[i].n.why = why; g_capn[i].t = t;
}
static int cap_waiting(double t) {   // an app waits for a slot: not started, or running and turned away (both retry)
    for (int i = 0; i < g_ncapn; i++)
        if ((!strcmp(g_capn[i].n.state, "waiting") || !strcmp(g_capn[i].n.state, "refused")) && t - g_capn[i].t < CAP_NOTE_S) return 1;
    return 0;
}
static int cap_noted(const char *slug, const char *state, double t) {
    for (int i = 0; i < g_ncapn; i++) if (!strncmp(g_capn[i].n.slug, slug, 24)) return !strcmp(g_capn[i].n.state, state) && t - g_capn[i].t < CAP_NOTE_S;
    return 0;
}
static void cap_forget(const char *slug) {   // (registered, or switched off)
    for (int i = 0; i < g_ncapn; i++) if (!strncmp(g_capn[i].n.slug, slug, 24)) { g_capn[i] = g_capn[--g_ncapn]; g_capdirty = 1; return; }
}
// a new registration: may it have a slot? -> its slot, or -1 (noted for the store)
static int ids_slot(const char *slug, unsigned glyph, int max);
// The apps that were running before this phoned started (phoned/apps, as the last one left it) keep their places for
// KEEP_S: when the app area is full, a new app waited for a free slot, but after a takeover every app registers again
// and the first ones in took the slots (2026-12-15: Station Test got in before PedSwitcher, which was refused "full" and
// lost its icon). A newcomer is refused while the free slots are all wanted by such apps; it asks again later.
#define KEEP_S 20.0
static char g_keep[NAPPS][24]; static int g_nkeep; static double g_keepto;
static void keep_load(double t) {
    FILE *f = fopen(PDIR "/apps", "r"); if (!f) return;
    char line[160];
    while (g_nkeep < NAPPS && fgets(line, sizeof line, f)) {
        char *tab = strchr(line, '\t'); if (!tab || tab == line || tab - line > 23) continue;
        memcpy(g_keep[g_nkeep], line, (size_t)(tab - line)); g_keep[g_nkeep][tab - line] = 0; g_nkeep++;
    }
    fclose(f); g_keepto = t + KEEP_S;
    if (g_nkeep) L("apps: %d app(s) from before keep their places for %.0f s", g_nkeep, KEEP_S);
}
static int keep_waiting(const char *slug, double t) {   // slots kept for apps from before that haven't registered yet (0: slug is one of them)
    if (t >= g_keepto) return 0;
    int n = 0;
    for (int i = 0; i < g_nkeep; i++) {
        if (!strcmp(g_keep[i], slug)) return 0;
        int in = 0; for (int k = 0; k < NAPPS; k++) in |= A[k].used && !strcmp(A[k].slug, g_keep[i]);
        n += !in;
    }
    return n;
}
static int ghost_evict(int max, const char *slug);   // (stopped apps' icons, below)
static int cap_slot(const char *slug, unsigned glyph, double t) {
    struct cap_limit l = cap_now(t);
    int why = cap_admit(apps_used(), app_find(APP_FB) != NULL, !strcmp(slug, APP_FB), &l), max = cap_slot_max(&l), k = -1;
    if (!why) { int w = keep_waiting(slug, t), free_ = 0; for (int j = 0; j < max; j++) free_ += !A[j].used || A[j].ghost;
        if (w && free_ <= w) { static double tl; if (t - tl > 5) { tl = t; L("app %s waits: the %d free slot(s) are kept for apps from before", slug, free_); } return -1; } }
    if (!why) { k = ids_slot(slug, glyph, max); if (k < 0) { k = 0; while (k < max && A[k].used) k++; } if (k >= max) k = ghost_evict(max, slug); if (k < 0 || k >= max) { k = -1; why = CAP_WHY_FULL; } }
    if (k < 0) { cap_note(slug, "refused", why, t); return -1; }
    cap_forget(slug); return k;
}
static int launch_failures(struct cap_note *n, int max);   // (the supervisor, below)
static int launch_dormant(struct cap_note *n, int max);
static void cap_write(double t) {   // phoned/capacity: when it changes (checked once a second)
    static double tw; static char last[CAP_STATUS_MAX]; static int lastn = -1;
    if (!g_capdirty && t - tw < 1) return;
    tw = t; g_capdirty = 0;
    struct cap_note n[64]; int nn = 0;
    for (int i = 0; i < g_ncapn; ) {
        if (t - g_capn[i].t >= CAP_NOTE_S) { g_capn[i] = g_capn[--g_ncapn]; continue; }   // (gone quiet: stopped trying)
        n[nn++] = g_capn[i++].n;
    }
    for (int k = 0; k < NAPPS && nn < 64; k++) if (A[k].used && A[k].hidden) {
        memset(&n[nn], 0, sizeof n[nn]); memcpy(n[nn].slug, A[k].slug, 24); n[nn].slug[23] = 0; strcpy(n[nn].state, "hidden"); n[nn].why = A[k].hidden; nn++; }
    nn += launch_failures(n + nn, 64 - nn);
    nn += launch_dormant(n + nn, 64 - nn);
    char b[CAP_STATUS_MAX]; struct cap_limit l = cap_now(t);
    int len = cap_status(b, sizeof b, &l, apps_used(), g_wide, audio_host_version(t), n, nn);
    if (len == lastn && !memcmp(b, last, (size_t)len)) return;
    if (fb_put(CAPF, b, (size_t)len)) { g_capdirty = 1; return; }
    memcpy(last, b, (size_t)len); lastn = len;
}

// ---- walker ring: hint-widget class + app list ----
static void gfocus_seen(uint64_t o, uint64_t off) {
    if (o == g_gfobj && off + 8 == g_gfoff) return;
    g_gfobj = o; g_gfoff = (uint32_t)off + 8;
    L("grid: _focusedIndex on %lx +%lx (now %d)%s", (unsigned long)o, (unsigned long)off, (int32_t)rdw(o + off + 8), o == g_gobj ? "" : ", not the app list's object");
}
static void gfocus_tick(double t) {   // GFOFF for the G cave (phoned/no_focus_notice: none); its value logged as it changes
    static double tc; static int32_t last = -99999; if (t - tc < 0.25) return; tc = t;
    int on = g_gfobj && g_gfobj == g_gobj && access(PDIR "/no_focus_notice", F_OK);
    uint32_t want = on ? g_gfoff : 0; if (rdw(GFOFF) != want) w32(GFOFF, want);
    if (!g_gfobj) return;
    int32_t v = (int32_t)rdw(g_gfobj + g_gfoff); if (v < 0) g_homeup = 0; if (v != last) { last = v; L("grid: _focusedIndex = %d", v); }
}
static void wk_poll(uint32_t *seen) {
    static double tw, tl; static uint32_t lost; double t = phone_now();
    if (t - tw > 1) { tw = t; uint32_t want = g_htype != 0; if (rdw(WHINT) != want) w32(WHINT, want); }   // (a new game, or a phoned that took over: learnt again)
    uint32_t wi = rdw(WIDX);
    if ((int32_t)(wi - *seen) < 0) *seen = wi;   // (a new game's control block starts again at 0)
    if (wi - *seen > 16) { lost += wi - *seen - 16; *seen = wi - 16; }
    if (lost && t - tl > 5) { tl = t; L("walker: %u hits lost (the ring filled before they were read)", lost); lost = 0; }
    for (; *seen != wi; (*seen)++) {
        uint64_t e[4]; if (dr(WENT + (*seen & 15) * 32, e, 32)) continue;
        uint32_t h = (uint32_t)e[2];
        if ((h == HINT_SUB_RAW || h == HINT_HDR_RAW) && heap(e[0]) && e[3] < 0x100) {
            uint64_t ty = rq(e[0]); if (ty >> 40 == 0x8 && ty != g_htype) { g_htype = ty; L("hint-widget class %lx", (unsigned long)ty); } }
        if (h == APP_LIST) grid_seen(e[0], e[3]);
        if (h == FOCIDX && heap(e[0]) && e[3] < 0x400) gfocus_seen(e[0], e[3]);
    }
}

// ---- apps over UDP ----
static int g_vpage, g_vtab;           // the active single-screen app's page, its last tab
static int g_options, g_options_tried;
#define OPTIONS_OFF PDIR "/no_options"
static int live_page_visible(const struct app *a) {
    return a->live_picture && a->shown && !a->stale && g_inapp && live() &&
           g_active >= 0 && a == &A[g_active] && g_vpage == a->live_page;
}
// ---- owned portrait snapshots (FB_OWNED_PORTRAIT builds only; the messages: owned_surface.h) ----
// Opt-in: built only with -DFB_OWNED_PORTRAIT (make OWNED_PORTRAIT=1). Without it none of this is compiled: no memory,
// no PH_CAP_OWNED, PH_OWN_* datagrams go the way any unknown type does.
// The provider boundary (whatever makes a snapshot show under fruitbasket_s0..7) is one header, given as
// -DFB_OWNED_PORTRAIT_PROVIDER="path/provider.h" (make OWNED_PORTRAIT_PROVIDER=path/provider.h). It defines
//     static const struct ows_provider *fb_owned_provider(double now);
// which phoned asks once per loop (single-threaded, must not block). NULL: no provider now (no PH_CAP_OWNED, every BEGIN
// answered FAILED / OWS_C_REFUSED). A different answer than the last one: every snapshot is released to the old
// provider first, then apps are acked again so they learn the caps. Stage numbers given to the provider are always 0.
// No header: no provider, ever (a guarded build behaves like a normal one but answers BEGIN with FAILED).
// A provider header may also define FB_OWNED_PROVIDER_STOP and
//     static int fb_owned_stop(void);
// called once when phoned leaves: at a normal stop after ot_stop and owned_drop_all (it may finish what its provider
// still has in the game there, bounded), and when superseded after owned_drop_all (it must post nothing then: the
// channel is the new host's). Without it nothing more is done at exit than the release of each snapshot.
// fruitbasket_s0..7 are one global set of names, so one snapshot at a time, and only for an app whose live page is on
// screen right now (live_page_visible: the foreground app, the phone open in it, its live page up, the models there),
// with its current registration (slug + token, not a staged run). g_active alone isn't enough: it stays set after the
// phone is put away. The phone put away, another app or page, the models lost (g_mlost: the game reloaded the phone):
// the snapshot is released on the next datagram or loop pass, whether or not the app's CANCEL arrives, and nothing it
// sends (a late CHUNK, an old BEGIN) takes the names back while it's hidden. Back on screen, a new BEGIN starts afresh.
// (The app hears NOAPP on its next BEGIN / keepalive.)
#ifdef FB_OWNED_PORTRAIT
#define OWS_HOST_STAGES 1
#include "owned_surface_host.h"
#ifdef FB_OWNED_PORTRAIT_PROVIDER
#include FB_OWNED_PORTRAIT_PROVIDER
#else
static const struct ows_provider *fb_owned_provider(double now) { (void)now; return NULL; }
#endif
static void reply(struct app *a, const struct sockaddr_in *to, int type, const char *slug, uint32_t token);
static struct ows_host *g_ows;              // made with the first provider (OWS_BYTES of stage): kept after
static const struct ows_provider *g_owsp;   // the provider now (NULL: none)
static uint32_t g_owsseq;                   // status seq before g_ows exists (an app ignores a seq that goes back)
static int g_owsnomem;
static int owned_app_ok(void *ctx, const char *slug, uint32_t token) {
    (void)ctx; struct app *a = app_find(slug);
    return a && a->token == token && !g_mlost && live_page_visible(a);
}
static void owned_send(void *ctx, const struct sockaddr_in *to, const void *msg, size_t n) {
    (void)ctx; sendto(g_sock, msg, n, 0, (const struct sockaddr *)to, sizeof *to);
}
static uint32_t owned_caps(void) { return g_ows && g_owsp ? ows_host_caps(g_ows) : 0; }
static void owned_drop_all(const char *why) {   // every snapshot released (a new game, a new provider, phoned stopping)
    if (!g_ows) return;
    for (int i = 0; i < OWS_HOST_STAGES; i++) if (g_ows->st[i].used) { L("owned portrait: %s's snapshot dropped (%s)", g_ows->st[i].slug, why); ows_stage_free(g_ows, &g_ows->st[i]); }
}
static void owned_evict(void) {   // the one stage back from an app that isn't on screen any more
    if (!g_ows) return;
    for (int i = 0; i < OWS_HOST_STAGES; i++) if (g_ows->st[i].used && !owned_app_ok(NULL, g_ows->st[i].slug, g_ows->st[i].token)) ows_stage_free(g_ows, &g_ows->st[i]);
}
static void owned_off_reply(const struct ph_hdr *hd, size_t n, const struct sockaddr_in *from) {   // no provider yet
    if (hd->type == PH_OWN_CHUNK) return;
    char slug[24]; memcpy(slug, hd->slug, sizeof slug); slug[sizeof slug - 1] = 0;
    struct ph_own_status m; memset(&m, 0, sizeof m);
    ows_hdr(&m.h, PH_OWN_STATUS, sizeof m, slug, hd->token);
    m.seq = ++g_owsseq;
    if (hd->type == PH_OWN_CANCEL) { if (n < sizeof(struct ph_own_cancel)) return; m.gen = ((const struct ph_own_cancel *)hd)->gen; m.state = OWS_S_CANCELLED; }
    else { if (n < sizeof(struct ph_own_begin)) return; m.gen = ((const struct ph_own_begin *)hd)->gen;
           if (owned_app_ok(NULL, slug, hd->token)) { m.state = OWS_S_FAILED; m.code = OWS_C_REFUSED; } else m.state = OWS_S_NOAPP; }
    owned_send(NULL, from, &m, sizeof m);
}
static void owned_receive(const void *msg, size_t n, const struct sockaddr_in *from, double t) {   // a PH_OWN_* datagram
    if (from->sin_addr.s_addr != htonl(INADDR_LOOPBACK)) return;   // (phoned's socket is on 127.0.0.1 anyway)
    const struct ph_hdr *hd = msg;
    owned_evict();   // (before any datagram: a hidden app's CHUNK can't finish its snapshot, a new app gets the stage at once)
    if (g_ows) ows_host_receive(g_ows, msg, n, from, t);
    else owned_off_reply(hd, n, from);
}
static void owned_tick(double t) {   // once per loop: the provider now, its confirmations, apps gone or in the background
    const struct ows_provider *p = g_owsnomem ? NULL : fb_owned_provider(t);
    if (p != g_owsp) {
        owned_drop_all(p ? "a new provider" : "the provider went");
        if (p && !g_ows && !(g_ows = calloc(1, sizeof *g_ows))) { g_owsnomem = 1; p = NULL; L("owned portrait: out of memory, off until phoned restarts"); }
        if (g_ows) { uint32_t seq = g_ows->seq ? g_ows->seq : g_owsseq; ows_host_init(g_ows, p, owned_app_ok, owned_send, NULL); g_ows->seq = seq; }
        if (p != g_owsp) {
            g_owsp = p; L("owned portrait: %s", p ? "provider on (PH_CAP_OWNED)" : "no provider");
            for (int k = 0; k < NAPPS; k++) if (A[k].used) reply(&A[k], &A[k].addr, PH_ACK, A[k].slug, A[k].token);   // (the caps changed)
        }
    }
    if (g_ows) ows_host_tick(g_ows, t);
}
static void owned_app_gone(const char *slug) { if (g_ows) ows_host_app_gone(g_ows, slug); }
#endif
static int ft_cap(void), ft_popups(void);   // (game toasts, below)
// PH_PICS_SHOWN: which generation of each picture is in its texture now (an app hides a picture until its new pixels are)
static void pics_shown_send(const struct app *a, const struct sockaddr_in *to, const char *slug, uint32_t token) {
    struct ph_pics_shown m; memset(&m, 0, sizeof m);
    m.h.type = PH_PICS_SHOWN; m.h.ver = PH_VER; m.h.len = sizeof m; m.h.token = token; strncpy(m.h.slug, slug, sizeof m.h.slug - 1);
    for (int i = 0; i < a->npics && i < PH_MAXPICS; i++) if (a->pic[i].sok) { m.shown |= 1u << i; m.gen[i] = a->pic[i].sgen; }
    sendto(g_sock, &m, sizeof m, 0, (const struct sockaddr *)to, sizeof *to);
}
static uint32_t g_shown_due;
_Static_assert(NAPPS <= 32, "g_shown_due: a bit per app");
static void pics_shown_tick(void) {   // (pic_tick painted new pixels of these apps)
    for (int k = 0; k < NAPPS && g_shown_due; k++) if (g_shown_due >> k & 1) {
        g_shown_due &= ~(1u << k);
        if (A[k].used && !A[k].legacy_page) pics_shown_send(&A[k], &A[k].addr, A[k].slug, A[k].token);
    }
}
static void reply(struct app *a,const struct sockaddr_in *to, int type, const char *slug, uint32_t token) {
    struct ph_ack m; memset(&m, 0, sizeof m);
    m.h.type = type; m.h.ver = PH_VER; m.h.len = sizeof m; m.h.token = token; strncpy(m.h.slug, slug, sizeof m.h.slug - 1);
    m.caps = PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_COMMIT | PH_CAP_COMMIT_64K | PH_CAP_NATIVE | PH_CAP_HOOKW | PH_CAP_PICS_SHOWN | PH_CAP_V036; m.game = g_pid > 0 ? g_pid : 0;
    {   // app audio: the mixer is there and carries this app's slot (a v4 mixer: slots 0..7 only; a 16-slot v5: 0..15)
        unsigned slots = audio_host_slots(phone_now());
        for (int k = 0; k < (int)slots && k < NAPPS; k++)
            if (a == &A[k] || a == &g_stage[k]) { m.caps |= PH_CAP_AUDIO; break; }
    }
    if (rows_cap()) m.caps |= PH_CAP_ROWS;
    if (ft_cap()) m.caps |= PH_CAP_TOAST | (ft_popups() ? PH_CAP_TOAST_POPUP : 0);
    if (a) { m.app_id = a->id; m.have_screen = a->ready; for (int i = 0; i < a->npics; i++) if (a->pic[i].done) m.pics |= 1u << i; m.live = live() && gobj_of(a->id) != NULL; m.focused = g_focus == 1 && g_active >= 0 && a == &A[g_active]; m.shown = (uint8_t)a->shown; }
    if (a && a->legacy_page) {   // #9 builds read bits 2/4/8 as page/visible/pad, not shown/live/commit
        m.caps = PH_CAP_EXT | (a->live_picture ? 2 : 0) | (live_page_visible(a) ? 4 : 0) | (a->live_pad ? 8 : 0);
    } else if (a && a->live_picture) {
        m.caps |= PH_CAP_LIVE_PAGE;
        if (a->live_pad) m.caps |= PH_CAP_PAD;
        if (a->live_options && g_options) m.caps |= PH_CAP_OPTIONS;
        if (live_page_visible(a)) m.caps |= PH_CAP_LIVE_VISIBLE;
    }
#ifdef FB_OWNED_PORTRAIT
    if (!(a && a->legacy_page)) m.caps |= owned_caps();
#endif
    sendto(g_sock, &m, sizeof m, 0, (const struct sockaddr *)to, sizeof *to);
    if (a && type == PH_ACK && !a->legacy_page) pics_shown_send(a, to, slug, token);
}
// ---- pictures: an app's images painted into borrowed game textures (phonekit/picture.py) ----
// Texture of a key (the UI's lookup, VI-Patch notes, game 0x2917FA0): bucket [0xE779C10 + (key & 0xFFF) * 8], count u16
// [0xE777C00 + (key & 0xFFF) * 2], u64 entries whose low 41 bits == key >> 23; object = [[0xE776C00 + page * 8]] + off
// (page = bits 41..48, off = bits 49..63 * 8); slot = [0xEB6F230] + (u16 [object + 6] << 4), +0 = the texture.
// Texture (vtable 0xA798C50): +0x18 pixel memory, +0x30 -> {5, key}, +0x38 u16 w, h, +0x3F format.
#define TX_BUCKETS 0xE779C10ull
#define TX_COUNTS  0xE777C00ull
#define TX_PAGES   0xE776C00ull
#define TX_SLOTS   0xEB6F230ull
#define TX_VT      0xA798C50ull
static int txp(uint64_t p) { return (p >= 0x1000000000ull && p < 0x2000000000ull) || heap(p); }   // texture-side heap pointers
static int tex_check(uint64_t tex, const struct pic *p, uint64_t *mem) {   // the texture of p's key, its size and format?
    uint8_t h[0x40]; uint64_t kp, k = 0;
    if (!txp(tex) || dr(tex, h, sizeof h) || *(uint64_t *)h != TX_VT) return 0;
    memcpy(&kp, h + 0x30, 8); if (!txp(kp) || dr(kp + 8, &k, 8) || k != p->key) return 0;
    uint16_t w, hh; memcpy(&w, h + 0x38, 2); memcpy(&hh, h + 0x3a, 2);
    if (w != p->w || hh != p->h || h[0x3f] != p->fmt) return 0;
    memcpy(mem, h + 0x18, 8); return *mem >= 0x10000000000ull;
}
static uint64_t tex_find(const struct pic *p) {
    uint32_t lo = (uint32_t)(p->key & 0xFFF); uint64_t bucket = rq(TX_BUCKETS + lo * 8ull), ent = 0, mem; uint16_t n = 0; dr(TX_COUNTS + lo * 2ull, &n, 2);
    for (int i = 0; txp(bucket) && i < n && i < 512; i++) { uint64_t e = rq(bucket + i * 8ull); if ((e & ((1ull << 41) - 1)) == (p->key >> 23)) { ent = e; break; } }
    if (!ent) return 0;
    uint64_t pg = rq(TX_PAGES + ((ent >> 41) & 0xFF) * 8), o = txp(pg) ? rq(pg) + (ent >> 49) * 8 : 0; uint16_t idx = 0;
    if (!txp(o) || dr(o + 6, &idx, 2)) return 0;
    uint64_t sl = rq(TX_SLOTS), tex = txp(sl) ? rq(sl + ((uint64_t)idx << 4)) : 0;
    return tex_check(tex, p, &mem) ? tex : 0;
}
// diagnostics: which candidate textures (texprobe.h) the game has loaded, at what size and format (once a session)
#include "texprobe.h"
static void tex_probe(void) {
    static int done_pid = -1; if (done_pid == g_pid) return; done_pid = g_pid;
    for (size_t i = 0; i < sizeof TEXPROBE / sizeof TEXPROBE[0]; i++) {
        struct pic p; memset(&p, 0, sizeof p); p.key = TEXPROBE[i].key;
        uint32_t lo = (uint32_t)(p.key & 0xFFF); uint64_t bucket = rq(TX_BUCKETS + lo * 8ull), ent = 0; uint16_t n = 0; dr(TX_COUNTS + lo * 2ull, &n, 2);
        for (int j = 0; txp(bucket) && j < n && j < 512; j++) { uint64_t e = rq(bucket + j * 8ull); if ((e & ((1ull << 41) - 1)) == (p.key >> 23)) { ent = e; break; } }
        uint64_t pg = ent ? rq(TX_PAGES + ((ent >> 41) & 0xFF) * 8) : 0, o = txp(pg) ? rq(pg) + (ent >> 49) * 8 : 0; uint16_t idx = 0;
        uint64_t sl = rq(TX_SLOTS), tex = txp(o) && !dr(o + 6, &idx, 2) && txp(sl) ? rq(sl + ((uint64_t)idx << 4)) : 0;
        uint8_t h[0x40];
        if (!ent) L("texprobe %s: no entry", TEXPROBE[i].name);
        else if (!txp(tex) || dr(tex, h, sizeof h) || *(uint64_t *)h != TX_VT) L("texprobe %s: entry, not loaded", TEXPROBE[i].name);
        else L("texprobe %s: %ux%u format %#x", TEXPROBE[i].name, *(uint16_t *)(h + 0x38), *(uint16_t *)(h + 0x3a), h[0x3f]);
    }
}
// textures every app paints with the same image (phonekit picture.SHARED: the credits' logos): several apps may hold one
static const uint64_t SHARED_KEYS[] = {0x198f742788730ae4ull /* vehicle_searchlight */, 0x015fbb6bae354b16ull /* vehicle_suspension_off */,
    0xc1214258f5801270ull /* vehicle_anchor */, 0x987d1b09192fc583ull /* vehicle_anchor_off */, 0x4790a0ee9d37062eull /* vehicle_suspension */,
    0xc2c36771d08d6e80ull /* vehicle_searchlight_off: look's back chevron */};
static int pic_shared(uint64_t key) { for (size_t i = 0; i < sizeof SHARED_KEYS / sizeof *SHARED_KEYS; i++) if (SHARED_KEYS[i] == key) return 1; return 0; }
static void live_page_register(struct app *a, const struct ph_reg *reg) {
    // Preserve #9's original registration and unflagged frames for apps built before 0.2.4.
    a->legacy_page = !!(reg->flags & 0x20);
    const struct pic *p = &a->pic[0];
    if (!(reg->flags & PH_REG_LIVE_PAGE) && !a->legacy_page) return;
    if (!a->single || reg->live_page >= PH_VPAGES || !a->npics || p->w != 256 || p->h != 256 ||
        p->fmt != 0x62 || p->size != 65536 || pic_shared(p->key)) return;
    a->live_picture = 1; a->live_page = reg->live_page;
    a->live_pad = !!(reg->flags & (a->legacy_page ? 0x40 : PH_REG_LIVE_PAD));
    a->live_options = a->live_pad && !a->legacy_page && (reg->flags & PH_REG_OPTIONS);
}
static struct pic *pic_other(uint64_t key, const struct app *except) {   // another app's picture in this texture
    for (int k = 0; k < NAPPS; k++) if (A[k].used && &A[k] != except) for (int i = 0; i < A[k].npics; i++) if (A[k].pic[i].key == key) return &A[k].pic[i];
    return NULL;
}
static int pic_painted_by_other(const struct pic *p, const uint8_t first[16]) {   // what is in the texture now is another app's image?
    for (int k = 0; k < NAPPS; k++) for (int i = 0; A[k].used && i < A[k].npics; i++) { const struct pic *q = &A[k].pic[i];
        if (q != p && q->key == p->key && q->data && !memcmp(first, q->data, 16)) return 1; }
    return 0;
}
static int tex_taken(uint64_t tex, const struct pic *self) {   // painted (or claimed) by a picture in another texture name?
    for (int k = 0; k < NAPPS; k++) for (int i = 0; A[k].used && i < A[k].npics; i++) { const struct pic *q = &A[k].pic[i]; if (q != self && q->key != self->key && q->tex == tex && q->mem) return 1; }
    return 0;
}
// A write that fails part-way leaves part of our image: painted is cleared before it and set only after a good one,
// and the picture is painted again on the next pass (repaint). pics_release puts the game's pixels back only if the
// texture still maps the memory we painted and holds exactly what we last wrote: the game may have reused it
// (another image, a reload) - restoring then would overwrite the game's own pixels. (Bentley734, PR #4)
static int pic_paint(struct pic *p, uint64_t mem) {
    p->painted[0] = 0;
    int rc = dw_pixels(mem, p->data, p->size);
    p->repaint = rc != 0; p->sok = !rc; p->sgen = p->dgen;
    if (!rc) { struct sha256 h; sha256_init(&h); sha256_update(&h, p->data, p->size); sha256_hex(&h, p->painted); }
    return rc;
}
static int pic_restore_matches(const struct pic *p) {
    uint64_t mem;
    if (!p->painted[0] || !p->mem || tex_find(p) != p->owned || !tex_check(p->owned, p, &mem) || mem != p->mem) return 0;
    struct sha256 h; sha256_init(&h); static uint8_t b[4096]; char cur[65];
    for (uint32_t off = 0; off < p->size; ) {
        uint32_t n = p->size - off < sizeof b ? p->size - off : (uint32_t)sizeof b;
        if (dr(mem + off, b, n)) return 0;
        sha256_update(&h, b, n); off += n;
    }
    sha256_hex(&h, cur);
    return !strcmp(cur, p->painted) && tex_find(p) == p->owned && tex_check(p->owned, p, &mem) && mem == p->mem;
}
// ---- moving pictures (phone_frame, PH_PIC_LIVE) ----
// The GPU doesn't read a texture's pixel pointer (+0x18): the renderer copies a 32-byte record (T#) the texture points
// to from +0x78 at every draw, whose first word is the pixel address >> 8. Writing a frame into the memory on screen
// tears. So each of up to four moving pictures gets a ring of 3 buffers in GPU memory of our own (gm_get: 512 KB the game
// allocates for us once per run) and a record of our own (one entry of the game's record pool, the same shape as the
// texture's but pointing at our buffers): the texture is pointed at our record (one 4-byte write), each frame goes into
// the buffer shown two frames ago, then our record is pointed at it (30 fps, no tearing; the game's record and pixels
// are never touched while it runs). Others, or without our memory, are plainly overwritten.
#define LIVE_NB 3
#define LIVE_MAX 4                     // moving pictures shown this way at once (each its own record and buffers)
#define LIVE_IDLE 1.0                  // no frame for this long: the moving picture stops (its last frame stays)
#define GM_SLOTS 8                     // our 512 KB in 64 KB slots: a ring takes ceil(3 x its size / 64 KB) of them
static int gm_get(int k, uint64_t *va, uint64_t *entry);   // (below: our GPU memory and record k)
static int gm_busy(void);   // its native call is on its way
static void gm_entry_lost(int k);
struct ring { struct pic *p; uint64_t tex, orig, entry, buf[LIVE_NB]; uint32_t word[LIVE_NB]; int cur, nf, slot, nslots; double tlast, tw; };
static struct ring g_lv[LIVE_MAX];
static double g_lvfail;                // the last live_start that failed (tried again after 5 s)
static struct ring *live_ring(const struct pic *p) { for (int k = 0; p && k < LIVE_MAX; k++) if (g_lv[k].p == p) return &g_lv[k]; return NULL; }
static int live_owns(const struct pic *p) { return live_ring(p) != NULL; }
static void live_forget(void) { memset(g_lv, 0, sizeof g_lv); }   // a new game: nothing of the last one to put back
static int live_ours(const struct ring *r) {   // the texture still on our record, our record on one of our buffers?
    uint32_t v = 0;
    if (rq(r->tex + 0x78) != r->entry || dr(r->entry, &v, 4)) return 0;
    for (int j = 0; j < LIVE_NB; j++) if (v == r->word[j]) return 1;
    return 0;
}
static void live_end(struct ring *r, const char *why) {   // the texture back on its own record, with the last frame in its own pixels
    struct pic *p = r->p; if (!p) return;
    uint64_t mem = 0; int onus = g_pid > 0 && rq(r->tex + 0x78) == r->entry, ours = onus && live_ours(r);
    if (onus) {
        uint8_t e[32];
        if (!ours) { if (!dr(r->entry, e, 32)) dw(r->orig, e, 32); }   // the game re-levelled it through our record: that's its record now
        else if (tex_check(r->tex, p, &mem) && mem == p->mem && (!p->still || pic_restore_matches(p))) pic_paint(p, mem);   // (shown from our buffers meanwhile: no tearing)
        w32(r->tex + 0x78, (uint32_t)r->orig);
    } else if (g_pid > 0) gm_entry_lost((int)(r - g_lv));   // the game rebuilt the texture: its destructor may have freed our record
    L("moving picture %d stopped (%s): %d frames%s", (int)(r - g_lv), why, r->nf, onus ? "" : ", the game had rebuilt its texture");
    memset(r, 0, sizeof *r);
}
static void live_page_restore(struct pic *p) {
    if (p->gen) p->ngot = p->size / PH_CHUNK;   // no completing a partial frame on re-entry
    if (!p->still) return;
    free(p->data); p->data = p->still;
    p->live = p->lnew = 0;
    struct ring *r = live_ring(p);
    if (r) live_end(r, "left the live page");
    else if (pic_restore_matches(p)) pic_paint(p, p->mem);   // idle ring or plain overwrite
    p->still = NULL;
}
static void live_end_all(const char *why) {
    for (int k = 0; k < NAPPS; k++) if (A[k].used && A[k].live_picture) live_page_restore(&A[k].pic[0]);
    for (int k = 0; k < LIVE_MAX; k++) if (g_lv[k].p) live_end(&g_lv[k], why);
}
static struct ring *live_start(struct pic *p) {   // p gets a ring: NULL = none free, or it can't
    struct ring *r = NULL; uint64_t mem = 0, tex = p->tex, va = 0, entry = 0; uint32_t d[8];
    for (int k = 0; k < LIVE_MAX && !r; k++) if (!g_lv[k].p) r = &g_lv[k];
    if (!r || !tex || !p->mem || p->size > 0x10000 || (p->size & 0xFF) || !tex_check(tex, p, &mem) || mem != p->mem) return NULL;
    int need = (int)((LIVE_NB * p->size + 0xFFFF) / 0x10000), slot = -1;   // free 64 KB slots in a row
    for (int s0 = 0; s0 + need <= GM_SLOTS && slot < 0; s0++) {
        int ok = 1; for (int k = 0; k < LIVE_MAX && ok; k++) if (g_lv[k].p && s0 < g_lv[k].slot + g_lv[k].nslots && g_lv[k].slot < s0 + need) ok = 0;
        if (ok) slot = s0; }
    if (slot < 0) return NULL;
    uint64_t orig = rq(tex + 0x78);
    if (!txp(orig) || dr(orig, d, 32) || d[0] != (uint32_t)(mem >> 8) || (d[1] & 0xFF) != (uint32_t)(mem >> 40)) { L("moving picture: texture %lx has no record we know: plain overwrite", (unsigned long)tex); return NULL; }
    int k = (int)(r - g_lv);
    if (gm_get(k, &va, &entry)) return NULL;
    if (entry >> 32 != orig >> 32) { L("moving picture: our record %lx is too far from the texture's %lx: plain overwrite", (unsigned long)entry, (unsigned long)orig); return NULL; }
    memset(r, 0, sizeof *r); r->tex = tex; r->orig = orig; r->entry = entry; r->slot = slot; r->nslots = need;
    for (int j = 0; j < LIVE_NB; j++) { r->buf[j] = va + (uint64_t)slot * 0x10000 + (uint64_t)j * p->size; r->word[j] = (uint32_t)(r->buf[j] >> 8); }
    uint32_t mine[8]; memcpy(mine, d, 32); mine[0] = r->word[0]; mine[1] = (d[1] & ~0xFFu) | (uint32_t)(va >> 40);
    if (dw_pixels(r->buf[0], p->data, p->size) || dw(entry, mine, 32) || w32(tex + 0x78, (uint32_t)entry)) {
        if (rq(tex + 0x78) == entry) w32(tex + 0x78, (uint32_t)orig);
        L("moving picture: setting up our record failed: plain overwrite"); memset(r, 0, sizeof *r); return NULL; }
    r->p = p;
    L("moving picture %d: texture %lx on our record %lx (its own %lx), buffers at %lx (slots %d..%d)", k, (unsigned long)tex, (unsigned long)entry,
      (unsigned long)orig, (unsigned long)r->buf[0], slot, slot + need - 1);
    return r;
}
static void live_frame(struct ring *r, double t) {   // the ring's picture: its new frame into the buffer shown two frames ago, then flipped to
    struct pic *p = r->p;
    if (!p->live) { live_end(r, "a still picture came"); return; }
    if (t - r->tlast > LIVE_IDLE && !p->lnew) { live_end(r, "no new frames"); p->live = 0; return; }
    if (!p->lnew || t - r->tw < 1 / 31.0) return;
    if (!live_ours(r)) { live_end(r, "its texture changed"); p->live = 0; p->mem = 0; return; }   // the game rebuilt it: painted again from scratch
    int nx = (r->cur + 1) % LIVE_NB;
    if (dw_pixels(r->buf[nx], p->data, p->size) || dw(r->entry, &r->word[nx], 4)) { live_end(r, "a write failed"); return; }
    r->cur = nx; r->nf++; r->tlast = r->tw = t; p->lnew = 0; p->sok = 1; p->sgen = p->dgen;
}
static void live_tick(double t) {
    for (int k = 0; k < LIVE_MAX; k++) if (g_lv[k].p) live_frame(&g_lv[k], t);
    for (int k = 0; k < NAPPS; k++) for (int i = 0; A[k].used && i < A[k].npics; i++) {
        struct pic *p = &A[k].pic[i]; uint64_t mem = 0; struct ring *r;
        if (!p->live || !p->lnew || !p->done || live_owns(p)) continue;
        if (t - g_lvfail > 5) { if ((r = live_start(p))) { r->tlast = t; live_frame(r, t); continue; } if (!gm_busy()) g_lvfail = t; }   // (GPU memory on its way: again next pass)
        // plain overwrite: the texture we already paint, at most 30 times a second each
        if (!p->tex || !p->mem || !tex_check(p->tex, p, &mem) || mem != p->mem) { p->lnew = 0; p->mem = 0; continue; }   // pic_tick paints it
        if (t - p->tlive < 1 / 31.0) continue;
        p->tlive = t; pic_paint(p, mem); p->lnew = 0;
        static int n; if (++n % 300 == 1) L("moving picture %d of %s: plain overwrite (%d frames)", i, A[k].slug, n);
    }
}
#define REPAINT_S 5.0
#define REPAINT_MAX 6
static uint32_t g_shown_due;   // apps with new pixels painted: PH_PICS_SHOWN goes to them (pics_shown_tick)
static void pic_unclaim(int k, struct pic *p) {   // app k's picture leaves its texture to another app's
    p->mem = 0; p->painted[0] = 0;
    if (p->sok) { p->sok = 0; g_shown_due |= 1u << k; }   // (the app hides it until its pixels are back: phone_picture_shown)
}
static int store_icon(int k, int i) {
    return (!i || A[k].pic[i].icon) && A[k].pic[i].w == 256 && !strcmp(A[k].slug, "fruitbasket");
}
// An app being opened: its screen file was just swapped in (the load hook's hits), a few frames before the game draws
// it, while shown_tick only sees it on screen after that. Its pictures are painted right then, ahead of the pass
// (pics_open), and it counts as on screen in the claims below, so a texture another app holds (FruityMusic's widget art,
// a shared POOL texture: the same 256 x 256 one for most apps) is ours before the first frame instead of up to half a
// second later: that was the other app's picture flashing as the app opened.
#define OPENING_S 2.0
static int g_opening = -1; static double g_opening_t;
static int app_up(int k) { return A[k].shown || (k == g_opening && phone_now() - g_opening_t < OPENING_S); }
static void pic_tick(int k, int i) {        // one picture: find its texture, paint it, keep it painted
    struct pic *p = &A[k].pic[i]; uint64_t mem = 0;
    if (!p->key || !p->done || live_owns(p)) return;   // moving: live_tick keeps it
    if (!p->tex || !tex_check(p->tex, p, &mem)) { p->tex = tex_find(p); if (!p->tex || !tex_check(p->tex, p, &mem)) { p->tex = 0; return; } }
    if (!pic_shared(p->key) && tex_taken(p->tex, p)) {   // another name resolving to a texture an app already paints (the game's fallback for a missing one)
        if (!p->clash) { p->clash = 1; L("picture %d of %s: texture %lx (key %016lx) already painted by another picture: skipped", i, A[k].slug, (unsigned long)p->tex, (unsigned long)p->key); }
        p->tex = 0; return; }
    // several apps with a picture in this texture: one paints it, the others leave it (p->mem 0) until it is theirs.
    // A shared one (the credits' logos, the same image in every app): the lowest app slot with it (two apps whose logo
    // builds differed - FruityFish's own SDK copy - repainted it in turn ~4 times a second for hours). Any other (two
    // apps' builds picked the same picture.POOL texture): the app on screen, else whichever painted it last, else the
    // lowest slot. FruitBasket's grid icon is borrowed only while the other app is shown: grid focus alone
    // (g_active) can stay on that app after it closes.
    // The widget owns its artwork on Home, even when a different tile has focus.
    int card = g_card >= 0 && A[g_card].card_art && GLYPH_KEYS[A[g_card].card_art - 1] == p->key ? g_card : -1;
    struct pic *o = NULL; int shared = pic_shared(p->key), icon = store_icon(k, i);
    for (int j = 0; j < NAPPS; j++) if (A[j].used && j != k) for (int q = 0; q < A[j].npics; q++) {
        struct pic *r = &A[j].pic[q];
        if (r->key != p->key || !r->done) continue;
        int other_icon = store_icon(j, q);
        int yield = shared ? j < k
                  : k == card ? app_up(j)
                  : j == card ? !app_up(k)
                  : icon ? app_up(j)
                  : other_icon ? !app_up(k)
                  : k == g_active ? 0                              // on screen: ours
                  : j == g_active ? 1                              // the other app is on screen: theirs
                  : r->mem ? !p->mem || j < k                      // neither: whoever paints it now keeps it
                  : !p->mem && j < k;
        if (yield) { pic_unclaim(k, p); return; }
        // ours: the other app's claim ends now, even if its turn is in a later pass. Two claims on one texture (Digamma's
        // and FruitBasket's row icons, both apps' builds picked the same POOL texture) each kept repainting it, and the
        // app whose pixels were gone was still told they were shown: FruitBasket reopened after Digamma updated
        // showed Digamma's pictures in its rows
        if (icon || other_icon || (!shared && r->mem)) {
            struct ring *ring = live_ring(r);
            if (ring) live_end(ring, "off screen");
            pic_unclaim(j, r);
        }
        o = r; }
    if (mem != p->mem) {                // new (or the game reloaded it): keep the original pixels, then ours
        uint8_t first[16];
        if (dr(mem, first, 16)) return;
        p->nre = 0; p->tre = 0;
        // the original pixels, once (the same texture after a reload; a shared one's come from the app before:
        // what is there now may be that app's logo)
        if (!p->orig && memcmp(first, p->data, 16) && !(o && pic_painted_by_other(p, first)) && (p->orig = malloc(p->size)) && dr(mem, p->orig, p->size)) { free(p->orig); p->orig = NULL; }
        if (!tex_check(p->tex, p, &mem)) return;   // re-validated right before the write
        int rc = pic_paint(p, mem); p->mem = mem; p->owned = p->tex;
        L("picture %d of %s -> texture %lx (%ux%u) pixels %lx: rc %d", i, A[k].slug, (unsigned long)p->tex, p->w, p->h, (unsigned long)mem, rc);
        if (!rc) g_shown_due |= 1u << k;   // (PH_PICS_SHOWN after the pass: the app may be waiting to show it)
        return;
    }
    // our pixels overwritten while the texture still points at the same memory: the game re-uploaded it (paint again),
    // or that memory went to something else (a stale texture while the map streams): writing there corrupts it. So at
    // most once per REPAINT_S, and never again after REPAINT_MAX in a row at this address
    uint8_t a[16], b[16]; uint32_t mid = p->size / 2 & ~15u; double now = phone_now();
    if (p->nre >= REPAINT_MAX || now - p->tre < REPAINT_S) return;
    if (!p->repaint && (dr(mem, a, 16) || dr(mem + mid, b, 16))) return;
    if ((p->repaint || memcmp(a, p->data, 16) || memcmp(b, p->data + mid, 16)) && tex_check(p->tex, p, &mem) && mem == p->mem) {
        p->tre = now;
        if (++p->nre == REPAINT_MAX) { L("picture %d of %s: its texture keeps changing under it: not painted again at %lx", i, A[k].slug, (unsigned long)mem); return; }
        L("picture %d of %s painted again (rc %d)", i, A[k].slug, pic_paint(p, mem));
    }
}
static void pics_tick(double t) {          // every 0.5 s a pass over every picture, spread over loop passes (3 ms each) so the
    static double tl; static int cur = -1;   // value writes are never held up behind it
    if (g_pid < 0) return;
    if (cur < 0) { if (t - tl < 0.5 && !g_picnow) return; tl = t; cur = 0; g_picnow = 0;
        { static double t0; if (!t0) t0 = t; if (t - t0 > 20 && live()) tex_probe(); } }
    double t1 = phone_now();
    for (; cur < NAPPS * PH_MAXPICS; cur++) {
        int k = cur / PH_MAXPICS, i = cur % PH_MAXPICS;
        if (!A[k].used || i >= A[k].npics) continue;
        if (phone_now() - t1 > 0.003) return;
        pic_tick(k, i);
    }
    cur = -1;
}
static void pics_open(int k) {             // app k's screen just loaded: its pictures now (g_opening above)
    if (k < 0 || !A[k].used) return;
    g_opening = k; g_opening_t = phone_now();
    for (int i = 0; i < A[k].npics; i++) pic_tick(k, i);
    g_picnow = 1;   // (the rest, and the textures it took, in a pass right after)
}
static void pics_release(struct app *a) {  // the textures' own pixels back
    if (a->live_picture) live_page_restore(&a->pic[0]);
    for (int i = 0; i < a->npics; i++) { struct pic *p = &a->pic[i];
        struct ring *r = live_ring(p);
        if (r) live_end(r, "the app went away");
        free(p->queued);
        struct pic *o = pic_other(p->key, a);
        if (o) { if (!o->orig) { o->orig = p->orig; p->orig = NULL; } free(p->data); free(p->got); free(p->orig); free(p->stage); continue; }   // another app's picture takes the texture next
        if (g_pid > 0 && p->orig && p->owned && p->mem) {
            if (pic_restore_matches(p)) L("picture %d of %s: texture restored (rc %d)", i, a->slug, dw(p->mem, p->orig, p->size));
            else L("picture %d of %s: not restored (the texture isn't ours any more)", i, a->slug);
        }
        free(p->data); free(p->got); free(p->orig); free(p->stage); }
    a->npics = 0;
}
static void launch_note(const char *slug, int stopped);
// the app on screen restarted (e.g. FruitBasket reinstalling itself): its old screen stays shown, so when it is back it
// is the active app again (else page changes and Circle went nowhere and the phone was stuck on that page)
static char g_was[24]; static double g_wast;
static int g_wasto;   // g_was came from a takeover: the screen is ours again too
static void onscr_match(void) {   // after seen_load: whose screen was it
    if (!g_onscr) return;
    for (int i = 0; i < CAP_SEEN; i++) { struct seen *e = &g_seen[i];
        if (!e->screen || e->npages < 1 || e->psz[0] != g_onscrn || e->poff[0] + e->psz[0] > e->ssize || memcmp(e->screen + e->poff[0], g_onscr, g_onscrn)) continue;
        memcpy(g_was, e->slug, sizeof g_was); g_was[sizeof g_was - 1] = 0; g_wast = phone_now(); g_wasto = 1;
        L("app %s had the phone's app screen when this phoned took over: it is the active app again once it registers", g_was); break; }
    free(g_onscr); g_onscr = NULL; g_onscrn = 0;
}
// phoned/ids: "<slug>\t<id>" a line, every app's last id: an app gets its id again (a phoned taking over mid-game: the
// game's open screen and home grid keep the ids they were given). Kept across restarts; best effort (the slot taken)
#define IDSF PDIR "/ids"
static struct { char slug[24]; uint32_t id; } g_ids[32]; static int g_nids;
static void ids_load(void) {
    size_t n = 0; char *b = fb_slurp(IDSF, 8192, &n); if (!b) return;
    for (char *l = b, *nl; l && *l && g_nids < 32; l = nl) { nl = strchr(l, '\n'); if (nl) *nl++ = 0;
        char *tb = strchr(l, '\t'); if (!tb) continue; *tb = 0;
        if (!*l || strlen(l) >= sizeof g_ids[0].slug) continue;
        strcpy(g_ids[g_nids].slug, l); g_ids[g_nids++].id = (uint32_t)strtoul(tb + 1, NULL, 16); }
    free(b);
}
static int ids_slot(const char *slug, unsigned glyph, int max) {   // the free slot below max that gives slug its last id; else a free slot no other app had
    for (int i = 0; i < g_nids; i++) if (!strcmp(g_ids[i].slug, slug)) { uint32_t id = g_ids[i].id;
        if (id >= 0x1000 && (id - 0x1000) / 0x40 == glyph && (id - 0x1000) % 0x40 < (uint32_t)max && !A[(id - 0x1000) % 0x40].used) return (int)((id - 0x1000) % 0x40);
        break; }
    for (int k = 0; k < max; k++) { if (A[k].used) continue; int other = 0;
        for (int i = 0; i < g_nids; i++) if (strcmp(g_ids[i].slug, slug) && g_ids[i].id >= 0x1000 && (g_ids[i].id - 0x1000) % 0x40 == (uint32_t)k) other = 1;
        if (!other) return k; }
    return -1;
}
static void ids_note(const char *slug, uint32_t id) {
    int i = 0; while (i < g_nids && strcmp(g_ids[i].slug, slug)) i++;
    if (i < g_nids && g_ids[i].id == id) return;
    if (i == g_nids) { if (g_nids == 32) return; g_nids++; strncpy(g_ids[i].slug, slug, sizeof g_ids[i].slug - 1); }
    g_ids[i].id = id;
    char b[32 * 40]; int n = 0; for (int j = 0; j < g_nids; j++) n += snprintf(b + n, sizeof b - n, "%s\t%x\n", g_ids[j].slug, g_ids[j].id);
    fb_put(IDSF, b, (size_t)n);
}
static void vpage_force(void);
// phoned/apps: the apps registered now, "<slug>\t<name>\t<version>" a line (FruitBasket's Installed lists those with no install
// folder too: an app sent straight to the ELF loader). Rewritten when the list changes.
static int g_appsdirty = 1;
static void apps_write(void) {
    if (!g_appsdirty) return; g_appsdirty = 0;
    char b[NAPPS * 128]; int n = 0;   // (a line: at most 24 + 48 + 16 + 3)
    for (int k = 0; k < NAPPS; k++) if (A[k].used && !A[k].ghost) n += snprintf(b + n, sizeof b - n, "%s\t%s\t%s\n", A[k].slug, A[k].name, A[k].version);   // (the store: a kept icon is a stopped app)
    if (fb_put(PDIR "/apps", b, (size_t)n)) g_appsdirty = 1;
}
// An app registering again (a restart, its Needs screen, an update) while it is shown: the new registration is staged
// here and replaces it in place once its screen is complete. Dropping it first took its tile off the phone and its
// screen entry away for a moment; with the phone opening right then the game crashed (FruityMusic's radio restarting,
// and FruitBasket's own updates before)
static int icon_registration(struct ph_reg *reg) {
    if (!(reg->flags & PH_REG_ICON)) return 0;   // older builds keep their pictures and glyphs
    if (!reg->npics || reg->npics > PH_MAXPICS || reg->glyph >= NGLYPHS || reg->pad[0] >= NGLYPHS) return -1;
    int i = reg->npics - 1;
    if (reg->pic_w[i] != 256 || reg->pic_h[i] != 256 || reg->pic_fmt[i] != 0x62 ||
        reg->pic_size[i] != 65536 || (!i && (reg->flags & (PH_REG_LIVE_PAGE | 0x20)))) return -1;
    if (g_icons) reg->glyph = reg->pad[0];
    return 1;
}
static void icon_screen(struct app *a, int k);
static void stage_free(struct app *s) {
    if (!s->used) return;
    for (int i = 0; i < s->npics; i++) { free(s->pic[i].data); free(s->pic[i].got); free(s->pic[i].orig); free(s->pic[i].stage); }
    free(s->screen); free(s->own); free(s->got); memset(s, 0, sizeof *s);
}
static void pics_release(struct app *a);
static void set_active(int k);
static void screen_switch(int k);
static int ot_icon(const char *slug, uint64_t *key, uint32_t *member);   // (owntex.c) the app's home icon is in the game
// The tile id after app k's in-place replacement. A staged registration carries its glyph's id; while the old run's
// painted icon is still in the game, the tile keeps ICON_BASE + k (owntex.c keeps that icon until the new picture
// differs, then shows the glyph itself). Taking the glyph's id here made new grid objects for it and listed the
// glyph, then the icon again a moment later: the home screen glitched after updates (Digamma, 1401 -> 1081 -> 1401)
static uint32_t swap_tile(int k, uint32_t was, const struct app *n) {
    uint64_t key; uint32_t member;
    if (k < 0 || k >= CAP_ICONS || !n->fallback || was != ICON_BASE + (uint32_t)k) return n->id;
    return ot_icon(n->slug, &key, &member) ? was : n->id;
}
static void stage_swap(int k) {   // the staged registration replaces app k: same slot, same tile, its screen shown next
    struct app *o = &A[k], *s = &g_stage[k];
    s->id = swap_tile(k, o->id, s);
    for (int i = 0; i < o->npics; i++) for (int j = 0; j < s->npics; j++)   // a texture both builds use: the new picture takes it (and its original pixels)
        if (s->pic[j].key == o->pic[i].key && !s->pic[j].orig) { s->pic[j].orig = o->pic[i].orig; o->pic[i].orig = NULL; break; }
    pics_release(o);
#ifdef FB_OWNED_PORTRAIT
    owned_app_gone(o->slug);   // (the old run's snapshot: the new run sends its own)
#endif
    int act = g_active == k, tab = g_tab3 >= 0 && g_tab3 / 16 == k;
    free(o->screen); free(o->own); free(o->got);
    *o = *s; memset(s, 0, sizeof *s);
    g_appsdirty = 1; g_gdirty = 1;
    L("app %s: its new registration is complete: it replaces the old one in place", o->slug);
    if (act) { int pg = g_vpage; g_active = -1; set_active(k); g_vpage = pg; vpage_force(); }
    if (tab) { g_tab3 = -2; screen_switch(k); }
    card_update();
}
static void app_drop(int k, const char *why) {
    struct app *a = &A[k]; if (!a->used) return;
    if (!strcmp(why, "stopped") && ghost_keep(a, k)) return;   // its icon stays on the home screen
    g_appsdirty = 1;
    char a_slug[24]; memcpy(a_slug, a->slug, sizeof a_slug);
    L("app %s removed (%s)", a->slug, why); launch_note(a->slug, !strcmp(why, "stopped"));
    pics_release(a); stage_free(&g_stage[k]);
#ifdef FB_OWNED_PORTRAIT
    owned_app_gone(a_slug);
#endif
    free(a->screen); free(a->own); free(a->got); memset(a, 0, sizeof *a);
    if (g_active == k) { g_active = -1; g_focus = 0; set_int(3, 0); memcpy(g_was, a_slug, sizeof g_was); g_wast = phone_now(); }
    if (g_tab3 >= 0 && g_tab3 / 16 == k) screen_switch(-1);
    g_gdirty = 1; card_update();
}
static void vpage_set(int n, const char *why);
static struct app *app_find(const char *slug) { for (int k = 0; k < NAPPS; k++) if (A[k].used && !strncmp(A[k].slug, slug, 24)) return &A[k]; return NULL; }
static struct app *app_run(const char *slug) { struct app *a = app_find(slug); return a && !a->ghost ? a : NULL; }   // running (not a stopped app's kept icon)
// ---- stopped apps keep their icons ----
// An installed app that stopped (FruitBasket's Stop, close_on_exit, its own exit) stays on the home screen: phoned keeps
// its entry as a ghost - tile, painted icon, last screen and values - with no process behind it, and it isn't a running
// app for the limit (apps_used) or the store (phoned/apps: it shows Stopped and Start). Opening it writes its start
// trigger, as the store's Start, and the new run takes that place the way an update does (staged, then swapped in: the
// same tile and icon). A running app that needs a slot when none is free takes a ghost's (ghost_evict: its icon goes
// then); uninstalling or switching it off drops it. Ghosts live in this phoned only: a takeover or a reboot starts
// over (a reboot starts every app anyway). Off with phoned/no_stopped_icons: stopped apps leave the home screen.
#define NOGHOSTS PDIR "/no_stopped_icons"
static int g_noghost;   // app_drop: drop it for real (the ghost itself goes)
static int ghost_keep(struct app *a, int k) {
    if (a->ghost) return !g_noghost;
    char p[160]; struct stat st;
    if (g_noghost || !a->ready || !a->screen || !strcmp(a->slug, APP_FB) || !access(NOGHOSTS, F_OK)) return 0;
    snprintf(p, sizeof p, FB_APPS "/%s/app.elf", a->slug); if (stat(p, &st)) return 0;    // (uninstalled)
    snprintf(p, sizeof p, FB_APPS "/%s/disabled", a->slug); if (!stat(p, &st)) return 0;  // (switched off)
    launch_note(a->slug, 1);
    stage_free(&g_stage[k]);
    for (int i = 0; i < a->npics; i++) { struct ring *r = live_ring(&a->pic[i]); if (r) live_end(r, "the app stopped"); }
    if (a->live_picture) live_page_restore(&a->pic[0]);
    a->live_picture = a->live_page = a->live_visible = a->live_pad = a->live_options = 0;
#ifdef FB_OWNED_PORTRAIT
    owned_app_gone(a->slug);
#endif
    a->ghost = 1; a->token = 0; a->close_exit = 0; a->left = a->idle = 0; a->card = 0; a->waiting = 0; a->flip = 0;
    g_appsdirty = 1; g_capdirty = 1; card_update();
    L("app %s stopped: its icon stays on the home screen (opening it starts it again)", a->slug);
    return 1;
}
static void ghost_drop(int k, const char *why) {   // the kept icon goes (the app stays stopped)
    L("app %s: its kept icon goes (%s)", A[k].slug, why);
    g_noghost = 1; app_drop(k, "stopped"); g_noghost = 0;
}
static int ghost_evict(int max, const char *slug) {   // no free slot below max: a ghost's, not on screen (the longest stopped: the lowest slot)
    // (the last app opened is still g_active on the home screen: only skip it while the player is in it)
    for (int j = 0; j < max; j++) if (A[j].used && A[j].ghost && !A[j].shown && !(j == g_active && g_inapp)) {
        char why[64]; snprintf(why, sizeof why, "its place went to %s", slug); ghost_drop(j, why); return j; }
    return -1;
}
static void ghost_tick(double t) {
    static double tl; if (t - tl < 1) return; tl = t;
    for (int k = 0; k < NAPPS; k++) {
        struct app *a = &A[k]; if (!a->used || !a->ghost) continue;
        char p[160]; struct stat st;
        snprintf(p, sizeof p, FB_APPS "/%s/app.elf", a->slug); int gone = stat(p, &st) != 0;
        snprintf(p, sizeof p, FB_APPS "/%s/disabled", a->slug); int off = !stat(p, &st);
        if (gone || off || !access(NOGHOSTS, F_OK)) { ghost_drop(k, gone ? "uninstalled" : off ? "switched off" : "no_stopped_icons"); continue; }
        if (a->ghost == 1 && a->shown) {   // opened from the home screen: started, as the store's Start
            snprintf(p, sizeof p, FB_APPS "/%s/start", a->slug); FILE *f = fopen(p, "w"); if (f) fclose(f);
            a->ghost = 2; L("app %s: opened from the home screen: starting it", a->slug);
        }
    }
}
// phone_picture()'s generations run 1..255 and wrap to 1; 0 is the registered image, older than any of them.
// Newer: up to half the ring ahead, so pieces still in flight from a few generations back never win
static int pic_gen_newer(uint8_t g, uint8_t cur) {
    if (!g) return 0;
    if (!cur) return 1;
    unsigned d = ((unsigned)g + 255 - cur) % 255;
    return d && d < 128;
}
static int live_bc7_valid(const uint8_t *pixels, size_t size) {
    for (size_t i = 0; i < size; i += 16) if ((pixels[i] & 0x7f) != 0x40) return 0;
    return 1;
}
static void pic_chunk(struct app *a, const struct ph_pic *mp, ssize_t n) {   // a piece of one of the app's pictures
    if (n >= (ssize_t)offsetof(struct ph_pic, data) && mp->idx < a->npics && ph_pic_chunk_valid(mp, (size_t)n, a->pic[mp->idx].size)) {
                struct pic *p = &a->pic[mp->idx]; uint32_t nch = (p->size + PH_CHUNK - 1) / PH_CHUNK;
                if (p->icon && (mp->flags || mp->gen || p->done)) return;
                int page = a->live_picture && !mp->idx;
                if (page) {
                    if (!mp->gen) { if (p->done || mp->flags) return; }
                    else if (!p->done || !live_page_visible(a) || mp->flags != (a->legacy_page ? 0 : PH_PIC_LIVE)) return;
                }
                int sync = mp->flags & (PH_PIC_SYNC | PH_PIC_TEMP);
                if (sync == PH_PIC_TEMP) return;
                if (sync && (!(mp->flags & PH_PIC_LIVE) || !mp->gen || p->size > PH_SYNC_SIZE || !a->shown)) return;
                if (mp->gen != p->gen) {    // new pixels (phone_picture): into a staging copy, the old ones stay painted meanwhile
                    if (!pic_gen_newer(mp->gen, p->gen)) return;   // a late piece of an older one (UDP, or its resends): dropped
                    p->gen = mp->gen; p->sync = sync; p->staged = 0; memset(p->got, 0, nch); p->ngot = 0;
                    if ((p->done || sync) && !p->stage) p->stage = malloc(p->size);
                }
                if (sync != p->sync) return;
                uint8_t *dst = p->done || sync ? p->stage : p->data;
                if (dst && p->ngot < nch) {
                    memcpy(dst + mp->off, mp->data, mp->n);
                    if (!p->got[mp->off / PH_CHUNK]) { p->got[mp->off / PH_CHUNK] = 1; p->ngot++; }
                    if (p->ngot == nch && (page || p->icon) && !live_bc7_valid(dst, p->size)) {
                        if (!p->done) { memset(p->got, 0, nch); p->ngot = 0; }
                        return;
                    }
                    if (p->ngot == nch && p->icon) p->crc = crc32c(dst, p->size);
                    if (p->ngot == nch && sync) p->staged = mp->gen;   // keep even the first frame out of pic_tick
                    else if (p->ngot == nch && !p->done) { p->done = 1; p->dgen = mp->gen; L("app %s: picture %d complete (%u bytes)", a->slug, mp->idx, p->size); }
                    else if (p->ngot == nch) { uint8_t *t = p->data; p->data = p->stage; p->stage = t; p->dgen = mp->gen;
                        if (page && !p->still) { p->still = p->stage; p->stage = NULL; }
                        p->live = page || (mp->flags & PH_PIC_LIVE); if (p->live) p->lnew = 1; else { p->mem = 0; g_picnow = 1; } }   // live: live_tick; else painted by the next pass, now
                } }
}
// ---- code space for payloads (fbcode.h, PH_CODE): blocks of the free end of a game module's code ----
// The eboot's code padding (0x93692dc..0x936c000) is where every code mod of the game goes, each at places of its own
// choosing (VI-Patch, frame generation, phoned, apps): nobody can hand out space there. The module mapped at 0x801a0000
// (its code ends at 0x805ac04e, its code mapping at 0x805b0000) has 16 KB of zeros no mod uses; rel32 reaches it from
// eboot code above 0x5b0000. Blocks: 64-aligned, 64 apart, ud2 until their owner writes them, a ledger per game process
// (<PDIR>/code, so a phoned taking over keeps it). Nothing is freed until the game closes; the same tag gets its block back.
// "This game process" is its pid and its SESSION, never the pid alone: after a console restart GTA often gets the pid it
// had before. A ledger from before the restart then passed for this game's, phoned handed out "our" data blocks at the
// old addresses, in memory the new game used for its own objects, and GTA crashed minutes in (0.2.0 - 0.3.8).
// Every other per-game file (hooks, rodata, gpumem) is only read once cp_session has settled whose the ledger is.
static struct { char tag[32]; uint64_t at; uint32_t len; } g_cp[CP_N];
static int g_cpn, g_cpok; static pid_t g_cppid = -1;
static uint8_t g_cpimg[CP_HI - CP_LO], g_cpknown[CP_HI - CP_LO];   // cp_write: what phoned last wrote there for this game (lost when phoned restarts: old bytes then)
#define DP_SIZE 0x10000u
static struct { char tag[32]; uint64_t at; uint32_t len; } g_dp[CP_N];
static int g_dpn; static uint64_t g_dpbase; static pid_t g_dppid = -1;
static uint32_t g_cpses;   // the game's SESSION as the ledger has it (0: not hooked yet, or not at all)
static void dp_load(void);
static int game_session(uint32_t *s) {   // SESSION (0: phoned hasn't hooked this game); -1: the game can't be read now
    uint32_t app; if (dr(APPID, &app, 4) || dr(SESSION, s, 4)) return -1;
    if (app != HOST_ID) *s = 0;
    return 0;
}
static void cp_save(void) {
    if (g_cppid == g_pid && g_dppid != g_pid) dp_load();   // keep unread data entries before replacing the ledger
    FILE *f = fopen(CODEF ".new", "w"); if (!f) return;
    fprintf(f, "pid %d session %x\n", (int)g_cppid, g_cpses); for (int i = 0; i < g_cpn; i++) fprintf(f, "%lx %u %s\n", (unsigned long)g_cp[i].at, g_cp[i].len, g_cp[i].tag);
    if (g_dppid == g_cppid) {   // the data space's (dp_*), when it belongs to this game
        if (g_dpbase) fprintf(f, "D %lx %u\n", (unsigned long)g_dpbase, DP_SIZE);
        for (int i = 0; i < g_dpn; i++) fprintf(f, "d %lx %u %s\n", (unsigned long)g_dp[i].at, g_dp[i].len, g_dp[i].tag);
    }
    fclose(f); rename(CODEF ".new", CODEF);
}
static int cp_used(uint64_t a, uint64_t b) { for (int i = 0; i < g_cpn; i++) if (a < g_cp[i].at + g_cp[i].len + 64 && g_cp[i].at < b + 64) return 1; return 0; }
// Is the ledger just read (g_cp) this game's? 1 yes, 0 no, -1 can't tell now. By its SESSION; a ledger without one (0.3.8
// and older, or a game phoned never hooked) by the game itself: a block is filled when it is handed out (cp_alloc), so
// one that is still empty was handed out in another process.
static int cp_mine(uint32_t fses, uint32_t ses) {
    if (fses) return fses == ses;
    for (int i = 0; i < g_cpn; i++) { uint8_t b[2]; if (dr(g_cp[i].at, b, 2)) return -1; if (!b[0] && !b[1]) return 0; }
    return g_cpn > 0;
}
static int cp_session(void) {   // the ledger of this game process: 1 = the pool can be used
    if (g_cppid == g_pid) return g_cpok;
    int mod = cp_module(); if (mod < 0) return 0;   // (not loaded yet: asked again)
    uint32_t ses = 0, fses = 0; if (mod && game_session(&ses)) return 0;   // (stopped, or still starting: asked again)
    g_cpn = 0; g_cpok = 0; memset(g_cpknown, 0, sizeof g_cpknown);
    if (!mod) { g_cppid = g_pid; L("code space: the game module's code isn't the known build: none to hand out"); return 0; }
    char *b = fb_slurp(CODEF, 16384, NULL); int pid = -1, mine = 0;
    if (b && sscanf(b, "pid %d session %x", &pid, &fses) >= 1 && pid == (int)g_pid) {   // (a phoned taking over: the blocks so far)
        for (char *l = strchr(b, '\n'); l && g_cpn < CP_N; l = strchr(l, '\n')) {
            l++; unsigned long at; unsigned len; char tag[32];
            if (sscanf(l, "%lx %u %31s", &at, &len, tag) != 3 || at < CP_LO || at + len > CP_HI) continue;
            g_cp[g_cpn].at = at; g_cp[g_cpn].len = len; snprintf(g_cp[g_cpn].tag, sizeof g_cp[g_cpn].tag, "%s", tag); g_cpn++;
        }
        if ((mine = cp_mine(fses, ses)) < 0) { free(b); g_cpn = 0; return 0; }
        if (!mine && g_cpn) L("code space: %d blocks are from an earlier game that had this one's process number: not used", g_cpn);
    }
    free(b); g_cppid = g_pid; g_cpok = 1; g_cpses = ses;
    if (mine) { L("code space: %d blocks of this game kept", g_cpn); if (fses != ses) cp_save(); return 1; }
    g_cpn = 0; g_dppid = g_pid; g_dpn = 0; g_dpbase = 0;   // (its data blocks too: before cp_save, which would read them back)
    unlink(HKF); unlink(ROF); unlink(GMF);                 // that game's hooks, patches and GPU memory went with it
    cp_save(); return 1;
}
static void cp_hooked(void) {   // after install: a ledger begun before the game had its SESSION gets it
    uint32_t s; if (g_cppid != g_pid || !g_cpok || game_session(&s) || s == g_cpses) return;
    g_cpses = s; cp_save();
}
static int cp_reach(uint64_t near, uint64_t a, uint32_t n) {
    if (!near) return 1;
    int64_t lo = (int64_t)a - (int64_t)near, hi = (int64_t)(a + n) - (int64_t)near;
    return lo > -0x7ff00000ll && lo < 0x7ff00000ll && hi > -0x7ff00000ll && hi < 0x7ff00000ll;
}
static int cp_alloc(const char *tag, uint32_t len, uint64_t near, uint64_t *out) {
    if (g_pid <= 0 || !g_cr3) return PH_CODE_NOGAME;
    if (!len || len > CP_HI - CP_LO || !tag[0] || strchr(tag, ' ') || strchr(tag, '\n')) return PH_CODE_BAD;
    if (!cp_session()) return PH_CODE_NOPOOL;
    for (int i = 0; i < g_cpn; i++) if (!strcmp(g_cp[i].tag, tag) && len <= g_cp[i].len) {
        if (!cp_reach(near, g_cp[i].at, len)) return PH_CODE_FAR;
        *out = g_cp[i].at; return PH_CODE_OK; }
    if (g_cpn >= CP_N) return PH_CODE_FULL;
    static uint8_t pool[CP_HI - CP_LO]; if (dr(CP_LO, pool, sizeof pool)) return PH_CODE_NOPOOL;   // (through the process: pages it in)
    for (uint64_t a = CP_LO; a + len <= CP_HI; a += 64) {   // the first free stretch: not ours, and 0 / CC (with 64 bytes after) in the game
        uint64_t e = a + len + 64 > CP_HI ? CP_HI : a + len + 64; int clean = 1;
        if (cp_used(a, a + len)) continue;
        for (uint64_t x = a; x < e && clean; x++) clean = pool[x - CP_LO] == 0 || pool[x - CP_LO] == 0xcc;
        if (!clean) continue;
        if (!cp_reach(near, a, len)) return PH_CODE_FAR;
        uint8_t ud[64]; for (int i = 0; i < 64; i += 2) ud[i] = 0x0f, ud[i + 1] = 0x0b;
        for (uint32_t o = 0; o < len; o += 64) if (prw(a + o, ud, len - o < 64 ? len - o : 64, 1)) return PH_CODE_NOPOOL;
        snprintf(g_cp[g_cpn].tag, sizeof g_cp[g_cpn].tag, "%s", tag); g_cp[g_cpn].at = a; g_cp[g_cpn].len = len; g_cpn++; cp_save();
        L("code space: %u bytes at %#lx for %s", len, (unsigned long)a, tag); *out = a; return PH_CODE_OK;
    }
    return PH_CODE_FULL;
}
// ---- native calls (PH_NATIVE): phoned is the only writer of the NC block (proto.h FB_NC_*) ----
// Apps and payloads send PH_NATIVE; phoned's own calls (data space, GPU memory: nq_own) join the same queue, ahead of
// the apps'. One call at a time, a small state machine moved on every pass of the main loop (nq_tick), never waited on:
//   written (NCREQ 1 / 4) -> taken (2: a cave runs it) -> done (3: results read, NCREQ 0)
//   not taken by its deadline: withdrawn (NCREQ 0), then NQ_SETTLE: a cave that took it just before still finishes it
//   (NCDONE moves) and its results count. Taken and not done by the deadline: the caller hears TIMEOUT and the block stays
//   held until the cave lets go (nothing is written over a running call).
// A game change cancels queued and running calls (NOGAME). Payloads that write the block themselves (before PH_NATIVE,
// deprecated): phoned writes only while NCREQ is 0 or 3, and gives a result that isn't its own 0.1 s to be read.
#define NQ_N 16
#define NQ_KEEP 10.0      // a finished call's answer, for a re-ask (UDP)
#define NQ_SETTLE 0.15
#define NQ_PENDING 0x200  // nq_own_poll: still running
enum { NQ_FREE, NQ_WAIT, NQ_RUN, NQ_DONE };
static struct nq { int st, own; uint32_t seq; pid_t pid; struct ph_native q; struct sockaddr_in from; double deadline, tdone, tin, tstart; struct ph_nativeack a; } g_nq[NQ_N];
static struct { int n; double wait, run, worst; double tl; } g_nqst;   // apps' calls: how long they wait for the block and run (logged every 10 s)
static uint32_t g_nqseq;
static int g_ncon;   // the game's hooks are in (main: install done): calls may be written
static struct { int k, phase; uint32_t req, sid0, done0; uint64_t fn; double t, deadline, foreign; } g_nc = {-1};
enum { NC_IDLE, NC_RUN, NC_SETTLE, NC_HELD };
static void nq_send(struct nq *e) {
    struct ph_nativeack *a = &e->a;
    a->h.type = PH_NATIVEACK; a->h.ver = PH_VER; a->h.len = sizeof *a; a->h.token = e->q.h.token; memcpy(a->h.slug, e->q.h.slug, sizeof a->h.slug);
    a->id = e->q.id; a->game = g_pid > 0 ? g_pid : 0;
    if (!e->own) sendto(g_sock, a, sizeof *a, 0, (const struct sockaddr *)&e->from, sizeof e->from);
}
static void nq_finish(int k, int status, const char *why) {
    struct nq *e = &g_nq[k];
    if (g_nc.k == k) g_nc.k = -1;
    e->st = NQ_DONE; e->tdone = phone_now(); e->a.status = status;
    if (status != PH_NATIVE_OK) L("native call %#lx for %s: %s", (unsigned long)e->q.fn, e->own ? "phoned" : e->q.h.slug, why);
    nq_send(e);
}
static void nq_game_gone(void) {   // a new game process (or none): the old one's calls end; the block is the new game's
    for (int k = 0; k < NQ_N; k++) {
        if (g_nq[k].st == NQ_WAIT || g_nq[k].st == NQ_RUN) nq_finish(k, PH_NATIVE_NOGAME, "the game changed");
        if (g_nq[k].own) g_nq[k].st = NQ_FREE;
    }
    memset(&g_nc, 0, sizeof g_nc); g_nc.k = -1; g_ncon = 0;
}
static int nq_slot(void) {   // a free entry, else the oldest finished app call
    int best = -1;
    for (int k = 0; k < NQ_N; k++) {
        if (g_nq[k].st == NQ_FREE) return k;
        if (g_nq[k].st == NQ_DONE && !g_nq[k].own && (best < 0 || g_nq[k].tdone < g_nq[best].tdone)) best = k;
    }
    return best;
}
static int nq_add(const struct ph_native *q, const struct sockaddr_in *from, int own) {   // the entry, -1: full
    int k = nq_slot(); if (k < 0) return -1;
    struct nq *e = &g_nq[k]; memset(e, 0, sizeof *e);
    e->tin = phone_now(); e->st = NQ_WAIT; e->own = own; e->seq = ++g_nqseq; e->pid = g_pid; e->q = *q; if (from) e->from = *from;
    uint32_t ms = q->timeout_ms ? q->timeout_ms : 20000; if (ms > 120000) ms = 120000;
    e->deadline = phone_now() + ms / 1000.0;
    return k;
}
static void nq_request(const struct ph_native *q, ssize_t n, const struct sockaddr_in *from) {   // an app's PH_NATIVE
    struct nq tmp; memset(&tmp, 0, sizeof tmp); tmp.from = *from;   // (answers for calls not queued)
    memcpy(&tmp.q, q, n < (ssize_t)sizeof *q ? sizeof q->h : sizeof *q);
    if (n < (ssize_t)sizeof *q || q->argc > 16 || !q->fn) { tmp.a.status = PH_NATIVE_BAD; nq_send(&tmp); return; }
    for (int k = 0; k < NQ_N; k++) {   // asked again: the same call
        struct nq *e = &g_nq[k];
        if (e->st == NQ_FREE || e->own || e->q.h.token != q->h.token || e->q.id != q->id || e->from.sin_port != from->sin_port) continue;
        if (e->st != NQ_DONE) { struct ph_nativeack keep = e->a; e->a.status = PH_NATIVE_QUEUED; nq_send(e); e->a = keep; }
        else nq_send(e);
        return;
    }
    int st = g_pid <= 0 || !g_cr3 || !g_ncon || !g_nt || ((q->flags & PH_NATIVE_ANY_TIME) && !(g_hmask >> H_PP & 1)) ? PH_NATIVE_NOGAME : -1;
    int k = st < 0 ? nq_add(q, from, 0) : -1;
    if (st < 0 && k < 0) { st = PH_NATIVE_BUSY; L("native call %#lx for %s: the queue is full", (unsigned long)q->fn, q->h.slug); }
    if (st >= 0) { tmp.a.status = st; nq_send(&tmp); return; }
    g_nq[k].a.status = PH_NATIVE_QUEUED; nq_send(&g_nq[k]);
}
static void nq_poll_native(void) {   // mid-pass: only native calls waiting at the head of the socket (the rest waits for net_poll)
    for (int guard = 0; guard < 8; guard++) {
        struct ph_hdr h; struct sockaddr_in from; socklen_t fl = sizeof from;
        ssize_t n = recvfrom(g_sock, &h, sizeof h, MSG_DONTWAIT | MSG_PEEK, (struct sockaddr *)&from, &fl);
        if (n < (ssize_t)sizeof h || h.ver != PH_VER || h.type != PH_NATIVE) return;
        struct ph_native q; fl = sizeof from; n = recvfrom(g_sock, &q, sizeof q, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
        if (n < (ssize_t)sizeof(struct ph_hdr)) return;
        q.h.slug[sizeof q.h.slug - 1] = 0; nq_request(&q, n, &from);
    }
}
// phoned's own calls: a handle (0: the queue is full); nq_own_poll: NQ_PENDING, PH_NATIVE_OK (ret / args filled) or another
// PH_NATIVE_* (NOGAME: the game changed, the handle is gone). Each finished one is read once.
static uint32_t nq_own(uint64_t fn, const uint64_t args[16], int argc, unsigned flags, unsigned secs) {
    struct ph_native q; memset(&q, 0, sizeof q); strncpy(q.h.slug, "phoned", sizeof q.h.slug - 1);
    q.fn = fn; q.argc = (uint32_t)argc; q.flags = flags; q.timeout_ms = secs * 1000u; memcpy(q.args, args, sizeof q.args);
    int k = nq_add(&q, NULL, 1); if (k < 0) { L("native call %#lx for phoned: the queue is full", (unsigned long)fn); return 0; }
    return g_nq[k].seq;
}
static int nq_own_poll(uint32_t h, uint64_t ret[3], uint64_t args[16]) {
    for (int k = 0; k < NQ_N; k++) {
        struct nq *e = &g_nq[k];
        if (!e->own || e->seq != h || e->st == NQ_FREE) continue;
        if (e->pid != g_pid) { e->st = NQ_FREE; return PH_NATIVE_NOGAME; }
        if (e->st != NQ_DONE) return NQ_PENDING;
        if (ret) memcpy(ret, e->a.ret, sizeof e->a.ret);
        if (args) memcpy(args, e->a.args, sizeof e->a.args);
        e->st = NQ_FREE; return e->a.status;
    }
    return PH_NATIVE_NOGAME;
}
static int nq_own_peek(uint32_t h) {   // NQ_PENDING, or 0: finished (nq_own_poll reads it)
    for (int k = 0; k < NQ_N; k++) if (g_nq[k].own && g_nq[k].seq == h && g_nq[k].st != NQ_FREE) return g_nq[k].st == NQ_DONE || g_nq[k].pid != g_pid ? 0 : NQ_PENDING;
    return 0;
}
static void nc_restore(void) { if (g_nc.req == 4) w32(CTL + FB_NC_SID, g_nc.sid0); }   // (a raw writer's pinned script, as it was)
static void nc_collect(void) {   // the call is done (NCREQ 3, our fn): its results, the block free again
    struct nq *e = g_nc.k >= 0 ? &g_nq[g_nc.k] : NULL;
    if (e) {
        dr(CTL + FB_NC_RET, e->a.ret, sizeof e->a.ret); dr(CTL + FB_NC_ARGS, e->a.args, sizeof e->a.args);
        e->a.script = g_nc.req == 4 ? rdw(CTL + FB_NC_WHO) : 0;
    }
    w32(CTL + FB_NC_REQ, 0); nc_restore();
    if (e) { double now = phone_now();
        if (!e->own) { g_nqst.n++; g_nqst.wait += e->tstart - e->tin; g_nqst.run += now - e->tstart; if (now - e->tin > g_nqst.worst) g_nqst.worst = now - e->tin; }
        nq_finish(g_nc.k, PH_NATIVE_OK, ""); }
    g_nc.phase = NC_IDLE;
}
// Apps' calls wait until the game is in play, for NC_SETTLE_S, by either of two signs. Calls during the game's boot
// took the console down twice: PLAYER_PED_ID through the always-on hook as the hooks went in (the first console test),
// and the home icons' gallery call on the always-on hook during the start's save-slot scan (owntex.c). The always-on
// hook already runs then (phoned's own operator new through it was taken ~14 s into a fresh game, 2026-12-14), so its
// running alone proves nothing.
//  - its phone set up (live(): the phone's models registered). Only once the player has opened the phone.
//  - in the world without the phone (play_tick, g_play_on): all of these at once, every second: the game process has run
//    PLAY_AGE_S (FruityMusic's attach_after: its writes at 60 s have been fine since a write at ~15 s crashed on the
//    loading screen, 2026-12-09), the always-on hook taken at PLAY_RATE calls/s or more (scripts checking positions:
//    63-261/s in play on the console), the player's ped there (PLAYER_PED_PTR) and the radio loaded (all 141 stations).
//    Any of them dropping (a save loading, the game paused with scripts stopped) starts the wait again.
// There is no known "loading screen" or "player control" flag in this build yet (the natives' hashes aren't GTA V's):
// with one, play_tick should use it.
#ifndef NC_SETTLE_S
#define NC_SETTLE_S 10
#endif
static int g_nclive_on; static double g_nclive;   // live() since g_nclive
static int g_play_on; static double g_play;       // in the world (play_tick) since g_play
static int nc_apps_ok(double t) { return (g_nclive_on && t - g_nclive >= NC_SETTLE_S) || (g_play_on && t - g_play >= NC_SETTLE_S); }
static void nc_start(double t) {
    int k = -1;
    if (!live()) g_nclive_on = 0; else if (!g_nclive_on) { g_nclive_on = 1; g_nclive = t; }
    int apps_ok = nc_apps_ok(t);
    for (int i = 0; i < NQ_N; i++) if (g_nq[i].st == NQ_WAIT && (g_nq[i].own || apps_ok) && (k < 0 || g_nq[i].own > g_nq[k].own || (g_nq[i].own == g_nq[k].own && g_nq[i].seq < g_nq[k].seq))) k = i;
    if (k < 0) return;
    struct nq *e = &g_nq[k];
    if ((e->q.flags & PH_NATIVE_ANY_TIME) && !(g_hmask >> H_PP & 1)) { nq_finish(k, PH_NATIVE_NOGAME, "the always-on hook isn't on"); return; }
    uint32_t r = rdw(CTL + FB_NC_REQ);
    if (r != 0 && r != 3) return;   // a payload that writes the block itself is using it: after it (the deadline still runs)
    if (r == 3 && rq(CTL + FB_NC_FN) != g_nc.fn) {   // its result: a moment to read it
        if (!g_nc.foreign) g_nc.foreign = t;
        if (t - g_nc.foreign < 0.1) return;
    }
    g_nc.foreign = 0;
    uint32_t req = e->q.flags & PH_NATIVE_ANY_TIME ? 4 : 1; uint64_t z[3] = {0};
    g_nc.k = k; g_nc.req = req; g_nc.fn = e->q.fn; g_nc.t = t; g_nc.deadline = e->deadline > t + 0.5 ? e->deadline : t + 0.5;
    g_nc.sid0 = rdw(CTL + FB_NC_SID); g_nc.done0 = rdw(CTL + FB_NC_DONE);
    if (dw(CTL + FB_NC_ARGS, e->q.args, sizeof e->q.args) || w32(CTL + FB_NC_ARGC, e->q.argc) || w64(CTL + FB_NC_FN, e->q.fn) || dw(CTL + FB_NC_RET, z, sizeof z) ||
        (req == 4 && w32(CTL + FB_NC_SID, e->q.script)) || w32(CTL + FB_NC_VIA, 0) || w32(CTL + FB_NC_REQ, req)) {
        nq_finish(k, PH_NATIVE_NOGAME, "writing the call failed"); g_nc.phase = NC_IDLE; return; }
    e->st = NQ_RUN; g_nc.phase = NC_RUN; e->tstart = phone_now();
}
static int nq_busy(void) {   // a call queued or running: phoned's loop doesn't wait on the socket meanwhile, and checks it more often
    if (g_nc.phase != NC_IDLE) return 1;
    for (int k = 0; k < NQ_N; k++) if (g_nq[k].st == NQ_WAIT) return 1;
    return 0;
}
static void nq_tick(double t) {
    if (g_nqst.n && t - g_nqst.tl > 10) { L("native calls: %d in %.0f s, ms avg: %.1f to start, %.1f running; slowest %.0f", g_nqst.n, t - g_nqst.tl, g_nqst.wait * 1000 / g_nqst.n, g_nqst.run * 1000 / g_nqst.n, g_nqst.worst * 1000);
        memset(&g_nqst, 0, sizeof g_nqst); g_nqst.tl = t; } else if (!g_nqst.n) g_nqst.tl = t;
    for (int k = 0; k < NQ_N; k++) {
        struct nq *e = &g_nq[k];
        if (e->st == NQ_WAIT && t > e->deadline) nq_finish(k, PH_NATIVE_TIMEOUT, !e->own && !nc_apps_ok(t) ? "not started: the game isn't in play yet (not in the world, nor its phone ready, for 10 s)" : "not started in time (another call held the block)");
        else if (e->st == NQ_DONE && t - e->tdone > (e->own ? 60 : NQ_KEEP)) e->st = NQ_FREE;
    }
    if (g_pid <= 0 || !g_cr3 || !g_ncon) return;
    uint32_t r;
    switch (g_nc.phase) {
    case NC_IDLE: nc_start(t); break;
    case NC_RUN:
        r = rdw(CTL + FB_NC_REQ);
        if (r == 3 && rq(CTL + FB_NC_FN) == g_nc.fn) { nc_collect(); nc_start(t); }   // (the next one at once: an app making many in a row)
        else if (r == 2) { if (t > g_nc.deadline + 1) { if (g_nc.k >= 0) nq_finish(g_nc.k, PH_NATIVE_TIMEOUT, "taken but not done in time: the block stays held"); g_nc.phase = NC_HELD; } }
        else if (r == g_nc.req) { if (t > g_nc.deadline) { w32(CTL + FB_NC_REQ, 0); g_nc.phase = NC_SETTLE; g_nc.t = t; } }
        else { if (g_nc.k >= 0) { L("native call %#lx: the block reads %u, fn %#lx (ours %#lx, req %u)", (unsigned long)g_nc.fn, r, (unsigned long)rq(CTL + FB_NC_FN), (unsigned long)g_nc.fn, g_nc.req); nq_finish(g_nc.k, PH_NATIVE_BUSY, "another payload wrote over the call"); } g_nc.phase = NC_IDLE; }
        break;
    case NC_SETTLE:   // withdrawn: unless a cave took it just before and finished it
        if (t - g_nc.t < NQ_SETTLE) break;
        r = rdw(CTL + FB_NC_REQ);
        if (r == 3 && rdw(CTL + FB_NC_DONE) != g_nc.done0 && rq(CTL + FB_NC_FN) == g_nc.fn) nc_collect();
        else if (r == 2) { if (g_nc.k >= 0) nq_finish(g_nc.k, PH_NATIVE_TIMEOUT, "taken late and still running: the block stays held"); g_nc.phase = NC_HELD; }
        else { if (g_nc.k >= 0) nq_finish(g_nc.k, PH_NATIVE_TIMEOUT, g_nc.req == 1 ? "not taken in time (withdrawn; is the phone out?)" : "not taken in time (withdrawn)"); nc_restore(); g_nc.phase = NC_IDLE; }
        break;
    case NC_HELD:   // a call that ran past its deadline: the block is the cave's until it's done
        r = rdw(CTL + FB_NC_REQ);
        if (r != 2) { if (r == 3 && rq(CTL + FB_NC_FN) == g_nc.fn) w32(CTL + FB_NC_REQ, 0); nc_restore(); g_nc.phase = NC_IDLE; L("native call %#lx: finished late, the block is free again", (unsigned long)g_nc.fn); }
        break;
    }
}
// ---- data space for payloads (fbcode.h fb_data_alloc, PH_DATA): no fixed "free" area of the game's memory is proven
// unused, so the game gives us a block of its own heap: operator new (NEWF, load.asm's) called once per game process on
// a script thread through the always-on hook (NCREQ 4) and a thunk in our code space. Never freed (the game doesn't
// know it), it lasts the game's run; handed out by tag like code (16-aligned), in the same ledger ("D" / "d" lines).
static void dp_load(void) {
    if (g_dppid == g_pid) return;
    g_dppid = g_pid; g_dpn = 0; g_dpbase = 0;
    char *b = fb_slurp(CODEF, 16384, NULL); int pid = -1;
    if (b && sscanf(b, "pid %d", &pid) == 1 && pid == (int)g_pid)
        for (char *l = strchr(b, '\n'); l; l = strchr(l, '\n')) {
            l++; unsigned long at; unsigned len; char tag[32];
            if (sscanf(l, "D %lx %u", &at, &len) == 2 && len == DP_SIZE) g_dpbase = at;
            else if (g_dpn < CP_N && sscanf(l, "d %lx %u %31s", &at, &len, tag) == 3) { g_dp[g_dpn].at = at; g_dp[g_dpn].len = len; snprintf(g_dp[g_dpn].tag, sizeof g_dp[g_dpn].tag, "%s", tag); g_dpn++; }
        }
    free(b);
    for (int i = 0; i < g_dpn; i++) if (!g_dpbase || g_dp[i].at < g_dpbase || g_dp[i].at + g_dp[i].len > g_dpbase + DP_SIZE) { g_dpn = 0; break; }
}
#define PH_CODE_PENDING 0x100   // dp_alloc: the game's heap is being asked (cp_request answers when it has said)
static uint32_t g_dpcall; static double g_dpfail;
static int dp_heap(uint64_t *base) {   // operator new(DP_SIZE) on a script thread (nq_own): 0 *base set, 1 asked, -1 not now
    if (g_dpcall) {
        uint64_t ret[3]; int rc = nq_own_poll(g_dpcall, ret, NULL);
        if (rc == NQ_PENDING) return 1;
        g_dpcall = 0;
        if (rc == PH_NATIVE_OK && ret[0]) { L("data space: the game's heap gave %#lx (%u bytes)", (unsigned long)ret[0], DP_SIZE); *base = ret[0]; return 0; }
        L("data space: the game's heap didn't answer (%d)", rc); if (rc != PH_NATIVE_NOGAME) g_dpfail = phone_now(); return -1;
    }
    if (phone_now() - g_dpfail < 2) return -1;   // (a payload asking again right away hears NOPOOL)
    static const uint8_t th[] = {0x53, 0x48,0x8b,0x5f,0x08, 0x48,0x8b,0x07, 0x48,0x8b,0x38, 0xb8,0x00,0xb7,0x46,0x00, 0xff,0xd0, 0x48,0x89,0x03, 0x5b, 0xc3};
    // push rbx; mov rbx,[rdi+8] (NCRET); mov rax,[rdi]; mov rdi,[rax] (arg 0: the size); mov eax,NEWF; call rax; mov [rbx],rax; pop rbx; ret
    uint64_t at = 0; uint8_t cur[sizeof th];
    if (cp_alloc("fb.newthunk", sizeof th, 0, &at)) { L("data space: no code space for the thunk"); return -1; }
    if (dr(at, cur, sizeof cur)) return -1;
    if (memcmp(cur, th, sizeof th)) { if (cur[0] != 0x0f || cur[1] != 0x0b || prw(at, (void *)th, sizeof th, 1)) { L("data space: the thunk's block isn't ours"); return -1; } }
    if (!(g_hmask >> H_PP & 1)) { L("data space: the always-on hook isn't on (no native calls with the phone closed)"); g_dpfail = phone_now(); return -1; }
    uint64_t a[16] = {DP_SIZE};
    if (!(g_dpcall = nq_own(at, a, 1, PH_NATIVE_ANY_TIME, 3))) return -1;
    return 1;
}
static int dp_alloc(const char *tag, uint32_t len, uint64_t *out) {
    if (g_pid <= 0 || !g_cr3) return PH_CODE_NOGAME;
    if (!len || len > DP_SIZE || !tag[0] || strchr(tag, ' ') || strchr(tag, '\n')) return PH_CODE_BAD;
    if (!cp_session()) return PH_CODE_NOPOOL;
    dp_load();
    for (int i = 0; i < g_dpn; i++) if (!strcmp(g_dp[i].tag, tag) && len <= g_dp[i].len) { *out = g_dp[i].at; return PH_CODE_OK; }
    if (g_dpn >= CP_N) return PH_CODE_FULL;
    if (!g_dpbase) { int r = dp_heap(&g_dpbase); if (r) return r > 0 ? PH_CODE_PENDING : PH_CODE_NOPOOL; }
    uint64_t a = g_dpbase; for (int i = 0; i < g_dpn; i++) if (g_dp[i].at + g_dp[i].len > a) a = g_dp[i].at + g_dp[i].len;
    a = (a + 15) & ~15ull; if (a + len > g_dpbase + DP_SIZE) return PH_CODE_FULL;
    static uint8_t z[DP_SIZE]; if (dw(a, z, len)) return PH_CODE_NOPOOL;   // (zeroed: operator new's memory isn't)
    snprintf(g_dp[g_dpn].tag, sizeof g_dp[g_dpn].tag, "%s", tag); g_dp[g_dpn].at = a; g_dp[g_dpn].len = len; g_dpn++;
    cp_save(); L("data space: %u bytes at %#lx for %s", len, (unsigned long)a, tag); *out = a; return PH_CODE_OK;
}
// ---- GPU memory of our own (moving pictures, live_start) ----
// Once per game process, on a script thread (NCREQ 4) through two thunks in our code space: 512 KB of the game's direct
// memory, the type its textures use (12, CPU + GPU read/write: 0xf3), mapped anywhere (8 buffers of 64 KB, never freed:
// the game's run), and one entry of the game's texture record pool (0xE7BEC30), taken under the pool's own lock as the
// game does (0x1082613). Kept in phoned/gpumem for the game process, so a newer phoned takes them over.
#define GM_SIZE 0x80000
static struct { int pid; uint64_t va, entry[LIVE_MAX]; } g_gm;   // entry k: ring k's record
static const uint8_t GM_ALLOC[] = {   // a[0] len, a[1] align, a[2] type, a[3] prot, a[4] near -> a[5] phys, a[6] va, a[7] alloc rc, a[8] map rc
    0x53,0x41,0x54,0x41,0x55,0x48,0x89,0xfb,0x4c,0x8b,0x27,0xb8,0x00,0x6a,0x36,0x09,0xff,0xd0,0x31,0xff,0x48,0x89,0xc6,0x49,0x8b,0x14,0x24,
    0x49,0x8b,0x4c,0x24,0x08,0x45,0x8b,0x44,0x24,0x10,0x4d,0x8d,0x4c,0x24,0x28,0xb8,0xf0,0x69,0x36,0x09,0xff,0xd0,0x49,0x89,0x44,0x24,0x38,
    0x85,0xc0,0x75,0x44,0x49,0x8b,0x44,0x24,0x20,0x49,0x89,0x44,0x24,0x30,0x49,0x8d,0x7c,0x24,0x30,0x49,0x8b,0x34,0x24,0x41,0x8b,0x54,0x24,
    0x18,0x31,0xc9,0x4d,0x8b,0x44,0x24,0x28,0x4d,0x8b,0x4c,0x24,0x08,0xb8,0x10,0x6a,0x36,0x09,0xff,0xd0,0x49,0x89,0x44,0x24,0x40,0x85,0xc0,
    0x74,0x10,0x49,0x8b,0x7c,0x24,0x28,0x49,0x8b,0x34,0x24,0xb8,0xb0,0x69,0x36,0x09,0xff,0xd0,0x48,0x8b,0x43,0x08,0x49,0x8b,0x4c,0x24,0x30,
    0x48,0x89,0x08,0x41,0x5d,0x41,0x5c,0x5b,0xc3};
static const uint8_t GM_ENTRY[] = {   // -> one zeroed pool entry (0: the pool is full)
    0x53,0x41,0x54,0x41,0x55,0x48,0x89,0xfb,0x45,0x31,0xe4,0xbf,0x60,0xec,0x7b,0x0e,0xb8,0x50,0x10,0x40,0x00,0xff,0xd0,0x8b,0x04,0x25,0x50,
    0xec,0x7b,0x0e,0x8b,0x0c,0x25,0x44,0xec,0x7b,0x0e,0x39,0xc8,0x73,0x62,0x4c,0x8b,0x04,0x25,0x30,0xec,0x7b,0x0e,0x44,0x8b,0x0c,0x25,0x40,
    0xec,0x7b,0x0e,0x4d,0x89,0xca,0x4c,0x0f,0xaf,0xd1,0x4d,0x01,0xc2,0x41,0x8b,0x14,0x82,0x89,0x14,0x25,0x50,0xec,0x7b,0x0e,0x8b,0x14,0x25,
    0x48,0xec,0x7b,0x0e,0xff,0xc2,0x89,0x14,0x25,0x48,0xec,0x7b,0x0e,0x3b,0x14,0x25,0x4c,0xec,0x7b,0x0e,0x76,0x07,0x89,0x14,0x25,0x4c,0xec,
    0x7b,0x0e,0x49,0x0f,0xaf,0xc1,0x4d,0x8d,0x24,0x00,0x31,0xd2,0x49,0x89,0x14,0x24,0x49,0x89,0x54,0x24,0x08,0x49,0x89,0x54,0x24,0x10,0x49,
    0x89,0x54,0x24,0x18,0xbf,0x60,0xec,0x7b,0x0e,0xb8,0x00,0x10,0x40,0x00,0xff,0xd0,0x48,0x8b,0x43,0x08,0x4c,0x89,0x20,0x41,0x5d,0x41,0x5c,
    0x5b,0xc3};
static uint64_t gm_thunk(const char *tag, const uint8_t *th, uint32_t n) {   // the thunk in our code space (written once)
    uint64_t at = 0; uint8_t cur[256];
    if (n > sizeof cur || cp_alloc(tag, n, 0, &at)) { L("gpu memory: no code space for %s", tag); return 0; }
    if (dr(at, cur, n)) return 0;
    if (memcmp(cur, th, n)) { if (cur[0] != 0x0f || cur[1] != 0x0b || prw(at, (void *)th, n, 1)) { L("gpu memory: %s's block isn't ours", tag); return 0; } }
    return at;
}
// Both calls go through the native-call queue (nq_own) and are polled on later passes (gm_prepare: 1 = in progress):
// the main loop (g_warm.fn) and live_start ask again until they're done. Meanwhile frames use the checked plain overwrite.
static struct { uint64_t fn; uint32_t call; double retry; int slot; } g_warm;
static int gm_busy(void) { return g_warm.fn != 0; }
static int nc4(uint64_t fn, uint64_t *args, uint64_t *ret, const char *what) {   // 0 done (args, *ret), 1 in progress, -1 failed
    if (g_warm.fn) {
        if (g_warm.fn != fn) return -1;
        uint64_t r[3]; int rc = nq_own_poll(g_warm.call, r, args);
        if (rc == NQ_PENDING) return 1;
        g_warm.fn = 0; g_warm.call = 0;
        if (rc != PH_NATIVE_OK) { L("gpu memory: %s: no answer (%d)", what, rc); return -1; }
        *ret = r[0]; return 0;
    }
    if (!g_nt || !(g_hmask >> H_PP & 1)) return -1;
    if (!(g_warm.call = nq_own(fn, args, 1, PH_NATIVE_ANY_TIME, 3))) return -1;
    g_warm.fn = fn; return 1;
}
static void gm_save(void) {   // "pid va entry0 entry1 ..."
    char b[160]; int n = snprintf(b, sizeof b, "%d %lx", g_gm.pid, (unsigned long)g_gm.va);
    for (int k = 0; k < LIVE_MAX; k++) n += snprintf(b + n, sizeof b - n, " %lx", (unsigned long)g_gm.entry[k]);
    b[n++] = '\n'; fb_put(GMF, b, (size_t)n);
}
static void gm_entry_lost(int k) { if (g_gm.entry[k]) { L("gpu memory: record %lx given up (the game rebuilt the texture)", (unsigned long)g_gm.entry[k]); g_gm.entry[k] = 0; gm_save(); } }
static int gm_prepare(int k) {   // our 512 KB and record k, for this game process: 0 ready, 1 in progress
    if (g_pid <= 0 || !g_cr3 || !cp_session()) return -1;
    if (g_gm.pid != (int)g_pid) {
        memset(&g_gm, 0, sizeof g_gm); g_gm.pid = (int)g_pid;
        char *b = fb_slurp(GMF, 256, NULL); int pid = -1; unsigned long x = 0, y[LIVE_MAX] = {0};
        if (b && sscanf(b, "%d %lx %lx %lx %lx %lx", &pid, &x, &y[0], &y[1], &y[2], &y[3]) >= 2 && pid == (int)g_pid) {
            g_gm.va = x; for (int j = 0; j < LIVE_MAX; j++) g_gm.entry[j] = y[j];
            L("gpu memory: %lx and records %lx %lx %lx %lx from before", x, y[0], y[1], y[2], y[3]); }
        free(b);
    }
    uint64_t a[16], ret = 0; int rc;
    if (!g_gm.va) {
        uint64_t fn = g_warm.fn ? g_warm.fn : gm_thunk("fb.gpumem", GM_ALLOC, sizeof GM_ALLOC); if (!fn) return -1;
        memset(a, 0, sizeof a); a[0] = GM_SIZE; a[1] = 0x10000; a[2] = 12; a[3] = 0xf3;
        if ((rc = nc4(fn, a, &ret, "allocating"))) return rc;
        L("gpu memory: %u KB: alloc rc %#x, map rc %#x, at %lx", GM_SIZE >> 10, (unsigned)a[7], (unsigned)a[8], (unsigned long)a[6]);
        if ((int)a[7] || (int)a[8] || !a[6] || (a[6] & 0xFFFF)) return -1;
        g_gm.va = a[6]; gm_save();
    }
    if (!g_gm.entry[k]) {
        uint64_t fn = g_warm.fn ? g_warm.fn : gm_thunk("fb.gpurec", GM_ENTRY, sizeof GM_ENTRY); if (!fn) return -1;
        memset(a, 0, sizeof a);
        if ((rc = nc4(fn, a, &ret, "taking a record"))) return rc;
        if (!txp(ret)) { L("gpu memory: no record (%lx)", (unsigned long)ret); return -1; }
        g_gm.entry[k] = ret; gm_save(); L("gpu memory: record %d at %lx", k, (unsigned long)ret);
    }
    return 0;
}
static int gm_get(int k, uint64_t *va, uint64_t *entry) {
    if (g_warm.fn && g_warm.slot != k) return -1;   // (another ring's call on its way)
    g_warm.slot = k;
    if (gm_prepare(k)) return -1;   // (in progress: the main loop moves it on, live_tick asks again)
    *va = g_gm.va; *entry = g_gm.entry[k]; return 0;
}
static struct ring *commit_ring(struct pic *p, double t) {
    if (g_warm.fn || t < g_warm.retry) return NULL;
    int k = 0; while (k < LIVE_MAX && g_lv[k].p) k++;
    if (k == LIVE_MAX) return NULL;
    g_warm.slot = k;
    int rc = gm_prepare(k);
    if (rc > 0) return NULL;
    struct ring *r = rc ? NULL : live_start(p);   // now cached: live_start won't wait for an allocation
    if (!r) g_warm.retry = t + 5;
    return r;
}
// CODEW (fbcode.h fb_code_write): an app's bytes into its block, written by phoned - the only one that knows the game
// process of the moment (its page tables: g_cr3, found again for each game). Apps never write game code themselves.
static int cp_write(const char *tag, uint32_t off, const uint8_t *nw, const uint8_t *old, uint32_t n, uint64_t *blk) {
    if (g_pid <= 0 || !g_cr3) return PH_CODE_NOGAME;
    if (!n || n > PH_CODEW_MAX || !tag[0]) return PH_CODE_BAD;
    if (!cp_session()) return PH_CODE_NOPOOL;
    int b = -1; for (int i = 0; i < g_cpn; i++) if (!strcmp(g_cp[i].tag, tag)) b = i;
    if (b < 0 || off > g_cp[b].len || n > g_cp[b].len - off) return PH_CODE_NOBLOCK;
    uint64_t a = g_cp[b].at + off; uint32_t x0 = (uint32_t)(a - CP_LO); *blk = g_cp[b].at;
    static uint8_t cur[PH_CODEW_MAX];
    if (prw(a, cur, n, 0)) return PH_CODE_WRITE;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t c = cur[i], ud = (off + i) & 1 ? 0x0b : 0x0f;   // (blocks are 64-aligned: ud2 at even offsets)
        if (c == nw[i] || c == ud || (g_cpknown[x0 + i] && c == g_cpimg[x0 + i]) || (old && c == old[i])) continue;
        L("code space: %s +%#x (%u bytes): refused, byte %u is %02x (not filler, ours or the old one)", tag, off, n, i, c); return PH_CODE_BUSY;
    }
    if (!memcmp(cur, nw, n)) { memcpy(g_cpimg + x0, nw, n); memset(g_cpknown + x0, 1, n); return PH_CODE_OK; }   // (already there)
    if (prw(a, (void *)nw, n, 1) || prw(a, cur, n, 0) || memcmp(cur, nw, n)) { L("code space: %s +%#x (%u bytes): the write didn't take", tag, off, n); return PH_CODE_WRITE; }
    memcpy(g_cpimg + x0, nw, n); memset(g_cpknown + x0, 1, n);
    L("code space: wrote %u bytes at %#lx (%s +%#x)", n, (unsigned long)a, tag, off); return PH_CODE_OK;
}
// RODATAW (fbcode.h fb_rodata_write): a few bytes of the game's read-only data (a vtable entry, a table) changed for
// an app - by phoned, through its page tables of this game, so apps keep no page-table code. Only in the eboot's
// read-only data (01.002.001's program headers, +0x400000: .rodata 0x936c000..0xa2c8ec0, read-only after load
// 0xa2cc000..0xa7f0000), never code; compare and write; one owner per range (<PDIR>/rodata: a phoned taking over keeps
// it); writing the original back ends the patch.
#define RO1_LO 0x936c000ull
#define RO1_HI 0xa2c8ec0ull
#define RO2_LO 0xa2cc000ull
#define RO2_HI 0xa7f0000ull
#define RO_N 64
static struct { char tag[32]; uint64_t at; uint32_t n; uint8_t orig[PH_RODATA_MAX]; } g_ro[RO_N];
static int g_ron; static pid_t g_ropid = -1;
static void ro_save(void) {
    FILE *f = fopen(ROF ".new", "w"); if (!f) return;
    fprintf(f, "pid %d\n", (int)g_ropid);
    for (int i = 0; i < g_ron; i++) { fprintf(f, "%lx %u %s ", (unsigned long)g_ro[i].at, g_ro[i].n, g_ro[i].tag); for (uint32_t k = 0; k < g_ro[i].n; k++) fprintf(f, "%02x", g_ro[i].orig[k]); fputc('\n', f); }
    fclose(f); rename(ROF ".new", ROF);
}
static void ro_load(void) {
    if (g_ropid == g_pid) return;
    g_ropid = g_pid; g_ron = 0;
    char *b = fb_slurp(ROF, 32768, NULL); int pid = -1;
    if (b && sscanf(b, "pid %d", &pid) == 1 && pid == (int)g_pid)
        for (char *l = strchr(b, '\n'); l && g_ron < RO_N; l = strchr(l, '\n')) {
            l++; unsigned long at; unsigned n; char tag[32], hex[2 * PH_RODATA_MAX + 1];
            if (sscanf(l, "%lx %u %31s %128s", &at, &n, tag, hex) != 4 || !n || n > PH_RODATA_MAX || strlen(hex) != 2 * n) continue;
            g_ro[g_ron].at = at; g_ro[g_ron].n = n; snprintf(g_ro[g_ron].tag, sizeof g_ro[g_ron].tag, "%s", tag);
            for (unsigned k = 0; k < n; k++) { unsigned v; sscanf(hex + 2 * k, "%2x", &v); g_ro[g_ron].orig[k] = (uint8_t)v; }
            g_ron++;
        }
    free(b);
}
static int ro_write(const char *tag, uint64_t a, const uint8_t *nw, const uint8_t *old, uint32_t n) {
    if (g_pid <= 0 || !g_cr3) return PH_CODE_NOGAME;
    if (!n || n > PH_RODATA_MAX || !tag[0] || strchr(tag, ' ') || strchr(tag, '\n')) return PH_CODE_BAD;
    if (!((a >= RO1_LO && a + n <= RO1_HI) || (a >= RO2_LO && a + n <= RO2_HI))) return PH_CODE_RANGE;
    if (!cp_session()) return PH_CODE_NOPOOL;   // (the game's module isn't the known build: these ranges may not be either)
    ro_load();
    int mine = -1;
    for (int i = 0; i < g_ron; i++) if (a < g_ro[i].at + g_ro[i].n && g_ro[i].at < a + n) {
        if (strcmp(g_ro[i].tag, tag)) { L("rodata: %s at %#lx: refused, %s patched it", tag, (unsigned long)a, g_ro[i].tag); return PH_CODE_BUSY; }
        if (g_ro[i].at != a || g_ro[i].n != n) { L("rodata: %s at %#lx: refused, overlaps its own patch at %#lx", tag, (unsigned long)a, (unsigned long)g_ro[i].at); return PH_CODE_BAD; }
        mine = i;
    }
    uint8_t cur[PH_RODATA_MAX];
    if (prw(a, cur, n, 0)) return PH_CODE_WRITE;
    if (memcmp(cur, nw, n)) {
        if (memcmp(cur, old, n)) { L("rodata: %s at %#lx (%u bytes): refused, the bytes there aren't the old ones", tag, (unsigned long)a, n); return PH_CODE_BUSY; }
        if (prw(a, (void *)nw, n, 1) || prw(a, cur, n, 0) || memcmp(cur, nw, n)) { L("rodata: %s at %#lx (%u bytes): the write didn't take", tag, (unsigned long)a, n); return PH_CODE_WRITE; }
        L("rodata: %s wrote %u bytes at %#lx", tag, n, (unsigned long)a);
    }
    if (mine < 0 && memcmp(old, nw, n) && g_ron < RO_N) {   // a new patch: its original bytes (the old ones)
        snprintf(g_ro[g_ron].tag, sizeof g_ro[g_ron].tag, "%s", tag); g_ro[g_ron].at = a; g_ro[g_ron].n = n; memcpy(g_ro[g_ron].orig, old, n); g_ron++; ro_save();
    } else if (mine >= 0 && !memcmp(nw, g_ro[mine].orig, n)) {   // put back: the patch ends
        g_ro[mine] = g_ro[--g_ron]; ro_save(); L("rodata: %s at %#lx: back to the game's bytes", tag, (unsigned long)a);
    }
    return PH_CODE_OK;
}
// HOOKW (fbcode.h fb_hook_write): a payload's jump at its hook site in the game's own code, written by phoned (its
// page tables of this game: a payload's kept page-table root writes nowhere after a game restart), so two mods never
// race on a site. Only the eboot's code (0x400000 .. the end of its code at 0x93692dc; not the padding after it, where
// other mods keep theirs), never phoned's own sites (with the 64 bytes after each that game_build_ok checks) or a
// code-space block (fb_code_write). Compare and write; the bytes go in as one aligned 8-byte store (as phoned's own
// site jumps: whole words), so a thread running the site sees the old bytes or the new ones, never half a jump - bytes
// that would cross a word are refused. One tag owns a range for the game's run (<PDIR>/hooks, kept next to the code
// ledger: a phoned taking over keeps it); writing the original bytes back ends it.
#define TX_LO 0x400000ull
#define TX_HI 0x93692dcull
#define HK_N 64
static struct { char tag[32]; uint64_t at; uint32_t n; uint8_t orig[PH_HOOKW_MAX]; } g_hk[HK_N];
static int g_hkn; static pid_t g_hkpid = -1;
static void hk_save(void) {
    FILE *f = fopen(HKF ".new", "w"); if (!f) return;
    fprintf(f, "pid %d\n", (int)g_hkpid);
    for (int i = 0; i < g_hkn; i++) { fprintf(f, "%lx %u %s ", (unsigned long)g_hk[i].at, g_hk[i].n, g_hk[i].tag); for (uint32_t k = 0; k < g_hk[i].n; k++) fprintf(f, "%02x", g_hk[i].orig[k]); fputc('\n', f); }
    fclose(f); rename(HKF ".new", HKF);
}
static void hk_load(void) {
    if (g_hkpid == g_pid) return;
    g_hkn = 0; if (!cp_session()) return;   // (sym_check asks early: whose the file is isn't settled yet)
    g_hkpid = g_pid;
    char *b = fb_slurp(HKF, 16384, NULL); int pid = -1;
    if (b && sscanf(b, "pid %d", &pid) == 1 && pid == (int)g_pid)
        for (char *l = strchr(b, '\n'); l && g_hkn < HK_N; l = strchr(l, '\n')) {
            l++; unsigned long at; unsigned n; char tag[32], hex[2 * PH_HOOKW_MAX + 1];
            if (sscanf(l, "%lx %u %31s %32s", &at, &n, tag, hex) != 4 || !n || n > PH_HOOKW_MAX || strlen(hex) != 2 * n) continue;
            g_hk[g_hkn].at = at; g_hk[g_hkn].n = n; snprintf(g_hk[g_hkn].tag, sizeof g_hk[g_hkn].tag, "%s", tag);
            for (unsigned k = 0; k < n; k++) { unsigned v; sscanf(hex + 2 * k, "%2x", &v); g_hk[g_hkn].orig[k] = (uint8_t)v; }
            g_hkn++;
        }
    free(b);
}
static int hk_ours(uint64_t a, uint32_t n) {   // 1: overlaps one of phoned's own hook sites (or the code after it it checks)
    static const uint64_t s[] = {SITE, ESITE, WSITE, NSITE, PSITE, PSITE_025};
    for (size_t i = 0; i < sizeof s / sizeof *s; i++) if (a < s[i] + 8 + 64 && s[i] < a + n) return 1;
    return 0;
}
static int hk_write(const char *tag, uint64_t a, const uint8_t *nw, const uint8_t *old, uint32_t n) {
    if (g_pid <= 0 || !g_cr3) return PH_CODE_NOGAME;
    if (!n || n > PH_HOOKW_MAX || !tag[0] || strchr(tag, ' ') || strchr(tag, '\n')) return PH_CODE_BAD;
    if (hk_ours(a, n)) { L("hook site: %s at %#lx: refused, one of phoned's own hook sites", tag, (unsigned long)a); return PH_CODE_BUSY; }
    if (a < TX_LO || a > TX_HI || n > TX_HI - a) return PH_CODE_RANGE;   // (phoned's springboards and the code space: not in it)
    uint64_t w = a & ~7ull; uint32_t o = (uint32_t)(a - w);
    if (o + n > 8) { L("hook site: %s at %#lx (%u bytes): refused, not in one aligned 8-byte word (it can't be written in one store)", tag, (unsigned long)a, n); return PH_CODE_BAD; }
    if (!cp_session()) return PH_CODE_NOPOOL;   // (the game's module isn't the known build: the game may not be either)
    hk_load();
    int mine = -1;
    for (int i = 0; i < g_hkn; i++) if (a < g_hk[i].at + g_hk[i].n && g_hk[i].at < a + n) {
        if (strcmp(g_hk[i].tag, tag)) { L("hook site: %s at %#lx: refused, %s owns it", tag, (unsigned long)a, g_hk[i].tag); return PH_CODE_BUSY; }
        if (g_hk[i].at != a || g_hk[i].n != n) { L("hook site: %s at %#lx: refused, overlaps its own at %#lx", tag, (unsigned long)a, (unsigned long)g_hk[i].at); return PH_CODE_BAD; }
        mine = i;
    }
    if (mine < 0 && memcmp(old, nw, n) && g_hkn >= HK_N) { L("hook site: %s at %#lx: refused, the ledger is full", tag, (unsigned long)a); return PH_CODE_FULL; }
    uint8_t cur[8], img[8];
    if (prw(w, cur, 8, 0)) return PH_CODE_WRITE;
    if (memcmp(cur + o, nw, n)) {
        if (memcmp(cur + o, old, n)) { L("hook site: %s at %#lx (%u bytes): refused, the bytes there aren't the old ones", tag, (unsigned long)a, n); return PH_CODE_BUSY; }
        memcpy(img, cur, 8); memcpy(img + o, nw, n);   // the whole word: the bytes around ours as they are
        if (prw(w, img, 8, 1) || prw(w, cur, 8, 0) || memcmp(cur, img, 8)) { L("hook site: %s at %#lx (%u bytes): the write didn't take", tag, (unsigned long)a, n); return PH_CODE_WRITE; }
        char hx[2 * PH_HOOKW_MAX + 1], ho[2 * PH_HOOKW_MAX + 1];
        for (uint32_t k = 0; k < n; k++) { snprintf(hx + 2 * k, 3, "%02x", nw[k]); snprintf(ho + 2 * k, 3, "%02x", old[k]); }
        L("hook site: %s wrote %u bytes at %#lx (%s, was %s)", tag, n, (unsigned long)a, hx, ho);
    }
    if (mine < 0 && memcmp(old, nw, n)) {   // a new hook: its original bytes (the old ones)
        snprintf(g_hk[g_hkn].tag, sizeof g_hk[g_hkn].tag, "%s", tag); g_hk[g_hkn].at = a; g_hk[g_hkn].n = n; memcpy(g_hk[g_hkn].orig, old, n); g_hkn++; hk_save();
    } else if (mine >= 0 && !memcmp(nw, g_hk[mine].orig, n)) {   // put back: released
        g_hk[mine] = g_hk[--g_hkn]; hk_save(); L("hook site: %s at %#lx: back to the bytes it had, released", tag, (unsigned long)a);
    }
    return PH_CODE_OK;
}
static struct { struct ph_code q; struct sockaddr_in to; } g_dpwait[8]; static int g_dpwn;   // PH_DATA waiting for dp_heap
static void cp_request(const struct ph_code *q, ssize_t qn, const struct sockaddr_in *to) {
    char tag[32]; memcpy(tag, q->tag, sizeof tag); tag[sizeof tag - 1] = 0;
    struct ph_codeack m; memset(&m, 0, sizeof m); uint64_t at = 0;
    if (q->h.type == PH_HOOKW) {
        const struct ph_hookw *w = (const struct ph_hookw *)q;
        m.status = qn < (ssize_t)sizeof *w ? PH_CODE_BAD : hk_write(tag, w->addr, w->data, w->old, w->n);
        at = qn < (ssize_t)sizeof *w ? 0 : w->addr; m.len = qn < (ssize_t)sizeof *w ? 0 : w->n;
        if (m.status && m.status != PH_CODE_BUSY) L("hook site: %s (%u bytes at %#lx): refused (%d)", tag, m.len, (unsigned long)at, m.status);
    } else if (q->h.type == PH_RODATAW) {
        const struct ph_rodataw *w = (const struct ph_rodataw *)q;
        m.status = qn < (ssize_t)sizeof *w ? PH_CODE_BAD : ro_write(tag, w->addr, w->data, w->old, w->n);
        at = qn < (ssize_t)sizeof *w ? 0 : w->addr; m.len = qn < (ssize_t)sizeof *w ? 0 : w->n;
        if (m.status && m.status != PH_CODE_BUSY) L("rodata: %s (%u bytes at %#lx): refused (%d)", tag, m.len, (unsigned long)at, m.status);
    } else if (q->h.type == PH_CODEW) {
        const struct ph_codew *w = (const struct ph_codew *)q; int o = w->flags & PH_CODEW_OLD;
        uint32_t n = w->n; size_t need = offsetof(struct ph_codew, data) + (size_t)n * (o ? 2 : 1);
        m.status = qn < (ssize_t)offsetof(struct ph_codew, data) || n > (o ? PH_CODEW_MAX / 2 : PH_CODEW_MAX) || (size_t)qn < need ? PH_CODE_BAD
                 : cp_write(tag, w->off, w->data, o ? w->data + n : NULL, n, &at);
        m.len = n; if (m.status && m.status != PH_CODE_BUSY) L("code space: write to %s (%u bytes): refused (%d)", tag, n, m.status);
    } else {
        m.status = q->h.type == PH_DATA ? dp_alloc(tag, q->len, &at) : cp_alloc(tag, q->len, q->near, &at); m.len = q->len;
        if (m.status == PH_CODE_PENDING) {   // answered once the game's heap has (dp_tick); asked again meanwhile: the same
            int k = 0; while (k < g_dpwn && (g_dpwait[k].q.h.token != q->h.token || g_dpwait[k].to.sin_port != to->sin_port)) k++;
            if (k == g_dpwn && k < (int)(sizeof g_dpwait / sizeof *g_dpwait)) { g_dpwait[k].q = *q; g_dpwait[k].to = *to; g_dpwn++; }
            return; }
        if (m.status) L("%s space: %s (%u bytes): refused (%d)", q->h.type == PH_DATA ? "data" : "code", tag, q->len, m.status);
    }
    m.addr = at; m.game = g_pid > 0 ? g_pid : 0;
    m.h.type = PH_CODEACK; m.h.ver = PH_VER; m.h.len = sizeof m; m.h.token = q->h.token; memcpy(m.h.slug, q->h.slug, sizeof m.h.slug); memcpy(m.tag, tag, sizeof tag);
    sendto(g_sock, &m, sizeof m, 0, (const struct sockaddr *)to, sizeof *to);
}
static void dp_tick(void) {   // PH_DATA requests waiting for the game's heap: answered once it has (or hasn't)
    if (g_dpcall) {
        if (nq_own_peek(g_dpcall) == NQ_PENDING) return;
        uint64_t b = 0; if (!dp_heap(&b) && g_dppid == g_pid && !g_dpbase) { g_dpbase = b; cp_save(); }   // (kept with nobody waiting)
    }
    if (!g_dpwn) return;
    int n = g_dpwn; g_dpwn = 0;
    for (int k = 0; k < n; k++) { struct ph_code q = g_dpwait[k].q; struct sockaddr_in to = g_dpwait[k].to; cp_request(&q, sizeof q, &to); }
}
// A tick can arrive before its last chunk. Replace a waiting tick with a newer snapshot, but never extend
// the deadline. Once submitted, keep its pixels separate from both the displayed and the incoming generation.
#define COMMIT_WAIT 0.050
static unsigned g_commits, g_together, g_late, g_forced;
static void commit_receive(struct app *a, const struct ph_commit *c, double t) {
    if (!a->shown || (a->commit.h.type && (int32_t)(c->seq - a->commit.seq) <= 0)) return;
    int count = 0;
    for (int i = 0; i < PH_MAXPICS; i++) if (c->gen[i] &&
        ((!i && a->live_picture) || i >= a->npics || a->pic[i].icon || a->pic[i].size > PH_SYNC_SIZE || ++count > PH_SYNC_MAX)) return;
    a->commit = *c; if (!a->waiting) a->waiting = t;
    lag_rx();
}
static void commit_submit(struct app *a, double t) {
    if (!a->waiting || a->flip || !a->shown) return;
    uint32_t ready = 0; int missing = 0;
    for (int i = 0; i < a->npics; i++) {
        struct pic *p = &a->pic[i]; uint8_t gen = a->commit.gen[i];
        if (!gen || gen == p->accepted) continue;
        if (gen == p->staged) ready |= 1u << i;
        else missing = 1;
    }
    if (missing && t - a->waiting < COMMIT_WAIT) return;
    a->since = a->waiting; a->waiting = 0;
    a->flip = ready; a->primed = 0; a->published = 0; a->forced = missing;
    for (int i = 0; i < a->npics; i++) {
        struct pic *p = &a->pic[i];
        if (a->commit.gen[i]) p->accepted = a->commit.gen[i];
        if (!(ready >> i & 1)) continue;
        uint8_t *old = p->queued; p->queued = p->stage; p->stage = old; p->staged = 0;
        p->live = 1; p->lnew = 0;   // keep a newly started ring alive but invisible to the ordinary live tick
        // Fill the hidden buffer before publishing VS2. Only the record flip is on the path from VDONE to draw.
        struct ring *r = live_ring(p);
        if (!r && p->done && p->mem) r = commit_ring(p, t);
        if (r && live_ours(r) && !dw_pixels(r->buf[(r->cur + 1) % LIVE_NB], p->queued, p->size)) {
            r->tlast = t; a->primed |= 1u << i;
        }
    }
    memcpy(a->iv, a->commit.iv, sizeof a->iv);
    for (int i = 0; i < PH_INTS; i++) if (!(a->single && ISLOT(i) == 9)) set_int(ISLOT(i), a->iv[i]);
    if (g_card == g_active) card_update();
    if (missing && !ready) { g_forced++; g_late++; g_commits++; }
}
// VS2 means written, VDONE means the script thread has applied the values and sent their notices (nt.asm vsvc).
// Check on each pass, never sleep here. A failed write or a missing model gets the same deadline as a lost chunk.
// the flip's offset from VDONE (DEV, tunable live: PDIR/flipms, read every second): > 0 waits that many ms more after
// VDONE (the UI redraws from the values a frame after they're applied); < 0 flips as soon as the values are written
static double g_flipms;
static void commit_flip(struct app *a, double t) {
    if (!a->flip || !a->shown) return;
    if (!a->published && g_vpid == g_pid) {
        a->published = 1;
        for (int i = 0; i < PH_INTS; i++) if (!(a->single && ISLOT(i) == 9) && !g_isent[ISLOT(i)]) a->published = 0;
        a->at = g_vseq;
    }
    uint32_t done;
    if (g_flipms < 0 && a->published) ;
    else if (!a->published || dr(VDONE, &done, sizeof done) || (int32_t)(done - a->at) < 0) {
        if (t - a->since < COMMIT_WAIT) return;
        a->forced = 1;
    } else if (g_flipms > 0) {
        if (!a->vdt) a->vdt = t;
        if (t - a->vdt < g_flipms / 1000 && t - a->since < COMMIT_WAIT) return;
    }
    a->vdt = 0;
    for (int i = 0; i < a->npics; i++) if (a->flip >> i & 1) {
        struct pic *p = &a->pic[i]; struct ring *r = live_ring(p);
        uint8_t *old = p->data; p->data = p->queued; p->queued = old; p->dgen = p->accepted;
        p->done = p->live = 1; p->lnew = 0;
        if (r) {
            int nx = (r->cur + 1) % LIVE_NB;
            if ((a->primed >> i & 1) && live_ours(r) && !dw(r->entry, &r->word[nx], 4)) {
                r->cur = nx; r->nf++; r->tlast = r->tw = t; p->sok = 1; p->sgen = p->dgen;
            } else { live_end(r, "commit failed"); p->mem = 0; g_picnow = 1; a->forced = 1; }
        } else {
            uint64_t mem;
            if (p->mem && tex_check(p->tex, p, &mem) && mem == p->mem) {
                p->tlive = t; if (pic_paint(p, mem)) a->forced = 1;
            } else { p->mem = 0; g_picnow = 1; a->forced = 1; }
        }
    }
    g_commits++; g_together += !a->forced; g_forced += a->forced;
    if (phone_now() - a->since > 1.0 / 60) g_late++;
    a->flip = 0;
}
static void ft_request(const struct ph_toast *q, ssize_t n, const struct sockaddr_in *from, double t);   // (game toasts, below)
static void net_poll(double t) {
    union { struct ph_hdr h; struct ph_reg r; struct ph_scr s; struct ph_pic p; struct ph_commit tick; struct ph_int i; struct ph_text x; struct ph_code c; struct ph_codew w; struct ph_rodataw ro; struct ph_hookw hw; uint8_t b[sizeof(struct ph_pic) + 64]; } m;
    struct sockaddr_in from; socklen_t fl;
    for (int guard = 0; guard < 64; guard++) {
        fl = sizeof from; ssize_t n = recvfrom(g_sock, &m, sizeof m, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
        if (n < (ssize_t)sizeof(struct ph_hdr) || m.h.ver != PH_VER) return;
        unsigned av = audio_ready_version(&m.h, (size_t)n);   // (audiod's READY: v4, or v5 too - audio_host.h)
        if (av && from.sin_port == htons(AUDIO_PORT) && from.sin_addr.s_addr == htonl(INADDR_LOOPBACK)) {
            unsigned was = audio_host_version(t), was_slots = audio_host_slots(t);
            audio_host_ready_slots(av, av == AUDIO_VERSION_V5 ? audio_ready_slots(&m.h) : AUDIO_V4_APPS, t);
            if (audio_host_version(t) != was || audio_host_slots(t) != was_slots) { g_capdirty = 1; L("app audio: state v%u (%u slots)", audio_host_version(t), audio_host_slots(t)); }
            continue;
        }
        m.h.slug[sizeof m.h.slug - 1] = 0;
        if (m.h.type == PH_CODE || m.h.type == PH_DATA || m.h.type == PH_CODEW || m.h.type == PH_RODATAW || m.h.type == PH_HOOKW) { if (n >= (ssize_t)sizeof(struct ph_code) || m.h.type == PH_CODEW || m.h.type == PH_RODATAW || m.h.type == PH_HOOKW) cp_request(&m.c, n, &from); continue; }   // (any payload: no registration)
        if (m.h.type == PH_NATIVE) { nq_request((const struct ph_native *)&m, n, &from); continue; }   // (any payload too)
        if (m.h.type == PH_TOAST) { ft_request((const struct ph_toast *)&m, n, &from, t); continue; }   // (any payload too)
#ifdef FB_OWNED_PORTRAIT
        if (m.h.type == PH_OWN_BEGIN || m.h.type == PH_OWN_CHUNK || m.h.type == PH_OWN_CANCEL) { owned_receive(&m, (size_t)n, &from, t); continue; }   // (checks slug + token itself)
#endif
        struct app *a = app_find(m.h.slug);
        if (m.h.type == PH_REG && n >= (ssize_t)PH_REG_V3) {
            if (a && a->token == m.h.token) { a->heard = t; a->addr = from; reply(a, &from, PH_ACK, a->slug, a->token); continue; }
            struct app *stg = a ? &g_stage[a - A] : NULL; int k = a ? (int)(a - A) : 0;
            if (stg && stg->used && stg->token == m.h.token) { stg->heard = t; stg->addr = from; reply(stg, &from, PH_ACK, stg->slug, stg->token); continue; }
            if (a && !a->ready) { app_drop(k, "re-registered"); a = stg = NULL; }   // (not shown yet: nothing to keep)
            if (a && a->ghost && !(stg && stg->used)) {   // a stopped app's kept icon: started again, it takes that place if the limit allows
                struct cap_limit lim = cap_now(t); int why = cap_admit(apps_used(), app_run(APP_FB) != NULL, 0, &lim);
                if (why) { cap_note(m.h.slug, "refused", why, t); continue; } cap_forget(m.h.slug); }
            uint8_t legacy = m.r.glyph;
            int icon = icon_registration(&m.r);
            if (icon < 0) continue;
            int last = icon ? m.r.npics - 1 : -1;
            if (stg) stage_free(stg);
            else if ((k = cap_slot(m.h.slug, m.r.glyph < NGLYPHS ? m.r.glyph : 0, t)) < 0) continue;   // (full: noted for the store, said once)
            int owned = g_icons && k < CAP_ICONS;   // a painted icon slot (slots past it: its glyph, as with the icons off)
            if (icon && g_icons && !owned) m.r.glyph = legacy;
            if (!m.r.screen_size || m.r.screen_size > 512 * 1024 || m.r.nev > PH_MAXEV || m.r.glyph >= NGLYPHS) { L("app %s refused", m.h.slug); continue; }
            a = stg ? stg : &A[k]; memset(a, 0, sizeof *a);
            if (stg) L("app %s registers again: shown as it was until its new screen is in", m.h.slug);
            a->used = 1; if (!stg) g_appsdirty = 1; strncpy(a->slug, m.h.slug, sizeof a->slug - 1); memcpy(a->name, m.r.name, sizeof a->name); a->name[sizeof a->name - 1] = 0;
            a->token = m.h.token; a->addr = from; a->heard = t; a->glyph = m.r.glyph; a->nev = m.r.nev; a->card = m.r.card; a->card_art = m.r.card_art <= NGLYPHS ? m.r.card_art : 0; a->build = m.r.build; a->tagged = !!(m.r.flags & PH_REG_TAGGED); memcpy(a->ev, m.r.ev, sizeof m.r.ev);
            if (n >= (ssize_t)sizeof(struct ph_reg)) { memcpy(a->version, m.r.version, sizeof a->version); a->version[sizeof a->version - 1] = 0; }
            a->close_exit = n >= (ssize_t)offsetof(struct ph_reg, version) && (m.r.flags2 & PH_REG2_CLOSE_ON_EXIT) && strcmp(a->slug, APP_FB);   // (never the store)
            a->tab_keys = n >= (ssize_t)offsetof(struct ph_reg, version) && (m.r.flags2 & PH_REG2_TAB_KEYS);
            if (n >= (ssize_t)offsetof(struct ph_reg, version) && m.r.nev == PH_MAXEV && m.r.nev_ext <= PH_MAXEV_ALL - PH_MAXEV) {   // events 32..
                memcpy(a->ev + PH_MAXEV, m.r.ev_ext, m.r.nev_ext * 4); a->nev = PH_MAXEV + m.r.nev_ext; }
            a->id = 0x1000 + (uint32_t)a->glyph * 0x40 + (uint32_t)k;   // the framework tile shows glyph (id - 0x1000) / 0x40
            ids_note(a->slug, a->id);
            a->npages = m.r.npages >= 1 && m.r.npages <= PH_MAXPAGES ? m.r.npages : 1; a->single = m.r.flags & PH_REG_SINGLE; a->tabs = a->single ? m.r.tabs : m.r.tabs <= a->npages ? m.r.tabs : 0; { uint32_t o = 0;
                for (int i = 0; i < a->npages; i++) { a->poff[i] = o; a->psz[i] = a->npages == 1 ? m.r.screen_size : m.r.page_size[i]; o += a->psz[i]; }
                if (o != m.r.screen_size) { L("app %s refused (page sizes)", m.h.slug); memset(a, 0, sizeof *a); continue; } }
            a->ssize = m.r.screen_size; a->screen = malloc(a->ssize); a->got = calloc((a->ssize + PH_CHUNK - 1) / PH_CHUNK, 1);
            if (!a->screen || !a->got) { if (stg) stage_free(stg); else app_drop(k, "out of memory"); continue; }
            for (int i = 0; i < m.r.npics && i < PH_MAXPICS; i++) {
                struct pic *p = &a->pic[a->npics];
                if (!m.r.pic_size[i] || m.r.pic_size[i] > PH_PICMAX) { L("app %s: picture %d refused (size %u)", a->slug, i, m.r.pic_size[i]); break; }   // (the ones after it too: their indexes)
                p->key = m.r.pic_key[i]; p->size = m.r.pic_size[i]; p->w = m.r.pic_w[i]; p->h = m.r.pic_h[i]; p->fmt = m.r.pic_fmt[i];
                p->icon = i == last;
                if (p->icon && owned) p->key = 0;
                p->data = malloc(p->size); p->got = calloc((p->size + PH_CHUNK - 1) / PH_CHUNK, 1);
                if (!p->data || !p->got) { free(p->data); free(p->got); memset(p, 0, sizeof *p); break; }
                a->npics++;
            }
            if (icon && a->npics == m.r.npics) {
                if (owned) a->fallback = a->id;
                a->pic[last].legacy = legacy;
            }
            live_page_register(a, &m.r);
            L("app %s (%s) registered: id %x, glyph %u, %u events, screen %u bytes, %d pictures", a->slug, a->name, a->id, a->glyph, a->nev, a->ssize, a->npics);
            reply(a, &from, PH_ACK, a->slug, a->token); continue;
        }
        if (a && a->token != m.h.token && g_stage[a - A].used && g_stage[a - A].token == m.h.token) {   // the staged registration's messages
            int k = (int)(a - A); struct app *s = &g_stage[k]; s->heard = t; s->addr = from;
            switch (m.h.type) {
            case PH_SCR:
                if (m.s.off % PH_CHUNK == 0 && m.s.n <= PH_CHUNK && m.s.off + m.s.n <= s->ssize && n >= (ssize_t)(offsetof(struct ph_scr, data) + m.s.n)) {
                    memcpy(s->screen + m.s.off, m.s.data, m.s.n);
                    if (!s->got[m.s.off / PH_CHUNK]) { s->got[m.s.off / PH_CHUNK] = 1; s->sgot += m.s.n; }
                    if (s->sgot == s->ssize) { icon_screen(s, k); s->ready = 1; L("app %s ready (screen complete)", s->slug); stage_swap(k); } }
                break;
            case PH_INT: if (m.i.i == PH_I_CARD_HOTKEY) s->card_hotkey = m.i.v != 0; else if (m.i.i == PH_I_CARD_SHOW) s->card_off = !m.i.v; else if (m.i.i < PH_INTS) s->iv[m.i.i] = m.i.v; break;
            case PH_TEXT: if (m.x.i < PH_TEXTS) { m.x.s[PH_TEXTLEN - 1] = 0; memcpy(s->tv[m.x.i], m.x.s, PH_TEXTLEN); } break;
            case PH_PIC: pic_chunk(s, &m.p, n); break;
            case PH_ROW: case PH_ROWS: rows_receive(s, k, n, &m); break;
            case PH_PING: reply(s, &from, PH_ACK, s->slug, s->token); break;
            case PH_BYE: stage_free(s); break;
            }
            continue;
        }
        if (!a || a->token != m.h.token) { if (m.h.type != PH_BYE) reply(NULL, &from, PH_RESET, m.h.slug, m.h.token); continue; }
        a->heard = t; a->addr = from;
        switch (m.h.type) {
        case PH_SCR:
            if (!a->ready && m.s.off % PH_CHUNK == 0 && m.s.n <= PH_CHUNK && m.s.off + m.s.n <= a->ssize && n >= (ssize_t)(offsetof(struct ph_scr, data) + m.s.n)) {
                memcpy(a->screen + m.s.off, m.s.data, m.s.n);
                if (!a->got[m.s.off / PH_CHUNK]) { a->got[m.s.off / PH_CHUNK] = 1; a->sgot += m.s.n; }
                if (a->sgot == a->ssize) { icon_screen(a, (int)(a - A)); a->ready = 1; g_gdirty = 1; L("app %s ready (screen complete)", a->slug); card_update();
                    if (g_active < 0 && g_was[0] && !strncmp(g_was, a->slug, 24) && phone_now() - g_wast < 60) {
                        g_was[0] = 0; int pg = g_vpage; set_active((int)(a - A)); g_vpage = pg; vpage_force(); L("app %s: back, still on screen (page %d)", a->slug, pg);
                        if (g_wasto) { g_wasto = 0; g_inapp = 1; g_focus = 1; set_int(3, 1); screen_switch((int)(a - A)); } } }
            }
            break;
        case PH_INT: if (m.i.i == PH_I_CARD_HOTKEY) { if (a->card_hotkey != (m.i.v != 0)) L("app %s: Triangle %s", a->slug, m.i.v ? "opens it" : "off");   // (resent with every registration)
                                             a->card_hotkey = m.i.v != 0; card_update(); }
            else if (m.i.i == PH_I_CARD_SHOW) { if (a->card_off != !m.i.v) L("app %s: card %s", a->slug, m.i.v ? "shown" : "hidden");
                                             a->card_off = !m.i.v; card_update(); }
            else if (m.i.i == PH_I_PAGE) {   // phone_page(): only the app on screen moves its own pages
                if (g_active == (int)(a - A) && a->single && g_inapp && m.i.v >= 0 && m.i.v < PH_VPAGES) vpage_set(m.i.v, "app"); }
            else if (m.i.i < PH_INTS) { a->iv[m.i.i] = m.i.v; if (g_active == (int)(a - A)) lag_rx(); if (g_active == (int)(a - A) && !(a->single && ISLOT(m.i.i) == 9)) set_int(ISLOT(m.i.i), m.i.v); if (g_card == (int)(a - A)) card_update(); } break;
        case PH_TEXT: if (m.x.i < PH_TEXTS) { m.x.s[PH_TEXTLEN - 1] = 0; memcpy(a->tv[m.x.i], m.x.s, PH_TEXTLEN); if (g_active == (int)(a - A)) set_text(TSLOT(m.x.i), m.x.s);
                if (g_card == (int)(a - A)) card_update(); } break;
        case PH_PIC: pic_chunk(a, &m.p, n); break;
        case PH_COMMIT: if (n == (ssize_t)sizeof m.tick) commit_receive(a, &m.tick, t); break;
        case PH_ROW: case PH_ROWS: rows_receive(a, (int)(a - A), n, &m); break;
        case PH_PING: reply(a, &from, PH_ACK, a->slug, a->token); break;
        case PH_BYE: if (g_stage[a - A].used) { L("app %s: its old run stopped (the new one is coming in)", a->slug); break; }   // (shown until the new one replaces it)
            app_drop((int)(a - A), "stopped"); break;
        }
    }
}
static void apps_timeout(double t) {
    for (int k = 0; k < NAPPS; k++) {
        if (g_stage[k].used && t - g_stage[k].heard > PH_TIMEOUT) { L("app %s: its new registration went quiet", g_stage[k].slug); stage_free(&g_stage[k]); }
        if (A[k].used && !A[k].ghost && !g_stage[k].used && t - A[k].heard > PH_TIMEOUT) app_drop(k, "no heartbeat"); }   // (the old run of an app registering again: kept until the new one is in)
}
static void send_event(struct app *a, int ev) {
    struct ph_event m; memset(&m, 0, sizeof m);
    m.h.type = PH_EVENT; m.h.ver = PH_VER; m.h.len = sizeof m; m.h.token = a->token; strncpy(m.h.slug, a->slug, sizeof m.h.slug - 1); m.ev = (uint8_t)ev;
    sendto(g_sock, &m, sizeof m, 0, (const struct sockaddr *)&a->addr, sizeof a->addr);
    if (ev < 0xE0) lag_sent();
}
// an app's screen on the phone or not: in it (opened, not left for the home screen or another app) with the game's phone
// ready. A change goes to the app as PH_EV_SHOWN / PH_EV_HIDDEN (and ph_ack.shown, for a lost event). A new registration
// starts hidden, so an app taken over while on screen gets PH_EV_SHOWN again
// (the phone in use since this phoned started or the game changed: a phoned that took over with an app's screen kept
// can't tell an open phone from one put away, so until then nothing counts as on screen; on_event sets it)
static int g_phoneseen;
// An app with PH_REG2_CLOSE_ON_EXIT that the player left (capacity.h cap_user_left) is told to stop once it has stayed
// off screen CAP_CLOSE_S with the phone still out: its <dir>/stop, as FruitBasket's Stop. It exits the usual way (its
// app_stop, its settings saved, BYE) and stays stopped (launch_note) until FruitBasket's Start. Hidden because the phone
// went away, a reset, a re-registration or a takeover never closes it.
// It closes only to free its slot for an app waiting for one (capacity.h cap_idle_close): with room to spare it keeps
// running, idle, and closes once an app waits.
static double g_idle_closed = -1e9;
static void close_now(struct app *a, const char *why) {
    char p[160]; snprintf(p, sizeof p, FB_APPS "/%s/stop", a->slug); FILE *f = fopen(p, "w"); if (f) fclose(f);
    a->idle = 0; g_idle_closed = phone_now();
    L("app %s: closed on exit (App close_on_exit, %s): it stays stopped until FruitBasket's Start", a->slug, why);
}
static void close_tick(struct app *a, int was, int s, int active) {
    double t = phone_now();
    if (s) a->idle = 0;
    if (cap_user_left(was, s, g_inapp, active, live(), g_phoneseen)) { a->left = t; L("app %s: left by the player: it closes in %.0f s unless it's opened again or no app is waiting for a slot", a->slug, CAP_CLOSE_S); }
    if (!cap_close_due(&a->left, s, live(), t)) return;
    if (cap_waiting(t)) { close_now(a, "an app is waiting for its slot"); return; }
    a->idle = t; L("app %s: left by the player: kept running, no app is waiting for a slot (it closes when one is)", a->slug);
}
static void idle_tick(double t) {   // an app waits: the close_on_exit app idle the longest gives its slot
    int w = -1, waiting = -1;
    for (int k = 0; k < NAPPS; k++) {
        struct app *a = &A[k];
        if (!a->used || !a->close_exit || a->idle <= 0) continue;
        if (waiting < 0) waiting = cap_waiting(t);
        if (cap_idle_close(a->idle, a->shown, waiting, g_idle_closed, t) && (w < 0 || a->idle < A[w].idle)) w = k;
    }
    if (w >= 0) close_now(&A[w], "an app is waiting for a slot now");
}
static void shown_tick(void) {
    for (int k = 0; k < NAPPS; k++) {
        struct app *a = &A[k]; if (!a->used) continue;
        int s = a->ready && g_active == k && g_inapp && live() && g_phoneseen;
        int was = a->shown; a->shown = s;
        if (a->close_exit) close_tick(a, was, s, g_active == k);
        int visible = live_page_visible(a);
        if (visible != a->live_visible) {
            a->live_visible = visible;
            if (!a->live_visible) live_page_restore(&a->pic[0]);
            reply(a, &a->addr, PH_ACK, a->slug, a->token);
        }
        if (s == was) continue;
        g_picnow = 1;   // borrow or return the grid icon even when focus hasn't moved
        if (!s) {
            if (g_opening == k) g_opening = -1;   // (left: the textures it took go back now)
            a->waiting = 0; a->flip = 0;
            // A temporary frame can borrow a grid icon. Release it even if the app still has grid focus.
            for (int i = 0; i < a->npics; i++) {
                struct pic *p = &a->pic[i];
                if (!(p->sync & PH_PIC_TEMP)) continue;
                struct ring *r = live_ring(p);
                if (r) live_end(r, "off screen");
                p->done = p->live = p->lnew = 0;
                struct pic *o = pic_other(p->key, a);
                if (o) { p->mem = o->mem = 0; g_picnow = 1; }
            }
        }
        send_event(a, s ? PH_EV_SHOWN : PH_EV_HIDDEN);
        L("app %s: %s (ready %d, active %d, in an app %d, phone %d: model %d, ui %d %d)", a->slug, s ? "on screen" : "off screen",
          a->ready, g_active == k, g_inapp, live(), g_mstate, g_ust[1], g_mreg);
    }
}
// Grid focus while an app is open: leaving a screen for a page (Cross on a tab) gives the home grid its focus back for
// a moment, and it re-posts the focus of the icon it last had (e.g. Frame Gen after Jellyfin FM was opened with
// Triangle): taken as is, that made Frame Gen the active app and the next load showed its screen. So a grid focus
// that comes while an app is open waits (g_held): a screen or page load within HOLD_S drops it (it was that bounce);
// else it is the real home screen (the app was left) and applies.
#define HOLD_S 0.8
// On the home grid a focus applies at once: holding it (it once filtered a stray re-post after Cross) opened the app
// focused before when Cross came within the hold (seen: Jellyfin FM left, ps5-mvfg focused, Cross 350 ms later).
static int g_onpage; static uint32_t g_hold4[4]; static double g_holdt, g_holdfor;
#define OPT_CTL (CTL + 0x6d0)
#define OPT_SITE 0x8812650ull
static int options_attach(void) {
    static const uint8_t orig[16] = {0x81,0xe1,0,1,0,0,0x0f,0xb7,0xc0,0x09,0xc8,0x09,0xd0,0x89,0x43,0x30};
    const char *tag = "fb.options.v1";
    uint8_t code[192], cur[16], jump[8];
    uint64_t at, ctl = OPT_CTL;
    int n = hexb(OPTIONS_HEX, code, sizeof code);
    // (the cave's movabs of OPT_CTL: code space is execute-only, so the address is an immediate, never data in the block)
    int imm = 0; for (int i = 0; i + 10 <= n && !imm; i++) if (code[i] == 0x48 && code[i + 1] == 0xb9 && !memcmp(code + i + 2, &ctl, 8)) imm = 1;
    if (n < 16 || !imm) return 0;
    if (!g_session || prw(OPT_SITE, cur, sizeof cur, 0) ||
        memcmp(cur + 6, orig + 6, 10) || cp_alloc(tag, n, OPT_SITE, &at)) return 0;
    jmp_at(jump, orig, OPT_SITE, at, 1);
    int32_t back = (int32_t)(OPT_SITE + sizeof orig - (at + n));
    memcpy(code + n - 4, &back, 4);
    if (!memcmp(cur, jump, 6)) {   // takeover: never rewrite code a thread could be running
        uint8_t installed[sizeof code];
        if (prw(at, installed, n, 0) || memcmp(code, installed, n)) return 0;
    } else if (memcmp(cur, orig, 6) || cp_write(tag, 0, code, NULL, n, &at)) return 0;
    if (w64(OPT_CTL, 0) || w32(OPT_CTL + 16, g_session)) return 0;
    return !hk_write(tag, OPT_SITE, jump, orig, 6);
}
// ---- area names on every entry (0.2.10, on unless phoned/no_area_names exists; area.asm) ----
// The game shows an area's title card (the district logo) only the first time the player enters it: the district
// logic (0x5f266b0) posts it on feed channel 0 only when the unlock setter (0x5873f90) newly unlocks the area. Two
// hook writes: the call to the setter at 0x5f2795f (its rel32) goes to the AREA cave, and the visited check at
// 0x5f27881 (and r14b, 1: the area's unlock bit) becomes and r14b, 0, so a known area takes the first-visit path to
// that call. The setter still runs for it (already unlocked: a no-op that returns 0, so saves, stats and trophies see
// nothing new) and the cave answers 1 unless the same area showed within AP_WIN_S (borders flip back and forth) or
// is the one the last call was for (leaving an area, an outer level without a card changes first and the old area
// came back as the top one: it showed the old area's card, then the new one's).
// Off: the check goes back to its bytes (the known area's path again: the small name under the map); the call stays
// on the cave, which with AP_ON 0 returns the setter's answer as is. Console-checked 2026-12-13 (both bytes flipped by
// hand: a known area showed its card).
#define AP_CTL  (CTL + 0x1b00)   // u32 on, u32 shown, u64 window (TSC ticks), u32 next slot, u32 quiet, u32 last area; 8 x {hash, tsc} at +0x20
#define AP_CALL 0x5f27960ull     // the call's rel32 (call at 0x5f2795f, next instruction 0x5f27964)
#define AP_CHK  0x5f27881ull     // and r14b, 1
#define AP_WIN_S 60
#define AREA_OFF PDIR "/no_area_names"
static pid_t g_appid = -1; static int g_apon;
static int sym_done(void);   // the game the cave is in for, it shows known areas
uint64_t sceKernelGetTscFrequency(void);
static int area_attach(void) {   // 1: on for this game
    static const uint8_t chk0[4] = {0x41, 0x80, 0xe6, 0x01}, chk1[4] = {0x41, 0x80, 0xe6, 0x00};
    static const uint8_t pre[3] = {0x48, 0x8d, 0x74};   // lea rsi, [rax+rsi+0x18] ends at 0x5f2795f; then e8 rel32
    const char *tag = "fb.area.v1";   // the hook sites' owner; the cave's block is tagged by its code (an update mid-game: a new block)
    uint8_t code[192], cur[8]; uint64_t at, ctl = AP_CTL;
    int n = hexb(AREA_HEX, code, sizeof code);
    char btag[32]; uint32_t ch = 2166136261u; for (int i = 0; i < n; i++) ch = (ch ^ code[i]) * 16777619u;
    snprintf(btag, sizeof btag, "fb.area.%08x", ch);
    int imm = 0; for (int i = 0; i + 10 <= n && !imm; i++) if (code[i] == 0x48 && code[i + 1] == 0xb9 && !memcmp(code + i + 2, &ctl, 8)) imm = 1;
    if (n < 16 || !imm || !g_session) return 0;
    uint8_t site[16]; if (prw(0x5f27958, site, sizeof site, 0) || memcmp(site + 2, pre, 3) || site[7] != 0xe8) { L("area names: the game's code isn't the known build here"); return 0; }
    int32_t rel0 = (int32_t)(0x5873f90 - 0x5f27964), rel, now; memcpy(&now, site + 8, 4);
    if (cp_alloc(btag, n, AP_CALL, &at)) { L("area names: no code space"); return 0; }
    rel = (int32_t)(at - 0x5f27964);
    uint64_t was = 0x5f27964 + (int64_t)now;
    if (now == rel) {   // takeover: never rewrite code a thread could be running
        uint8_t installed[sizeof code];
        if (prw(at, installed, n, 0) || memcmp(code, installed, n)) { L("area names: the cave isn't this build's"); return 0; }
    } else if (now != rel0 && !(was >= CP_LO && was < CP_HI)) { L("area names: the call isn't the game's (%08x)", (unsigned)now); return 0; }
    else if (cp_write(btag, 0, code, NULL, n, &at)) return 0;   // (a cave of an earlier build: this one beside it, the call moves over)
    uint64_t tf = sceKernelGetTscFrequency(); if (!tf) tf = 1600000000ull;
    uint8_t d[0x20] = {0}; memcpy(d + 8, &(uint64_t){tf * AP_WIN_S}, 8); d[0] = 1;
    uint32_t on; if (prw(AP_CTL, &on, 4, 0)) return 0;
    if (on != 1 && (dw(AP_CTL, d, sizeof d) || dw(AP_CTL + 0x20, (uint8_t[0x80]){0}, 0x80))) return 0;   // (on: a takeover keeps the list)
    if (now != rel && hk_write(tag, AP_CALL, (const uint8_t *)&rel, (const uint8_t *)&now, 4)) return 0;
    if (prw(AP_CHK & ~7ull, cur, 8, 0)) return 0;
    if (memcmp(cur + (AP_CHK & 7), chk1, 4) && hk_write("fb.area.v1.chk", AP_CHK, chk1, chk0, 4)) { w32(AP_CTL, 0); return 0; }
    return 1;
}
static void area_release(void) {   // the check back; the cave stays (AP_ON 0: the setter's answer)
    static const uint8_t chk0[4] = {0x41, 0x80, 0xe6, 0x01}, chk1[4] = {0x41, 0x80, 0xe6, 0x00};
    if (!g_apon || g_appid != g_pid) { g_apon = 0; return; }
    hk_write("fb.area.v1.chk", AP_CHK, chk0, chk1, 4); w32(AP_CTL, 0); g_apon = 0;
    L("area names: known areas back to the game's own (no card)");
}
static void area_tick(void) {   // about once a second
    int want = access(AREA_OFF, F_OK) != 0;
    if (g_pid <= 0 || !g_session || !sym_done()) return;
    if (g_appid != g_pid) { g_appid = g_pid; g_apon = 0; if (want) { g_apon = area_attach(); L("area names on every entry: %s", g_apon ? "on" : "unavailable"); } return; }
    if (!want && g_apon) area_release();
    else if (want && !g_apon) { g_apon = area_attach(); L("area names on every entry: %s", g_apon ? "on" : "unavailable"); }
    static uint32_t shown, quiet; uint32_t s[6];
    if (g_apon && !prw(AP_CTL, s, sizeof s, 0) && (s[1] != shown || s[5] != quiet)) { L("area names: %u card(s) for known areas, %u kept quiet (seen within %d s)", s[1], s[5], AP_WIN_S); shown = s[1]; quiet = s[5]; }
}
#include "foreground_pad.h"
static uint32_t g_lastgrid;   // the grid icon focused when the app was opened (a bounce re-posts it)
static double ms(void) { double t = phone_now(); return (t - (long)t) * 1000; }   // log: the millisecond   // g_onpage: page n >= 1 on screen
static void vpage_reset(void);
static int g_gridseen;   // a home grid focus came since this phoned started: g_active says what's on screen
// The card's controls take Cross only while the selector is really on the card: its own focus or a control's
// (framework CARD_CTL_FOCUS) came last. A page change hid the focused page; the game moved the selector to a control,
// then the page's setFocus moved the D-pad on and left that control lit, taking Cross (0.3.0: Cross on MVFG on page 2
// skipped FruityFish's track). Any other home focus (an icon, a page-2 tile, Reminders) ends the card's turn.
static int g_cardown;
static int card_owner(uint32_t focused) { return g_cardown = focused == CARD_FOCUS_HASH; }
static void grid_focus(const uint32_t e4[4]) {   // home grid focus: one of ours? (the page goes back to 0 after each load)
    g_gridseen = 1; g_homeup = 1; pages_focus_seen(e4[2]); card_owner(e4[2]);
    if (!g_alt) { g_alt = 1; L("launcher in: the page slot takes its table entry"); page_arm(-1, 0); }
    g_page = 0; g_inapp = 0; g_onpage = 0; g_lastgrid = e4[2];
    int k = -1; for (int i = 0; i < NAPPS; i++) if (A[i].used && A[i].ready &&
            (A[i].id == e4[2] || (A[i].fallback && (A[i].fallback == e4[2] || ICON_BASE + i == e4[2])))) k = i;
    if (e4[2] == CARD_FOCUS_HASH) L("card focused");
    int gone = k < 0 && e4[2] >= 0x1000 && e4[2] < ICON_BASE + CAP_ICONS;   // one of our ids with no app: a tile the open
    if (gone) L("grid focus %08x: a removed app's tile (the open home screen keeps it until the phone opens again)", e4[2]);   // list still shows
    if (k >= 0) g_focus = 1;            // a custom app: Cross opens it
    else if (gone) { g_focus = 0; screen_switch(-1); }   // (not the card app's screen: Cross on it opened FruityFish)
    else if (!e4[2]) { g_focus = 0; set_int(3, 0); return; }   // id 0: a game widget (Reminders: no HashParameter), which
    // takes the focus for a moment on every list rebuild. It handles Cross itself: no active app or screen change for it
    else if (g_card >= 0) { g_focus = 2; k = g_card; }   // a game app or the card: the card app is the one Triangle/Cross on the card opens
    else g_focus = 0;
    set_int(3, g_focus);
    if (k >= 0) { set_active(k); screen_switch(k); vpage_reset(); }
}
// single-screen apps (PH_REG_SINGLE): every page is a panel of the one screen, shown while int 8 (PhoneNav) is its
// index: a page change is a value write (no load, no flash). Cross on a page link posts PAGE_<n>, Circle on a page
// posts its parent's PAGE_<n> (page 0: the screen's own exit), L1 / R1 (the screen's tab control) the tab before / after.
#define TAB_R1 0x29eb385cu    // (seen twice in game: R1 -> 29eb385c)
#define TAB_L1 0xd4e9057du
#define FDELAY 0.05
static double g_ftime = -1; static int g_fphase;
static int g_ontab;   // the selector is on the tab bar (ui.tab_link's FB_TABF; FB_LINKF, a list row: elsewhere): a page it opens keeps it there
static void vpage_set(int n, const char *why) {
    if (g_active < 0) return;
    if (n < A[g_active].tabs) g_vtab = n;
    set_int(8, n); set_int(10, n); g_ftime = g_ontab ? -1 : phone_now() + FDELAY; g_fphase = 0;
    if (n != g_vpage) { g_vpage = n; L("page %d of %s (%s)", n, A[g_active].slug, why); send_event(&A[g_active], PH_EV_PAGE + n); }
}
// (written again even when our copy says 0: the field is the game's PhoneNav header value, which the game's own apps
// change behind us - Hello World opened with its pages hidden, the shared header and credits shown)
// The focus page (int 9, ui.FPAGE): written FDELAY after the page value, once the page is visible: a page's setFocus
// (ui.focus_on_enter) bound to the page value itself ran before its page was shown and took nothing (the tab bar did)
static void vpage_force(void) { g_iset[8] = g_iset[10] = 0; set_int(8, g_vpage); set_int(10, g_vpage); g_ftime = phone_now() + FDELAY; g_fphase = 0; }
#define FPAGE_NONE 127   // (ui.focus_on_enter: every setFocus's index past its children)
// phoned/nc: the always-on hook's state for apps and tests, every 5 s while it is on: "<calls/s> <done> <who> <via>
// <8 script ids seen>" (CTL NCBEAT, NCDONE, NCWHO, NCVIA, NCSEEN). Logged when it first moves.
// ---- game addresses for apps (sdk/game/<version>.txt, built in as gamesyms.h): checked once per game process ----
// Each entry's 16 bytes are read where they are (code) or at its @site (an instruction that refers to writable data)
// through the game's page tables; the ones that match go to FB_SYMS_FILE for apps (phone_sym) and payloads (fb_sym),
// the rest are left out (and logged). No game: the file says "game 0". A table is picked by the game's version (not
// readable: the table that matches best).
static pid_t g_sympid = -1, g_symchk; static double g_symt, g_symfrom;   // the game the file is for, the one being checked
static const struct gsym *g_symtab; static int g_symn; static uint8_t g_symok[512];   // the table picked for g_sympid, per entry: matched
static int sym_matched(const char *name, uint64_t addr) {   // 1: this game's table has name at addr and its bytes matched
    if (g_sympid <= 0 || g_sympid != g_pid || !g_symtab) return 0;
    for (int i = 0; i < g_symn; i++) if (!strcmp(g_symtab[i].name, name)) return g_symok[i] && g_symtab[i].addr == addr;
    return 0;
}
static int sym_done(void) { return g_sympid > 0 && g_sympid == g_pid; }   // this game's addresses are checked
// A mod's jump that didn't go through phoned (it writes game code itself) at an entry's start: jmp rel32 out of the
// game's own code (to the padding after it, the code space, a payload's memory), then the nops that fill the
// instruction it cut. The bytes after it are compared instead (8 at least). A jump into the game's own code is the
// game's: compared as usual. Its target, 0: not one.
static uint64_t sym_modjump(const uint8_t b[16], uint64_t at, const uint8_t want[16]) {
    if (b[0] != 0xe9 || want[0] == 0xe9) return 0;
    int32_t rel; memcpy(&rel, b + 1, 4); uint64_t to = at + 5 + (int64_t)rel;
    if (to >= TX_LO && to < TX_HI) return 0;
    int k = 5; while (k < 8 && b[k] == 0x90 && want[k] != 0x90) k++;
    return memcmp(b + k, want + k, 16 - k) ? 0 : to;
}
static int sym_check(const struct gsym *t, int n, uint8_t *ok, int *unread) {   // matches; ok[i] per entry (2: past a mod's jump)
    int m = 0; *unread = 0;
    for (int i = 0; i < n; i++) {
        uint8_t b[16]; ok[i] = 0;
        uint64_t at = t[i].site ? t[i].site : t[i].addr;
        if (prw(at, b, sizeof b, 0)) { (*unread)++; continue; }
        hk_load();   // a mod's jump phoned wrote there (fb_hook_write): compared as the bytes it replaced, kept in the ledger
        for (int h = 0; h < g_hkn; h++) for (uint32_t k = 0; k < g_hk[h].n; k++) {
            uint64_t x = g_hk[h].at + k; if (x >= at && x < at + sizeof b) b[x - at] = g_hk[h].orig[k]; }
        if (!memcmp(b, t[i].b, sizeof b)) { ok[i] = 1; m++; }
        else if (sym_modjump(b, at, t[i].b)) { ok[i] = 2; m++; }   // (those bytes were another mod's jump: FruityMusic chains to one)
    }
    return m;
}
static void sym_tick(double t) {
    if (g_pid <= 0 || !g_cr3) {
        if (g_sympid != 0) { g_sympid = 0; fb_put(FB_SYMS_FILE, "game 0\n", 7); }
        return;
    }
    if (g_sympid == g_pid || t - g_symt < 1) return;
    if (g_symchk != g_pid) { g_symchk = g_pid; g_symfrom = t; }
    g_symt = t;
    char v[24] = ""; fb_game_version(v, sizeof v);
    int best = -1, bm = -1, n = 0, unread = 0; static uint8_t ok[512], tmp[512];
    for (int k = 0; k < (int)(sizeof GSYM_TABLES / sizeof *GSYM_TABLES); k++) {
        if (GSYM_TABLES[k].n > (int)sizeof ok || (v[0] && strcmp(v, GSYM_TABLES[k].version))) continue;
        int u, m = sym_check(GSYM_TABLES[k].t, GSYM_TABLES[k].n, tmp, &u);
        if (m > bm) { best = k; bm = m; unread = u; memcpy(ok, tmp, GSYM_TABLES[k].n); }
    }
    if (best >= 0 && unread && t - g_symfrom < 30) return;   // (code not readable yet: asked again for up to 30 s)
    size_t cap = 64 + (best >= 0 ? (size_t)GSYM_TABLES[best].n * 80 : 0), o = 0; char *b = malloc(cap); if (!b) return;
    o += snprintf(b + o, cap - o, "game %d %s\n", (int)g_pid, best >= 0 ? GSYM_TABLES[best].version : v[0] ? v : "unknown");
    for (int i = 0; best >= 0 && i < GSYM_TABLES[best].n; i++) {
        const struct gsym *e = &GSYM_TABLES[best].t[i];
        if (ok[i] == 2) L("game addresses: %s (%#lx) has another mod's jump at its start: checked past it", e->name, (unsigned long)e->addr);
        if (ok[i]) n++, o += snprintf(b + o, cap - o, "%s %#lx\n", e->name, (unsigned long)e->addr);
        else { o += snprintf(b + o, cap - o, "# left out: %s\n", e->name);
               if (i - n < 8) L("game addresses: %s (%#lx) isn't this build's: left out", e->name, (unsigned long)e->addr); }   // (the rest: in the file)
    }
    fb_put(FB_SYMS_FILE, b, o); free(b); g_sympid = g_pid;
    g_symtab = best >= 0 ? GSYM_TABLES[best].t : NULL; g_symn = best >= 0 ? GSYM_TABLES[best].n : 0; if (best >= 0) memcpy(g_symok, ok, (size_t)g_symn);
    if (best < 0) L("game addresses: no table for game version %s", v[0] ? v : "(not readable)");
    else L("game addresses: %d of %d of the %s table match", n, GSYM_TABLES[best].n, GSYM_TABLES[best].version);
}
static void nc_tick(double t) {
    static double tl; static uint32_t lb; static int said;
    if (!g_nt || !(g_hmask >> H_PP & 1) || t - tl < 5) return;
    uint32_t v[12]; if (dr(CTL + 0xe74, v, 4) || dr(CTL + 0xe6c, v + 1, 8) || dr(CTL + 0xed8, v + 3, 4) || dr(CTL + 0xe78, v + 4, 32)) return;
    double rate = tl > 0 ? (double)(uint32_t)(v[0] - lb) / (t - tl) : 0; tl = t; lb = v[0];
    if (rate > 0 && !said++) L("always-on hook live: %.0f calls/s", rate);
    char b[200]; int n = snprintf(b, sizeof b, "%.0f %u %u %u %u %u %u %u %u %u %u %u\n", rate, v[3], v[1], v[2], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
    fb_put(PDIR "/nc", b, (size_t)n);
}
// ---- the game in the world without the phone (nc_start's second sign, g_play_on): sampled once a second ----
#define PLAY_AGE_S 60     // the game process has run this long (s)
#define PLAY_RATE 20      // the always-on hook: calls/s at least
#define PLAY_PED 0xe0dbcb0ull     // PLAYER_PED_PTR (sdk/game): the player's ped, 0 until there is one
#define PLAY_RADIO 0xe0ec6c0ull   // RADIO_OBJECT: the radio, u32 station count at +0x840 (141: all loaded)
static double game_age(void) {   // seconds since the game process started, -1: unknown
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)g_pid }; static uint8_t b[8192]; size_t len = sizeof b;   // (as FruityMusic's game_age)
    if (g_pid <= 0 || sysctl(mib, 4, b, &len, NULL, 0) || len < sizeof(struct kinfo_proc)) return -1;
    const struct kinfo_proc *k = (const struct kinfo_proc *)b; if (!k->ki_start.tv_sec) return -1;
    struct timeval now; gettimeofday(&now, NULL);
    return (double)(now.tv_sec - k->ki_start.tv_sec) + (now.tv_usec - k->ki_start.tv_usec) / 1e6;
}
static void play_tick(double t) {
    static pid_t pid; static double ts, tb, tlog; static uint32_t lb; static int ever;
    if (g_pid != pid) { pid = g_pid; g_play_on = 0; tb = 0; tlog = 0; ever = 0; }
    if (g_pid <= 0 || t - ts < 1) return;
    ts = t;
    int hook = g_nt && g_ncon && (g_hmask >> H_PP & 1); uint32_t beat = 0;
    if (hook && dr(CTL + FB_NC_BEAT, &beat, 4)) hook = 0;
    double rate = hook && tb > 0 ? (double)(uint32_t)(beat - lb) / (t - tb) : 0;
    if (hook) { tb = t; lb = beat; } else tb = 0;
    uint64_t ped = sym_matched("PLAYER_PED_PTR", PLAY_PED) ? rq(PLAY_PED) : 0;
    uint64_t radio = sym_matched("RADIO_OBJECT", PLAY_RADIO) ? rq(PLAY_RADIO) : 0;
    uint32_t n = radio ? rdw(radio + 0x840) : 0;
    double age = game_age();
    int ok = rate >= PLAY_RATE && ped && n >= 141 && n <= 256 && age >= PLAY_AGE_S;
    if (ok && !g_play_on) {
        g_play_on = 1; g_play = t; ever = 1;
        L("in play: in the world (game %.0f s old, always-on hook %.0f calls/s, player ped %#lx, %u stations): apps' native calls in %d s", age, rate, (unsigned long)ped, n, NC_SETTLE_S);
    } else if (!ok && g_play_on) {
        g_play_on = 0;
        L("in play: not any more (game %.0f s old, always-on hook %.0f calls/s, player ped %#lx, %u stations)", age, rate, (unsigned long)ped, n);
    } else if (!ok && !ever && t - tlog >= (age < 180 ? 5 : 60)) {   // (the game's start: what each sign says, for the console)
        tlog = t; L("in play: not yet (game %.0f s old, always-on hook %.0f calls/s, player ped %#lx, %u stations)", age, rate, (unsigned long)ped, n);
    }
}
// ---- game toasts (PH_TOAST): the game's own top-right notification and its help text box, for apps ----
// fs.asm builds one feed item the way the game's natives do and posts it (FEED_POST, the feed owns it from there); the
// always-on hook runs it while FREQ is 1. phoned is the only writer of the feed block: one request at a time, at most one
// per FT_GAP across every app, only while the game is in play (live() for NC_SETTLE_S, as apps' native calls), and only
// once this game's checks passed: the address table (sym_matched: every function and vtable fs.asm uses), the game's
// own callers of them (FT_SITES: the rel32 calls and leas in 16 bytes each), the feed manager (the static object, a sane
// ring). Posting is on unless phoned/no_toasts exists (console-checked 2026-12-13). The
// manager's address is logged once per game (read only) whatever the switches say.
#define NOTOASTS    PDIR "/no_toasts"
#define FREQ  (CTL + 0x1800)   // u32 1 = post (fs.asm: 2 busy, 0 done)
#define FKIND (CTL + 0x1804)   // u32 12 toast, 4 help text
#define FRES  (CTL + 0x1808)   // u32 (cave) the item's id, 0 refused
#define FDONE (CTL + 0x180c)   // u32 (cave) requests done
#define FID   (CTL + 0x1810)   // u32 HOST_ID: the block is phoned's
#define FBAD  (CTL + 0x1814)   // u32 (cave) refused before the game saw it
#define FMGR  (CTL + 0x1818)   // u64 the manager phoned checked
#define FDUR  (CTL + 0x1820)   // u32 float seconds
#define FCAT  (CTL + 0x1824)   // u32 toast category
#define FPIC  (CTL + 0x1828)   // u64 toast +0x50 IconTiledTextureId: a game picture's key, 0 none
#define FTXD  (CTL + 0x1830)   // u64 toast +0x58 IconTXD (TxdHashString): the dictionary's key (MurmurHash3, as TiledTextureId), 0 none
#define FTXN  (CTL + 0x1838)   // u32 toast +0x60 IconTXN (HashString): the texture's joaat, 0 none
#define FTXT  (CTL + 0x1900)   // 2 x 0x100 texts
#define FBLK_N 0x300           // the feed block: CTL + 0x1800 .. + 0x1b00 (past the rows, in the same free mapping: ctl.inc)
#define FEED_MGRP 0xc71f9c0ull // the game's pointer to its feed manager (01.002.001; FEED_MGR in sdk/game)
#define FEED_OBJ  0xb38e960ull // ... a static object in the eboot
#define FT_CAT_GENERAL 0x33104e7cu   // Toast_FeedCat_General
#define FT_GAP  2.0            // seconds between two accepted posts (every app together)
#define FT_WAIT 5.0            // accepted and not written by then (the game not in play): dropped
#define FT_TAKE 2.0            // written and not taken by the always-on hook by then: withdrawn
#define FT_SETTLE 0.5          // after a withdrawal: a hook that took it just before still finishes it
static int sym_matched(const char *name, uint64_t addr), sym_done(void);   // (game addresses, below)
static int ot_icon(const char *slug, uint64_t *key, uint32_t *member);   // (owntex.c) the app's home icon, when it's in the game
static const struct { const char *name; uint64_t addr; } FT_SYMS[] = {   // what fs.asm calls and stores (sdk/game/01.002.001.txt)
    { "FEED_POST", 0x25cc510 }, { "FEED_BASE_CTOR", 0x25cb260 }, { "GAME_NEW", 0x46b700 }, { "GAME_STR_ASSIGN", 0x25fe9b0 },
    { "FEED_MGR", FEED_MGRP }, { "FEED_TOAST_VTABLE", 0xa4fb3d0 }, { "FEED_TOAST_VTABLE2", 0xa4e36d0 },
    { "FEED_HELP_VTABLE", 0xa4e5e90 }, { "FEED_HELP_VTABLE2", 0xa4e5d70 } };
static const struct { uint64_t at; const char b[17]; } FT_SITES[] = {   // the game's own toast / help natives, using the same
    { 0x25cc76e, "\x4c\x8b\x3d\x4b\x32\x15\x0a\x48\x89\x03\x4c\x8b\x37\xbf\xc0\x00" },   // mov r15, [FEED_MGRP]
    { 0x25cc77b, "\xbf\xc0\x00\x00\x00\xe8\x7b\xef\xe9\xfd\x48\x89\xc7\x48\x89\xde" },   // new(0xc0): GAME_NEW
    { 0x25cc7a1, "\x41\xc7\x44\x24\x40\x0c\x00\x00\x00\xe8\x61\xfd\xff\xff\x49\x8b" },   // channel 12, FEED_POST
    { 0x25cc8a0, "\xe8\xbb\xe9\xff\xff\x48\x8d\x05\x24\xeb\xf2\x07\xc5\xf8\x57\xc0" },   // FEED_BASE_CTOR, toast vtable
    { 0x25cc8bb, "\x48\x8d\x05\x0e\x6e\xf1\x07\x48\x89\x43\x10\x31\xc0\xc5\xf8\x11" },   // toast vtable 2
    { 0x25cca58, "\x48\x89\xc6\x4c\x89\xe7\xe8\x4d\x1f\x03\x00\xe9\xd3\xfe\xff\xff" },   // GAME_STR_ASSIGN (TitleRaw)
    { 0x25cb1bf, "\xe8\x9c\x00\x00\x00\x48\x8d\x05\xc5\xac\xf1\x07\x48\x8d\x0d\x9e" },   // help: FEED_BASE_CTOR, help vtable
    { 0x25cb1cb, "\x48\x8d\x0d\x9e\xab\xf1\x07\x4c\x89\xf7\xbe\x96\xc7\x39\xfe\x48" } }; // help vtable 2
enum { FT_FREE, FT_WAIT_, FT_RUN, FT_SETTLE_ };
static struct ftq { int st; struct ph_toast q; struct sockaddr_in from; double t, wt; uint32_t done0, bad0; pid_t pid; } g_ft;
static int g_ftok;             // this game's checks: 0 not yet, 1 passed, -1 failed (no PH_CAP_TOAST)
static pid_t g_ftpid;          // the game g_ftok is for
static double g_ftlast = -1e9, g_ftchk;   // the last accepted post; the last check
static int g_ftblk;            // the feed block this game: 0 not checked, 1 ours, -1 not usable
static uint64_t g_ftmgr;       // the manager pointer last logged
static double g_ftswt = -1e9;  // the last time ft_tick looked for the switch files (once a second: phoned's loop can run every ms)
static int ft_switch(void) { return access(NOTOASTS, F_OK) != 0; }   // (checked when asked: cheap, and it can be flipped while the game runs)
static int ft_cap(void) { return g_ftok > 0 && g_ftblk >= 0 && g_ftpid == g_pid && g_pid > 0 && g_nt && (g_hmask >> H_PP & 1) && ft_switch(); }
static void ft_send(const struct ph_toast *q, const struct sockaddr_in *to, int st) {
    struct ph_toastack a; memset(&a, 0, sizeof a);
    a.h.type = PH_TOASTACK; a.h.ver = PH_VER; a.h.len = sizeof a; a.h.token = q->h.token; memcpy(a.h.slug, q->h.slug, sizeof a.h.slug);
    a.id = q->id; a.status = st; a.game = g_pid > 0 ? g_pid : 0;
    sendto(g_sock, &a, sizeof a, 0, (const struct sockaddr *)to, sizeof *to);
}
static int ft_block(void) {    // the feed block, checked once a game: zero or ours (FID)
    if (!g_ftblk) {
        static uint8_t b[FBLK_N];
        if (ctl_vm_writable(FREQ, FBLK_N) == 0 || dr(FREQ, b, FBLK_N)) { L("game toasts: the feed block %#llx isn't writable game memory: off this game", (unsigned long long)FREQ); return g_ftblk = -1; }
        uint32_t id; memcpy(&id, b + (FID - FREQ), 4);
        if (id != HOST_ID && !allz(b, FBLK_N)) { L("game toasts: the feed block isn't zero and isn't ours: off this game"); return g_ftblk = -1; }
        if (id == HOST_ID && rdw(FREQ) == 1) w32(FREQ, 0);   // (an earlier phoned's request: dropped)
        if (w32(FID, HOST_ID)) return 0;
        g_ftblk = 1;
    }
    return g_ftblk;
}
static int ft_check(double t) {   // this game's checks (read only): 1 passed, 0 not yet (asked again), -1 failed for this game
    int i, n = (int)(sizeof FT_SYMS / sizeof *FT_SYMS);
    for (i = 0; i < n; i++) if (!sym_matched(FT_SYMS[i].name, FT_SYMS[i].addr)) break;
    if (i < n) { if (!sym_done()) return 0; L("game toasts: %s isn't this game's (address table): off this game", FT_SYMS[i].name); return -1; }
    for (i = 0; i < (int)(sizeof FT_SITES / sizeof *FT_SITES); i++) { uint8_t b[16];
        if (prw(FT_SITES[i].at, b, 16, 0)) return 0;
        if (memcmp(b, FT_SITES[i].b, 16)) { L("game toasts: the game's own toast code differs at %#lx: off this game", (unsigned long)FT_SITES[i].at); return -1; } }
    uint64_t m = rq(FEED_MGRP); uint32_t ring[3] = {0}; uint64_t p[3] = {0};
    if (m != FEED_OBJ) { if (t - g_ftchk > 60 && m) { L("game toasts: feed manager %#lx isn't %#lx: off this game", (unsigned long)m, (unsigned long)FEED_OBJ); return -1; } return 0; }
    if (dr(m + 0x1488, ring, sizeof ring) || dr(m + 0x1498, p, 16) || dr(m + 0x14b8, p + 2, 8)) return 0;
    if (!ring[0] || ring[0] > 1024 || (ring[0] & (ring[0] - 1)) || !p[0] || !p[1] || !p[2]) {
        if (t - g_ftchk > 60) { L("game toasts: the feed manager isn't set up (ring %u, %#lx %#lx %#lx): off this game", ring[0], (unsigned long)p[0], (unsigned long)p[1], (unsigned long)p[2]); return -1; }
        return 0; }
    return 1;
}
static void ft_log_mgr(void) {   // read only, once per value per game: the manager pointer and its ring
    uint64_t m = rq(FEED_MGRP); if (m == g_ftmgr) return;
    g_ftmgr = m; uint32_t r[3] = {0}, ids = 0;
    if (m) { dr(m + 0x1488, r, sizeof r); dr(m + 0x14c0, &ids, 4); }
    L("game toasts: feed manager %#lx (%s; ring %u, %u/%u read/written, %u ids)%s", (unsigned long)m, m == FEED_OBJ ? "the expected object" : m ? "NOT the expected object" : "not set yet",
      r[0], r[1], r[2], ids, ft_switch() ? "" : ": posting off (phoned/no_toasts)");
}
#define FT_ICON_WAIT 6.0       // a toast for an app whose icon is on its way (just installed): held this long for it
static double g_ftnow;   // ft_tick's clock
static char g_fthold[24]; static double g_fthold_until;   // the app whose icon a toast shows: owntex.c keeps the icon until it's gone
static int ft_holds(const char *slug, double t) { return t < g_fthold_until && !strncmp(g_fthold, slug, sizeof g_fthold); }
static int ft_icon_soon(const char *slug, double age) {   // its home icon should be in shortly: worth holding the toast for
    if (!g_icons || age > FT_ICON_WAIT || !strcmp(slug, "fruitbasket")) return 0;
    for (int k = 0; k < NAPPS; k++) if (A[k].used && !strncmp(A[k].slug, slug, 24)) return ot_icon_pending(k);   // (registered: its screen, its pictures, then its icon)
    char p[160]; snprintf(p, sizeof p, FB_APPS "/%s/icon.bc7", slug);   // not yet: an app (not a payload) that was just installed, starting
    if (access(p, F_OK)) return 0;
    snprintf(p, sizeof p, FB_APPS "/%s/app.json", slug); char *j = fb_slurp(p, 8192, NULL); if (!j) return 0;
    int app = !strstr(j, "\"payload\"") && !strstr(j, "\"host\""); free(j); return app && age < 4;
}
static void ft_finish(int shown, const char *why) {   // the request is over (its answer went out when phoned took it)
    const char *k = g_ft.q.flags & PH_TOAST_HELP ? "help text" : "toast";
    if (shown) L("game toasts: %s for %s posted (id %u): %.0f ms after it was asked, %.0f ms in the game's hands", k, g_ft.q.h.slug, rdw(FRES), (g_ftnow - g_ft.t) * 1000, (g_ftnow - g_ft.wt) * 1000);
    else L("game toasts: %s for %s not shown: %s", k, g_ft.q.h.slug, why);
    g_ft.st = FT_FREE;
}
static void ft_request(const struct ph_toast *q, ssize_t n, const struct sockaddr_in *from, double t) {   // an app's PH_TOAST
    if (n < (ssize_t)sizeof *q) { struct ph_toast z; memset(&z, 0, sizeof z); memcpy(&z.h, &q->h, sizeof z.h); ft_send(&z, from, PH_TOAST_BAD); return; }
    if (g_ft.st != FT_FREE && g_ft.q.h.token == q->h.token && g_ft.q.id == q->id && g_ft.from.sin_port == from->sin_port) { ft_send(q, from, PH_TOAST_OK); return; }   // (asked again)
    struct ph_toast c = *q; c.text[0][PH_TOASTLEN - 1] = c.text[1][PH_TOASTLEN - 1] = 0;
    int help = (c.flags & PH_TOAST_HELP) != 0;
    if (help ? !c.text[0][0] : !c.text[0][0] && !c.text[1][0]) { ft_send(q, from, PH_TOAST_BAD); return; }
    if (!ft_switch()) { ft_send(q, from, PH_TOAST_OFF); return; }
    if (g_pid <= 0 || !g_nt || !(g_hmask >> H_PP & 1)) { ft_send(q, from, PH_TOAST_NOGAME); return; }
    if (g_ftpid == g_pid && (g_ftok < 0 || g_ftblk < 0)) { ft_send(q, from, PH_TOAST_OFF); return; }   // (failed for this game)
    if (g_ft.st != FT_FREE) { ft_send(q, from, PH_TOAST_BUSY); return; }
    if (t - g_ftlast < FT_GAP) { ft_send(q, from, PH_TOAST_LIMITED); return; }
    memset(&g_ft, 0, sizeof g_ft); g_ft.q = c; g_ft.from = *from; g_ft.t = t; g_ft.pid = g_pid; g_ft.st = FT_WAIT_; g_ftlast = t;
    if (!help) { memcpy(g_fthold, c.h.slug, sizeof g_fthold); g_fthold[sizeof g_fthold - 1] = 0; g_fthold_until = t + FT_WAIT + FT_ICON_WAIT; }   // (its icon stays: an app uninstalled says so as it stops)
    ft_send(q, from, PH_TOAST_OK);
}
// While the game holds a kind back it takes the item, draws none, and plays them all later (watching the TV, inspecting
// an item, other views that hide the HUD). Its feed manager has a word of the kinds it shows now, a bit each, at
// +0x14c4, and the same as a byte each from +0x1464; a toast is kind 12, help text 4. Recorded on 01.002.001 at the TV:
// both went to 0 for toasts on the way in and back to 1 on the way out, when the held ones played (FruitDabs 2.1). Read
// only, and only once this game's checks passed. Both have to say it; anything unreadable is "not held".
#define FEED_KINDS 0x14c4
#define FEED_SHOWN 0x1464
static int ft_held(int kind) {
    uint32_t kinds = 0; uint8_t shown = 1;
    if (g_ftok <= 0 || dr(FEED_OBJ + FEED_KINDS, &kinds, 4) || dr(FEED_OBJ + FEED_SHOWN + kind, &shown, 1)) return 0;
    return !(kinds >> kind & 1) && !shown;
}
// ... so a held one goes to the PS5's popup instead, now, never both (the game would play it later, out of time). The
// popup says which app: "<app>: <title>: <body>" (the title left out when it's the app's name). One per FT_POPUP_GAP
// from phoned; a request waits for it within FT_WAIT. Turned off with phoned/no_toast_popups.
#include "fbnotify.h"
#define NOPOPUPS PDIR "/no_toast_popups"
#define FT_POPUP_GAP 3.0
static double g_ftpop;
static int ft_popups(void) { return access(NOPOPUPS, F_OK) != 0; }
static int ft_popup(double t) {   // 0: not held (the game's toast), 1: done with the request (shown or dropped), -1: wait
    int help = (g_ft.q.flags & PH_TOAST_HELP) != 0;
    if (!ft_popups() || !ft_held(help ? 4 : 12)) return 0;
    if (t - g_ftpop < FT_POPUP_GAP) { if (t - g_ft.t > FT_WAIT) { L("game toasts: %s for %s held back by the game, and no popup free in time: not shown", help ? "help text" : "toast", g_ft.q.h.slug); g_ft.st = FT_FREE; } return -1; }
    const char *name = g_ft.q.h.slug;
    for (int k = 0; k < NAPPS; k++) if (A[k].used && !strncmp(A[k].slug, g_ft.q.h.slug, sizeof A[k].slug) && A[k].name[0]) { name = A[k].name; break; }
    const char *a = g_ft.q.text[0], *b = help ? "" : g_ft.q.text[1];
    char m[PH_TOASTLEN * 2 + 64];
    if (!strcmp(a, name)) a = "";
    if (*a && *b) snprintf(m, sizeof m, "%s: %s: %s", name, a, b);
    else snprintf(m, sizeof m, "%s: %s", name, *a ? a : b);
    int rc = fb_notify_send(m); g_ftpop = t;
    if (rc) { L("game toasts: %s for %s held back by the game, and the PS5 popup failed (%#x): not shown", help ? "help text" : "toast", g_ft.q.h.slug, rc); g_ft.st = FT_FREE; return 1; }
    L("game toasts: %s for %s went to a PS5 popup (the game holds them back now): %.0f ms after it was asked", help ? "help text" : "toast", g_ft.q.h.slug, (t - g_ft.t) * 1000);
    g_ft.st = FT_FREE; return 1;
}
static void ft_tick(double t) {
    g_ftnow = t;
    if (g_pid <= 0 || !g_cr3) { if (g_ft.st) ft_finish(0, "the game went away"); g_ftpid = 0; g_ftok = 0; g_ftblk = 0; g_ftmgr = 0; return; }
    if (g_ftpid != g_pid) { g_ftpid = g_pid; g_ftok = 0; g_ftblk = 0; g_ftmgr = 0; g_ftchk = t; g_ftswt = -1e9; }
    static double tl; if (t - tl >= 5) { tl = t; ft_log_mgr(); }
    if (!g_ftok && t - g_ftswt >= 1 && (g_ftswt = t, ft_switch())) { g_ftok = ft_check(t); if (g_ftok > 0) L("game toasts: checks passed (feed manager %#lx): on", (unsigned long)FEED_OBJ); }
    if (g_ft.st == FT_FREE) return;
    if (g_ft.pid != g_pid) { ft_finish(0, "the game changed"); return; }
    if (g_ft.st == FT_WAIT_) {
        if (ft_popup(t)) return;   // (held back by the game: a popup, now or once one is free)
        int ready = g_ftok > 0 && g_nt && (g_hmask >> H_PP & 1) && live() && g_nclive_on && t - g_nclive >= NC_SETTLE_S && ft_switch();
        if (!ready || ft_block() != 1 || rdw(FREQ)) {
            if (t - g_ft.t > FT_WAIT) ft_finish(0, g_ftok < 0 ? "off this game" : !ft_switch() ? "turned off" : "the game isn't in play (its phone not ready for 10 s)");
            else if (g_ftblk < 0 || g_ftok < 0) ft_finish(0, "off this game");
            return;
        }
        int help = (g_ft.q.flags & PH_TOAST_HELP) != 0;
        uint64_t ikey = 0; uint32_t imem = 0;   // the toast's picture: the app's home icon, else FruitBasket's, else none
        if (!help && !ot_icon(g_ft.q.h.slug, &ikey, &imem)) {
            if (ft_icon_soon(g_ft.q.h.slug, t - g_ft.t)) return;   // (just installed: its icon is a second or two away)
            ot_icon("fruitbasket", &ikey, &imem); }
        float dur = g_ft.q.duration_ms ? g_ft.q.duration_ms / 1000.0f : 5.0f; if (dur > 30) dur = 30;
        if (!help) g_fthold_until = t + dur + 2;
        uint32_t fd; memcpy(&fd, &dur, 4); uint8_t txt[0x200]; memset(txt, 0, sizeof txt);
        memcpy(txt, g_ft.q.text[0], PH_TOASTLEN - 1); if (!help) memcpy(txt + 0x100, g_ft.q.text[1], PH_TOASTLEN - 1);
        g_ft.done0 = rdw(FDONE); g_ft.bad0 = rdw(FBAD);
        if (w64(FPIC, 0) || w64(FTXD, ikey) || w32(FTXN, imem)) { ft_finish(0, "writing the request failed"); return; }
        if (w32(FKIND, help ? 4 : 12) || w32(FDUR, fd) || w32(FCAT, help ? 0 : FT_CAT_GENERAL) || w64(FMGR, FEED_OBJ) || w32(FRES, 0) ||
            dw(FTXT, txt, sizeof txt) || w32(FREQ, 1)) { ft_finish(0, "writing the request failed"); return; }
        g_ft.st = FT_RUN; g_ft.wt = t; return;
    }
    uint32_t q = rdw(FREQ), done = rdw(FDONE);
    if (g_ft.st == FT_RUN) {
        if (q == 0 && done != g_ft.done0) { uint32_t id = rdw(FRES);
            ft_finish(id != 0, rdw(FBAD) != g_ft.bad0 ? "refused before the game saw it (the feed manager changed, or no memory)" : "the game's feed refused it"); return; }
        if (q == 1 && t - g_ft.wt > FT_TAKE) { w32(FREQ, 0); g_ft.st = FT_SETTLE_; g_ft.wt = t; return; }   // (withdrawn: the hook may have just taken it)
        if (q != 1 && t - g_ft.wt > 10) { static double said; if (t - said > 60) { said = t; L("game toasts: the always-on hook has held a request for %.0f s", t - g_ft.wt); } }
        return;
    }
    if (g_ft.st == FT_SETTLE_ && t - g_ft.wt > FT_SETTLE && q == 0) {
        if (done != g_ft.done0) ft_finish(rdw(FRES) != 0, "the game's feed refused it");
        else ft_finish(0, "the always-on hook didn't take it in time");
    }
}
static void fpage_tick(double t) {   // two writes: FPAGE_NONE, then (once that one went out) the page
    if (g_ftime < 0 || t < g_ftime) return;
    if (g_active < 0 || !A[g_active].single) { g_ftime = -1; return; }
    if (!g_fphase) { set_int(9, FPAGE_NONE); g_fphase = 1; return; }
    if (!applied(9)) return;            // (FPAGE_NONE not in the game yet)
    g_ftime = -1; g_fphase = 0; set_int(9, g_vpage); L("focus page %d (%s)", g_vpage, A[g_active].slug);
}
static void vpage_reset(void) { g_vpage = g_vtab = 0; g_ontab = 0; vpage_force(); }   // an app opens on page 0
static void focus_loaded(void) {   // a screen or page just loaded: we are in an app; a held grid focus was the bounce
    if (g_held) { g_held = 0; L("grid focus %08x during a page load (%.0f ms after it): ignored", g_hold4[2], (phone_now() - g_holdt) * 1000); }
    g_inapp = 1;
}
static void focus_tick(double t) {  // a held grid focus with no load after it: the home screen is really up
    if (g_held && t - g_holdt > g_holdfor) { g_held = 0; grid_focus(g_hold4); }
}
static int pages_event(uint32_t e4[4]) {   // home screen pages: a page-2 tile's focus (as its app's grid focus), L1 / R1
    if (!g_pglayout || g_pgst != 6) return 0;
    int s = hp_focus_slot(e4, EV_FOCUS, PG_FOCUS_HASH);
    if (s >= 0) {
        if (g_pgpage == 1) return 1;   // late focus from a now hidden tile
        int k = pg_tiles()[s];
        if (k < 0 || !A[k].used) { L("pages: page %d tile %d focused, no app in it", g_pgpage, s); return 1; }
        pg_pos_set(hp_pos(s, pg_ntiles()));
        L("pages: page %d tile %d: %s", g_pgpage, s, A[k].slug); e4[2] = A[k].id; return 0;   // (then as a grid focus on its icon)
    }
    static double tdup; static uint32_t kdup;   // each press comes again right after, without our hash (the game's page
    if ((e4[1] == TAB_L1 || e4[1] == TAB_R1) && e4[2] != PG_TAB_HASH && e4[3] != PG_TAB_HASH && e4[1] == kdup && phone_now() - tdup < 0.3) { kdup = 0; return 1; }   // hotkey): swallowed
    int d = hp_tab(e4, PG_TAB_HASH, TAB_L1, TAB_R1);
    if (d) { kdup = e4[1]; tdup = phone_now(); }
    if (!d || !g_pgrun || pg_count() < 2) return d != 0;   // (no page 2: nothing to flip; ours are never an app's tab keys)
    pages_go(d, 0, d > 0 ? "R1" : "L1");
    return 1;
}
// phoned/log_events (checked every 2 s): every CELLPHONE event, named where known, with the focus state: which Cross
// fired (the game's LaunchFocusedApp, a widget's own select) and which focus came before it
#define EVLOG PDIR "/log_events"
static const char *ev_name(uint32_t h) {
    switch (h) {
    case EV_FOCUS: return "focus"; case 0xda4d50f6u: return "focus-lost"; case 0xb841988cu: return "select";
    case 0xe15de0a1u: return "LaunchFocusedApp"; case 0xf17981d3u: return "SELECT_WIDGET"; case 0: return "0";
    case TAB_L1: return "L1"; case TAB_R1: return "R1";
    default: return NULL; }
}
static void ev_log(const uint32_t e4[4]) {
    static double tc; static int on; double t = phone_now();
    if (t - tc > 2) { tc = t; on = access(EVLOG, F_OK) == 0; }
    if (!on) return;
    char n[3][24];
    for (int i = 0; i < 3; i++) { const char *s = ev_name(e4[i + 1]); if (s) snprintf(n[i], sizeof n[i], "%s", s); else snprintf(n[i], sizeof n[i], "%08x", e4[i + 1]); }
    L("ev .%03.0f [%s %s %s] focus=%d active=%s page=%d inapp=%d home=%d fidx=%d", ms(), n[0], n[1], n[2], g_focus,
      g_active >= 0 ? A[g_active].slug : "-", g_pgpage, g_inapp, g_homeup, g_gfobj ? (int32_t)rdw(g_gfobj + g_gfoff) : -99);
}
static void on_event(uint32_t e4[4]) {
    ev_log(e4);
    if (!g_phoneseen) { g_phoneseen = 1; g_inapp = 0; g_open_t = phone_now(); }   // the first phone event: in an app only if this event says so (one
                                                         // a takeover kept would flash on screen as the phone opens on home)
    if (pages_event(e4)) return;
    if (e4[1] == EV_FOCUS && e4[2] == CARD_CTL_FOCUS_HASH) { g_cardctl = 1; e4[2] = CARD_FOCUS_HASH; }   // a card control: as the card's own focus (card_owner)
    // ui.page_link: focusing a tab / About posts PAGE_<n>: the next load of the app screen (Cross follows the reload link)
    // shows page n
    for (int n = 0; n < (g_active >= 0 && A[g_active].single ? NVPAGES : NPAGES); n++) if (g_active >= 0 && (e4[1] == PAGE_HASH[n] || e4[2] == PAGE_HASH[n] || e4[3] == PAGE_HASH[n])) {
        if (g_held) { g_held = 0; L("grid focus %08x before a page focus: ignored", g_hold4[2]); }
        if (A[g_active].single) { g_inapp = 1; vpage_set(n, "Cross / Circle"); return; }
        // (Home / this page: L1 / R1's next page stays armed; a page posted by Cross (ui open_page: a details page) comes
        // again after a load re-armed L1 / R1's page, so that page is armed again)
        g_inapp = 1; if (g_page != n || (n > 0 && n != g_onpage && g_armed != n)) { g_page = n; page_arm(g_active, n > 0 && n != g_onpage ? n : tab_next(g_active, g_onpage)); } return; }
    if (g_active >= 0 && A[g_active].single && (e4[1] == PAGE_UP_HASH || e4[2] == PAGE_UP_HASH || e4[3] == PAGE_UP_HASH)) {
        g_inapp = 1; vpage_set(g_vtab, "Circle: its tab"); return; }
    if (g_active >= 0 && A[g_active].single && A[g_active].tab_keys && (e4[1] == TAB_L1 || e4[1] == TAB_R1)) {   // its own tabs: it switches
        g_inapp = 1; L("%s to %s", e4[1] == TAB_R1 ? "R1" : "L1", A[g_active].slug); send_event(&A[g_active], PH_EV_TAB_KEY + (e4[1] == TAB_R1)); return; }
    if (g_active >= 0 && A[g_active].single && A[g_active].tabs && (e4[1] == TAB_L1 || e4[1] == TAB_R1)) {
        int t = A[g_active].tabs, c = g_vpage < t ? g_vpage : g_vtab;   // (a sub-page: from its last tab)
        g_inapp = 1; vpage_set(e4[1] == TAB_R1 ? (c + 1) % t : (c + t - 1) % t, e4[1] == TAB_R1 ? "R1" : "L1"); return; }
    // a list row's Cross / focus (ui.list_view: fixed hashes, never a grid focus)
    if (rows_event(e4)) { g_ontab = 0; if (g_held) { g_held = 0; L("grid focus %08x before a list row's event: ignored", g_hold4[2]); } g_inapp = 1; return; }
    // the selector on a tab (ui.tab_link) or another page link: where a page opened next puts it (vpage_set)
    { static uint32_t tabf, linkf; if (!tabf) { tabf = joaat("fb_tabf"); linkf = joaat("fb_linkf"); }
      if (e4[1] == EV_FOCUS && g_active >= 0 && (e4[2] == tabf || e4[2] == linkf)) { g_ontab = e4[2] == tabf; g_inapp = 1;
          if (g_held) { g_held = 0; L("grid focus %08x before a link's focus: ignored", g_hold4[2]); } return; } }
    // an app's own focus event (ui uiFocusedScriptEventBehavior, e.g. FruitBasket's rows) comes as EV_FOCUS too, its hash
    // where a grid focus has the app id: the active app's, not the grid's
    if (e4[1] == EV_FOCUS && g_active >= 0) for (int i = 0; i < A[g_active].nev; i++) if (e4[2] == A[g_active].ev[i]) {
        if (g_held) { g_held = 0; L("grid focus %08x before an app's focus event: ignored", g_hold4[2]); }
        g_inapp = 1; L("focus: %s event %d", A[g_active].slug, i); send_event(&A[g_active], i); return; }
    if (e4[1] == EV_FOCUS) {
        // back to page 0 from page n (Home / the first tab): main is kept loaded, so no load follows that bounce
        if (g_inapp && g_onpage > 0 && g_page == 0) { g_onpage = 0; L("grid focus %08x: back to page 0, ignored", e4[2]);
            if (g_active >= 0) send_event(&A[g_active], PH_EV_PAGE); return; }
        // in an app, only a re-post of the icon the app was opened from can be a bounce; any other icon is the user on the
        // home grid (the app was left: no event says so), applied as on the home grid
        if (g_inapp && e4[2] != g_lastgrid) { g_inapp = 0; g_onpage = 0; L("grid focus %08x: the app was left", e4[2]); if (g_armed > 0) page_arm(-1, 0); }
        L("grid focus %08x at .%03.0f%s", e4[2], ms(), g_inapp ? " (in an app)" : "");
        if (g_held && !g_inapp) L("grid focus %08x replaced before it applied", g_hold4[2]);
        // on the home grid: at once (Cross can follow the focus within 100 ms; a held focus opened the app focused before)
        if (!g_inapp) { g_held = 0; grid_focus(e4); return; }
        memcpy(g_hold4, e4, 16); g_held = 1; g_holdt = phone_now(); g_holdfor = HOLD_S; return;
    }
    if (g_card >= 0 && (e4[1] == CARD_OPEN_HASH || e4[2] == CARD_OPEN_HASH || e4[3] == CARD_OPEN_HASH)) {   // Triangle: the card
        set_active(g_card); screen_switch(g_card); vpage_reset(); L("Triangle: %s", A[g_card].slug); return; }                // app's screen, now
    for (int j = 0; j < 3; j++) if (g_card >= 0 && (e4[1] == CARD_EV_HASH[j] || e4[2] == CARD_EV_HASH[j] || e4[3] == CARD_EV_HASH[j])) {
        if (g_cardctl && !g_cardown) { L("card button %d ignored: the selector is on the home screen, not the card (a control left lit)", j); return; }
        L("card button %d -> %s", j, A[g_card].slug); send_event(&A[g_card], PH_EV_CARD + j); return; }
    for (int pass = 0; pass < 2; pass++)    // a button event: the active app first, then any app that has it
        for (int k = 0; k < NAPPS; k++) {
            if (!A[k].used || (pass == 0) != (k == g_active)) continue;
            for (int i = 0; i < A[k].nev; i++) if (e4[1] == A[k].ev[i] || e4[2] == A[k].ev[i] || e4[3] == A[k].ev[i]) {
                // ui.adjustable: Left / Right (the PHONE input context's DataAdjustableHorizontal, -1 / +1) post the
                // row's event with the step in another word: a negative step reaches the app as PH_EV_LEFT | i
                int neg = 0; for (int w = 1; w < 4; w++) if (e4[w] != A[k].ev[i] && (int32_t)e4[w] < 0 && (int32_t)e4[w] >= -16) neg = 1;
                L("event %08x -> %s #%d%s [%08x %08x %08x]", A[k].ev[i], A[k].slug, i, neg ? " (left)" : "", e4[1], e4[2], e4[3]);
                send_event(&A[k], neg ? PH_EV_LEFT | i : i); return; }
        }
}

// ---- installed apps: autostart + restart ----
#define LOADER_PORT 9021
#define LAUNCH_TRIES 3
#define LAUNCH_GAP 20.0       // seconds between launches of one app (it registers within ~1 s of starting)
static struct launch { char slug[24]; int tries, stopped, want, parked, upd, oldctl; double last, wantt, updt; pid_t game; long long cm, cs, sm, ss, si, sc; int cres, pin; char was[65], now[65]; } g_ln[32];   // sm/ss/si/sc: the app.elf (mtime, size, inode, ctime) when it stopped, sm -1: gone since; pin: that app.elf held open (fd + 1, 0: none)   // upd: payload_update's state; cm/cs/cres: the app.elf last checked (mtime, size) and the answer   // parked: a boot payload waiting for the game to close   // want: switched on (<dir>/start)
static int launch_failures(struct cap_note *n, int max) {   // apps whose launches gave up (phoned/capacity: failed)
    int c = 0;
    for (int i = 0; i < 32 && c < max; i++) if (g_ln[i].slug[0] && g_ln[i].tries >= LAUNCH_TRIES && !g_ln[i].stopped && !app_run(g_ln[i].slug)) {
        char p[160]; struct stat st; snprintf(p, sizeof p, FB_APPS "/%s/disabled", g_ln[i].slug);
        if (!stat(p, &st)) continue;   // (switched off: the store says so itself)
        snprintf(p, sizeof p, FB_APPS "/%s/app.json", g_ln[i].slug); char kind[16] = ""; char *j = fb_slurp(p, 8192, NULL); fb_json_str(j, "kind", kind, sizeof kind); free(j);
        if (!strcmp(kind, "payload")) continue;   // (payloads never register)
        memset(&n[c], 0, sizeof n[c]); memcpy(n[c].slug, g_ln[i].slug, 24); n[c].slug[23] = 0; strcpy(n[c].state, "failed"); n[c].why = CAP_WHY_NONE; c++; }
    return c;
}
static struct launch *launch_get(const char *slug) {
    for (int i = 0; i < 32; i++) if (g_ln[i].slug[0] && !strncmp(g_ln[i].slug, slug, 24)) return &g_ln[i];
    for (int i = 0; i < 32; i++) if (!g_ln[i].slug[0]) { strncpy(g_ln[i].slug, slug, 23); return &g_ln[i]; }
    return NULL;
}
// An app that stopped itself stays stopped until its app.elf changes: uninstalled and installed again while full (the
// store can't start it then and leaves it to us), or updated. Any of mtime, size, inode or ctime changing counts, and so
// does the file going away while stopped (seen every 2 s). The old app.elf is held open while stopped: its inode can't
// be freed and handed to the new file (ext4 does that), so a same-size build installed within the same second still counts.
static void launch_unpin(struct launch *l) { if (l->pin) close(l->pin - 1); l->pin = 0; }
static void launch_seen(struct launch *l) {   // records the stopped app's app.elf
    char p[160]; struct stat st; snprintf(p, sizeof p, FB_APPS "/%s/app.elf", l->slug); launch_unpin(l);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || fstat(fd, &st)) { if (fd >= 0) close(fd); l->sm = l->ss = l->si = l->sc = -1; return; }
    l->pin = fd + 1; l->sm = st.st_mtime; l->ss = st.st_size; l->si = (long long)st.st_ino; l->sc = st.st_ctime;
}
static int launch_reinstalled(const struct launch *l, const struct stat *st) {
    return l->sm < 0 || st->st_mtime != l->sm || st->st_size != l->ss || (long long)st->st_ino != l->si || st->st_ctime != l->sc;
}
static char g_restart[24];   // an app told to stop only to be restarted (the FruitBasket app replaced by store_ensure)
static void launch_note(const char *slug, int stopped) {
    struct launch *l = launch_get(slug); if (!l) return;
    if (stopped && !strcmp(slug, g_restart)) { stopped = 0; g_restart[0] = 0; l->tries = 0; L("app %s: restarting with the new build", slug); }
    l->stopped = stopped;
    if (stopped) launch_seen(l); else launch_unpin(l);   // (an install after this starts it again)
}
static int elf_send(const char *path) {    // to the ELF loader, as tools/send.py does
    if (phone_now() < g_quiet) return -5;   // (Rest Mode: rest_tick)
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = n > 0 && n < (64 << 20) ? malloc(n) : NULL; int ok = b && fread(b, 1, n, f) == (size_t)n; fclose(f);
    if (!ok) { free(b); return -2; }
    int s = socket(AF_INET, SOCK_STREAM, 0); struct timeval tv = {5, 0};
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(LOADER_PORT); a.sin_addr.s_addr = htonl(0x7f000001);
    int r = s < 0 || connect(s, (struct sockaddr *)&a, sizeof a) ? -3 : 0;
    for (long o = 0; !r && o < n; ) { ssize_t w = write(s, b + o, n - o); if (w <= 0) r = -4; else o += w; }
    if (s >= 0) close(s); free(b); return r;
}
// FruitBasket's Start (0.3.0): its <dir>/start on an app that stopped, or whose launches gave up, launches it again (or
// it waits for a slot). Payloads keep their own handling of the same file (apps_launch, payload_once), which removes it.
static void launch_wake(void) {
    for (int i = 0; i < 32; i++) {
        struct launch *l = &g_ln[i]; if (!l->slug[0] || (!l->stopped && l->tries < LAUNCH_TRIES)) continue;
        char p[160]; struct stat st; snprintf(p, sizeof p, FB_APPS "/%s/start", l->slug); if (stat(p, &st)) continue;
        snprintf(p, sizeof p, FB_APPS "/%s/app.json", l->slug); char kind[16] = ""; char *j = fb_slurp(p, 8192, NULL); fb_json_str(j, "kind", kind, sizeof kind); free(j);
        if (!strcmp(kind, "payload")) continue;
        L("app %s: started from FruitBasket (it was %s)", l->slug, l->stopped ? "stopped" : "given up on");
        l->stopped = 0; l->tries = 0; l->last = 0;
    }
}
// Installed apps that stopped and stay stopped (phoned/capacity: stopped): FruitBasket shows Start for them
static int launch_dormant(struct cap_note *n, int max) {
    int c = 0;
    for (int i = 0; i < 32 && c < max; i++) if (g_ln[i].slug[0] && g_ln[i].stopped && !app_run(g_ln[i].slug) && strcmp(g_ln[i].slug, APP_FB)) {
        char p[160]; struct stat st; snprintf(p, sizeof p, FB_APPS "/%s/app.elf", g_ln[i].slug);
        if (stat(p, &st)) continue;   // (uninstalled)
        snprintf(p, sizeof p, FB_APPS "/%s/disabled", g_ln[i].slug); if (!stat(p, &st)) continue;
        snprintf(p, sizeof p, FB_APPS "/%s/app.json", g_ln[i].slug); char kind[16] = ""; char *j = fb_slurp(p, 8192, NULL); fb_json_str(j, "kind", kind, sizeof kind); free(j);
        if (!strcmp(kind, "payload")) continue;   // (payloads have their own switch)
        memset(&n[c], 0, sizeof n[c]); memcpy(n[c].slug, g_ln[i].slug, 24); n[c].slug[23] = 0; strcpy(n[c].state, "stopped"); n[c].why = CAP_WHY_NONE; c++; }
    return c;
}

// ---- crash guard ----
// A game that crashed can leave the console unstable: the next session we hook (or a payload we start in it) has taken
// the whole console down. So after GUARD_AFTER crashed sessions in a row (a game dump appeared for a game we hooked, with
// no clean session between), phoned hooks nothing and starts no game payloads until the console reboots. A session that
// ends without a dump resets the count. GUARD holds "<boot time> <crashes in a row>" (phoned is re-sent often);
// <PDIR>/unguard or a reboot clears it.
// The dump is DUMPS/PPSA38500_<epoch>, made when the game crashes (it lives ~5 s more) and deleted by Crash Report
// ~3 s after it's gone: it is polled every 2 s while the hooked game runs, and for 10 s after.
#define DUMPS "/user/devlog/system/sce_coredumps.0"
#define GUARD PDIR "/crashed"
#define GUARD_AFTER 2
static int g_guard, g_crashes; static time_t g_twfrom, g_twatch;   // the session's start; dumps since g_twfrom are looked for until g_twatch
static int dump_since(time_t t, char *name, size_t n) {
    DIR *d = opendir(DUMPS); if (!d) { static int said; if (!said++) L("crash guard: can't read %s", DUMPS); return 0; }
    struct dirent *e; struct stat st; char p[512]; int hit = 0;
    while (!hit && (e = readdir(d))) {
        if (strncmp(e->d_name, "PPSA", 4)) continue;
        snprintf(p, sizeof p, "%s/%s", DUMPS, e->d_name);
        if (!stat(p, &st) && st.st_mtime >= t) { hit = 1; snprintf(name, n, "%s", e->d_name); }
    }
    closedir(d); return hit;
}
static void guard_save(void) {
    if (!g_crashes) { unlink(GUARD); return; }
    char b[48]; int n = snprintf(b, sizeof b, "%ld %d\n", fb_boot_time(), g_crashes); fb_put(GUARD, b, (size_t)n);
}
static void guard_load(void) {   // (an older phoned's file: "<boot time>" alone, written on its first crash: one crash)
    char *b = fb_slurp(GUARD, 48, NULL); long was = 0; int c = 0; if (b) { char *e = NULL; was = strtol(b, &e, 10); c = e && *e == ' ' ? atoi(e + 1) : 1; } free(b);
    if (!was || labs(was - fb_boot_time()) >= 30) { unlink(GUARD); return; }
    g_crashes = c;
    if (c >= GUARD_AFTER) { g_guard = 1; L("crash guard: on (%d game crashes in a row this boot): reboot to hook the game again", c); }
    else L("crash guard: %d game crash(es) in a row this boot (on at %d)", c, GUARD_AFTER);
}
static void guard_check(void) {
    if (g_guard || !g_twatch) return;
    char name[256];
    if (dump_since(g_twfrom - 2, name, sizeof name)) {
        g_twatch = 0; g_crashes++; guard_save();
        if (g_crashes >= GUARD_AFTER) { g_guard = 1; L("crash guard: the game crashed again (dump %s, %d in a row): no hooks or game payloads until the console reboots", name, g_crashes); }
        else L("crash guard: the game crashed (dump %s, %d in a row): the next game is still hooked; on at %d", name, g_crashes, GUARD_AFTER);
    } else if (time(NULL) > g_twatch) { g_twatch = 0; if (g_crashes) { g_crashes = 0; guard_save(); L("crash guard: a clean session: the crash count is reset"); } }
}
static void guard_tick(double t) {
    static double tl; if (t - tl < 2) return; tl = t;
    if (phone_trigger("unguard")) { g_guard = 0; g_crashes = 0; g_twatch = 0; unlink(GUARD); L("crash guard: lifted (unguard)"); }
    guard_check();
}

// A payload (app.json "kind": "payload", e.g. a radio or MVFG): it never registers with us, so it is not retried, and
// it is not sent while its "running" checks (repo Running:, fbutil.h fb_running) find it already running.
// app.json "start": "boot" - once a console boot, and only while the game isn't running (MVFG: its launcher must be
// resident before the game starts); "game" - once for each game session (a radio that attaches to one game process;
// it keeps a single instance itself); else once a boot, whenever. <dir>/booted holds the boot time it was started in
// (phoned itself is re-sent often).
// An update: a payload's app.elf changed while its old copy runs (a store install, a copy over FTP). The old copy is
// replaced once the game isn't running (the user gets a PS5 notice to close it), or at once with "update": "live" (a
// payload that's fine being swapped mid-game: per "stop" if it has one, else the new build retires the old one itself):
// app.json "update": "takeover" - the new build is just sent (it retires the old
// one itself: ps5-mvfg's launcher, whose armed launch injector must not be killed); else "stop": "kill" ends it by its
// running name, "clean" asks it through <dir>/stop; once it's gone the new one is sent ("game": with the next game).
// No "stop" or "update": it can't be replaced, it starts after a restart. <dir>/started (fbutil.h fb_started_put) holds
// the file last sent; with none (an older phoned, or sent by hand), an app.elf newer than <dir>/booted counts as changed.
#include "fbnotify.h"
static void notify(const char *msg) { fb_notify_send(msg); L("notified: %s", msg); }
#define UPD_WAIT 20.0   // seconds for the old copy to end
enum { UPD_NONE, UPD_ENDING, UPD_GAME, UPD_STUCK, UPD_NEVER };
static int file_sha(const char *path, char h[65]) {
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    struct sha256 s; sha256_init(&s); static unsigned char b[1 << 16]; size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) sha256_update(&s, b, n);
    fclose(f); sha256_hex(&s, h); return 0;
}
static void payload_started(const char *slug, const char *elf) {   // after a send: its <dir>/started
    char d[160], h[65] = ""; snprintf(d, sizeof d, FB_APPS "/%s", slug); file_sha(elf, h); fb_started_put(d, elf, h);
}
static int payload_changed(const char *slug, const char *elf, struct launch *l) {   // 1: app.elf isn't the file last sent (l->was, l->now: their shas)
    struct stat st; char p[256]; if (stat(elf, &st)) return 0;
    if (st.st_mtime == l->cm && st.st_size == l->cs) return l->cres;   // (checked before: not hashed again)
    l->cm = st.st_mtime; l->cs = st.st_size; l->cres = 0;
    snprintf(p, sizeof p, FB_APPS "/%s/started", slug); char *b = fb_slurp(p, 160, NULL);
    if (b) {
        long long m = 0, z = 0; char was[65] = ""; sscanf(b, "%lld %lld %64s", &m, &z, was); free(b);
        if (m == st.st_mtime && z == st.st_size) return 0;
        if (file_sha(elf, l->now)) return 0;
        if (!strcmp(was, l->now)) { payload_started(slug, elf); return 0; }   // (touched, not changed)
        snprintf(l->was, sizeof l->was, "%s", was);
    } else {
        struct stat bs; snprintf(p, sizeof p, FB_APPS "/%s/booted", slug);
        if (stat(p, &bs) || st.st_mtime <= bs.st_mtime + 2) return 0;
        snprintf(l->was, sizeof l->was, "?"); file_sha(elf, l->now);
    }
    return l->cres = 1;
}
// 1: handled (the caller sends nothing now); 0: carry on as usual
static int payload_update(const char *slug, const char *name, const char *elf, const char *start, const char *stop, const char *upd, const char *run, int busy, struct launch *l) {
    char p[256];
    // an old copy that wouldn't stop (or couldn't be asked) has ended after all (killed, crashed): the new build starts
    // now, as after a clean stop (a live one even mid-game; else once the game is closed)
    if ((l->upd == UPD_STUCK || l->upd == UPD_NEVER) && !busy && (!strcmp(upd, "live") || g_pid <= 0)) l->upd = UPD_ENDING;
    if (l->upd == UPD_ENDING) {
        if (busy) {
            if (phone_now() - l->updt < UPD_WAIT) return 1;
            L("payload %s: the old copy didn't end in %.0f s: the new build starts after a restart", slug, UPD_WAIT); l->upd = UPD_STUCK; return 1;
        }
        snprintf(p, sizeof p, FB_APPS "/%s/stop", slug); unlink(p);
        l->upd = UPD_NONE;
        l->cm = 0;   // (app.elf is checked again: payload_once's send records it as started)
        if (!strcmp(start, "game")) { L("payload %s: the old copy ended: the new build starts %s", slug, g_pid > 0 ? "now" : "with the next game"); l->game = 0; return 1; }
        int r = elf_send(elf); L("payload %s: %s (sha %.8s -> %.8s)", slug, r ? "update: launch failed" : "updated, restarted", l->was, l->now);
        if (!r) { payload_started(slug, elf); char t[32]; int n = snprintf(t, sizeof t, "%ld\n", fb_boot_time()); snprintf(p, sizeof p, FB_APPS "/%s/booted", slug); fb_put(p, t, (size_t)n); }
        l->tries = 1; l->cm = 0; return 1;
    }
    if (!busy || l->upd == UPD_STUCK || l->upd == UPD_NEVER || !payload_changed(slug, elf, l)) return 0;
    int live = !strcmp(upd, "live"), kill_ = !strcmp(stop, "kill"), clean = !strcmp(stop, "clean"), take = !strcmp(upd, "takeover") || (live && !kill_ && !clean);
    char msg[128];
    if (!take && !kill_ && !clean) {
        L("payload %s: a new build is installed (sha %.8s -> %.8s); it can't be stopped (no \"stop\" in app.json): it starts the next time it's sent", slug, l->was, l->now); l->upd = UPD_NEVER; return 0;   // (no notice: nothing the player can do)
    }
    if (g_pid > 0 && !live) {
        if (l->upd != UPD_GAME) {
            L("payload %s: a new build is installed (sha %.8s -> %.8s): it replaces the running one once the game closes", slug, l->was, l->now);
            snprintf(msg, sizeof msg, "%s updated: close the game to finish the update", name); notify(msg);
        }
        l->upd = UPD_GAME; return 0;
    }
    if (take) {
        int r = elf_send(elf); L("payload %s: %s (sha %.8s -> %.8s): the new build takes over from the old one", slug, r ? "update: launch failed" : "updated", l->was, l->now);
        if (!r) { payload_started(slug, elf); char t[32]; int n = snprintf(t, sizeof t, "%ld\n", fb_boot_time()); snprintf(p, sizeof p, FB_APPS "/%s/booted", slug); fb_put(p, t, (size_t)n); }
        l->upd = r ? UPD_STUCK : UPD_NONE; l->tries = 1; l->cm = 0; return 1;
    }
    if (kill_) { int n = fb_kill(run); L("payload %s: a new build is installed (sha %.8s -> %.8s): ended the old copy (%d process%s)", slug, l->was, l->now, n, n == 1 ? "" : "es"); }
    else { snprintf(p, sizeof p, FB_APPS "/%s/stop", slug); FILE *f = fopen(p, "w"); if (f) fclose(f); L("payload %s: a new build is installed (sha %.8s -> %.8s): asked the old copy to stop", slug, l->was, l->now); }
    l->upd = UPD_ENDING; l->updt = phone_now(); return 1;
}
static int payload_once(const char *slug, const char *elf, struct launch *l) {
    char p[256], kind[16] = "", start[8] = "", run[256] = "", stop[8] = "", upd[12] = "", name[48] = ""; snprintf(p, sizeof p, FB_APPS "/%s/app.json", slug);
    char *j = fb_slurp(p, 8192, NULL); fb_json_str(j, "kind", kind, sizeof kind); fb_json_str(j, "start", start, sizeof start); fb_json_str(j, "name", name, sizeof name);
    if (!name[0]) snprintf(name, sizeof name, "%s", slug);
    fb_json_str(j, "running", run, sizeof run); fb_json_str(j, "stop", stop, sizeof stop); fb_json_str(j, "update", upd, sizeof upd); free(j);
    if (strcmp(kind, "payload")) return 0;
    // (switched on while the copy switched off still exits: its check still finds it - tried again for 20 s)
    int busy = fb_running(run), wait = busy && l->want && phone_now() - l->wantt < 20;
    if (!wait && payload_update(slug, name, elf, start, stop, upd, run, busy, l)) return 1;
    if (!strcmp(start, "game")) {
        if (g_pid <= 0 || l->game == g_pid || g_guard || wait) return 1;
        l->game = g_pid; l->want = 0;
        if (busy) { L("payload %s: already running (%s): not sent again", slug, run); return 1; }
        snprintf(p, sizeof p, FB_APPS "/%s/stop", slug); unlink(p);   // (left for an older copy)
        int r = elf_send(elf); L("payload %s: %s for game %d", slug, r ? "launch failed" : "started", (int)g_pid); if (!r) { payload_started(slug, elf); l->cm = 0; } return 1;
    }
    if (wait || (l->tries && !l->want)) return 1;
    char rest[256]; snprintf(rest, sizeof rest, FB_APPS "/%s/rested", slug);   // (ended for Rest Mode in mid-game: a "live" one comes back in it)
    if (!strcmp(start, "boot") && g_pid > 0 && (strcmp(upd, "live") || access(rest, F_OK))) { if (!l->parked) L("payload %s: the game is running, starts once it closes", slug); l->parked = 1; return 1; }   // (before the next game: not mid-game)
    l->parked = 0; if (strcmp(upd, "live")) unlink(rest);   // (a "live" one takes it itself: audiod.c)
    snprintf(p, sizeof p, FB_APPS "/%s/booted", slug); char *b = fb_slurp(p, 32, NULL); long was = b ? atol(b) : 0; free(b);
    long now = fb_boot_time(); l->tries = 1;
    if (was && labs(was - now) < 30 && !l->want) { L("payload %s: already started this boot", slug); return 1; }
    l->want = 0;
    if (busy) { L("payload %s: already running (%s): not sent again", slug, run); return 1; }   // (sent by hand, or before this phoned)
    snprintf(p, sizeof p, FB_APPS "/%s/stop", slug); unlink(p);   // (a stop file left for an older copy: not for this one)
    snprintf(p, sizeof p, FB_APPS "/%s/booted", slug);
    int r = elf_send(elf); L("payload %s: %s", slug, r ? "launch failed" : "started (once a boot)");
    if (!r) { char t[32]; int n = snprintf(t, sizeof t, "%ld\n", now); fb_put(p, t, (size_t)n); payload_started(slug, elf); }
    return 1;
}
// FruityMusic's radio and PedSwitcher write phoned's native-call block themselves. Before these versions they wrote it
// at its old fixed place (0xE7C2000), which is the game's own table (issue #8): an older one isn't started, and a copy
// still running is asked to end (the radio payload through its stop file, the app through its owner token, client.c).
// Their newer builds find the block through phoned/ctl (fbutil.h fb_ctl).
static const struct { const char *slug, *min, *name; } CTL_MIN[] = {
    {"fruityfish_radio", "0.2.3", "FruityMusic"}, {"pedswap", "0.1.2", "PedSwitcher"} };
static int ctl_too_old(const char *slug, struct launch *l) {   // 1: not started (and retired if it runs)
    const char *min = NULL, *name = NULL;
    for (size_t i = 0; i < sizeof CTL_MIN / sizeof CTL_MIN[0]; i++) if (!strcmp(slug, CTL_MIN[i].slug)) { min = CTL_MIN[i].min; name = CTL_MIN[i].name; }
    if (!min) return 0;
    char p[256], ver[24] = "", run[256] = ""; snprintf(p, sizeof p, FB_APPS "/%s/app.json", slug);
    char *j = fb_slurp(p, 8192, NULL); fb_json_str(j, "version", ver, sizeof ver); fb_json_str(j, "running", run, sizeof run); free(j);
    if (ver[0] && fb_vercmp(ver, min) >= 0) {
        if (l->oldctl == 2) { snprintf(p, sizeof p, FB_APPS "/%s/stop", slug); unlink(p); }   // (our stop file: not for the new build)
        l->oldctl = 0; return 0;
    }
    if (!l->oldctl) {
        L("app %s %s: writes the native-call block at its old place (the game's own memory): not started until it's %s or newer", slug, ver[0] ? ver : "?", min);
        char msg[128]; snprintf(msg, sizeof msg, "%s needs an update for this FruitBasket: update it in FruitBasket's Installed", name); notify(msg);
        l->oldctl = 1;
    }
    if (run[0]) {   // a payload: its "stop": "clean" file while it still runs
        snprintf(p, sizeof p, FB_APPS "/%s/stop", slug);
        if (fb_running(run)) { struct stat st; if (stat(p, &st)) { FILE *f = fopen(p, "w"); if (f) fclose(f); L("app %s: asked the running old copy to stop", slug); } l->oldctl = 2; }
        else if (l->oldctl == 2) { unlink(p); l->oldctl = 1; }
    } else if (app_run(slug)) {   // an app: a new owner token ends the running copy (client.c checks it every second)
        snprintf(p, sizeof p, FB_APPS "/%s/owner", slug); fb_put(p, "ctl-too-old", 11);
    }
    return 1;
}
static void apps_launch(double t) {
    struct stat st; char p[256];
    for (int i = 0; i < 32; i++) if (g_ln[i].slug[0] && g_ln[i].stopped && g_ln[i].sm >= 0) {   // stopped, then uninstalled: any install after counts as new
        snprintf(p, sizeof p, FB_APPS "/%s/app.elf", g_ln[i].slug); if (stat(p, &st)) g_ln[i].sm = -1; }
    DIR *d = opendir(FB_APPS); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 23 || !strcmp(e->d_name, "phoned")) continue;   // (phoned's own package: handoff)
        snprintf(p, sizeof p, FB_APPS "/%s/disabled", e->d_name);
        if (!stat(p, &st)) { struct launch *l = launch_get(e->d_name); if (l) l->game = 0; if (cap_noted(e->d_name, "waiting", t)) cap_forget(e->d_name); continue; }   // (switched off: on again mid-game sends it again)
        snprintf(p, sizeof p, FB_APPS "/%s/start", e->d_name);   // switched on (FruitBasket): send it again now, even if off and on came between two checks
        if (!stat(p, &st)) { unlink(p); struct launch *l = launch_get(e->d_name); if (l) { l->want = 1; l->wantt = phone_now(); l->game = 0; } }
        snprintf(p, sizeof p, FB_APPS "/%s/app.elf", e->d_name); if (stat(p, &st)) continue;
        if (time(NULL) - st.st_mtime < 10 && strcmp(e->d_name, "fruitbasket")) continue;   // just installed: its installer starts it
        struct launch *l = launch_get(e->d_name); struct app *a = app_run(e->d_name);
        if (!l) continue;
        if (ctl_too_old(e->d_name, l)) continue;
        if (payload_once(e->d_name, p, l)) continue;   // a payload (no phone app): once a boot
        if (a) { l->stopped = 0; launch_unpin(l); if (t - l->last > 60) l->tries = 0; continue; }   // running (for a while: tries again)
        if (l->stopped && launch_reinstalled(l, &st)) { l->stopped = 0; l->tries = 0; launch_unpin(l); L("app %s: installed again since it stopped: started once there's room", e->d_name); }
        if (l->stopped || l->tries >= LAUNCH_TRIES || t - l->last < LAUNCH_GAP) continue;
        if (cap_noted(e->d_name, "refused", t)) continue;   // (running, turned away: it registers by itself once there's room)
        if (strcmp(e->d_name, APP_FB)) {   // full: not started (no try used up), the store says why
            struct cap_limit lim = cap_now(t); int why = cap_admit(apps_used(), app_find(APP_FB) != NULL, 0, &lim);
            if (why) { cap_note(e->d_name, "waiting", why, t); continue; }
        }
        l->tries++; l->last = t; double ts = phone_now(); int r = elf_send(p); g_capdirty = 1;
        L("app %s: %s (%d of %d, %.0f ms)%s", e->d_name, r ? "launch failed" : "launched", l->tries, LAUNCH_TRIES, (phone_now() - ts) * 1000, r == -3 ? ": no ELF loader on 9021" : "");
        if (l->tries == LAUNCH_TRIES) L("app %s: no more launches until phoned restarts", e->d_name);
    }
    closedir(d);
}

// ---- phoned updates: FruitBasket installs a newer phoned as the package "phoned" (apps/phoned: app.elf, app.json
// with its version and "restart": required / recommended). This phoned hands over to it - sends it to the ELF loader and
// exits once it has taken over (OWNER) - at start (an old phoned sent at boot runs the newest installed one) and, after
// an install, at once when it has this one's springboards (it updates the hooks' code while the game runs and reads
// phoned/seen for the screens the game showed), else once the game isn't running. One that
// doesn't take over in 10 s is marked bad (phoned/bad) and not tried again.
#ifndef PHONED_VERSION
#define PHONED_VERSION FB_VERSION
#endif
#define HOSTPKG FB_APPS "/phoned"
static long g_tinst;   // the installed phoned package's build stamp (host_newer)
__attribute__((used)) static const char fb_spring[] = "FBSPRING:" SB_ID;   // (in the ELF: a phoned with these springboards takes over mid-game)
static int g_insthot;  // the installed phoned has them
static int host_newer(char ver[24], char restart[16]) {   // the installed phoned package: newer than this one, not bad
    char *j = fb_slurp(HOSTPKG "/app.json", 8192, NULL); ver[0] = 0; fb_json_str(j, "version", ver, 24);
    if (restart) { restart[0] = 0; fb_json_str(j, "restart", restart, 16); } free(j);
    struct stat st; int c = ver[0] ? fb_vercmp(ver, PHONED_VERSION) : -1;
    if (c < 0 || stat(HOSTPKG "/app.elf", &st)) return 0;
    static time_t seen; static long t; if (st.st_mtime != seen) {   // (read again only when it changes)
        size_t n = 0; char *e = fb_slurp(HOSTPKG "/app.elf", 64 << 20, &n); t = fb_stamp_time(e, n, "PHSTAMP:");
        g_insthot = 0; for (size_t i = 0; e && !g_insthot && i + sizeof fb_spring - 1 <= n; i++) g_insthot = !memcmp(e + i, fb_spring, sizeof fb_spring - 1); free(e); seen = st.st_mtime; }
    g_tinst = t;
    if (!c && t <= fb_stamp_time(fb_stamp, sizeof fb_stamp, "PHSTAMP:")) return 0;   // the same version: newer only by its build stamp
    char id[64]; snprintf(id, sizeof id, "%s %ld", ver, t);
    char *b = fb_slurp(PDIR "/bad", 64, NULL); int bad = b && !strcmp(b, id); free(b);
    return !bad;
}
static int g_hostwait;   // a newer phoned installed, waiting for the game to close
static void stale_write(void) {   // phoned/stale: what waits for a restart (FruitBasket shows it): apps on an old screen, "phoned"
    FILE *f = fopen(PDIR "/stale.new", "w"); if (!f) return;
    for (int k = 0; k < NAPPS; k++) if (A[k].used && A[k].stale) fprintf(f, "%s\n", A[k].slug);
    if (g_hostwait || g_legacy) fprintf(f, "phoned\n");
    fclose(f); rename(PDIR "/stale.new", PDIR "/stale");
}
static int handoff(const char *why) {   // 1: the newer phoned took over (this one exits)
    char ver[24]; if (!host_newer(ver, NULL)) return 0;
    char was[48] = {0}; { FILE *o = fopen(OWNER, "r"); if (o) { fread(was, 1, sizeof was - 1, o); fclose(o); } }
    L("phoned %s -> %s (%s): handing over", PHONED_VERSION, ver, why);
    if (elf_send(HOSTPKG "/app.elf")) { L("phoned %s: the ELF loader didn't take it, tried again later", ver); return 0; }   // (not its fault)
    for (int i = 0; i < 100; i++) { usleep(100000); char b[48] = {0}; FILE *o = fopen(OWNER, "r"); if (o) { fread(b, 1, sizeof b - 1, o); fclose(o); }
        if (b[0] && strcmp(b, was)) { L("phoned %s took over", ver); return 1; } }
    L("phoned %s didn't start in 10 s: this one stays, and won't try that one again", ver);
    FILE *f = fopen(PDIR "/bad", "w"); if (f) { fprintf(f, "%s %ld", ver, g_tinst); fclose(f); }
    g_hostwait = 0; stale_write(); return 0;
}
// loop profile (DEV): the slowest pass of each section over 10 s, logged when a section took over 30 ms
static double g_pt, g_pmax[11];
#define PROF_BEGIN() (g_pt = phone_now())
#define PROF(i) do { double _n = phone_now(); if (_n - g_pt > g_pmax[i]) g_pmax[i] = _n - g_pt; g_pt = _n; } while (0)
static void prof_report(double t) {
    static double tl; static unsigned passes; passes++;
    if (t - tl < 10) return;
    double m = 0; for (int i = 0; i < 11; i++) if (g_pmax[i] > m) m = g_pmax[i];
    if (m > 0.03) L("loop: %u passes/10 s, slowest ms: net %.0f host %.0f gta %.0f guard %.0f wk %.0f model %.0f grid %.0f pics %.0f files %.0f focus %.0f values %.0f",
        passes, g_pmax[0]*1e3, g_pmax[1]*1e3, g_pmax[2]*1e3, g_pmax[3]*1e3, g_pmax[4]*1e3, g_pmax[5]*1e3, g_pmax[6]*1e3, g_pmax[7]*1e3, g_pmax[8]*1e3, g_pmax[9]*1e3, g_pmax[10]*1e3);
    else L("loop: %u passes/10 s", passes);
    if (g_commits) { L("loop: %u picture commits/10 s, %u together after VDONE, %u late (>16.7 ms), %u forced",
        g_commits, g_together, g_late, g_forced); g_commits = g_together = g_late = g_forced = 0; }
    if (g_nlag) { L("lag: %u presses, ms avg/max: app reply %.1f/%.1f, to the game %.1f/%.1f, seen within %.1f/%.1f", g_nlag,
        g_lag[0] / g_nlag * 1e3, g_lag[1] * 1e3, g_lag[2] / g_nlag * 1e3, g_lag[3] * 1e3, g_lag[4] / g_nlag * 1e3, g_lag[5] * 1e3); g_nlag = 0; memset(g_lag, 0, sizeof g_lag); }
    memset(g_pmax, 0, sizeof g_pmax); passes = 0; tl = t;
}
static void host_tick(double t) {   // every 5 s: a newer phoned installed? hand over now, or once the game closes
    static double tl; if (t - tl < 5) return; tl = t;
    char ver[24], restart[16]; int newer = host_newer(ver, restart);
    if (newer && g_pid > 0 && g_insthot && !g_legacy && strcmp(restart, "required")) { handoff("installed, while the game runs"); return; }
    if (newer && g_pid > 0 && !g_hostwait) {
        g_hostwait = 1; stale_write(); L("phoned %s installed: it takes over once the game closes", ver);
        notify("FruitBasket updated: close the game to finish the update");   // (it can't take over mid-game: say so, not just in the store)
    }
    if (newer && g_pid <= 0) handoff("installed");   // (taken over: the owner check below ends this one)
    if (!newer && g_hostwait) { g_hostwait = 0; stale_write(); }
}

// A phoned FruitBasket just installed (its package's app.elf is new) takes over while FruitBasket is still installing
// its own update: putting the built-in FruitBasket app there at the same moment made FruitBasket's save fail
// ("Couldn't save FruitBasket"). Then it waits STORE_WAIT s and checks again: by then it's usually that same build.
#define STORE_WAIT 20.0
static double g_store_at;
static void sha_hex(const void *b, size_t n, char h[65]) { struct sha256 s; sha256_init(&s); sha256_update(&s, b, n); sha256_hex(&s, h); }
#ifdef FB_OWNED_PORTRAIT
// The experimental owned portrait build is sent by hand for a test and never installed: it leaves the installed packages
// (the FruitBasket app, audiod) and the one-time cleanup to the normal phoned, so going back to it undoes nothing. Read
// only here: what is installed against what this build carries, said in the log.
static void owned_pkg_leave(const char *what, const char *slug, const uint8_t *bjson, const uint8_t *belf, size_t ben) {   // (bjson: embed.py's, NUL-terminated)
    char p[160], have[16] = "", ver[16] = "", sha[65] = "", bsha[65]; size_t n = 0;
    snprintf(p, sizeof p, FB_APPS "/%s/app.json", slug); char *j = fb_slurp(p, 8192, NULL); fb_json_str(j, "version", have, sizeof have); free(j);
    snprintf(p, sizeof p, FB_APPS "/%s/app.elf", slug); char *e = fb_slurp(p, 64 << 20, &n); if (e) sha_hex(e, n, sha); free(e);
    fb_json_str((const char *)bjson, "version", ver, sizeof ver); sha_hex(belf, ben, bsha);
    L("%s: left alone (experimental build): installed %s, built-in %s%s", what, have[0] ? have : sha[0] ? "?" : "missing", ver[0] ? ver : "?",
      sha[0] && !strcmp(sha, bsha) ? " (the same build)" : "");
}
#endif
static void store_ensure(void) {
#ifdef FB_OWNED_PORTRAIT
    owned_pkg_leave("FruitBasket app", "fruitbasket", STORE_JSON, STORE_ELF, STORE_ELF_SIZE); return;
#endif
#ifndef FB_WAKE_COPY   // (the copy started after Rest Mode installs nothing)
    char ver[16], have[16] = "", want[65] = "", sha[65], bsha[65], why[48] = "";
    fb_json_str((const char *)STORE_JSON, "version", ver, sizeof ver);
    mkdir(FB_APPS "/fruitbasket", 0777);
    size_t n = 0; char *elf = fb_slurp(FB_APPS "/fruitbasket/app.elf", 64 << 20, &n), *j = fb_slurp(FB_APPS "/fruitbasket/app.json", 8192, NULL);
    fb_json_str(j, "version", have, sizeof have); fb_json_str(j, "sha256", want, sizeof want);
    sha_hex(STORE_ELF, STORE_ELF_SIZE, bsha);
    if (elf) sha_hex(elf, n, sha);
    if (!elf || n < 4 || memcmp(elf, "\x7f" "ELF", 4)) snprintf(why, sizeof why, "missing");
    else if (!have[0] || fb_vercmp(have, ver) < 0) snprintf(why, sizeof why, "%s -> %s", have[0] ? have : "?", ver);
    else if (want[0] ? strcmp(sha, want) : (!fb_vercmp(have, ver) && strcmp(sha, bsha))) snprintf(why, sizeof why, want[0] ? "damaged" : "differs from the built-in copy");
    else if (!fb_vercmp(have, ver) && strcmp(sha, bsha) && fb_stamp_time(elf, n, "FBSTAMP:") < fb_stamp_time((const char *)STORE_ELF, STORE_ELF_SIZE, "FBSTAMP:"))
        snprintf(why, sizeof why, "%s, an older build", have);   // the same version: the built-in one is the newer build
    free(elf); free(j);
    if (!why[0]) { L("FruitBasket app %s installed", have); return; }
    // its app.json with the file's sha256 (else a FruitBasket put there later, e.g. its own update, looked "different from the built-in copy")
    char js[STORE_JSON_SIZE + 128]; size_t jn = STORE_JSON_SIZE; while (jn && STORE_JSON[jn - 1] != '}') jn--;
    if (jn) { jn--; while (jn && (STORE_JSON[jn - 1] == '\n' || STORE_JSON[jn - 1] == ' ')) jn--; }
    int jl = jn ? snprintf(js, sizeof js, "%.*s,\n \"sha256\": \"%s\"\n}\n", (int)jn, (const char *)STORE_JSON, bsha) : 0;
    int r = fb_put(FB_APPS "/fruitbasket/app.elf", STORE_ELF, STORE_ELF_SIZE) || (jl > 0 ? fb_put(FB_APPS "/fruitbasket/app.json", js, (size_t)jl) : fb_put(FB_APPS "/fruitbasket/app.json", STORE_JSON, STORE_JSON_SIZE));
    L("FruitBasket app %s: %s", why, r ? "install failed" : "installed");
    if (!r) fb_put(FB_APPS "/fruitbasket/pending", "", 0);   // a running older copy is replaced as its own update is (pending_live / pending_apply)
#endif
}

// App audio's mixer (sdk/audiod), built into phoned like the FruitBasket app: installed as the payload "audiod" (started
// once a boot while no game runs, see its app.json). A changed build is swapped live by the payload update code ("stop":
// "clean"); the speaker service it started stays in SceShellUI and the new copy reconnects to it. A newer one (the
// store's) is left alone.
static void audiod_ensure(void) {
#ifdef FB_OWNED_PORTRAIT
    owned_pkg_leave("app audio", "audiod", AUDIOD_JSON, AUDIOD_ELF, AUDIOD_ELF_SIZE); return;
#endif
#ifndef FB_WAKE_COPY   // (the copy started after Rest Mode installs nothing)
    char ver[16], have[16] = "", sha[65] = "", bsha[65];
    fb_json_str((const char *)AUDIOD_JSON, "version", ver, sizeof ver);
    mkdir(FB_APPS "/audiod", 0777);
    size_t n = 0; char *elf = fb_slurp(FB_APPS "/audiod/app.elf", 16 << 20, &n), *j = fb_slurp(FB_APPS "/audiod/app.json", 8192, NULL);
    fb_json_str(j, "version", have, sizeof have);
    sha_hex(AUDIOD_ELF, AUDIOD_ELF_SIZE, bsha);
    int got = elf && n >= 4 && !memcmp(elf, "\x7f" "ELF", 4);
    if (got) sha_hex(elf, n, sha);
    free(elf); free(j);
    if (got && have[0] && fb_vercmp(have, ver) > 0) return;   // a newer one (the store's)
    // this same build under an older (or no) label, e.g. sent before its version was raised: only app.json is rewritten, so
    // the running copy isn't swapped (payload_changed looks at app.elf) and an older host that ships another build with
    // the old label sees a newer version and leaves it
    int same = got && !strcmp(sha, bsha);
    if (same && have[0] && !fb_vercmp(have, ver)) return;
    char js[AUDIOD_JSON_SIZE + 128]; size_t jn = AUDIOD_JSON_SIZE; while (jn && AUDIOD_JSON[jn - 1] != '}') jn--;
    if (jn) { jn--; while (jn && (AUDIOD_JSON[jn - 1] == '\n' || AUDIOD_JSON[jn - 1] == ' ')) jn--; }
    int jl = snprintf(js, sizeof js, "%.*s,\n \"sha256\": \"%s\"\n}\n", (int)jn, (const char *)AUDIOD_JSON, bsha);
    int r = (!same && fb_put(FB_APPS "/audiod/app.elf", AUDIOD_ELF, AUDIOD_ELF_SIZE)) || fb_put(FB_APPS "/audiod/app.json", js, (size_t)jl);
    L("app audio %s -> %s: %s", have[0] ? have : "missing", ver, r ? (same ? "label update failed" : "install failed") : same ? "same build, label updated" : "installed");
#endif
}

// Until phone dismissal is verified, only count a visible app as proof the phone is up.
static void audio_tick(double t) {   // the state audiod mixes by: v5 (a count, up to 18 slots, or 16 for an older mixer) or v4 (slots 0..7) as it reads
    static struct audio_state last; static unsigned lastv;
    static double sent;
    unsigned ver = audio_host_version(t);
    if (!ver) return;
    static struct audio_settings prefs;
    static double reload;
    if (t >= reload || !prefs.version) { prefs = audio_load(); reload = t + 0.25; }
    struct audio_state s = audio_policy(&prefs);
    int max = (int)audio_host_slots(t);   // (v4: slots past 7 are left out, a 16-slot v5 mixer: past 15: no audio there)
    for (int k = 0; k < (int)(sizeof A / sizeof *A) && k < max; k++) {   // (slot k: app k, so a stream follows its app)
        struct app *a = &A[k];
        if (!a->used || !a->ready) continue;
        s.apps[k] = (struct audio_app){ a->id, a->token, a->addr.sin_port, a->shown, 100 };
        if (a->shown) s.phone = 1;
    }
    if (t - sent < 0.1 && ver == lastv && !memcmp(&s, &last, sizeof s)) return;
    last = s; lastv = ver; sent = t;
    s.h = (struct audio_header){ (uint8_t)ver, AUDIO_STATE, 0, audio_ms() };
    uint8_t wire[AUDIO_STATE_MAX]; size_t n = audio_host_encode_slots(wire, &s, ver, (unsigned)max);
    if (!n) return;
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(AUDIO_PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    sendto(g_sock, wire, n, MSG_DONTWAIT, (struct sockaddr *)&to, sizeof to);
}

// FruitBasket updated from inside itself: it keeps running the old build while it's open. When the game closes or
// restarts, the old copy stops and apps_launch starts the new one. While the game runs, the new one is sent 3 s after
// you left FruitBasket (pending_live): it takes the owner token and the old run exits, so it re-registers in one step as
// any updated app (stopping first, as before, emptied the phone's app list for a few seconds while FruitBasket's
// screen was still loaded: that crashed the game once). A new build shows at once with its own root name (PH_REG_TAGGED)
static void pending_apply(const char *why);
static void pending_live(double t) {
    static double tseen, t0; struct stat st;
    if (!t0) t0 = t;
    if (g_pid <= 0) { if (t - t0 > 2 && !stat(FB_APPS "/" APP_FB "/pending", &st)) pending_apply("the game isn't running"); return; }   // (stop + restart: safe without a game)
    if (g_active >= 0 && !strcmp(A[g_active].slug, APP_FB) && g_inapp) tseen = t;   // (open: on the home screen it stays the active app)
    if (!g_gridseen) return;   // (just took over: FruitBasket may be open, it isn't known yet. Swapping it under the player left the
                               // phone stuck in it, Circle greyed out: wait for the home grid, else for the game to close)
    if (t - tseen < 3 || g_pid <= 0 || stat(FB_APPS "/" APP_FB "/pending", &st) || !app_find(APP_FB)) return;
    unlink(FB_APPS "/" APP_FB "/pending");
    int r = elf_send(FB_APPS "/" APP_FB "/app.elf");
    if (r) { L("FruitBasket app: sending its update failed (%d): it takes over when the game closes", r); fb_put(FB_APPS "/" APP_FB "/pending", "", 0); tseen = t + 600; return; }
    L("FruitBasket app: its update sent (you left it)");
}
static void pending_apply(const char *why) {
    struct stat st; if (stat(FB_APPS "/fruitbasket/pending", &st)) return;
    unlink(FB_APPS "/fruitbasket/pending");
    FILE *f = fopen(FB_APPS "/fruitbasket/stop", "w"); if (f) fclose(f); snprintf(g_restart, sizeof g_restart, "fruitbasket");
    L("FruitBasket app: its update takes over (%s)", why);
}

#include "owntex.c"

// Leaving before Rest Mode (store #19). With phoned loaded, even one that only sleeps, the PS5 (4.51, kstuff-ng) hangs at
// the start of the wake; without it the same boot wakes. Why isn't known: it stops before anything logs. So once the
// PS5's power state leaves "awake" (about 18 s before it sleeps) phoned ends the apps and payloads it started, sends
// waker.elf and exits; the waker sends REST_WAKE (this phoned without the packages it installs) once it's awake again.
#define REST_WAKE  PDIR "/wake.elf"
#define REST_WAKER PDIR "/waker.elf"
static void rest_files(void) {
#ifndef FB_WAKE_COPY
    const struct { const char *p; const uint8_t *b; size_t n; } F[] = {{REST_WAKE, WAKE_ELF, WAKE_ELF_SIZE}, {REST_WAKER, WAKER_ELF, WAKER_ELF_SIZE}};
    for (int i = 0; i < 2; i++) {
        size_t n = 0; char *h = fb_slurp(F[i].p, 64 << 20, &n); int same = h && n == F[i].n && !memcmp(h, F[i].b, n); free(h);
        if (!same && fb_put(F[i].p, F[i].b, F[i].n)) L("Rest Mode: could not write %s", F[i].p);
    }
#endif
}
static int rest_due(double t) {   // 1: the PS5 is going to Rest Mode (seen awake first; an unreadable state never counts)
    static double chk; static int awake;
    if (t - chk < 0.5 && t >= chk) return 0;
    chk = t; int s = power_state();
    if (s == POWER_AWAKE) awake = 1;
    return awake && s > 0 && s <= POWER_STANDBY;
}
static void rest_leave(void) {
    struct { char slug[24], run[256]; int clean; } P[32]; int np = 0, na = 0; char p[256]; struct dirent *e;
    DIR *d = opendir(FB_APPS);
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 23 || !strcmp(e->d_name, "phoned")) continue;
        char kind[16] = "", run[256] = "", stop[8] = ""; snprintf(p, sizeof p, FB_APPS "/%s/app.json", e->d_name);
        char *j = fb_slurp(p, 8192, NULL); fb_json_str(j, "kind", kind, sizeof kind); fb_json_str(j, "running", run, sizeof run); fb_json_str(j, "stop", stop, sizeof stop); free(j);
        if (strcmp(kind, "payload")) {   // an app: a new owner token ends it within a second (client.c)
            if (app_run(e->d_name)) { snprintf(p, sizeof p, FB_APPS "/%s/owner", e->d_name); fb_put(p, "rest-mode", 9); na++; }
            continue;
        }
        if (!run[0] || !fb_running(run) || np == 32) continue;
        int clean = !strcmp(stop, "clean");
        if (!clean && strcmp(stop, "kill")) { L("Rest Mode: %s can't be stopped (no \"stop\" in its app.json)", e->d_name); continue; }
        // With a game open the process alone is ended, never asked by its own stop file: the game is frozen by now, and FGNG,
        // asked to leave it, got no answer in 3 s and cleared its blocks anyway (the game jumped to 0 after the wake). Left
        // running it stopped the wake, as phoned did. Its code in the game runs on; its loader is back once the game closes.
        if (!clean && g_pid > 0) for (char *c; (c = strstr(run, "stop ")) && (c == run || c[-1] == ' ' || c[-1] == ';'); ) {
            char *q = strchr(c, ';'); memmove(c, q ? q + 1 : c + strlen(c), strlen(q ? q + 1 : c + strlen(c)) + 1); }
        if (clean) { snprintf(p, sizeof p, FB_APPS "/%s/stop", e->d_name); fb_put(p, "", 0); } else fb_kill(run);
        snprintf(p, sizeof p, FB_APPS "/%s/booted", e->d_name); unlink(p);   // (once a boot: this one starts again after the wake)
        snprintf(p, sizeof p, FB_APPS "/%s/rested", e->d_name); fb_put(p, "", 0);
        snprintf(P[np].slug, sizeof P[np].slug, "%s", e->d_name); snprintf(P[np].run, sizeof P[np].run, "%s", run); P[np++].clean = clean;
    }
    if (d) closedir(d);
    int left = np;
    for (int i = 0; i < 16 && (left || i < 4); i++) { usleep(500000); left = 0; for (int k = 0; k < np; k++) left += fb_running(P[k].run); }
    for (int k = 0; k < np; k++) {
        if (fb_running(P[k].run)) L("Rest Mode: %s still runs", P[k].slug);
        else if (P[k].clean) { snprintf(p, sizeof p, FB_APPS "/%s/stop", P[k].slug); unlink(p); }
    }
    fb_put(OWNER, "rest-mode", 9);   // (the waker sends nothing if another phoned came since)
    g_quiet = 0; int r = elf_send(REST_WAKER);
    L("---- Rest Mode is coming: %d app%s and %d payload%s ended, back after the wake%s", na, na == 1 ? "" : "s", np - left, np - left == 1 ? "" : "s", r ? " (the waker didn't start: send FruitBasket again)" : "");
}

// Each pass, first (store #19). A pass more than 8 s after the last one (the loop waits 20 ms at most, launches ~0.2 s an app) means the
// PS5 slept: the apps slept too, so they keep their places instead of being dropped for a missed heartbeat, and nothing
// goes to the ELF loader for 20 s while the system finishes waking. A stopped game (the PS5 about to sleep, or waking)
// is left alone: the pass is skipped until it runs again, and then for 3 s more before its page tables are read again.
// Only a stop of 5 s or more holds the ELF loader: FGNG stops the game for some ms at each start and closing stops it
// for 2-4 s. Held then too, the next game got its payloads 20 s late, in the middle of its loading (FruityMusic's radio
// was the last thing sent before a kernel panic, 2026-12-24), or started before FGNG's loader was back.
// The apps register again by themselves if they went 4 s without an answer.
static int rest_tick(double t) {
    static double last, tchk, settle, tstop; static int need_cr3, held;
    if (last && t - last > 8) {
        g_quiet = t + 20; held = 0; L("woke after %.0f s asleep: apps keep their places, nothing sent to the ELF loader for 20 s", t - last);
        for (int k = 0; k < NAPPS; k++) { if (A[k].used) A[k].heard = t; if (g_stage[k].used) g_stage[k].heard = t; } }
    last = t;
    if (g_pid <= 0) { g_gsusp = 0; settle = 0; need_cr3 = 0; if (held) { held = 0; g_quiet = 0; } return 0; }   // (held for that game only)
    if (t - tchk >= 0.1 || t < tchk) { tchk = t;
        int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)g_pid }; static uint8_t b[8192]; size_t len = sizeof b;
        if (!sysctl(mib, 4, b, &len, NULL, 0) && len >= sizeof(struct kinfo_proc)) {
            const struct kinfo_proc *k = (const struct kinfo_proc *)b;
            int stopped = k->ki_stat == 4 || (k->ki_flag & 0x20000);   // (SSTOP, P_STOPPED_SIG: seen as stat 4, flag 0x10024080)
            if (stopped && !g_gsusp) { g_gsusp = 1; tstop = t; L("game %d stopped (stat %d flag %#lx): left alone until it runs again", (int)g_pid, (int)k->ki_stat, (long)k->ki_flag); }
            else if (!stopped && g_gsusp) { double d = t - tstop; g_gsusp = 0; settle = d >= 1 ? t + 3 : t; need_cr3 = 1;
                if (d >= 5 && g_quiet < t + 20) { g_quiet = t + 20; held = 1; }
                L("game %d runs again after %.1f s%s%s", (int)g_pid, d, d >= 1 ? ": back in 3 s" : "", d >= 5 ? ", nothing sent to the ELF loader for 20 s" : ""); } } }
    if (g_gsusp || t < settle) {
        for (int k = 0; k < NAPPS; k++) { if (A[k].used) A[k].heard = t; if (g_stage[k].used) g_stage[k].heard = t; }
        usleep(100000); return 1; }
    if (need_cr3) { need_cr3 = 0; uint64_t c = proc_cr3(g_pid); if (c && c != g_cr3) { L("game %d: its page tables moved while it was stopped", (int)g_pid); g_cr3 = c; } }
    return 0;
}

// First run of a new version: test leftovers and the logs of apps that are gone. Once per FruitBasket version
// (phoned/cleaned). Never an app's own data: an app folder goes only when it has no app.elf and nothing but the files a
// run leaves (logs, owner, started, booted, triggers); temporary install files only once they're 10 minutes old.
#define CLEANED PDIR "/cleaned"
static int clean_byproduct(const char *slug, const char *n) {
    static const char *const K[] = {"owner", "started", "booted", "stop", "rested", "disabled", "install.log", "install.log.1"};
    for (size_t i = 0; i < sizeof K / sizeof *K; i++) if (!strcmp(n, K[i])) return 1;
    size_t l = strlen(slug);
    return !strncmp(n, slug, l) && (!strcmp(n + l, ".log") || !strcmp(n + l, ".log.1"));
}
static void cleanup_once(void) {
#ifdef FB_OWNED_PORTRAIT
    L("cleanup: left to the normal phoned (experimental build)"); return;   // (owned_pkg_leave)
#endif
    char *was = fb_slurp(CLEANED, 32, NULL); int done = was && !strncmp(was, FB_VERSION "\n", strlen(FB_VERSION) + 1); free(was);
    if (done) return;
    static const char *const OLD[] = {"candidate", "writer", "flipms", "logsync", "dbg_noguard", "toasts_test", "toast_pic",
        "pages_probe", "killfg.log", "codetest.log", "codewtest.log", "rodtest.log", "vmmap.txt"};
    int files = 0, dirs = 0; char p[512];
    for (size_t i = 0; i < sizeof OLD / sizeof *OLD; i++) { snprintf(p, sizeof p, PDIR "/%s", OLD[i]); if (!unlink(p)) files++; }
    g_logsync = 0;
    DIR *d = opendir(FB_APPS); struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 64) continue;
        char dir[256]; snprintf(dir, sizeof dir, FB_APPS "/%s", e->d_name);
        struct stat st; if (stat(dir, &st) || !S_ISDIR(st.st_mode)) continue;
        snprintf(p, sizeof p, "%s/app.elf", dir); int installed = !stat(p, &st), other = 0;
        DIR *a = opendir(dir); struct dirent *f;
        while (a && (f = readdir(a))) {
            if (!strcmp(f->d_name, ".") || !strcmp(f->d_name, "..")) continue;
            snprintf(p, sizeof p, "%s/%s", dir, f->d_name); size_t n = strlen(f->d_name);
            int tmp = (f->d_name[0] == '.' && n > 4 && !strcmp(f->d_name + n - 4, ".tmp")) || !strcmp(f->d_name, "app.json.tmp");
            if (tmp && !stat(p, &st) && S_ISREG(st.st_mode) && time(NULL) - st.st_mtime > 600) { if (!unlink(p)) files++; continue; }
            if (installed || !clean_byproduct(e->d_name, f->d_name)) other = 1;
        }
        if (a) closedir(a);
        if (installed || other) continue;
        a = opendir(dir);
        while (a && (f = readdir(a))) { if (f->d_name[0] == '.' && (!f->d_name[1] || !strcmp(f->d_name, ".."))) continue;
            snprintf(p, sizeof p, "%s/%s", dir, f->d_name); if (!unlink(p)) files++; }
        if (a) closedir(a);
        if (!rmdir(dir)) dirs++;
    }
    if (d) closedir(d);
    L("cleanup (first run of %s): %d old files, %d folders of apps that are gone", FB_VERSION, files, dirs);
    fb_put(CLEANED, FB_VERSION "\n", strlen(FB_VERSION) + 1);
}

int main(void) {
    mkdir(ROOT, 0777); mkdir(PDIR, 0777); mkdir(FB_APPS, 0777);
    struct stat ls; g_logsync = !stat(PDIR "/logsync", &ls);
    int logloads = !stat(PDIR "/logloads", &ls); uint32_t li = 0xffffffffu; int samples = 8;
    log_open(); unlink(PDIR "/stop");
    L("---- FruitBasket %s phoned %s start (protocol %d, %d framework files, %u bytes)", FB_VERSION, PHONED_VERSION, PH_VER, NFILES, TOTAL + APPAREA);
    if (g_logsync) L("logsync on: every log line goes to the drive at once (remove 'logsync' to stop)");
    if (handoff("start")) { log_close(); return 0; }   // a newer phoned is installed: it runs instead
    cleanup_once();
    fb_put(PDIR "/version", PHONED_VERSION " hot apps nc code data live cap start\n", strlen(PHONED_VERSION " hot apps nc code data live cap start\n"));   // (FruitBasket shows it: Installed; "hot": a newer phoned with these springboards takes over while the game runs; "apps": app updates show at once (PH_REG_TAGGED), FruitBasket's own once you leave it; "nc": native calls with the phone closed (NCREQ 4, pp.asm); "cap": phoned/capacity says why an app is not running or not shown (capacity.h); "start": it lists stopped apps and launches one again on FruitBasket's Start (<dir>/start))
    unlink(PDIR "/stale");
    { char c[64]; int n = snprintf(c, sizeof c, "ctl %#llx %08x\n", (unsigned long long)CTL, CTL_LAYOUT); fb_put(FB_CTL_FILE, c, (size_t)n); }   // (apps: fbutil.h fb_ctl)
    g_icons = access(ICON_OFF, F_OK) && errno == ENOENT;
    L("home icons: %s", g_icons ? "enabled" : "disabled, using the old icons");
    g_rows_off = !access(NOROWS, F_OK); if (g_rows_off) L("list rows: off (%s): apps with a list show their Needs screen", NOROWS);
    L("game toasts: %s", !access(NOTOASTS, F_OK) ? "off (" NOTOASTS ")" : "on");
    ids_load(); keep_load(phone_now());
    { struct stat hs; if (!stat(HOSTPKG "/app.elf", &hs) && time(NULL) - hs.st_mtime < 30) { g_store_at = phone_now() + STORE_WAIT; L("just installed: checking the FruitBasket app in %.0f s", STORE_WAIT); } else store_ensure(); audiod_ensure(); }
    guard_load(); rest_files();
    char tok[48]; snprintf(tok, sizeof tok, "phoned %d-%.6f", (int)getpid(), phone_now());
    snprintf(ot_owner, sizeof ot_owner, "%s", tok);
    L("home icons: host %s, %s", tok, fb_stamp);
    { FILE *o = fopen(OWNER, "w"); if (o) { fputs(tok, o); fclose(o); } }
    { FILE *o = fopen("/data/gta6-fm/phoned.owner", "r+"); if (o) { fputs(tok, o); fclose(o); } }   // a pre-0.1 host: exits
    g_sock = socket(AF_INET, SOCK_DGRAM, 0);
    { int one = 1; setsockopt(g_sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
      // a screen's chunks come faster than one loop (up to 20 ms): as big a receive buffer as the system gives, said in the log
      for (int rb = 4 << 20; rb >= 256 << 10; rb >>= 1) if (!setsockopt(g_sock, SOL_SOCKET, SO_RCVBUF, &rb, sizeof rb)) break;
      { int got = 0; socklen_t gl = sizeof got; getsockopt(g_sock, SOL_SOCKET, SO_RCVBUF, &got, &gl);
        L("receive buffer %d KB%s", got >> 10, got < 4 << 20 ? " (less than the 4 MB asked: big screens may drop pieces)" : ""); }
      struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(PH_PORT); a.sin_addr.s_addr = htonl(0x7f000001);
      for (int i = 0; i < 50 && bind(g_sock, (struct sockaddr *)&a, sizeof a); i++) usleep(100000);   // an older host may still hold the port
    }
    int state = 0; uint32_t wseen = 0, eseen = 0, lastcalls = 0, hits[NFILES + 1] = {0}; double towner = 0, tseen = 0, tlog = 0, t0 = phone_now(), tlaunch = 0; int ready = 0;
    struct stat st;
    while (stat(PDIR "/stop", &st)) {
        { int pend = 0; for (int i = 0; i < NV; i++) pend |= (g_iset[i] && !g_isent[i]) || (g_tset[i] && !g_tsent[i]);
          if (pend) usleep(1000);
          else { struct pollfd pf = { g_sock, POLLIN, 0 }; poll(&pf, 1, (g_active >= 0 && A[g_active].flip) || (g_ncon && nq_busy()) || (g_pid > 0 && !g_fastoff && fo_fast(&g_ffast, phone_now(), FO_FAST_S)) ? 1 : state == 2 ? (g_inapp ? 4 : 20) : 5); } }   // 1 ms: VDONE while a flip is pending; the one-time setup moving (first_open.h)
        PROF_BEGIN(); g_passprev = g_passt; g_passt = g_pt;
        double t = phone_now();
        if (rest_due(t)) {
            if (!g_gsusp) {   // (a stopped game is left alone: the phoned after the wake takes it from there)
                options_release(); ot_handoff(); live_end_all("Rest Mode");
#ifdef FB_OWNED_PORTRAIT
                owned_drop_all("Rest Mode");
#endif
            }
            rest_leave(); log_close(); return 0; }
        if (rest_tick(t)) continue;   // (first: Rest Mode)
        if (g_active >= 0 && A[g_active].flip) commit_flip(&A[g_active], t);
        net_poll(t); if (g_ncon) nq_tick(t); apps_timeout(t); audio_tick(t); apps_write(); cap_write(t);
#ifdef FB_OWNED_PORTRAIT
        owned_tick(t);
#endif
        PROF(0);   // (native calls: as soon as one comes in)
        if (t - t0 > 3 && t - tlaunch > 2 && t >= g_quiet) { tlaunch = t; launch_wake(); apps_launch(t); }   // (3 s: running apps register first)
        if (t >= g_quiet) { host_tick(t); pending_live(t); } PROF(1);
        if (g_store_at && t >= g_store_at && t >= g_quiet) { g_store_at = 0; store_ensure(); }
        if (!ready && t - t0 > 4) { ready = 1;   // started, its apps and boot payloads launched: say so (the PS5's own notification)
            notify(g_guard ? "FruitBasket " FB_VERSION ": the game crashed last time - restart the PS5 before playing" : g_pid > 0 ? "FruitBasket " FB_VERSION " is ready - open the phone" : "FruitBasket " FB_VERSION " is ready - launch the game"); }
        if (t - towner > 1.0) { FILE *fm = fopen(PDIR "/flipms", "r"); double v = 0; if (fm) { if (fscanf(fm, "%lf", &v) != 1) v = 0; fclose(fm); }
            if (v != g_flipms) { L("rim flip offset %.1f ms (flipms)", v); g_flipms = v; } }
        if (t - towner > 1.0) area_tick();
        if (t - towner > 1.0 && g_options && !access(OPTIONS_OFF, F_OK)) {
            options_release(); g_options = 0; L("live Options capture: off for this game");
        }
        if (t - towner > 1.0) { towner = t; FILE *o = fopen(OWNER, "r"); char b[48] = {0}; if (o) { fread(b, 1, sizeof b - 1, o); fclose(o); }
            if (b[0] && strcmp(b, tok)) { options_release(); ot_handoff(); live_end_all("a newer host took over");
#ifdef FB_OWNED_PORTRAIT
                owned_drop_all("a newer host took over");
#ifdef FB_OWNED_PROVIDER_STOP
                fb_owned_stop();   // (not the owner any more: says what it leaves, posts nothing)
#endif
#endif
                L("---- superseded by a newer host (%s), exiting and leaving the hooks to it", b); log_close(); return 0; } }
        if (g_mlost && g_pid > 0) {   // the game freed our models (a session / loading change): models, grid objects and values again
            ot_recheck();
            g_mlost = 0; g_play_on = g_nclive_on = 0; g_mstate = g_mreg = g_gstate = 0; memset(g_ust, 0, sizeof g_ust);
            g_mretry = g_mcan = g_gretry = 0; memset(g_uretry, 0, sizeof g_uretry); memset(g_ucan, 0, sizeof g_ucan); g_gobj = g_goff = g_gity = g_gbty = 0;
            g_glgame = g_gheld = g_gshown = g_gwant = 0; g_gfobj = 0; g_gfoff = 0; memset(&g_ghold, 0, sizeof g_ghold); memset(&g_nhold, 0, sizeof g_nhold); fo_forget(&g_ffast);
            { uint32_t q = rdw(AREQ); if (q == 1 || q == 5 || q == 8) w32(AREQ, 0); }   // a request still waiting would run on the freed class
            g_htype = 0; w64(ATYPE, 0);   // the load freed the class too: reading the old one faults the game (exit 0x8b);
                                          // the binding walker finds the new one the next time the phone is used
            g_gbusy = g_focus = 0; g_ngo = 0; g_gdirty = 1; g_tab3 = -2; g_armed = -1; g_inapp = g_held = g_phoneseen = 0; memset(g_iset, 0, sizeof g_iset); memset(g_tset, 0, sizeof g_tset);
            sync_reset(); set_int(3, 0); card_update(); rows_lost();
            pages_lost(0);
        }
        if (t - tseen > (state == 2 ? 1.0 : 0.02)) {
            tseen = t; pid_t p = find_gta();
            if (p != g_pid) {
                if (g_pid > 0) { L("game %d gone", (int)g_pid); if (g_twatch) g_twatch = time(NULL) + 10; }   // a crash's dump can come later
                g_gpend = 0;   // a pending refresh belongs to the previous game process
                ot_game_gone();
#ifdef FB_OWNED_PORTRAIT
                owned_drop_all("the game changed");
#endif
                li = 0xffffffffu; samples = 8;
                g_options = g_options_tried = 0; g_pid = p; state = 0; g_play_on = g_nclive_on = 0; g_mstate = g_mreg = g_gstate = 0; memset(g_ust, 0, sizeof g_ust);
                g_warm.fn = 0; g_warm.call = 0; g_warm.retry = 0; nq_game_gone(); rows_game_reset();
                live_forget();
                for (int k = 0; k < NAPPS; k++) {
                    struct app *a = &A[k]; a->waiting = 0; a->flip = 0;
                    if (!a->live_picture) continue;
                    struct pic *slot = &a->pic[0];
                    free(slot->orig); slot->orig = NULL;
                    slot->tex = slot->mem = slot->owned = 0; slot->painted[0] = 0;
                    live_page_restore(slot);
                    slot->gen = 0;   // clients start again at generation 1 on PHONE_EV_GAME
                }
                g_mretry = g_mcan = g_gretry = 0; memset(g_uretry, 0, sizeof g_uretry); memset(g_ucan, 0, sizeof g_ucan); g_htype = g_gobj = g_goff = g_gity = g_gbty = 0;
                g_glgame = g_gheld = g_gshown = g_gwant = 0; g_gfobj = 0; g_gfoff = 0; g_open_t = 0; memset(&g_ghold, 0, sizeof g_ghold); memset(&g_nhold, 0, sizeof g_nhold); fo_forget(&g_ffast);
                for (int k = 0; k < NAPPS; k++) A[k].hidden = 0;   // (a new game: room in its history and grid again)
                g_gofull = 0; g_capdirty = 1;
                g_gbusy = g_focus = 0; g_ngo = 0; g_gdirty = 1; g_tab3 = -2; g_alt = 0; g_page = 0; g_vpage = g_vtab = 0; g_armed = -1; g_active = -1; g_inapp = g_held = g_phoneseen = g_onpage = 0; memset(g_iset, 0, sizeof g_iset); memset(g_tset, 0, sizeof g_tset);
                set_int(3, 0); card_update();   // values again for the new session
                pages_lost(1);
                shown_tick(); idle_tick(phone_now()); foreground_pad_tick();
                for (int k = 0; k < NAPPS; k++) if (A[k].used) reply(&A[k], &A[k].addr, PH_ACK, A[k].slug, A[k].token);   // apps: the game changed (ack.game: PHONE_EV_GAME) now, not at their next ping
                seen_reset(); if (p < 0) pending_apply("the game closed");   // (with a game: pending_live, once you left FruitBasket)
                if (p < 0) continue;
                g_cr3 = proc_cr3(p); L("game %d found", (int)p); if (!g_cr3) { L("no page tables yet"); g_pid = -1; continue; }
                guard_check();   // (the last session's dump, if it came after its last check: before we hook this one)
                if (g_guard) { L("game %d: not hooked (crash guard: reboot first)", (int)p); state = 4; } else { g_twfrom = time(NULL); g_twatch = (time_t)1 << 62; }   // watched while it runs
            }
        }
        PROF(2); guard_tick(t); PROF(3);
        g_ncon = g_pid > 0 && (state == 1 || state == 2); nq_tick(t); dp_tick();   // native calls: one step each pass
        sym_tick(t);   // the game address table, once per game process
        if (g_pid < 0) continue;
        if (state == 0) {
            int r = install();
            if (r == 0) { state = 1; cp_hooked(); eseen = rdw(EIDX); wseen = 0; memset(hits, 0, sizeof hits); seen_load(); onscr_match(); ot_attach(); }
            else if (r == -2) state = 4;
            continue;
        }
        if (state >= 3) continue;   // 3: fill failed after install. 4: refused before install, leave hooks alone.
        if (phone_trigger("areafull")) { apps_unplace(); g_abump = TOTAL + APPAREA - 64; g_tab3 = -2; L("areafull (test): the app area counts as full"); }   // the next screen shown moves to a new buffer
        if (phone_trigger("killgame")) { L("killgame: ending game process %d (rc %d)", (int)g_pid, kill(g_pid, SIGKILL)); continue; }
        if (state == 2) edit_poll();      // first: a load is waiting on it
        if (g_warm.fn && gm_prepare(g_warm.slot) < 0) g_warm.retry = t + 5;
        wk_poll(&wseen); PROF(4); model_tick(t); if (g_ncon && nq_busy()) { nq_poll_native(); nq_tick(phone_now()); }   // (a long pass: a call's answer and the next call don't wait for its end)
        ui_tick(t); nc_tick(t); play_tick(t); PROF(5); ot_tick(t); grid_learn(t); grid_tick(t); gwant_tick(t); gfocus_tick(t); rows_tick(t); ft_tick(t); PROF(6); if (g_ncon && nq_busy()) { nq_poll_native(); nq_tick(phone_now()); } pics_tick(t); pics_shown_tick(); PROF(7);
        pages_tick(t);   // home screen pages
        fo_seen(&g_ffast, rdw(AREQ), t);   // (the setup chain moving: 1 ms polls, first_open.h)
        { static double tf; if (t - tf > 1) { tf = t; int o = !access(FASTOFF, F_OK);
            if (o != g_fastoff) { g_fastoff = o; L("first open: %s", o ? "no_fast_setup: the lazy setup (lists as each step is done)" : "fast setup on"); } } }
        if (g_rollreq && state == 2) { g_rollreq = 0; if (!area_roll()) state = 1; }   // the app area is full (place_screen)
        if (state == 1) {   // the buffer comes with the game's next file load: until then everything else runs as usual (events,
            int r = fill();  // values, focus; screens and pages check the buffer themselves), not just the model and grid steps
            if (r == 0) { state = 2; if (g_active >= 0) screen_switch(g_active); } else if (r < 0) { state = 3; continue; } }
        for (int i = 0; i < (int)rdw(NTAB) && i < NFILES + 1; i++) {
            uint32_t h = rdw(TAB + 0x40 * i + 0x30);
            if (h != hits[i]) {
                int pg = i == 0 && g_alt;
                if (pg) L("swapped in page %d (x%u) at .%03.0f", g_armed, h, ms()); else L("swapped in %s (x%u) at .%03.0f", i == NFILES ? "app screen" : FILES[i].name, h, ms());
                if (g_icon_edit && i < NFILES && !strcmp(FILES[i].name, "app_tile") && h > hits[i]) ot_tile_loaded(g_icon_edit > 0);
                if ((pg && g_armed > 0) || i == NFILES) { focus_loaded(); g_onpage = pg ? g_armed : 0; }
                if (i == NFILES && g_active >= 0) pics_open(g_active);   // (before the game draws it)
                if (g_active >= 0 && i == NFILES && A[g_active].single) vpage_force();   // its screen is up: the page value again
                if (g_active >= 0 && ((pg && g_armed > 0) || i == NFILES)) send_event(&A[g_active], PH_EV_PAGE + (pg ? g_armed : 0));   // the app: page n is on screen
                hits[i] = h;
                if (i == 0 && !g_alt && h) { g_alt = 1; L("launcher in: the page slot takes its table entry"); page_arm(-1, 0); }
                else if (pg || i == NFILES) {   // loaded: the next page armed for L1 / R1 (App tab_hotkey: page p -> p + 1, its
                    int nx = tab_next(g_active, pg ? g_armed : 0);   // the hotkey's page armed ahead, else disarmed (the game's own use of that screen gets the original)
                    if (nx > 0) page_arm(g_active, nx); else if (pg) page_arm(-1, 0); } }
        }
        { static uint32_t late[NFILES];   // loads that stopped waiting for an edit (they got the game's own file)
          for (int i = 0; i < NFILES && i < (int)rdw(NTAB); i++) {
              uint32_t n = rdw(TAB + 0x40 * i + 0x28);
              if (n > late[i]) L("%s: a load stopped waiting for its edit (%u time(s)): that load kept the game's own", FILES[i].name, n);
              late[i] = n; } }
        if (logloads || samples) { uint32_t n = rdw(LIDX);   // diagnostics: every file the game loads (size,
          if (li == 0xffffffffu || n - li > 8) li = n > 8 ? n - 8 : 0; // head, tail: tools name them from the extract)
          for (; li != n && (logloads || samples); li++) { uint8_t r[0x20]; if (dr(LRING + (li & 7) * 0x20, r, sizeof r)) break;
              if (!logloads) samples--;
              L("load %u %016lx%016lx %016lx", *(uint32_t *)r, (unsigned long)__builtin_bswap64(*(uint64_t *)(r + 8)),
                (unsigned long)__builtin_bswap64(*(uint64_t *)(r + 16)), (unsigned long)__builtin_bswap64(*(uint64_t *)(r + 24))); } }
        if (t - tlog > 60) { tlog = t; uint32_t c = rdw(CALLS); L("alive: %u file loads (+%u), grid appends %u (arrays grown %u)", c, c >= lastcalls ? c - lastcalls : c, rdw(GCNT), rdw(GROWN)); lastcalls = c; }
        uint32_t ei = rdw(EIDX);
        if (ei - eseen > 64) eseen = ei - 64;
        for (; eseen != ei; eseen++) {
            uint32_t e4[4]; if (dr(EENT + (eseen & 63) * 16, e4, 16)) continue;
            if (e4[0] == CELLPHONE) on_event(e4);
        }
        PROF(8); focus_tick(t); fpage_tick(t);
        if (!g_options_tried && g_active >= 0 && A[g_active].live_options) {
            g_options_tried = 1;
            g_options = access(OPTIONS_OFF, F_OK) != 0 && options_attach();
            L("live Options capture: %s", g_options ? "available" : "off or unavailable");
        }
        shown_tick(); idle_tick(t); ghost_tick(t); foreground_pad_tick(); live_tick(t); PROF(9);
        if (g_active >= 0) screen_switch(g_active);   // no-op while TAB[3] already holds the active app's page
        if (g_active >= 0 && A[g_active].waiting) commit_submit(&A[g_active], phone_now());
        values_sync(); texts_check(t);
        if (g_active >= 0 && A[g_active].flip) commit_flip(&A[g_active], phone_now());
        PROF(10); prof_report(t);
    }
    options_release();
    area_release();
    ot_stop();
#ifdef FB_OWNED_PORTRAIT
    owned_drop_all("phoned stopping");
#ifdef FB_OWNED_PROVIDER_STOP
    fb_owned_stop();   // the provider's receipts still out (an earlier release, a lost provider too), bounded
#endif
#endif
    for (int k = 0; k < NAPPS; k++) if (A[k].used) { reply(&A[k], &A[k].addr, PH_RESET, A[k].slug, A[k].token); pics_release(&A[k]); }
    if (g_pid > 0 && state >= 1 && state != 4) uninstall();
    L("---- phoned stop"); log_close();
    return 0;
}
