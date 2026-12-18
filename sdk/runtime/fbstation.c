// fbstation.c - apps' own stations on GTA VI's radio wheel (fbstation.h). Linked into each app or payload that wants
// one (sdk/station.mk). Ported from FruityMusic's own station (console-tested 2026-12-13, its src/radio/game.c), made
// for several apps at once. Game 01.002.001 (PPSA38500) only; addresses are runtime VAs (image at 0x400000).
//
// Who owns what (docs/internals.md "Radio stations"):
// - The game-wide things (the station list, the UI row table, the text dictionary we add names to, the song-line hook)
//   are changed only under one lock that every app using this library takes: flock on FB_STATION_LOCK. The kernel lets
//   go of it when an app dies, so a crash never leaves it held. Nothing in phoned changes: it already hands out the
//   memory (fb_data_alloc / fb_code_alloc, by tag: the same tag gives every app the same block), runs native calls
//   one at a time (fb_native_ex) and writes the hook site (fb_hook_write).
// - Shared state lives in the game's memory, in one data-space block every app finds by its tag ("fb.radio"): the
//   rows table that replaces the game's, which app has which station, the song-line list. So it is the same for every
//   app, survives an app restarting, and goes away with the game.
// - Each station has its own block ("fb.st.<hash>"): its asset copy, its name's text object, its two label buffers.
//   Only the app that has the station open writes its label.
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "fbstation.h"
#include "emoji_text.h"   // (the wheel's font has no emoji either: they go)
#ifndef FBST_OPS   // (tests/station_test.py puts a fake game and a fake phoned in here)
#include <sys/sysctl.h>
#include <sys/user.h>
#include <ps5/kernel.h>
#include "fbcode.h"
#include "fbgame.h"
#define st_data_alloc   fb_data_alloc
#define st_code_alloc   fb_code_alloc
#define st_code_write   fb_code_write
#define st_hook_write   fb_hook_write
#define st_native       fb_native_ex
#define st_game_pid     fb_game_pid
#define st_game_version fb_game_version
#define st_rd(a, v, n)  kernel_proc_copyout(G.pid, (intptr_t)(a), (v), (n))
#define st_wr(a, v, n)  kernel_proc_copyin(G.pid, (v), (intptr_t)(a), (n))
static int st_proc_comm(int pid, char *comm, size_t n) {   // 0: pid runs (its command name in comm)
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid }; static uint8_t b[8192]; size_t len = sizeof b;
    if (pid <= 0 || sysctl(mib, 4, b, &len, NULL, 0) || len < sizeof(struct kinfo_proc)) return -1;
    const struct kinfo_proc *k = (const struct kinfo_proc *)b;
    if (k->ki_pid != pid) return -1;
    snprintf(comm, n, "%s", k->ki_comm); return 0;
}
static int st_pid_alive(int pid) { char c[32]; return !st_proc_comm(pid, c, sizeof c); }
static int st_game_alive(int pid) { char c[32]; return !st_proc_comm(pid, c, sizeof c) && !strncmp(c, "eboot.bin", 9); }
#define st_sym(pid, name) (fb_syms_ready(pid) ? fb_sym(pid, name) : 0)
// n bytes of the game's code at a, read by this payload through the game's page tables (the kernel's direct map), as
// phoned and FruityMusic read hook sites: code pages are execute-only, a plain copy faults. Read only; nothing in the
// game reads code as data. 0 ok
static int st_code_read(int pid, uint64_t a, void *v, size_t n) {
    intptr_t proc = kernel_get_proc(pid); uint64_t d[2];
    if (!proc || !KERNEL_OFFSET_VMSPACE_VM_PMAP) return -1;
    uint64_t vms = (uint64_t)kernel_getlong(proc + KERNEL_OFFSET_PROC_P_VMSPACE);
    if (!vms || kernel_copyout((intptr_t)(vms + KERNEL_OFFSET_VMSPACE_VM_PMAP + 32), d, sizeof d)) return -1;
    uint64_t dmap = d[0] - d[1], cr3 = d[1]; uint8_t *p = v;
    while (n) {
        uint64_t e = cr3 & 0x000ffffffffff000ull, pa = (uint64_t)-1, lim = 0;
        for (int sh = 39; sh >= 12; sh -= 9) {
            e = (uint64_t)kernel_getlong((intptr_t)(dmap + e + ((a >> sh) & 0x1ff) * 8));
            if (!(e & 1)) return -1;
            if ((e & 0x80) || sh == 12) {
                e &= (1ull << 52) - (1ull << sh); pa = e | (a & ((1ull << sh) - 1)); lim = (e | ((1ull << sh) - 1)) + 1; break;
            }
            e &= 0x000ffffffffff000ull;
        }
        if (pa == (uint64_t)-1 || lim <= pa) return -1;
        size_t c = (size_t)(lim - pa); if (c > n) c = n;
        if (kernel_copyout((intptr_t)(dmap + pa), p, c)) return -1;
        a += c; p += c; n -= c;
    }
    return 0;
}
#endif
#ifndef FB_STATION_DIR
#define FB_STATION_DIR  "/data/fruitbasket/stations"
#endif
#define FB_STATION_LOCK FB_STATION_DIR "/lock"
#define GAME_VERSION    "01.002.001"

// ---- the game (01.002.001). "(game fact: ...)": read in the game's code; FruityMusic's NOTES.md and
// scratch/wheel-capacity-re.md give the function and instructions for each ----
#define RADIO_PTR    0xE0EC6C0ull   // (game fact: [RADIO_PTR] = the radio object; RADIO_OBJECT in sdk/game)
#define R_UI_ROWS    0x8u           // (game fact: UI rows {u32 station hash, u32 text key, u64 icon key, u32}, 0x18 B)
#define R_UI_COUNT   0x10u          // (game fact: u16 row count; the only reader 0x6ECFE20 reads it before the pointer)
#define R_UI_CAP     0x12u          // (game fact: u16 capacity, read by no code found)
#define R_LIST       0x40u          // (game fact: station pointer list, 256 slots up to +0x840)
#define R_COUNT      0x840u         // (game fact: u32 station count; 141 = all the game's stations loaded)
#define R_WHEEL      0x964u         // (game fact: u32 stations on the wheel, sorted first in the list)
#define R_LIST_DIRTY 0x978u         // (game fact: 1 = re-sort the list, cleared at 0x6A9FD55)
#define R_INIT       0x979u         // (game fact: radio init sets it 0 at 0x3D74F2C)
#define R_CALLBACKS  0xD88u         // (game fact: callback list {u32 cap, u32 count, u64 entries})
#define R_TUNED      0xF68u         // (game fact: tuned station, 0 = none; heap dump)
#define LIST_MAX     256u           // (game fact: the station list's slots; index 255 means "none" to scripts)
#define ST_ASSET     0x368u         // (game fact: station +0x368 = asset)
#define ST_TRACKS    0x14u          // (game fact: station +0x14 = track count)
#define AS_FLAGS     0x1u           // (game fact: (f & 0xC) == 4 or (f & 0x30) == 0x10 hides the station, 0x6A9FC39)
#define AS_HASH      0x8u
#define AS_ORDER     0xCu           // (game fact: i32 sort key, comparator 0x48CDF20)
#define AS_RULES     0x3Cu
#define DONOR_HASH   0xBDB27099u    // an unnamed station in the game's data, never on the wheel: our template
#define MUDCLUB_HASH 0xFD094486u    // Thrillbilly Mud Club: hidden, with its own row (its picture: our default icon)
#define VAULT_HASH   0x914C61B6u    // The Vault: story-locked
#define RANDOM_HASH  0xEBE23568u    // "random station"
#define VAULT_ICON   0x718DC4E912037335ull   // audio_mix_the_vault: our pictures' records are copies of its record
#define MUDCLUB_ICON 0x4565E7460CD71E92ull   // radio_mudclub (preloaded by the wheel)
#define DEF_TEXT     0xA4CB4487u    // (game fact: the text key 0x6ECFE65 gives a station without a row)
// station factory (the radio init's own make branch, 0x3D74988..0x3D74EEA)
#define ST_SIZE      0x670u         // (game fact: 0x3D74988 mov edi,0x670)
#define FN_NEW       0x46B700ull    // (game fact: operator new; GAME_NEW in sdk/game)
#define FN_CTOR      0x48CE060ull   // (game fact: station constructor, only a memset inside)
#define FN_ADDLIST   0x29360F0ull   // (game fact: per rule's track list, 0x3D74CFE)
#define ALLOC_GLOBAL 0xEB911A8ull   // (game fact: 0x46B780)
#define HANDLE_TABS  0xE0F41C0ull   // (game fact: 0x3D74BBB, 10 tables)
#define ASSET_MGR    0xE0F41D0ull   // (game fact: 0x3D74C42)
// wheel open, buttons
#define TIME_FLAGS   0xB1B71ACull   // (game fact: u16 time flags, bit 0x04 at 0x152D512)
#define CB_VTABLE    0xA6EE5A8ull   // (game fact: callback entry vtable, constructor 0x4CFC1E0)
#define SCRIPT_CTX   0xAFC28B8ull   // (game fact: 3 script context pointers, read at 0x14178CF)
#define DELEGATE_VT  0xA6AD150ull   // (game fact: delegate +8, set at 0x71EE4D6)
#define WHEEL_FN     0x0010A92Eu    // the radio wheel's station callback function (live probe, not a binary fact)
#define PAD_HELD     0xE463660ull   // (game fact: pad 0 = 0xE463630, held word +0x30 built at 0x881265D)
#define PAD_L2       0x1u
#define PAD_R2       0x2u
#define PAD_L3       0x200u
// text (a station's name is a text object {vtable TEXT_VT, char *} found by its key)
#define TEXT_VT      0xA7B7D20ull
#define TX_SETS      0xEB6B2F8ull
#define TX_ORDER     0xEB6B318ull
#define TX_ORDER_N   0xEB6B314ull
#define TX_ID_BASE   0xEB6B208ull
#define TX_ID_GEN    0xEB6B20Cull
#define TX_POOL      0xEB6B238ull
#define TX_STRIDE    0xEB6B240ull
#define TX_COUNT     0xEB6B244ull
#define TX_LOADED    0xEB6B258ull
#define TX_NOP       0x411550ull    // (game fact: xor eax, eax; ret: the text vtable's slots 3..6)
#define TX_DTOR      0x8FCDBA0ull   // (game fact: text vtable slot 0, frees [obj+8])
#define TX_DTOR_DEL  0x8FCDBB0ull   // (game fact: slot 1, frees [obj+8] and obj)
#define TX_GET       0x8FCDBE0ull   // (game fact: slot 2, [rdx+0x18] = [obj+8])
// the wheel's event queue (live label)
#define EV_MGR       0xEB688E0ull
#define EV_LISTEN    0x2C790E9Cu
#define EV_SELECT    0x984750E7u    // "station focused"
#define EV_LIST      0x25F3C684u
// pictures: the game's asset catalog (docs/internals.md "Radio stations", tools/iconprobe; console-read 2026-12-14)
#define ICON_BUCKETS 0xE779C10ull   // (game fact: u64 *[4096] by key & 0xFFF, entries sorted by their low 41 bits = key >> 23)
#define ICON_COUNTS  0xE777C00ull   // (game fact: u16[4096])
#define ICON_PAGES   0xE776C00ull   // (game fact: page structs [255]; entry bits 41..48 the page, 49..63 the record)
#define ICON_SLOTS   0xEB6F230ull   // (game fact: [ICON_SLOTS] + (u16 [record + 6] << 4): the texture)
#define CAT_BUILT    0xE777BF8ull   // (game fact: u8 1 once the catalog is built, 0x2D17E57; 0 while a mount rebuilds it)
#define CAT_NPAGES   0xE776BF0ull   // (game fact: u32 pages in use; every page walk stops there, the mount stops at 255)
#define CAT_HANDLES  0xE9607F0ull   // (game fact: [page + 1] = the page's records, the streamer's handle -> record 0x10842E9)
#define CAT_REQUEST  0x1BAC2F0ull   // (game fact: request(keys, n, 3, 8, 0) -> entry, as the script native 0x71717CA)
#define TEX_VTABLE   0xA798C50ull
#define TEX_BC7      0x62
// song line: "current track of a station" (rdi = station), NULL for ours
#define TRACK_FN     0x1F482B0ull   // (game fact: RADIO_STATION_TRACK in sdk/game; 8-aligned)
static const uint8_t TRACK_HEAD[8] = { 0x55, 0x48, 0x89, 0xE5, 0x41, 0x56, 0x53, 0x48 };   // push rbp; mov rbp,rsp; push r14; push rbx; (48: next insn)

// ---- our blocks (phoned's data space) ----
#define FBR_TAG      "fb.radio"
#define FBR_MAGIC    0x31524246u    // "FBR1"
#define FBR_LAYOUT   2u             // this file's layout of the shared block; another app's must match (2: own pictures)
#define FBR_SLOTS    16u            // stations per game run, all apps together
#define FBR_ROWN     128u           // rows in our table (the game has ~24)
#define FBR_VT       0x40u          // the text vtable (8 slots) our name objects use
#define FBR_BLANK    0x80u          // u64 per slot: stations the song-line cave answers NULL for
#define FBR_SLOT     0x100u         // FBR_SLOTS x 0x50
#define FBR_ROWS     0x600u
#define FBR_SIZE     (FBR_ROWS + FBR_ROWN * 0x18u)   // 0x1200
typedef struct {
    uint32_t magic, layout;
    uint64_t radio;                 // the radio object this is for
    uint64_t rows0;                 // the table that was in before ours (the game's), its count and capacity
    uint16_t count0, cap0, count, rows_in;   // our table's count; rows_in 1: the radio reads ours
    uint32_t res0, res1;            // (layout 1: The Vault's picture owner)
    uint32_t vt_ok, made;           // our text vtable written; stations made in this game run
    uint64_t def_icon; uint32_t x10, pad;   // the icon key of a station without its own picture, row +0x10
} fbr_hdr;                          // 0x40
typedef struct {
    uint32_t hash, text;            // station hash (0: free slot); its name's text key (0: none in)
    uint64_t station, asset, blk;   // the station (never freed), its asset (in blk), its block
    int32_t pid;                    // the app that has it open (0: closed)
    uint8_t open, vis, hid, flags;  // 1: shown; the asset's flags byte shown / hidden; FB_STATION_*
    uint64_t tx_dict, tx_groups;    // the dictionary and its groups we wrote our name into (0: not in)
    uint32_t tx_cap, tx_slot, tx_idx; int32_t order;
    uint64_t icon_key;              // the picture key its row shows (its own, once painted; 0: the plain one)
} fbr_slot;                         // 0x50
#define ST_TAGFMT    "fb.st.%08x"
#define ST_BLK_SIZE  0x240u
#define SB_ASSET     0x0u           // the asset copy (at the donor's address mod 16), room 0x80
#define SB_ASZ       0x80u
#define SB_TXOBJ     0x80u          // our name's text object {vtable, char *}
#define SB_LBL_A     0xC0u          // two label buffers, used in turn (0xC0 each)
#define SB_LBL_B     0x180u
#define LBL_MAX      0xC0u
#define CALL_TAG     "fb.radio.call"
// The catalog cave (icat.asm). (The first version, tag "fb.radio.icat", wrote one entry past the end of the bucket's heap
// block: the game crashed at the next save load. This one has its own tag, so it never takes the old one's block.)
#define ICAT_TAG     "fb.radio.icat2"
#define ICAT_BLK     "fb.icat"            // our catalog page: one for every app
#define BLANK_TAG    "fb.radio.blank2"

_Static_assert(sizeof(fbr_hdr) == 0x40, "fbr_hdr");
_Static_assert(sizeof(fbr_slot) == 0x50, "fbr_slot");
_Static_assert(FBR_SLOT + FBR_SLOTS * sizeof(fbr_slot) <= FBR_ROWS, "slots");
_Static_assert(FBR_BLANK + FBR_SLOTS * 8 <= FBR_SLOT, "blank list");

// The call cave (phoned's code space; reads only its ctx): fn(ctx), [ctx] = args {fn, rdi, rsi, rdx, rcx, r8, r9},
// [ctx+8] = ret: ret[0] = rax (0 when fn is 0: no call), ret[1] = fs:[-0x140], the thread's allocator. FruityMusic's
// scratch/caves/call.s (checked with capstone).
static const uint8_t CALL_CODE[87] = {
    0x55, 0x48, 0x89, 0xE5, 0x53, 0x50, 0x48, 0x89, 0xFB, 0x48, 0x8B, 0x07, 0x4C, 0x8B, 0x18, 0x45, 0x31, 0xD2,
    0x4D, 0x85, 0xDB, 0x74, 0x1E,
    0x48, 0x8B, 0x78, 0x08, 0x48, 0x8B, 0x70, 0x10, 0x48, 0x8B, 0x50, 0x18, 0x48, 0x8B, 0x48, 0x20,
    0x4C, 0x8B, 0x40, 0x28, 0x4C, 0x8B, 0x48, 0x30, 0x41, 0xFF, 0xD3, 0x49, 0x89, 0xC2,
    0x48, 0x8B, 0x4B, 0x08, 0x4C, 0x89, 0x11,
    0x64, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x80, 0xC0, 0xFE, 0xFF, 0xFF,
    0x48, 0x89, 0x41, 0x08, 0x48, 0x83, 0xC4, 0x08, 0x5B, 0x5D, 0xC3 };
// The song-line cave (48 bytes): rdi is one of the FBR_SLOTS stations in the list (data space) -> return NULL; else
// the function's own first 7 bytes and back, or (chain != 0: another mod's jump was at the site) a jump to where that
// one went. Uses only rax and r11 (free at a call's entry). Everything it needs is in its own bytes or data space.
// (The first version, tag "fb.radio.blank", fell out of its list loop into the NULL answer: every station had no
// current track, so no song names on the wheel and no in-car dancing anywhere. This one has its own tag: the site is
// moved to it with one 8-byte write, the old cave is left unused, never rewritten while the game may run it.)
#define BLANK_TAG_OLD "fb.radio.blank"
#define BLANK_LEN 48
#define BLANK_HEAD 33   // (the list check; then the way on at +33)
static const uint8_t BLANK_OLD_HEAD[7] = { 0x48, 0x85, 0xFF, 0x74, 0x1F, 0x49, 0xBB };   // the first version's start
#define BLANK_OLD_ON 36                                                                    // ... and its way on
static void blank_code(uint8_t c[BLANK_LEN], uint64_t cave, uint64_t list, uint64_t chain) {
    static const uint8_t head[] = {
        0x49, 0xBB, 0,0,0,0,0,0,0,0,  // mov r11, list
        0xB8, FBR_SLOTS, 0, 0, 0,     // mov eax, FBR_SLOTS
        0x49, 0x3B, 0x3B,             // L: cmp rdi, [r11]     (rdi 0 matches an empty slot: NULL for no station)
        0x74, 0x0A,                   // je hit
        0x49, 0x83, 0xC3, 0x08,       // add r11, 8
        0xFF, 0xC8,                   // dec eax
        0x75, 0xF3,                   // jne L
        0xEB, 0x03,                   // jmp cont              (not in the list: the function as usual)
        0x31, 0xC0, 0xC3 };           // hit: xor eax, eax; ret
    _Static_assert(sizeof head == BLANK_HEAD, "blank head");
    memset(c, 0xCC, BLANK_LEN);
    memcpy(c, head, sizeof head); memcpy(c + 2, &list, 8);
    if (chain) {                                                 // cont: jmp chain (the other mod's code)
        int32_t rel = (int32_t)((int64_t)chain - (int64_t)(cave + sizeof head + 5));
        c[sizeof head] = 0xE9; memcpy(c + sizeof head + 1, &rel, 4);
        return;
    }
    memcpy(c + sizeof head, TRACK_HEAD, 7);                      // cont: push rbp; mov rbp,rsp; push r14; push rbx
    int32_t back = (int32_t)((int64_t)(TRACK_FN + 7) - (int64_t)(cave + sizeof head + 12));
    c[sizeof head + 7] = 0xE9; memcpy(c + sizeof head + 8, &back, 4);   // jmp TRACK_FN + 7
}

// ---- process state ----
struct fb_station {
    int slot, dead, gpid; unsigned flags; uint32_t hash, text; uint64_t station, blk, radio;
    char slug[32], id[32], name[96], label[LBL_MAX];
    void (*log)(const char *fmt, ...);
    double tick_t, alive_t, keep_t, chk_t, sync_t, icon_t;
    int evq[16], evn, tuned, focused, blank_ok;
    uint32_t last, trig; int trig_n, trig_done, trig_in; double seen, lock, up;   // pad
    struct { int req, pending, fails, off; double req_t, open_t, pad_t, q_t, sent_t; uint32_t pad, head, cap; uint64_t entry; } lv;
    uint8_t *icon; int icon_on; uint64_t pix;   // our picture (fb_station_icon), its texture's pixels as last painted
    uint64_t ikey; int icat_ok, painted; double req_t, warn_t;   // its catalog key; entry in; painted once; our last request
};
static struct {
    int pid; uint64_t radio, shared, call; int call_ok, lock_fd, lock_n, nolock; uint32_t wheel_id; double wheel_t;
    void (*log)(const char *fmt, ...);
} G = { .lock_fd = -1 };
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
#define L(...) do { if (G.log) G.log(__VA_ARGS__); } while (0)

static int rd(uint64_t a, void *v, size_t n) { return G.pid > 0 && a ? st_rd(a, v, n) : -1; }
static int wr(uint64_t a, const void *v, size_t n) { return G.pid > 0 && a ? st_wr(a, v, n) : -1; }
static uint64_t r64(uint64_t a) { uint64_t v = 0; return rd(a, &v, 8) ? 0 : v; }
static uint32_t r32(uint64_t a) { uint32_t v = 0; return rd(a, &v, 4) ? 0 : v; }
static uint16_t r16(uint64_t a) { uint16_t v = 0; return rd(a, &v, 2) ? 0 : v; }
static uint8_t r8(uint64_t a) { uint8_t v = 0; return rd(a, &v, 1) ? 0 : v; }
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec / 1e9; }
static void nap(int ms) { struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }

static uint32_t joaat(const char *s) {   // the game's one-at-a-time hash, lower case
    uint32_t h = 0;
    for (; *s; s++) { uint8_t c = (uint8_t)*s; if (c >= 'A' && c <= 'Z') c += 32; h += c; h += h << 10; h ^= h >> 6; }
    h += h << 3; h ^= h >> 11; h += h << 15; return h;
}
uint32_t fb_station_hash(const char *slug, const char *id) {
    char b[80]; snprintf(b, sizeof b, "fb.%s.%s", slug ? slug : "", id && id[0] ? id : "main"); return joaat(b);
}

// ---- the lock: every app's changes to the shared things, one at a time (flock: let go by the kernel on exit) ----
static int lock_take(double secs) {   // 0 held (nests), -1 not
    if (G.lock_n) { G.lock_n++; return 0; }
    if (G.lock_fd < 0) {
        mkdir("/data/fruitbasket", 0777); mkdir(FB_STATION_DIR, 0777);
        G.lock_fd = open(FB_STATION_LOCK, O_RDWR | O_CREAT, 0666);
        if (G.lock_fd < 0) { L("stations: can't open the lock file %s (%d)", FB_STATION_LOCK, errno); return -1; }
    }
    double end = now_s() + secs;
    for (;;) {
        if (!flock(G.lock_fd, LOCK_EX | LOCK_NB)) { G.lock_n = 1; return 0; }
        if (errno == ENOSYS || errno == EOPNOTSUPP || errno == EINVAL) {   // (this system has no flock: one app at a time is safe)
            static int said; if (!said++) L("stations: no file locks here (%d): working without the lock", errno);
            G.lock_n = 1; G.nolock = 1; return 0;
        }
        if (errno != EWOULDBLOCK && errno != EINTR) { L("stations: lock: error %d", errno); return -1; }
        if (now_s() >= end) return -1;
        nap(20);
    }
}
static void lock_give(void) { if (G.lock_n && !--G.lock_n && !G.nolock) flock(G.lock_fd, LOCK_UN); }

// ---- the shared block ----
static uint64_t slot_at(int i) { return G.shared + FBR_SLOT + (uint64_t)i * sizeof(fbr_slot); }
static int hdr_get(fbr_hdr *h) { return rd(G.shared, h, sizeof *h); }
static int hdr_put(const fbr_hdr *h) { return wr(G.shared, h, sizeof *h); }
static int slot_get(int i, fbr_slot *s) { return rd(slot_at(i), s, sizeof *s); }
static int slot_put(int i, const fbr_slot *s) { return wr(slot_at(i), s, sizeof *s); }

static int status_of(int st) {   // PH_CODE_* -> FB_STATION_*
    return st == PH_CODE_NOGAME || st == PH_CODE_NOPOOL ? FB_STATION_NOGAME : st == PH_CODE_FULL ? FB_STATION_FULL :
           st == PH_CODE_BAD ? FB_STATION_BAD : FB_STATION_OLDHOST;
}

// ---- native calls on the script thread, through phoned's queue and our call cave ----
static int call_cave(void) {   // 0: the cave is in (once per game run)
    if (G.call && G.call_ok) return 0;
    int st = 0; uint64_t at = st_code_alloc(CALL_TAG, sizeof CALL_CODE, 0, &st);
    if (!at) { L("stations: code space: %s", fb_code_err(st)); return -1; }
    st = st_code_write(CALL_TAG, 0, CALL_CODE, sizeof CALL_CODE, NULL);   // (the same bytes as any other app's: fine)
    if (st != PH_CODE_OK) { L("stations: call cave: %s", fb_code_err(st)); return -1; }
    G.call = at; G.call_ok = 1; return 0;
}
// fn(a0..a5): 0 ok (*rax, *tls: the thread's allocator); -5 no native calls (phoned before 0.2.9 / not running), -6 not
// run yet (phoned holds calls until the game is in play: try again), -4 failed
// The first call of an open (fn 0, alloc_check) waits 5 s: an app retrying while the game loads hears "try again" soon.
// The rest wait up to 20 s: a call in the middle of making a station can't be retried (it may have run), and the block
// can be held longer than 5 s by phoned's home icons, which wait for the phone's own script (~20 s on the console).
// Apps' calls run one at a time in the order asked (25 ms each), so two apps opening stations at once don't starve.
static int ncall(const char *slug, uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                 uint64_t *rax, uint64_t *tls) {
    if (call_cave()) return -4;
    uint64_t a[7] = { fn, a0, a1, a2, a3, a4, a5 }, ret[3] = { 0 };
    int st = PH_NATIVE_BUSY;
    for (int t = 0; t < 4 && st == PH_NATIVE_BUSY; t++) {
        if (t) nap(50);
        st = st_native(slug, G.call, a, 7, ret, PH_NATIVE_ANY_TIME | (fn ? PH_NATIVE_WAIT(20) : PH_NATIVE_WAIT(5)), 0, NULL, NULL);
    }
    if (st == PH_NATIVE_OK && st_game_pid() && st_game_pid() != G.pid) { L("stations: the game changed during a call"); return -4; }
    if (st != PH_NATIVE_OK) {
        L("stations: native call %llx: %s", (unsigned long long)fn, fb_native_err(st));
        return st == PH_NATIVE_OLDHOST || st == PH_NATIVE_NOHOST ? -5 : st == PH_NATIVE_TIMEOUT || st == PH_NATIVE_NOGAME ? -6 : -4;
    }
    if (rax) *rax = ret[0];
    if (tls) *tls = ret[1];
    return 0;
}

// ---- the station list ----
static uint64_t station_asset(uint64_t st) { return st ? r64(st + ST_ASSET) : 0; }
static uint32_t list_read(uint64_t *list) {   // the station list, its count (0: unreadable)
    uint32_t n = r32(G.radio + R_COUNT);
    return n && n <= LIST_MAX && !rd(G.radio + R_LIST, list, 8ull * n) ? n : 0;
}
static int list_index(uint64_t st) {
    static uint64_t list[LIST_MAX]; uint32_t n = list_read(list);
    for (uint32_t i = 0; st && i < n; i++) if (list[i] == st) return (int)i;
    return -1;
}

// ---- the station factory (the radio init's own make branch, with the game's code doing the work) ----
// A u32 asset reference -> object, as the game's inline conversion (0x3D74B8E..0x3D74C3B) and 0x16C1650 do it.
// 0 when the game would fail it, resolve it lazily (0xAD6AC0) or redirect it (0x16C16DD).
static uint64_t asset_ref(uint32_t R, uint32_t *cls) {
    if ((R >> 1) > 0x7FFFFFFEu) return 0;
    uint32_t t = (R >> 20) & 0xF; if (t > 9) return 0;
    uint64_t T = r64(HANDLE_TABS + t * 8ull); if (!T) return 0;
    uint32_t c = R >> 24; if (c >= r16(T + 0x60)) return 0;
    uint64_t C = r64(T + 0x58); if (!C) return 0; C += c * 0xF8ull;
    if (r8(C + 0xF1) != 1) return 0;
    uint32_t i = R & 0x7FFFF, v;
    if (R & 0x80000) { if (i >= r32(C + 0x1C)) return 0; uint64_t p = r64(C + 0x28); if (!p) return 0; v = (r32(p + i * 8ull + 4) & 0xFFFFFF) | (R & 0xFF000000u); }
    else {
        if (i >= r32(C + 0x94)) return 0;
        uint64_t E = r64(C + 0x98); if (!E) return 0; E += i * 10ull;
        uint32_t e0 = r32(E), e1 = r32(E + 4);
        if (e0 && e1 + 2u <= 2u) return 0;
        v = e1;
    }
    if (v + 2u < 3u) return 0;
    uint64_t M = r64(ASSET_MGR); if (!M) return 0;
    uint32_t c2 = v >> 24; if (c2 >= r16(M + 0x60)) return 0;
    uint64_t C2 = r64(M + 0x58); if (!C2) return 0; C2 += c2 * 0xF8ull;
    if (r8(C2 + 0xF1) != 1) return 0;
    uint32_t off = v & 0xFFFFFF; if (off >= r32(C2 + 0x18)) return 0;
    uint64_t base = r64(C2 + 0x10); if (!base) return 0;
    uint64_t obj = base + off; uint32_t red = r32(M + 0xB0); uint8_t b = r8(obj);
    if (red != 0xFFFFFFFFu && red == b) return 0;
    *cls = r8(M + 0xD4) ? r32(obj) : b;
    return obj;
}
static uint32_t asset_size(uint64_t A) {   // as the game reads it (0x2936232..0x29363DD)
    uint32_t n = r32(A + AS_RULES); if (n > 16) return 0;
    uint64_t a = A + 0x40 + 12ull * n; uint32_t m = r32(a); if (m > 64) return 0;
    uint64_t P = m ? ((a + 7) & ~3ull) + 8ull * m : a + 4;
    uint32_t k = r32(P); if (k > 64) return 0;
    uint64_t end = k ? ((P + 7) & ~3ull) + 12ull * k : P + 4;
    return (uint32_t)(((end - A) + 7) & ~7ull);
}
typedef struct { uint64_t Sd, Ad, d388; uint32_t asz, lead, nr; uint8_t abuf[SB_ASZ]; uint64_t lists[8]; uint8_t masks[8], vis, hid; } donor_t;
static int donor_read(const uint64_t *list, uint32_t n, donor_t *d) {
    memset(d, 0, sizeof *d);
    for (uint32_t i = 0; i < n && !d->Sd; i++) { uint64_t a = station_asset(list[i]); if (a && r32(a + AS_HASH) == DONOR_HASH) { d->Sd = list[i]; d->Ad = a; } }
    if (!d->Sd) { L("stations: the template station %08x isn't in the list", DONOR_HASH); return -1; }
    d->asz = asset_size(d->Ad); d->lead = (uint32_t)(d->Ad & 0xF);
    if (r8(d->Ad) != 0x10 || !d->asz || d->lead + d->asz > SB_ASZ || rd(d->Ad, d->abuf, d->asz)) { L("stations: the template's asset doesn't look right"); return -1; }
    memcpy(&d->nr, d->abuf + AS_RULES, 4);
    if (!d->nr || d->nr > 8) { L("stations: the template has %u rules", d->nr); return -1; }
    for (uint32_t j = 0; j < d->nr; j++) {
        uint32_t R; memcpy(&R, d->abuf + 0x40 + 12 * j, 4); d->masks[j] = d->abuf[0x48 + 12 * j];
        uint32_t cls = 0; d->lists[j] = asset_ref(R, &cls);
        if (!d->lists[j] || cls != 0x11) { L("stations: the template's rule %u (%08x) isn't a track list", j, R); return -1; }
    }
    d->d388 = r64(d->Sd + 0x388);
    if (!d->d388) { L("stations: the template's +388 is 0"); return -1; }
    uint8_t vis = d->abuf[AS_FLAGS];
    if ((vis & 0xC) == 4) vis &= (uint8_t)~0x4;
    if ((vis & 0x30) == 0x10) vis &= (uint8_t)~0x10;
    if (vis & 0x30) { L("stations: the template's flags %02x have no clean hidden form", d->abuf[AS_FLAGS]); return -1; }
    d->vis = vis; d->hid = vis | 0x10;
    return 0;
}
static int alloc_check(const char *slug) {   // the script thread allocates from the boot path's global allocator: 0
    uint64_t tls = 0, g = r64(ALLOC_GLOBAL);
    int r = ncall(slug, 0, 0, 0, 0, 0, 0, 0, NULL, &tls);
    if (r) return r;
    if (!g || (tls && tls != g)) { L("stations: the script thread's allocator %llx isn't the global one %llx: nothing made", (unsigned long long)tls, (unsigned long long)g); return -1; }
    return 0;
}
// One station, not in the list yet (nothing can see it): the asset copy at A (the template's bytes, hash h, shown
// flags, order ord), 0x46B700(0x670), the constructor, the init loop's finalize with 0x29360F0 per rule. 0: failed (an
// object made before the failure stays: 0x670 bytes of the game's heap).
static uint64_t station_make(const char *slug, const donor_t *d, uint64_t A, uint32_t h, int32_t ord) {
    static uint8_t nb[SB_ASZ], chk[SB_ASZ];
    memcpy(nb, d->abuf, d->asz); memcpy(nb + AS_HASH, &h, 4); nb[AS_FLAGS] = d->vis; memcpy(nb + AS_ORDER, &ord, 4);
    if (wr(A, nb, d->asz) || rd(A, chk, d->asz) || memcmp(chk, nb, d->asz)) { L("stations: %08x: asset write failed", h); return 0; }
    uint64_t s = 0, z = 0;
    if (ncall(slug, FN_NEW, ST_SIZE, 0, 0, 0, 0, 0, &s, NULL)) return 0;
    if (!s || (s & 0xF)) { L("stations: %08x: the game gave no memory (%llx)", h, (unsigned long long)s); return 0; }
    if (ncall(slug, FN_CTOR, s, A, 0, 0, 0, 0, NULL, NULL)) return 0;
    if (r64(s + 0x18) != s + 0x20 || r64(s + 0x10) != 0x20 || r64(s + ST_ASSET) != A || r64(s + 0x600)) { L("stations: %08x: the constructor's fields aren't as expected", h); return 0; }
    uint16_t rnd[2] = { (uint16_t)(h * 0x5CDCFAA7u), (uint16_t)((h * 0x5CDCFAA7u >> 16) & 0x7FFF) }; uint8_t one = 1;
    if (wr(s, &s, 8) || wr(s + 0x620, rnd, 4) || wr(s + 0x659, &one, 1)) return 0;
    for (uint32_t j = 0; j < d->nr; j++) {
        uint8_t m = d->masks[j];
        if (ncall(slug, FN_ADDLIST, s, d->lists[j], m >> 3 & 1, m >> 2 & 1, m >> 1 & 1, m & 1, NULL, NULL)) return 0;
    }
    static const uint8_t tail[16] = { 0,0,0,0, 0,0,0,0, 0,0,0,0, 0x20,0xBC,0xBE,0x4C };   // (game fact: 0x9EABB90)
    static const uint8_t zero[0x48];
    if (wr(s + 0x388, &d->d388, 8) || wr(s + 0x5F0, zero, 0x10) || wr(s + 0x600, zero, 0x12) || wr(s + 0x614, &z, 8) ||
        wr(s + 0x61C, zero, 2) || wr(s + 0x62C, zero, 4) || wr(s + 0x634, zero, 4) || wr(s + 0x63C, tail, 16)) return 0;
    if (!r32(s + 0x3C8)) { L("stations: %08x: no track list map after 0x29360F0", h); return 0; }
    L("stations: %08x: made station %llx (asset %llx, order %d)", h, (unsigned long long)s, (unsigned long long)A, ord);
    return s;
}
static int list_append(uint64_t S) {   // slot first, then the count (readers load the count, then index), then re-sort
    uint32_t c = r32(G.radio + R_COUNT); uint8_t one = 1;
    if (!c || c >= LIST_MAX - 1) { L("stations: the station list is full (%u)", c); return FB_STATION_FULL; }
    uint32_t c1 = c + 1;
    if (wr(G.radio + R_LIST + c * 8ull, &S, 8) || r32(G.radio + R_COUNT) != c || wr(G.radio + R_COUNT, &c1, 4)) { L("stations: list append failed"); return FB_STATION_FAILED; }
    wr(G.radio + R_LIST_DIRTY, &one, 1);
    return 0;
}

// ---- names: a text key of our own in a dictionary the wheel reads (wheel-capacity-re.md §9) ----
static uint64_t text_dict(uint32_t handle, uint32_t *idx_out) {
    uint32_t idx = handle & 0x3FFFFF;
    if (idx == 0x3FFFFF || idx >= r32(TX_COUNT)) return 0;
    uint64_t bits = r64(TX_LOADED), pool = r64(TX_POOL); uint8_t b = 0;
    if (!bits || !pool || rd(bits + (idx >> 3), &b, 1) || !(b & (1u << (idx & 7)))) return 0;
    uint64_t p = r64(pool + (uint64_t)idx * r32(TX_STRIDE));
    p = p ? r64(p) : 0;
    if (idx_out) *idx_out = idx;
    return p;
}
static uint64_t dict_find(uint64_t p, uint32_t hash) {
    uint32_t cap = p ? r32(p) : 0; uint64_t groups = p ? r64(p + 8) : 0;
    if (!cap || !groups || (cap & (cap - 1)) || cap > 0x10000) return 0;
    for (uint32_t g = (hash >> 7) & (cap - 1), probes = 0; probes < cap; g = (g + 1) & (cap - 1), probes++) {
        uint8_t ctl[16]; uint64_t gb = groups + (uint64_t)g * 0x110; int empty = 0;
        if (rd(gb, ctl, 16)) return 0;
        for (int s = 0; s < 16; s++) {
            if (ctl[s] & 0x80) empty = 1;
            if (ctl[s] == (hash & 0x7F) && r32(gb + 0x10 + s * 16) == hash) return r64(gb + 0x18 + s * 16);
        }
        if (empty) return 0;
    }
    return 0;
}
static uint64_t text_find(uint32_t hash, uint64_t *dict, uint32_t *didx) {   // as 0x236B340 searches (never writes)
    uint32_t n = r32(TX_ORDER_N), base = r32(TX_ID_BASE), gen = (r32(TX_ID_GEN) & 0x3F) << 22;
    uint64_t order = r64(TX_ORDER), sets = r64(TX_SETS);
    if (!order || !sets || n > 256) return 0;
    for (uint32_t i = n; i-- > 0; ) {
        uint64_t set = r64(sets + (r64(order + i * 8ull) >> 32) * 8);
        uint32_t m = set ? r32(set + 4) : 0; uint64_t arr = set ? r64(set + 8) : 0;
        if (!arr || m > 4096) continue;
        for (uint32_t k = m; k-- > 0; ) {
            uint32_t id = r32(arr + k * 8ull + 4), idx = 0;
            if (!(~id & 0xFFFFFFF)) id = 0xFFFFFFF;
            uint64_t D = text_dict(((id - base) & 0x3FFFFF) | gen, &idx), o = dict_find(D, hash);
            if (o) { if (dict) *dict = D; if (didx) *didx = idx; return o; }
        }
    }
    return 0;
}
typedef struct { uint32_t k, z; uint64_t v; } tx_ent;
static int text_ok(const fbr_slot *s) {   // our entry still in the dictionary we wrote it into
    if (!s->tx_dict) return 0;
    uint32_t idx = 0; uint64_t D = text_dict(s->tx_idx, &idx);
    if (D != s->tx_dict || r64(D + 8) != s->tx_groups || r32(D) != s->tx_cap) return 0;
    uint64_t g = s->tx_groups + (s->tx_slot >> 4) * 0x110ull; uint32_t k = s->tx_slot & 15; uint8_t c = 0; tx_ent e;
    if (rd(g + k, &c, 1) || rd(g + 0x10 + k * 16ull, &e, sizeof e)) return 0;
    return c == (s->text & 0x7F) && e.k == s->text && e.v == s->blk + SB_TXOBJ;
}
// Into an empty slot of the group where the lookup for key stops, only if that group keeps another empty or deleted
// byte (every other key's lookup stops where it did). Entry first, control byte last. 0 in
static int text_put(uint64_t D, uint32_t idx, uint32_t key, uint64_t obj, fbr_slot *s) {
    uint32_t cap = r32(D); uint64_t groups = r64(D + 8);
    if (!cap || (cap & (cap - 1)) || cap > 0x10000 || !groups) return -1;
    for (uint32_t g = (key >> 7) & (cap - 1), probes = 0; probes < cap; g = (g + 1) & (cap - 1), probes++) {
        static uint8_t grp[0x110]; uint64_t gb = groups + (uint64_t)g * 0x110;
        if (rd(gb, grp, sizeof grp)) return -1;
        int stops = 0, fs = -1;
        for (int k = 0; k < 16; k++) {
            if (grp[k] & 0x80) { stops++; if (grp[k] == 0x80 && fs < 0) fs = k; continue; }
            uint32_t kk; memcpy(&kk, grp + 0x10 + k * 16, 4);
            if (grp[k] == (key & 0x7F) && kk == key) return -1;   // (in already: not ours to touch)
        }
        if (!stops) continue;
        if (fs < 0 || stops < 2) return -1;
        tx_ent e = { key, 0, obj }; uint8_t c = 0, mine = (uint8_t)(key & 0x7F);
        if (wr(gb + 0x10 + fs * 16ull, &e, sizeof e) || rd(gb + fs, &c, 1) || c != 0x80 || wr(gb + fs, &mine, 1)) return -1;
        s->text = key; s->tx_idx = idx; s->tx_dict = D; s->tx_groups = groups; s->tx_cap = cap; s->tx_slot = g * 16 + (uint32_t)fs;
        return 0;
    }
    return -1;
}
static void text_out(fbr_slot *s) {
    if (s->tx_dict && text_ok(s)) {
        uint64_t g = s->tx_groups + (s->tx_slot >> 4) * 0x110ull; uint32_t k = s->tx_slot & 15; uint8_t e80 = 0x80; tx_ent z = { 0, 0, 0 };
        if (!wr(g + k, &e80, 1)) wr(g + 0x10 + k * 16ull, &z, sizeof z);
    }
    s->tx_dict = 0;
}
// Our name's text key in (or still in): the key, 0 = not (the row gets the game's default name). rows: a table whose
// text keys say which dictionaries the wheel reads.
static uint32_t text_in(fbr_slot *s, const uint8_t *rows, uint16_t c0) {
    char kb[24]; snprintf(kb, sizeof kb, "fb.%08x.name", s->hash);
    uint32_t key = joaat(kb); uint64_t obj = s->blk + SB_TXOBJ;
    if (s->tx_dict && s->text == key && text_ok(s)) return key;
    s->tx_dict = 0;
    uint64_t f = text_find(key, NULL, NULL);
    if (f && f != obj) { L("stations: text key %08x is the game's: no name of our own", key); return 0; }
    if (f == obj) { s->text = key; return key; }   // (in, where isn't known: stays on close)
    uint64_t tried[4] = { 0 }; int nt = 0;
    for (uint16_t i = 0; i < c0 && nt < 4; i++) {
        uint32_t tk; memcpy(&tk, rows + i * 0x18 + 4, 4);
        uint64_t D = 0; uint32_t idx = 0;
        if (!tk || tk == DEF_TEXT || !text_find(tk, &D, &idx) || !D) continue;
        int seen = 0; for (int k = 0; k < nt; k++) seen |= tried[k] == D;
        if (seen) continue;
        tried[nt++] = D;
        if (text_put(D, idx, key, obj, s)) continue;
        if (text_find(key, NULL, NULL) == obj) return key;
        text_out(s);
    }
    L("stations: %08x: no dictionary took our name key", s->hash);
    return 0;
}

// ---- rows: one table for every app (in the shared block), the game's rows first, then ours ----
// (game facts: read only by 0x6ECFE20, count first, then the pointer. In: rows written, then pointer, count, capacity;
// out: count, capacity, pointer. A row taken out: the last one copied over it, then the count. The game's table is
// never written.)
static int rows_base(fbr_hdr *h, uint64_t *rows0, uint16_t *c0) {   // the table under ours (or the current one)
    uint64_t cur = r64(G.radio + R_UI_ROWS);
    if (h->rows_in && cur == G.shared + FBR_ROWS) { *rows0 = h->rows0; *c0 = h->count0; }
    else { *rows0 = cur; *c0 = r16(G.radio + R_UI_COUNT); }
    return *rows0 && *c0 && *c0 < FBR_ROWN ? 0 : -1;
}
static void row_make(const fbr_hdr *h, const fbr_slot *s, uint8_t r[0x18]) {
    uint32_t text = s->text ? s->text : DEF_TEXT;
    uint64_t icon = s->icon_key ? s->icon_key : h->def_icon;   // (its own picture once painted)
    memset(r, 0, 0x18); memcpy(r, &s->hash, 4); memcpy(r + 4, &text, 4); memcpy(r + 8, &icon, 8); memcpy(r + 0x10, &h->x10, 4);
}
static int row_find(const fbr_hdr *h, uint32_t hash) {
    if (!h->rows_in) return -1;
    for (uint16_t i = h->count0; i < h->count && i < FBR_ROWN; i++) if (r32(G.shared + FBR_ROWS + i * 0x18ull) == hash) return i;
    return -1;
}
static int row_in(fbr_hdr *h, const fbr_slot *s) {   // put (or update) the station's row: 0 ok
    uint64_t ours = G.shared + FBR_ROWS, cur = r64(G.radio + R_UI_ROWS); uint8_t r[0x18];
    if (h->rows_in && cur != ours) {   // (another mod put its own table in: leave it, start again on top of it)
        L("stations: the radio reads another table (%llx), not ours: ours goes on top of it", (unsigned long long)cur);
        h->rows_in = 0;
    }
    if (!h->rows_in) {
        uint64_t rows0; uint16_t c0, cap0 = r16(G.radio + R_UI_CAP);
        if (rows_base(h, &rows0, &c0)) { L("stations: the game's row table looks wrong"); return FB_STATION_FAILED; }
        static uint8_t buf[FBR_ROWN * 0x18], chk[FBR_ROWN * 0x18];
        if (rd(rows0, buf, c0 * 0x18ull)) return FB_STATION_FAILED;
        h->def_icon = MUDCLUB_ICON; h->x10 = 0; int xs = 0;   // +0x10 and the default icon as a radio's row has them
        for (uint16_t i = 0; i < c0; i++) {
            uint32_t rh; memcpy(&rh, buf + i * 0x18, 4);
            if (rh == MUDCLUB_HASH) { memcpy(&h->x10, buf + i * 0x18 + 0x10, 4); memcpy(&h->def_icon, buf + i * 0x18 + 8, 8); xs = 2; }
            else if (rh == VAULT_HASH && xs < 2) { memcpy(&h->x10, buf + i * 0x18 + 0x10, 4); xs = 1; }
        }
        if (!xs) memcpy(&h->x10, buf + 0x10, 4);
        if (!h->def_icon) h->def_icon = MUDCLUB_ICON;
        row_make(h, s, buf + c0 * 0x18); uint16_t cnt = c0 + 1, capn = FBR_ROWN;
        if (wr(ours, buf, cnt * 0x18ull) || rd(ours, chk, cnt * 0x18ull) || memcmp(chk, buf, cnt * 0x18ull)) return FB_STATION_FAILED;
        h->rows0 = rows0; h->count0 = c0; h->cap0 = cap0; h->count = cnt; h->rows_in = 1;
        if (hdr_put(h)) return FB_STATION_FAILED;
        if (wr(G.radio + R_UI_ROWS, &ours, 8) || wr(G.radio + R_UI_COUNT, &cnt, 2) || wr(G.radio + R_UI_CAP, &capn, 2)) {
            wr(G.radio + R_UI_COUNT, &c0, 2); wr(G.radio + R_UI_CAP, &cap0, 2); wr(G.radio + R_UI_ROWS, &rows0, 8);
            h->rows_in = 0; hdr_put(h); L("stations: could not switch the row table"); return FB_STATION_FAILED;
        }
        L("stations: row table %llx in (under it %llx, %u rows)", (unsigned long long)ours, (unsigned long long)rows0, c0);
        return 0;
    }
    int at = row_find(h, s->hash);
    row_make(h, s, r);
    if (at >= 0) return wr(ours + at * 0x18ull, r, 0x18) ? FB_STATION_FAILED : 0;
    if (h->count >= FBR_ROWN) return FB_STATION_FULL;
    uint16_t cnt = h->count + 1;
    if (wr(ours + h->count * 0x18ull, r, 0x18) || wr(G.radio + R_UI_COUNT, &cnt, 2)) return FB_STATION_FAILED;
    h->count = cnt; return hdr_put(h) ? FB_STATION_FAILED : 0;
}
static void row_out(fbr_hdr *h, uint32_t hash) {
    uint64_t ours = G.shared + FBR_ROWS, cur = r64(G.radio + R_UI_ROWS);
    int at = row_find(h, hash);
    if (!h->rows_in || at < 0) return;
    if (cur != ours) { L("stations: the radio reads another table: ours left as it is"); h->rows_in = 0; hdr_put(h); return; }
    uint16_t last = h->count - 1;
    if (last == h->count0) {   // no app rows left: the table under ours back (count, capacity, pointer)
        if (wr(G.radio + R_UI_COUNT, &h->count0, 2) || wr(G.radio + R_UI_CAP, &h->cap0, 2) || wr(G.radio + R_UI_ROWS, &h->rows0, 8)) { L("stations: row table: write back failed"); return; }
        h->rows_in = 0; h->count = h->count0; hdr_put(h);
        L("stations: the game's row table back (%llx, %u rows)", (unsigned long long)h->rows0, h->count0);
        return;
    }
    uint8_t r[0x18];
    if (at != last && (rd(ours + last * 0x18ull, r, 0x18) || wr(ours + at * 0x18ull, r, 0x18))) return;
    if (wr(G.radio + R_UI_COUNT, &last, 2)) return;
    h->count = last; hdr_put(h);
}

// ---- song line: one cave and one hook for every app; a station list in the shared block ----
// The site as it is now: the game's own first bytes (the cave runs them, then jumps back), or another mod's jump
// (VI-Patch has one there: the cave goes on to its target instead, so both work), or ours already (done). The bytes
// read are passed to phoned as the old ones, so it writes only if nobody changed the site meanwhile. Kept for the
// game's run (an empty list passes every call through); if it came out, the next app puts it back.
static int blank_hook(void) {   // 0: the hook is in (the cave answers for the stations in the list)
    int st = 0; uint64_t cave = st_code_alloc(BLANK_TAG, BLANK_LEN, TRACK_FN, &st), chain = 0;
    if (!cave) { L("stations: song line: code space: %s", fb_code_err(st)); return -1; }
    uint8_t cur[8], site[8];
    if (st_code_read(G.pid, TRACK_FN, cur, 8)) { L("stations: song line: the site can't be read"); return -1; }
    if (cur[0] == 0xE9) {
        int32_t rel; memcpy(&rel, cur + 1, 4); chain = TRACK_FN + 5 + (int64_t)rel;
        if (chain == cave) return 0;   // (ours: another app, or an earlier run of this one, put it in)
        uint8_t oc[BLANK_LEN];         // the first version's cave: go on where it went (the game's bytes or the other jump)
        if (!st_code_read(G.pid, chain, oc, BLANK_LEN) && !memcmp(oc, BLANK_OLD_HEAD, sizeof BLANK_OLD_HEAD)) {
            uint64_t old = chain;
            if (oc[BLANK_OLD_ON] == 0xE9) { int32_t r2; memcpy(&r2, oc + BLANK_OLD_ON + 1, 4); chain = old + BLANK_OLD_ON + 5 + (int64_t)r2; }
            else if (!memcmp(oc + BLANK_OLD_ON, TRACK_HEAD, 7)) chain = 0;
            else { L("stations: song line: the old cave looks wrong: not hooked"); return -1; }
            L("stations: song line: replacing the first cave %llx (it answered no track for every station)", (unsigned long long)old);
        }
        int64_t back = (int64_t)chain - (int64_t)(cave + BLANK_HEAD + 5);
        if (chain && back != (int32_t)back) { L("stations: song line: the jump at the site goes out of reach (%llx)", (unsigned long long)chain); return -1; }
    } else if (memcmp(cur, TRACK_HEAD, 8)) {
        L("stations: song line: unknown bytes at the site (%02x %02x %02x ...): not hooked", cur[0], cur[1], cur[2]); return -1;
    }
    uint8_t c[BLANK_LEN], had[BLANK_LEN]; blank_code(c, cave, G.shared + FBR_BLANK, chain);
    int known = !st_code_read(G.pid, cave, had, BLANK_LEN);   // (what's in the cave now: passed as old, so phoned replaces
    if (!known || memcmp(had, c, BLANK_LEN)) {                  //  an image written for another site state, also after it restarted)
        if ((st = st_code_write(BLANK_TAG, 0, c, BLANK_LEN, known ? had : NULL)) != PH_CODE_OK) { L("stations: song line: cave: %s", fb_code_err(st)); return -1; }
    }
    int32_t rel = (int32_t)((int64_t)cave - (int64_t)(TRACK_FN + 5));
    memcpy(site, cur, 8); site[0] = 0xE9; memcpy(site + 1, &rel, 4);
    if (!chain) site[5] = site[6] = 0x90;   // (chained: the bytes after the other jump stay as they are)
    st = st_hook_write(BLANK_TAG_OLD, TRACK_FN, site, cur, 8);   // (the site keeps its first tag: phoned's ledger owner)
    if (st != PH_CODE_OK) { L("stations: song line: hook site: %s", fb_code_err(st)); return -1; }
    L("stations: song line hook in (%s)", chain ? "chained to the jump that was there" : "the game's own bytes");
    return 0;
}
static int blank_set(int slot, uint64_t st) {   // the station into (0: out of) the list. 0 ok
    if (st && blank_hook()) return -1;
    return wr(G.shared + FBR_BLANK + slot * 8ull, &st, 8);
}

// ---- show / hide ----
static int show(fbr_slot *s) {   // appended (new) or its flags shown again: 0 ok
    uint8_t one = 1, f = r8(s->asset + AS_FLAGS);
    if (list_index(s->station) < 0) {
        int r = list_append(s->station); if (r) return r;
        L("stations: %08x appended to the station list", s->hash);
    } else if (f != s->vis) {
        if (f != s->hid || wr(s->asset + AS_FLAGS, &s->vis, 1)) { L("stations: %08x: flags %02x, not ours: not shown", s->hash, f); return FB_STATION_FAILED; }
        wr(G.radio + R_LIST_DIRTY, &one, 1);
    }
    int32_t o = (int32_t)r32(s->asset + AS_ORDER);
    if (o != s->order) { wr(s->asset + AS_ORDER, &s->order, 4); wr(G.radio + R_LIST_DIRTY, &one, 1); }
    return 0;
}
static void hide(fbr_slot *s) {   // never freed: the game holds pointers to it
    uint8_t one = 1, f = r8(s->asset + AS_FLAGS);
    if (s->asset && f == s->vis && !wr(s->asset + AS_FLAGS, &s->hid, 1)) wr(G.radio + R_LIST_DIRTY, &one, 1);
}

// ---- pictures: each station's own texture, through a catalog record of ours (docs/internals.md "Radio stations") ----
// The game finds a wheel picture by key in its asset catalog: bucket (key & 0xFFF) -> sorted entry -> page -> record ->
// slot -> texture. Each station gets a record of its own in one page of ours (the "fb.icat" block, every app's): a copy
// of The Vault's record, in a copy of The Vault's page (its pack file), with our records, keys and file offsets (each
// The Vault's). Asked for (the game's own request, held for the game's run), the game streams The Vault's picture into
// a new texture of that station's own; we paint ours over it. Load, unload and memory stay the game's.
// Our page sits at a free index above the page count (no page walk goes past the count) and in the handle table
// (CAT_HANDLES[page + 1]). Entries go in through the catalog cave under the catalog's write lock, each into a new block
// for its bucket (the game's blocks have no room to spare); a mount's rebuild (a save load is one) drops them and frees
// the block, the 5-second check puts them back.
#define ICAT_MAGIC   0x43494246u    // "FBIC"
#define ICAT_N       FBR_SLOTS      // one record per station slot
#define ICAT_PAGE    0x100u         // our page struct (0x38: records, file, keys, offsets, count, ...)
#define ICAT_RECS    0x140u         // records (8 bytes each)
#define ICAT_KEYS    0x1C0u         // their keys
#define ICAT_OFFS    0x240u         // their file offsets (21 bits, 3 per u64)
#define ICAT_SIZE    0x280u
#define ICAT_PAGE_AT 200u           // the page index we try first (the game has 56; a mount takes the next one up)
typedef struct {
    uint32_t magic, page;           // our page index (0: none yet)
    uint64_t vpage;                 // The Vault's page we copied
    uint64_t req[ICAT_N];           // the request entry per record (0: not asked yet this game run)
    uint8_t nreq[ICAT_N];           // requests made per record (at most 3 a game run)
} icat_hdr;
_Static_assert(sizeof(icat_hdr) <= ICAT_PAGE, "icat header");
// The catalog cave (sdk/runtime/icat.asm; tests/station_test.py assembles it and compares): icat(entry, key) -> 1 in,
// 2 in already, -1 the catalog isn't built, -2 not now (its lock is busy), -3 another record's key, -4 no memory, -5 no bucket
static const uint8_t ICAT_CODE[389] = {
    0x55, 0x48, 0x89, 0xE5, 0x53, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x08, 0x48, 0x89, 0xFB,
    0x49, 0x89, 0xF4, 0x49, 0xC7, 0xC6, 0xFC, 0xFF, 0xFF, 0xFF, 0x44, 0x89, 0xE0, 0x25, 0xFF, 0x0F, 0x00, 0x00, 0xBA, 0x00,
    0x7C, 0x77, 0x0E, 0x44, 0x0F, 0xB7, 0x3C, 0x42, 0x41, 0x81, 0xFF, 0x00, 0x02, 0x00, 0x00, 0x0F, 0x83, 0x36, 0x01, 0x00,
    0x00, 0x41, 0x81, 0xC7, 0x80, 0x00, 0x00, 0x00, 0x41, 0x83, 0xE7, 0x80, 0x44, 0x89, 0xFF, 0xC1, 0xE7, 0x03, 0xB8, 0x00,
    0xB7, 0x46, 0x00, 0xFF, 0xD0, 0x48, 0x85, 0xC0, 0x0F, 0x84, 0x15, 0x01, 0x00, 0x00, 0x49, 0x89, 0xC5, 0x49, 0xC7, 0xC6,
    0xFE, 0xFF, 0xFF, 0xFF, 0x41, 0xB8, 0xD0, 0x6B, 0x77, 0x0E, 0xB9, 0x40, 0x0D, 0x03, 0x00, 0x41, 0x8B, 0x00, 0xA9, 0xFF,
    0xFF, 0xFF, 0x01, 0x75, 0x0F, 0x89, 0xC2, 0x81, 0xCA, 0x00, 0x00, 0x00, 0x01, 0xF0, 0x41, 0x0F, 0xB1, 0x10, 0x74, 0x0B,
    0xF3, 0x90, 0xFF, 0xC9, 0x75, 0xE1, 0xE9, 0xD2, 0x00, 0x00, 0x00, 0x49, 0xC7, 0xC6, 0xFF, 0xFF, 0xFF, 0xFF, 0xB8, 0xF8,
    0x7B, 0x77, 0x0E, 0x80, 0x38, 0x01, 0x0F, 0x85, 0xB1, 0x00, 0x00, 0x00, 0x49, 0xC7, 0xC6, 0xFB, 0xFF, 0xFF, 0xFF, 0x44,
    0x89, 0xE0, 0x25, 0xFF, 0x0F, 0x00, 0x00, 0xBA, 0x10, 0x9C, 0x77, 0x0E, 0x4C, 0x8D, 0x04, 0xC2, 0x4D, 0x8B, 0x08, 0x4D,
    0x85, 0xC9, 0x0F, 0x84, 0x8D, 0x00, 0x00, 0x00, 0xBA, 0x00, 0x7C, 0x77, 0x0E, 0x4C, 0x8D, 0x14, 0x42, 0x41, 0x0F, 0xB7,
    0x0A, 0x4D, 0x89, 0xE3, 0x49, 0xC1, 0xEB, 0x17, 0x31, 0xC0, 0x39, 0xC8, 0x73, 0x2C, 0x49, 0x8B, 0x14, 0xC1, 0x48, 0xC1,
    0xE2, 0x17, 0x48, 0xC1, 0xEA, 0x17, 0x4C, 0x39, 0xDA, 0x73, 0x04, 0xFF, 0xC0, 0xEB, 0xE7, 0x75, 0x15, 0x41, 0xBE, 0x02,
    0x00, 0x00, 0x00, 0x49, 0x39, 0x1C, 0xC1, 0x74, 0x50, 0x49, 0xC7, 0xC6, 0xFD, 0xFF, 0xFF, 0xFF, 0xEB, 0x47, 0x49, 0xC7,
    0xC6, 0xFE, 0xFF, 0xFF, 0xFF, 0x44, 0x39, 0xF9, 0x73, 0x3B, 0x31, 0xD2, 0x39, 0xC2, 0x73, 0x0D, 0x49, 0x8B, 0x34, 0xD1,
    0x49, 0x89, 0x74, 0xD5, 0x00, 0xFF, 0xC2, 0xEB, 0xEF, 0x49, 0x89, 0x5C, 0xC5, 0x00, 0x39, 0xCA, 0x73, 0x0D, 0x49, 0x8B,
    0x34, 0xD1, 0x49, 0x89, 0x74, 0xD5, 0x08, 0xFF, 0xC2, 0xEB, 0xEF, 0x4D, 0x89, 0x28, 0xFF, 0xC1, 0x66, 0x41, 0x89, 0x0A,
    0x4D, 0x89, 0xCD, 0x41, 0xBE, 0x01, 0x00, 0x00, 0x00, 0xBF, 0xD0, 0x6B, 0x77, 0x0E, 0xB8, 0x80, 0xDE, 0xBA, 0x01, 0xFF,
    0xD0, 0x4C, 0x89, 0xEF, 0xB8, 0xA0, 0x4C, 0x7A, 0x00, 0xFF, 0xD0, 0x4C, 0x89, 0xF0, 0x48, 0x83, 0xC4, 0x08, 0x41, 0x5F,
    0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5B, 0x5D, 0xC3 };
static uint64_t g_icat;   // the "fb.icat" block (this game run)

// MurmurHash3 x64 128 (seed 0), first 64 bits: the game's texture key of a name (phonekit picture.key). MurmurHash3 is
// by Austin Appleby (public domain).
static uint64_t mm_rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static uint64_t mm_fmix(uint64_t k) { k ^= k >> 33; k *= 0xff51afd7ed558ccdull; k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ull; return k ^ (k >> 33); }
static uint64_t tex_key(const char *name) {
    const uint8_t *b = (const uint8_t *)name; size_t n = strlen(name), nb = n / 16;
    const uint64_t c1 = 0x87c37b91114253d5ull, c2 = 0x4cf5ad432745937full; uint64_t h1 = 0, h2 = 0;
    for (size_t i = 0; i < nb; i++) {
        uint64_t k1, k2; memcpy(&k1, b + i * 16, 8); memcpy(&k2, b + i * 16 + 8, 8);
        h1 ^= mm_rotl(k1 * c1, 31) * c2; h1 = (mm_rotl(h1, 27) + h2) * 5 + 0x52dce729;
        h2 ^= mm_rotl(k2 * c2, 33) * c1; h2 = (mm_rotl(h2, 31) + h1) * 5 + 0x38495ab5;
    }
    const uint8_t *t = b + nb * 16; size_t r = n & 15; uint64_t k1 = 0, k2 = 0;
    for (size_t i = r; i-- > 8; ) k2 ^= (uint64_t)t[i] << ((i - 8) * 8);
    if (r > 8) h2 ^= mm_rotl(k2 * c2, 33) * c1;
    for (size_t i = r < 8 ? r : 8; i-- > 0; ) k1 ^= (uint64_t)t[i] << (i * 8);
    if (r) h1 ^= mm_rotl(k1 * c1, 31) * c2;
    h1 ^= n; h2 ^= n; h1 += h2; h2 += h1; h1 = mm_fmix(h1); h2 = mm_fmix(h2);
    return h1 + h2;
}
uint64_t fb_station_icon_key(const char *slug, const char *id) {   // the key of the name "fbst_<slug>_<id>" (lower case)
    char b[80]; snprintf(b, sizeof b, "fbst_%s_%s", slug ? slug : "", id && id[0] ? id : "main");
    for (char *c = b; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
    return tex_key(b);
}

// the catalog lookup as the game does it: the record of key (0: none), its entry in *ent_out
static uint64_t icon_obj(uint64_t key, uint64_t *ent_out) {
    uint32_t b = (uint32_t)(key & 0xFFF);
    uint64_t bucket = r64(ICON_BUCKETS + b * 8ull), ent = 0; uint16_t cnt = r16(ICON_COUNTS + b * 2ull);
    static uint64_t e[512];
    if (!bucket || !cnt || cnt > 512 || rd(bucket, e, cnt * 8ull)) return 0;
    for (uint16_t i = 0; i < cnt && !ent; i++) if ((e[i] & ((1ull << 41) - 1)) == key >> 23) ent = e[i];
    if (!ent) return 0;
    if (ent_out) *ent_out = ent;
    uint64_t page = r64(ICON_PAGES + ((ent >> 41) & 0xFF) * 8);
    return page ? r64(page) + (ent >> 49) * 8 : 0;
}
static uint64_t icon_texture(uint64_t key) {   // a loaded 256x256 BC7 texture by its key, else 0
    uint64_t obj = icon_obj(key, NULL), slots = r64(ICON_SLOTS);
    uint16_t sl = obj ? r16(obj + 6) : 0;
    if (!obj || !slots || !sl) return 0;
    uint64_t tex = r64(slots + ((uint64_t)sl << 4)); uint16_t wh[2] = { 0, 0 }; uint8_t fmt = 0;
    if (!tex || r64(tex) != TEX_VTABLE || rd(tex + 0x38, wh, 4) || rd(tex + 0x3F, &fmt, 1) || wh[0] != 256 || wh[1] != 256 || fmt != TEX_BC7) return 0;
    return tex;
}
// Our page (under the lock): a copy of The Vault's page with our arrays, at a free index, in the handle table. 0 ok
static int icat_page(icat_hdr *ih) {
    uint64_t vent = 0, vrec = icon_obj(VAULT_ICON, &vent);
    if (!vrec) { L("stations: The Vault's picture isn't in the game's catalog"); return -1; }
    uint32_t vp = (uint32_t)(vent >> 41) & 0xFF, np = r32(CAT_NPAGES);
    uint64_t vpage = r64(ICON_PAGES + vp * 8ull), pg[7], mine[7];
    if (!vpage || vp >= np || rd(vpage, pg, sizeof pg) || !pg[1]) { L("stations: The Vault's catalog page looks wrong"); return -1; }
    uint64_t at = g_icat + ICAT_PAGE, recs = g_icat + ICAT_RECS;
    if (!ih->page || ih->page <= np || r64(ICON_PAGES + ih->page * 8ull) != at || r64(CAT_HANDLES + (ih->page + 1) * 8ull) != recs) {
        uint32_t p = 0;
        for (uint32_t k = 0; k < 255 && !p; k++) {   // 200, 201 .. 254, then 199 down to the count + 17
            uint32_t c = k < 55 ? ICAT_PAGE_AT + k : ICAT_PAGE_AT - (k - 54);
            if (c <= np + 16 || c > 254) continue;
            uint64_t a = r64(ICON_PAGES + c * 8ull), h = r64(CAT_HANDLES + (c + 1) * 8ull);
            if ((!a || a == at) && (!h || h == recs)) p = c;
        }
        if (!p) { L("stations: no free page index in the game's catalog"); return -1; }
        ih->page = p;
    }
    memcpy(mine, pg, sizeof mine);   // (file, pack id, flags: The Vault's; our records, keys, offsets; no key index)
    mine[0] = recs; mine[2] = g_icat + ICAT_KEYS; mine[3] = g_icat + ICAT_OFFS;
    mine[4] = (pg[4] & ~0xFFFFFFFFull) | ICAT_N; mine[5] = 0;
    if (rd(at, pg, sizeof pg) || memcmp(pg, mine, sizeof mine)) {
        if (wr(at, mine, sizeof mine)) return -1;
        L("stations: picture page %u (a copy of The Vault's page %u, file %llx)", ih->page, vp, (unsigned long long)mine[1]);
    }
    ih->vpage = vpage;
    if (r64(CAT_HANDLES + (ih->page + 1) * 8ull) != recs && wr(CAT_HANDLES + (ih->page + 1) * 8ull, &recs, 8)) return -1;
    if (r64(ICON_PAGES + ih->page * 8ull) != at && wr(ICON_PAGES + ih->page * 8ull, &at, 8)) return -1;
    return 0;
}
static int icat_hdr_get(icat_hdr *ih) {
    int st = 0;
    if (!g_icat) g_icat = st_data_alloc(ICAT_BLK, ICAT_SIZE, &st);
    if (!g_icat) { L("stations: data space for pictures: %s", fb_code_err(st)); return -1; }
    if (rd(g_icat, ih, sizeof *ih)) return -1;
    if (ih->magic != ICAT_MAGIC) { memset(ih, 0, sizeof *ih); ih->magic = ICAT_MAGIC; }
    return 0;
}
static int icat_cave(uint64_t *at) {
    int st = 0; uint64_t a = st_code_alloc(ICAT_TAG, sizeof ICAT_CODE, 0, &st);
    if (!a) { L("stations: code space: %s", fb_code_err(st)); return -1; }
    uint8_t have[sizeof ICAT_CODE];
    if (st_code_read(G.pid, a, have, sizeof have) || memcmp(have, ICAT_CODE, sizeof have)) {
        st = st_code_write(ICAT_TAG, 0, ICAT_CODE, sizeof ICAT_CODE, NULL);   // (the same bytes as any other app's)
        if (st != PH_CODE_OK) { L("stations: catalog cave: %s", fb_code_err(st)); return -1; }
    }
    *at = a; return 0;
}
// The station's record, key and entry in, and the game asked to load it (under the lock). 0 ok (the texture comes a
// moment later), -1 failed, -2 not now (the catalog is being rebuilt, or its lock is busy)
static int icat_station(fb_station *s) {
    icat_hdr ih; int i = s->slot, r = 0;
    if (i < 0 || i >= (int)ICAT_N || icat_hdr_get(&ih) || icat_page(&ih)) return -1;
    uint64_t vent = 0, vrec = icon_obj(VAULT_ICON, &vent), rec = g_icat + ICAT_RECS + i * 8ull, key = s->ikey;
    uint64_t k0 = r64(g_icat + ICAT_KEYS + i * 8ull);
    uint32_t vp = (uint32_t)(vent >> 41) & 0xFF, vidx = (uint32_t)(vent >> 49);
    uint64_t voffs = r64(r64(ICON_PAGES + vp * 8ull) + 0x18), vo = voffs ? r64(voffs + (vidx / 3) * 8ull) : 0;
    uint32_t off = (uint32_t)(vo >> ((vidx % 3) * 21)) & 0x1FFFFF;
    uint8_t rb[8];
    if (!vrec || !voffs || rd(rec, rb, 8)) return -1;
    if (k0 != key || !r32(rec) || rb[4] != ih.page) {   // (a record keeps its slot once loaded: written only when new)
        uint8_t vb[8]; if (rd(vrec, vb, 8)) return -1;
        vb[4] = (uint8_t)ih.page; vb[5] = 0; vb[6] = vb[7] = 0;
        if (k0 != key) { ih.req[i] = 0; ih.nreq[i] = 0; }
        uint64_t oa = g_icat + ICAT_OFFS + (i / 3) * 8ull, ov = r64(oa); int sh = (i % 3) * 21;
        ov = (ov & ~(0x1FFFFFull << sh)) | ((uint64_t)off << sh);
        if (wr(oa, &ov, 8) || wr(g_icat + ICAT_KEYS + i * 8ull, &key, 8) || wr(rec, vb, 8)) return -1;
    }
    uint64_t ent = (key >> 23) | ((uint64_t)ih.page << 41) | ((uint64_t)i << 49), have = 0;
    uint64_t obj = icon_obj(key, &have);
    if (obj && have != ent) { L("stations: %08x: picture key %016llx is another picture's", s->hash, (unsigned long long)key); r = -1; goto out; }
    if (!obj) {
        if (r8(CAT_BUILT) != 1) { r = -2; goto out; }
        uint64_t cave = 0, res = 0;
        if (icat_cave(&cave) || ncall(s->slug, cave, ent, key, 0, 0, 0, 0, &res, NULL)) { r = -1; goto out; }
        if ((int64_t)res == -1 || (int64_t)res == -2) { r = -2; goto out; }
        if ((int64_t)res < 0) { L("stations: %08x: the catalog took no entry (%lld)", s->hash, (long long)(int64_t)res); r = -1; goto out; }
        L("stations: %08x: picture key %016llx in the catalog (page %u, record %d)", s->hash, (unsigned long long)key, ih.page, i);
    }
    // the game's request, held for the game's run; again (3 a game run at most) when 20 s later nothing came
    double t = now_s();
    if ((!ih.req[i] || (!icon_texture(key) && s->req_t && t - s->req_t > 20)) && ih.nreq[i] < 3) {
        uint64_t e = 0;
        if (ncall(s->slug, CAT_REQUEST, g_icat + ICAT_KEYS + i * 8ull, 1, 3, 8, 0, 0, &e, NULL)) { r = -1; goto out; }
        ih.nreq[i]++; s->req_t = t;
        if (e) ih.req[i] = e;
        L("stations: %08x: picture asked for (request %llx)", s->hash, (unsigned long long)e);
    } else if (!s->req_t) s->req_t = t;
out:
    return wr(g_icat, &ih, sizeof ih) ? -1 : r;
}
static void icon_tick(fb_station *s) {   // our pixels in the station's texture (the game reloads it now and then)
    uint64_t tex = s->icat_ok ? icon_texture(s->ikey) : 0, pix = tex ? r64(tex + 0x18) : 0;
    if (!pix) { s->pix = 0; return; }
    if (!s->icon_on || !s->icon) return;
    uint8_t a[16], b[16];
    if (pix == s->pix && !rd(pix, a, 16) && !rd(pix + FB_STATION_ICON_BYTES / 2 + 512, b, 16) &&
        !memcmp(a, s->icon, 16) && !memcmp(b, s->icon + FB_STATION_ICON_BYTES / 2 + 512, 16)) return;
    if (!wr(pix, s->icon, FB_STATION_ICON_BYTES)) { s->pix = pix; s->painted = 1; }
}
// the row's picture: the station's own key once painted, else the plain one (under the lock)
static void icon_row(fb_station *s, fbr_hdr *h, fbr_slot *sl) {
    uint64_t want = s->icon_on && s->painted ? s->ikey : 0;
    if (sl->icon_key == want) return;
    sl->icon_key = want; slot_put(s->slot, sl); row_in(h, sl);
}
// fb_station_icon and the 5-second check (under the lock): page, entry and request in, painted, the row
static int icon_check(fb_station *s, fbr_hdr *h, fbr_slot *sl) {
    if (!s->icon_on) { icon_row(s, h, sl); return 0; }
    int r = icat_station(s);
    s->icat_ok = !r;
    if (r == -1 && now_s() - s->warn_t > 60) { s->warn_t = now_s(); L("stations: %08x: picture not in (tried again every 5 s)", s->hash); }
    icon_tick(s);
    icon_row(s, h, sl);
    return r;
}

// ---- a slot closed: hidden, out of the song-line list, its row and name out, the picture back (under the lock) ----
static void slot_close(fbr_hdr *h, int i, fbr_slot *s) {
    hide(s);
    if (r64(G.shared + FBR_BLANK + i * 8ull)) blank_set(i, 0);
    row_out(h, s->hash);
    text_out(s);
    s->icon_key = 0;   // (the record, its texture and its catalog entry stay for the game's run: the same next time)
    s->open = 0; s->pid = 0; slot_put(i, s);
}
static void reap(fbr_hdr *h) {   // stations of apps that died: closed for them
    for (int i = 0; i < (int)FBR_SLOTS; i++) {
        fbr_slot s; if (slot_get(i, &s) || !s.hash || !s.open || !s.pid || s.pid == getpid() || st_pid_alive(s.pid)) continue;
        L("stations: %08x: its app (pid %d) is gone: closed", s.hash, s.pid);
        slot_close(h, i, &s);
    }
}

// ---- the wheel open, focus, buttons ----
static uint32_t script_function(uint32_t h) {
    if (!(h & 0x80000000u)) return 0;
    uint64_t ctx[3]; if (rd(SCRIPT_CTX, ctx, sizeof ctx)) return 0;
    uint32_t heap = (h >> 28) & 7, table = h & 0xF, slot = (h >> 4) & 0xFFFF;
    for (int i = 0; i < 3; i++) {
        if (!ctx[i] || r32(ctx[i] + 0x17E8) != heap) continue;
        struct { uint64_t base; uint32_t cap, stride; } t;
        if (rd(ctx[i] + 0x15A8 + table * 0x40ull, &t, sizeof t) || !t.base || t.stride != 8 || slot >= t.cap) return 0;
        uint64_t d = r64(t.base + slot * 8ull) & 0x00FFFFFFFFFFFFFFull, del[4];
        if (!d || rd(d, del, sizeof del) || del[1] != DELEGATE_VT || del[2]) return 0;
        return (uint32_t)del[3];
    }
    return 0;
}
static int wheel_open_(void) {
    uint8_t tf[2];
    if (rd(TIME_FLAGS, tf, 2) || !(tf[0] & 0x04) || tf[1]) { G.wheel_id = 0; return 0; }
    struct { uint32_t cap, count; uint64_t arr; } cb; uint64_t ent[16];
    if (rd(G.radio + R_CALLBACKS, &cb, sizeof cb) || !cb.count || cb.count > 16 || cb.count > cb.cap || !cb.arr || rd(cb.arr, ent, 8ull * cb.count)) return 0;
    for (uint32_t i = 0; i < cb.count; i++) {
        struct { uint64_t vt; int32_t kind; uint32_t thread, fn, id; } e;
        if (!ent[i] || rd(ent[i], &e, sizeof e) || e.vt != CB_VTABLE || e.kind != 1 || !e.id) continue;
        if (e.id == G.wheel_id) return 1;
        if (script_function(e.fn) == WHEEL_FN) { G.wheel_id = e.id; return 1; }
    }
    return 0;
}
static int wheel_open(void) {   // (asked by every station each tick: one answer per 30 ms)
    static double t; static int o; double n = now_s();
    if (n - t >= 0.03) { t = n; o = wheel_open_(); if (o) G.wheel_t = n; }
    return o;
}
typedef struct { uint64_t key; uint32_t cap, count, head, tail; uint64_t ring; } ev_q;
typedef struct { uint32_t id, index; uint64_t list; uint32_t zero, arg; } ev_t;
static uint64_t ev_queue(ev_q *q) {   // the wheel listener's queue entry, 0 = none
    uint64_t mgr = r64(EV_MGR), tab = mgr ? r64(mgr + 0x38) : 0; uint32_t n = mgr ? r32(mgr + 0x30) : 0;
    if (!tab || !n || n > 64) return 0;
    static uint8_t grp[0x210];
    for (uint32_t g = 0; g < n; g++) {
        if (rd(tab + g * 0x210ull, grp, sizeof grp)) return 0;
        for (int s = 0; s < 16; s++) {
            memcpy(q, grp + 0x10 + s * 0x20, sizeof *q);
            if (grp[s] < 0x80 && (uint32_t)q->key == EV_LISTEN)
                return q->cap && q->cap <= 64 && q->ring && q->head < q->cap && q->tail < q->cap && q->count <= q->cap ? tab + g * 0x210ull + 0x10 + s * 0x20ull : 0;
        }
    }
    return 0;
}
static int ev_last_select(const ev_q *q, ev_t *out) {
    for (uint32_t k = 1; k <= q->cap; k++) {
        ev_t e;
        if (rd(q->ring + (uint64_t)((q->tail + q->cap - k) % q->cap) * sizeof e, &e, sizeof e)) return -1;
        if (e.id == EV_SELECT && (uint32_t)e.list == EV_LIST) { *out = e; return 0; }
    }
    return -1;
}
static int wheel_index(uint64_t st) {
    static uint64_t l[LIST_MAX]; uint32_t w = r32(G.radio + R_WHEEL);
    if (w < 1 || w > LIST_MAX || rd(G.radio + R_LIST, l, w * 8ull)) return -1;
    for (uint32_t i = 0; i < w; i++) if (l[i] == st) return (int)i;
    return -1;
}
static int on_station(fb_station *s) {   // the wheel is open on our station (tuned or highlighted)
    if (!wheel_open()) return 0;
    if (r64(G.radio + R_TUNED) == s->station) return 1;
    ev_q q; ev_t e; int idx = wheel_index(s->station);
    return idx >= 0 && ev_queue(&q) && !ev_last_select(&q, &e) && e.index == (uint32_t)idx;
}
// A trigger press = held two polls, or a tap. After a skip: both up for 150 ms, then 400 ms before the next. Only
// presses that began with the wheel on our station count. 1 R2, -1 L2, 2 L3, 0 nothing
static int pad(fb_station *s, int open) {
    uint32_t h = r32(PAD_HELD); double t = now_s(); int r = 0;
    if (open) s->seen = t;
    if (s->seen > 0 && t - s->seen <= 0.3 && (h & PAD_L3) && !(s->last & PAD_L3)) r = 2;
    uint32_t tr = h & (PAD_L2 | PAD_R2), which = 0; int fire = 0;
    if (tr == PAD_L2 || tr == PAD_R2) {
        if (tr == s->trig) s->trig_n++; else { s->trig = tr; s->trig_n = 1; s->trig_in = open; }
        s->up = 0;
        if (s->trig_n == 2 && !s->trig_done) { fire = 1; which = tr; }
    } else {
        if (!tr && s->trig && s->trig_n == 1 && !s->trig_done) { fire = 1; which = s->trig; }
        if (!tr) { if (s->up == 0) s->up = t; if (t - s->up >= 0.15) s->trig_done = 0; } else s->up = 0;
        s->trig = 0; s->trig_n = 0;
    }
    if (fire && t >= s->lock && s->trig_in) { r = which == PAD_R2 ? 1 : -1; s->lock = t + 0.4; s->trig_done = 1; }
    s->last = h;
    return r;
}

// ---- the label: our text object points at one of two buffers; a change goes into the other, then the pointer ----
static void live_request(fb_station *s) { s->lv.req = 1; s->lv.req_t = now_s(); }
static void label_apply(fb_station *s) {
    uint64_t obj = s->blk + SB_TXOBJ, la = s->blk + SB_LBL_A, lb = s->blk + SB_LBL_B, str = r64(obj + 8);
    if (!s->label[0] || (str != la && str != lb)) return;
    static char cur[LBL_MAX];
    if (!rd(str, cur, sizeof cur) && !strncmp(cur, s->label, sizeof cur)) return;
    // The new text into the spare buffer, the pointer to it, then the same text into the one the pointer left at once:
    // the open wheel keeps drawing from the string it last built with (the old one) until it builds the label again.
    // Both buffers always end in a 0 at byte 191 (labels are 191 bytes at most), so a draw during the copy still reads
    // a whole string, the new text's start and the old one's end for one frame at worst.
    uint64_t buf = str == la ? lb : la; size_t n = strlen(s->label) + 1;
    if (wr(buf, s->label, n) || wr(obj + 8, &buf, 8)) return;
    wr(str, s->label, n);
    s->sync_t = now_s() + 0.3;   // (and once more, in case the wheel was building from the other one meanwhile)
    live_request(s);
}
static void label_sync(fb_station *s) {   // the open wheel draws from the string it last built with: both get the text
    if (!s->sync_t || now_s() < s->sync_t) return;
    s->sync_t = 0;
    uint64_t la = s->blk + SB_LBL_A, lb = s->blk + SB_LBL_B, str = r64(s->blk + SB_TXOBJ + 8);
    if (str != la && str != lb) return;
    static char cur[LBL_MAX]; uint64_t other = str == la ? lb : la;
    if (!rd(other, cur, sizeof cur) && !strncmp(cur, s->label, sizeof cur)) return;
    wr(other, s->label, strlen(s->label) + 1);
}
// live label: the open wheel builds the label only on a "station focused" event: after a change, one such event for
// the station it shows goes into the empty queue (under the lock: other apps do the same). Off after two failures.
static int ev_put(uint64_t e0, const ev_t *ev, uint32_t head, uint32_t cap) {   // 0 in, -1 nothing written, -2 raced
    ev_q q; uint64_t e = ev_queue(&q);
    if (!e || e != e0 || q.count || q.head != head || q.tail != head || q.cap != cap) return -1;
    uint64_t slot = q.ring + (uint64_t)head * sizeof *ev; uint32_t one = 1, nt = (head + 1) % cap; ev_t chk;
    if (wr(slot, ev, sizeof *ev)) return -1;
    if (ev_queue(&q) != e || q.count || q.head != head || q.tail != head) return -1;
    if (wr(e + 0x14, &nt, 4) || wr(e + 0xC, &one, 4)) return -2;
    if (ev_queue(&q) != e || rd(slot, &chk, sizeof chk) || memcmp(&chk, ev, sizeof chk)) return -2;
    return (q.count == 1 && q.head == head) || (!q.count && q.head == nt) ? 0 : -2;
}
static int ev_take_back(fb_station *s, uint32_t head) {
    ev_q q; uint32_t zero = 0;
    if (ev_queue(&q) != s->lv.entry || q.count != 1 || q.head != head) return -1;
    wr(s->lv.entry + 0xC, &zero, 4); wr(s->lv.entry + 0x14, &head, 4);
    return ev_queue(&q) == s->lv.entry && !q.count && q.head == head && q.tail == head ? 0 : -1;
}
static void live_fail(fb_station *s, const char *why) {
    L("stations: %08x: live label: %s", s->hash, why);
    s->lv.pending = 0;
    if (++s->lv.fails >= 2 && !s->lv.off) { s->lv.off = 1; L("stations: %08x: live label off until the game restarts", s->hash); }
}
static void live_tick(fb_station *s, int open) {
    double t = now_s();
    if (s->lv.off) { s->lv.req = 0; return; }
    if (!open) s->lv.open_t = t;
    uint32_t h = r32(PAD_HELD);
    if (h != s->lv.pad || (h & (PAD_L2 | PAD_R2))) { s->lv.pad = h; s->lv.pad_t = t; }
    int idle = t - s->lv.pad_t >= 0.15;
    ev_q q; uint64_t e = ev_queue(&q);
    if (!e || q.count || q.head != s->lv.head || q.cap != s->lv.cap) { s->lv.q_t = t; if (e) { s->lv.head = q.head; s->lv.cap = q.cap; } }
    if (!s->lv.pending) {
        if (!s->lv.req) return;
        if (t - s->lv.req_t > 5 || (!open && t - s->lv.req_t > 0.6)) { s->lv.req = 0; return; }   // (the next view builds it)
        if (!open || t - s->lv.open_t < 0.15 || !idle || !e || q.head != q.tail || t - s->lv.q_t < 0.15 || t - s->lv.sent_t < 0.6) return;
        int idx = wheel_index(s->station); ev_t last;
        s->lv.req = 0;
        if (idx < 0 || ev_last_select(&q, &last) || last.index != (uint32_t)idx) return;   // (highlight elsewhere)
        if (lock_take(0)) { s->lv.req = 1; return; }   // (another app is changing things: next tick)
        ev_t ev = { EV_SELECT, (uint32_t)idx, last.list, 0, 7 };
        s->lv.entry = e; s->lv.head = q.head; s->lv.sent_t = t;
        int r = ev_put(e, &ev, q.head, q.cap);
        lock_give();
        if (r == 0) s->lv.pending = 1;
        return;
    }
    if (!e || e != s->lv.entry) { live_fail(s, "queue moved"); return; }
    uint32_t next = (s->lv.head + 1) % q.cap;
    if (!q.count && q.head == next) { s->lv.pending = 0; s->lv.fails = 0; return; }
    if (!(q.count == 1 && q.head == s->lv.head)) { s->lv.pending = 0; return; }   // (the wheel moved: its choice stands)
    if (t - s->lv.sent_t > 2) live_fail(s, ev_take_back(s, s->lv.head) ? "not served in 2 s" : "not served in 2 s: taken back out");
}

// ---- public calls ----
static fb_station *g_open[8];   // this app's open stations
static void ev_push(fb_station *s, int type) { if (s->evn < (int)(sizeof s->evq / sizeof *s->evq)) s->evq[s->evn++] = type; }
static void cut_label(char *dst, const char *src) {   // up to LBL_MAX - 1 bytes, at a UTF-8 boundary, never inside ~token~
    size_t n = strlen(src);
    if (n > LBL_MAX - 1) {
        n = LBL_MAX - 1;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
        int tildes = 0; for (size_t i = 0; i < n; i++) tildes += src[i] == '~';
        if (tildes & 1) while (n && src[--n] != '~') {}
    }
    memcpy(dst, src, n); dst[n] = 0;
}

// the game, its radio and our shared block for this game run: 0 or FB_STATION_*
static int attach(void) {
    char ver[16] = "";
    int st = 0; uint64_t blk = st_data_alloc(FBR_TAG, FBR_SIZE, &st);
    if (!blk) { L("stations: data space: %s", fb_code_err(st)); return status_of(st); }
    int pid = st_game_pid();
    if (pid <= 0) { L("stations: phoned didn't say which game runs (older than 0.2.9?)"); return FB_STATION_OLDHOST; }
    if (pid != G.pid) { G.pid = pid; G.call = 0; G.call_ok = 0; G.wheel_id = 0; }
    G.shared = blk;
    if (st_game_version(ver, sizeof ver) || strcmp(ver, GAME_VERSION)) { L("stations: game version \"%s\": made for %s", ver, GAME_VERSION); return FB_STATION_WRONG_GAME; }
    uint64_t sym = st_sym(pid, "RADIO_OBJECT");   // (phoned checked it against the running game: it must agree)
    if (sym && sym != RADIO_PTR) { L("stations: RADIO_OBJECT is %llx in phoned's table, not %llx", (unsigned long long)sym, (unsigned long long)RADIO_PTR); return FB_STATION_WRONG_GAME; }
    uint64_t r = r64(RADIO_PTR); uint32_t n = r ? r32(r + R_COUNT) : 0;
    if (!r || n < 141 || n > LIST_MAX || r8(r + R_INIT)) { L("stations: the game's radio isn't ready yet"); return FB_STATION_NOGAME; }
    G.radio = r;
    return 0;
}
static int hdr_ready(fbr_hdr *h) {   // the shared header (made if new); under the lock. 0 or FB_STATION_*
    if (hdr_get(h)) return FB_STATION_NOGAME;
    if (h->magic == FBR_MAGIC && h->layout != FBR_LAYOUT) { L("stations: another app uses stations layout %u, this one %u: update one of them", h->layout, FBR_LAYOUT); return FB_STATION_VERSION; }
    if (h->magic != FBR_MAGIC || h->radio != G.radio) {
        memset(h, 0, sizeof *h); h->magic = FBR_MAGIC; h->layout = FBR_LAYOUT; h->radio = G.radio;
        static const uint8_t z[FBR_ROWS - FBR_VT]; if (wr(G.shared + FBR_VT, z, sizeof z)) return FB_STATION_NOGAME;
    }
    if (!h->vt_ok) {   // our name objects' vtable: the game's text vtable, both destructors made no-ops (never frees ours)
        uint64_t v[8];
        if (rd(TEXT_VT, v, sizeof v) || v[0] != TX_DTOR || v[1] != TX_DTOR_DEL || v[2] != TX_GET) { L("stations: the game's text vtable isn't as expected"); return FB_STATION_WRONG_GAME; }
        v[0] = v[1] = TX_NOP;
        if (wr(G.shared + FBR_VT, v, sizeof v)) return FB_STATION_NOGAME;
        h->vt_ok = 1;
    }
    return hdr_put(h) ? FB_STATION_NOGAME : 0;
}

static int open_locked(fb_station *s, const fb_station_desc *d) {
    fbr_hdr h; int r = hdr_ready(&h); if (r) return r;
    reap(&h); hdr_get(&h);
    uint32_t H = s->hash;
    if (!H || H == DONOR_HASH || H == RANDOM_HASH || H == MUDCLUB_HASH || H == VAULT_HASH) return FB_STATION_TAKEN;
    // our slot: the one with this hash (made earlier in this game run), else a free one
    int si = -1, fr = -1; fbr_slot sl;
    for (int i = 0; i < (int)FBR_SLOTS; i++) {
        if (slot_get(i, &sl)) return FB_STATION_NOGAME;
        if (sl.hash == H) { si = i; break; }
        if (!sl.hash && fr < 0) fr = i;
    }
    if (si >= 0) {
        slot_get(si, &sl);
        if (sl.open && sl.pid && sl.pid != getpid()) { L("stations: %08x is open in another app (pid %d)", H, sl.pid); return FB_STATION_TAKEN; }
        for (int k = 0; k < 8; k++) if (g_open[k] && g_open[k]->hash == H) return FB_STATION_TAKEN;
    } else {
        if (fr < 0) { L("stations: all %u stations of this game run are taken", FBR_SLOTS); return FB_STATION_FULL; }
        si = fr; memset(&sl, 0, sizeof sl); sl.hash = H;
    }
    // the hash: in no game row, and no station but ours has it
    static uint64_t list[LIST_MAX]; uint32_t n = list_read(list);
    if (!n) return FB_STATION_NOGAME;
    { uint64_t rows0; uint16_t c0; static uint8_t rows[FBR_ROWN * 0x18];
      if (rows_base(&h, &rows0, &c0) || rd(rows0, rows, c0 * 0x18ull)) { L("stations: the game's row table looks wrong"); return FB_STATION_FAILED; }
      for (uint16_t i = 0; i < c0; i++) if (!memcmp(rows + i * 0x18, &H, 4)) { L("stations: %08x has a game row", H); return FB_STATION_TAKEN; } }
    int st = 0; char tag[32]; snprintf(tag, sizeof tag, ST_TAGFMT, H);
    uint64_t blk = st_data_alloc(tag, ST_BLK_SIZE, &st);
    if (!blk) { L("stations: data space for %s: %s", tag, fb_code_err(st)); return status_of(st); }
    sl.blk = s->blk = blk;
    uint64_t S = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t a = station_asset(list[i]); if (!a || r32(a + AS_HASH) != H) continue;
        if (a < blk || a >= blk + SB_ASZ || S) { L("stations: %08x is another station's (%llx)", H, (unsigned long long)list[i]); return FB_STATION_TAKEN; }
        S = list[i];
    }
    if (S) {   // made earlier in this game run: reused
        uint64_t a = station_asset(S); uint8_t f = r8(a + AS_FLAGS);
        if (f & 0x20) { L("stations: %08x: flags %02x", H, f); return FB_STATION_FAILED; }
        sl.station = S; sl.asset = a; sl.vis = f & (uint8_t)~0x10; sl.hid = sl.vis | 0x10;
        L("stations: %08x: in the list already (made earlier in this game run): reused", H);
    } else if (sl.station && station_asset(sl.station) == sl.asset && sl.asset >= blk && sl.asset < blk + SB_ASZ && r32(sl.station + 0x3C8)) {
        L("stations: %08x: made earlier but never shown: used now", H);   // (an app that died between make and append)
    } else {
        if (n >= LIST_MAX - 1) return FB_STATION_FULL;
        static donor_t dn;
        if (donor_read(list, n, &dn)) return FB_STATION_FAILED;
        r = alloc_check(s->slug);
        if (r == -5) return FB_STATION_OLDHOST;
        if (r == -6) { L("stations: the game isn't taking calls yet (still loading?): try again"); return FB_STATION_NOGAME; }   // (nothing made yet)
        if (r) return FB_STATION_FAILED;
        uint64_t A = blk + SB_ASSET + dn.lead;   // (the template's address mod 16: the game reads its tail aligned)
        sl.station = 0; sl.asset = A; slot_put(si, &sl);
        S = station_make(s->slug, &dn, A, H, (int32_t)r32(dn.Ad + AS_ORDER));
        if (!S) return FB_STATION_FAILED;   // (an object made before the failure stays, unused: 0x670 bytes)
        sl.station = S; sl.vis = dn.vis; sl.hid = dn.hid; h.made++;
    }
    // the order: asked, or after the game's visible stations (in slot order)
    if (d->order) sl.order = d->order;
    else {
        uint32_t ours[FBR_SLOTS]; int32_t omax = INT32_MIN;
        for (int i = 0; i < (int)FBR_SLOTS; i++) { fbr_slot o; ours[i] = slot_get(i, &o) ? 0 : o.hash; }
        for (uint32_t i = 0; i < n; i++) {
            uint64_t a = station_asset(list[i]); if (!a) continue;
            uint8_t f = r8(a + AS_FLAGS); int32_t o = (int32_t)r32(a + AS_ORDER); uint32_t ah = r32(a + AS_HASH); int mine = ah == H;
            for (int k = 0; k < (int)FBR_SLOTS; k++) mine |= ours[k] == ah;   // (the game's stations only: ours go after them)
            if ((f & 0xC) != 4 && (f & 0x30) != 0x10 && !mine && o > omax && o < 90000) omax = o;
        }
        sl.order = omax != INT32_MIN ? omax + 1 + si : (int32_t)r32(sl.asset + AS_ORDER);
    }
    sl.pid = getpid(); sl.flags = (uint8_t)s->flags; s->station = S; s->slot = si;
    if (slot_put(si, &sl) || hdr_put(&h)) return FB_STATION_NOGAME;
    // the name: our text key and object (pointing at label A, which holds the name)
    { uint64_t rows0; uint16_t c0; static uint8_t rows[FBR_ROWN * 0x18];
      if (rows_base(&h, &rows0, &c0) || rd(rows0, rows, c0 * 0x18ull)) c0 = 0;
      uint64_t o[2] = { G.shared + FBR_VT, blk + SB_LBL_A }, cur = r64(blk + SB_TXOBJ + 8);
      if (cur == blk + SB_LBL_A || cur == blk + SB_LBL_B) o[1] = cur;
      if (wr(o[1], s->label, strlen(s->label) + 1) || wr(blk + SB_TXOBJ, o, sizeof o)) return FB_STATION_NOGAME;
      sl.text = s->text = text_in(&sl, rows, c0); slot_put(si, &sl); }
    if ((r = row_in(&h, &sl))) return r;
    if ((r = show(&sl))) { row_out(&h, H); text_out(&sl); slot_put(si, &sl); return r; }
    s->blank_ok = (s->flags & FB_STATION_BLANK_SONG) ? !blank_set(si, S) : (blank_set(si, 0), 0);
    sl.open = 1; slot_put(si, &sl);
    L("stations: %08x \"%s\" (%s.%s) on the wheel: station %llx, row text %08x%s", H, s->name, s->slug, s->id, (unsigned long long)S,
      sl.text, s->blank_ok ? ", song line blank" : "");
    return 0;
}

int fb_station_open(const fb_station_desc *d, fb_station **out) {
    if (!d || !out || !d->slug || !d->slug[0] || strchr(d->slug, '.')) return FB_STATION_BAD;
    *out = NULL;
    pthread_mutex_lock(&g_mu);
    int k = 0; while (k < 8 && g_open[k]) k++;
    fb_station *s = k < 8 ? calloc(1, sizeof *s) : NULL;
    if (!s) { pthread_mutex_unlock(&g_mu); return FB_STATION_FULL; }
    if (d->log) G.log = d->log;
    s->log = d->log; s->flags = d->flags; s->slot = -1;
    snprintf(s->slug, sizeof s->slug, "%s", d->slug); snprintf(s->id, sizeof s->id, "%s", d->id && d->id[0] ? d->id : "main");
    fb_emoji_strip(d->name && d->name[0] ? d->name : d->slug, s->name, sizeof s->name);
    if (!s->name[0]) snprintf(s->name, sizeof s->name, "%s", d->slug);
    cut_label(s->label, s->name);
    s->hash = fb_station_hash(s->slug, s->id); s->ikey = fb_station_icon_key(s->slug, s->id);
    int r = attach();
    if (!r) { if (lock_take(20)) r = FB_STATION_BUSY; else { r = open_locked(s, d); lock_give(); } }
    if (r) { free(s); pthread_mutex_unlock(&g_mu); return r; }
    g_open[k] = s; s->gpid = G.pid; s->radio = G.radio;
    pthread_mutex_unlock(&g_mu);
    for (int t = 0; t < 4 && !r32(s->station + ST_TRACKS); t++) nap(250);   // (the game makes its tracks within a frame or so)
    if (!r32(s->station + ST_TRACKS)) L("stations: %08x has no tracks yet (it stays silent if it gets none)", s->hash);
    *out = s;
    return FB_STATION_OK;
}

int fb_station_label(fb_station *s, const char *text) {
    if (!s || !text) return FB_STATION_BAD;
    char t[3 * LBL_MAX]; fb_emoji_strip(text, t, sizeof t);
    pthread_mutex_lock(&g_mu);
    int r = s->dead || s->gpid != G.pid ? FB_STATION_NOGAME : 0;
    if (!r) { cut_label(s->label, t); label_apply(s); }
    pthread_mutex_unlock(&g_mu);
    return r;
}
static void tilde_free(char *dst, const char *src, size_t n) {   // n bytes of src, '~' as '-', at a UTF-8 boundary
    size_t len = strlen(src);
    if (n < len) while (n && ((unsigned char)src[n] & 0xC0) == 0x80) n--; else n = len;
    for (size_t i = 0; i < n; i++) dst[i] = src[i] == '~' ? '-' : src[i];
    dst[n] = 0;
}
int fb_station_song(fb_station *s, const char *title, const char *artist, const char *footer) {
    if (!s) return FB_STATION_BAD;
    char e[3][3 * LBL_MAX];   // (without emoji: the wheel draws them as boxes)
    title = fb_emoji_strip(title, e[0], sizeof e[0]); artist = fb_emoji_strip(artist, e[1], sizeof e[1]); footer = fb_emoji_strip(footer, e[2], sizeof e[2]);
    char ti[LBL_MAX], ar[LBL_MAX], ft[LBL_MAX], out[3 * LBL_MAX];
    cut_label(ft, footer);
    size_t fixed = strlen(s->name) + (ft[0] ? 6 + strlen(ft) : 0) + 6, room = fixed < LBL_MAX - 1 ? LBL_MAX - 1 - fixed : 0;
    size_t tn = strlen(title), an = strlen(artist);
    if (tn + an > room) {   // share the room: the artist gets at most half
        size_t ta = room - (an < room / 2 ? an : room / 2);
        if (ta > tn) ta = tn;
        if (an > room - ta) an = room - ta;
        tn = ta;
    }
    tilde_free(ti, title, tn); tilde_free(ar, artist, an);
    int o = snprintf(out, sizeof out, "%s", s->name);
    if (ti[0]) o += snprintf(out + o, sizeof out - o, "~n~%s", ti);
    if (ar[0]) o += snprintf(out + o, sizeof out - o, "~n~%s", ar);
    if (ft[0]) snprintf(out + o, sizeof out - o, "~n~~n~%s", ft);
    return fb_station_label(s, out);
}
int fb_station_name(fb_station *s, const char *name) {
    if (!s || !name || !name[0]) return FB_STATION_BAD;
    char t[sizeof s->name]; fb_emoji_strip(name, t, sizeof t);
    if (!t[0]) return FB_STATION_BAD;
    pthread_mutex_lock(&g_mu); snprintf(s->name, sizeof s->name, "%s", t); pthread_mutex_unlock(&g_mu);
    return 0;
}

int fb_station_icon(fb_station *s, const uint8_t *bc7) {
    if (!s) return FB_STATION_BAD;
    pthread_mutex_lock(&g_mu);
    int r = s->dead || s->gpid != G.pid ? FB_STATION_NOGAME : 0;
    if (!r && bc7 && !s->icon && !(s->icon = malloc(FB_STATION_ICON_BYTES))) r = FB_STATION_FULL;
    if (!r && lock_take(3)) r = FB_STATION_BUSY;
    if (r) { pthread_mutex_unlock(&g_mu); return r; }
    fbr_hdr h; fbr_slot sl;
    if (hdr_get(&h) || slot_get(s->slot, &sl) || sl.hash != s->hash) r = FB_STATION_NOGAME;
    else {
        if (bc7) {
            int same = s->icon_on && !memcmp(s->icon, bc7, FB_STATION_ICON_BYTES);
            memcpy(s->icon, bc7, FB_STATION_ICON_BYTES); s->icon_on = 1;
            if (!same) s->pix = 0;   // (painted again at the next look)
        } else { s->icon_on = 0; s->painted = 0; }
        // (in: the texture comes a moment after the request; the row shows it once painted. A catalog being rebuilt
        //  or busy is tried again by the 5-second check)
        if (icon_check(s, &h, &sl) == -1) r = FB_STATION_FAILED;
    }
    lock_give();
    pthread_mutex_unlock(&g_mu);
    return r;
}

static void tick(fb_station *s) {
    double t = now_s();
    if (t - s->alive_t >= 1) {
        s->alive_t = t;
        if (s->gpid != G.pid || !st_game_alive(G.pid) || r64(RADIO_PTR) != s->radio) { s->dead = 1; ev_push(s, FB_STATION_EV_GONE); return; }
    }
    if (t - s->keep_t >= 1) { s->keep_t = t; label_apply(s); }   // (keeps the label if the game reloads its text)
    label_sync(s);
    if (t - s->chk_t >= 5 && !lock_take(0)) {   // our name and row still in; apps that died closed for them
        s->chk_t = t;
        fbr_hdr h; fbr_slot sl;
        if (!hdr_get(&h) && !slot_get(s->slot, &sl) && sl.hash == s->hash) {
            reap(&h); hdr_get(&h);
            if (sl.tx_dict && !text_ok(&sl)) {
                uint64_t rows0; uint16_t c0; static uint8_t rows[FBR_ROWN * 0x18];
                if (rows_base(&h, &rows0, &c0) || rd(rows0, rows, c0 * 0x18ull)) c0 = 0;
                L("stations: %08x: our name is gone from its dictionary (the game reloaded its text): in again", s->hash);
                sl.tx_dict = 0; sl.text = s->text = text_in(&sl, rows, c0); slot_put(s->slot, &sl); row_in(&h, &sl);
            } else if (h.rows_in && r64(G.radio + R_UI_ROWS) == G.shared + FBR_ROWS && row_find(&h, s->hash) < 0) row_in(&h, &sl);
            // (another mod's table in place of ours: left alone, not fought over)
            if (s->icon_on || sl.icon_key) icon_check(s, &h, &sl);
        }
        lock_give();
    }
    int open = on_station(s), tuned = r64(G.radio + R_TUNED) == s->station;
    if (tuned != s->tuned) { s->tuned = tuned; ev_push(s, tuned ? FB_STATION_EV_TUNED : FB_STATION_EV_UNTUNED); }
    if (open != s->focused) { s->focused = open; ev_push(s, open ? FB_STATION_EV_FOCUSED : FB_STATION_EV_UNFOCUSED); }
    if (s->flags & FB_STATION_PAD) {
        int p = pad(s, open);
        if (p) ev_push(s, p == 1 ? FB_STATION_EV_NEXT : p == -1 ? FB_STATION_EV_PREV : FB_STATION_EV_L3);
    }
    live_tick(s, open);
    if (s->icon_on && t - s->icon_t >= (wheel_open() ? 0.2 : 1.0)) {
        s->icon_t = t; int was = s->painted; icon_tick(s);
        if (s->painted && !was && !lock_take(0)) {   // (painted the first time: the row shows it now)
            fbr_hdr h; fbr_slot sl;
            if (!hdr_get(&h) && !slot_get(s->slot, &sl) && sl.hash == s->hash) icon_row(s, &h, &sl);
            lock_give();
        }
    }
}
int fb_station_poll(fb_station *s, fb_station_event *ev) {
    if (!s || !ev) return FB_STATION_BAD;
    pthread_mutex_lock(&g_mu);
    double t = now_s();
    if (!s->dead && t - s->tick_t >= 0.04) { s->tick_t = t; tick(s); }
    int r = 0;
    if (s->evn) { ev->type = s->evq[0]; memmove(s->evq, s->evq + 1, (size_t)--s->evn * sizeof *s->evq); r = 1; }
    pthread_mutex_unlock(&g_mu);
    return r;
}

int fb_station_state_get(fb_station *s, fb_station_state *st) {
    if (!s || !st) return FB_STATION_BAD;
    pthread_mutex_lock(&g_mu);
    memset(st, 0, sizeof *st); st->hash = s->hash; st->object = s->station; st->index = -1;
    int r = s->dead || s->gpid != G.pid ? FB_STATION_NOGAME : 0;
    if (!r) {
        st->index = list_index(s->station); st->on_wheel = wheel_index(s->station) >= 0;
        st->tuned = r64(G.radio + R_TUNED) == s->station; st->focused = s->focused;
        st->tracks = (int)r32(s->station + ST_TRACKS); st->has_icon = s->icon_on && s->painted;
        st->icon_key = s->ikey; st->song_blanked = s->blank_ok;
    }
    pthread_mutex_unlock(&g_mu);
    return r;
}

void fb_station_close(fb_station *s) {
    if (!s) return;
    pthread_mutex_lock(&g_mu);
    for (int k = 0; k < 8; k++) if (g_open[k] == s) g_open[k] = NULL;
    if (s->dead || s->gpid != G.pid || !st_game_alive(G.pid)) {}
    else if (lock_take(10)) L("stations: %08x: the lock is busy: not hidden", s->hash);
    else {
        fbr_hdr h; fbr_slot sl;
        if (!hdr_get(&h) && h.magic == FBR_MAGIC && !slot_get(s->slot, &sl) && sl.hash == s->hash && sl.pid == getpid()) {
            slot_close(&h, s->slot, &sl);
            L("stations: %08x hidden (kept for the game's run)", s->hash);
        }
        lock_give();
    }
    free(s->icon); free(s);
    pthread_mutex_unlock(&g_mu);
}

const char *fb_station_err(int st) {
    switch (st) {
    case FB_STATION_OK: return "ok"; case FB_STATION_NOGAME: return "no game, or its radio isn't loaded yet";
    case FB_STATION_WRONG_GAME: return "made for GTA VI " GAME_VERSION; case FB_STATION_OLDHOST: return "needs FruitBasket 0.2.9 or newer running";
    case FB_STATION_FULL: return "no room for another station"; case FB_STATION_TAKEN: return "that station is in use";
    case FB_STATION_FAILED: return "the game didn't make the station (see the log)"; case FB_STATION_BUSY: return "another app is busy with its station";
    case FB_STATION_VERSION: return "another app uses another version of the stations library"; case FB_STATION_BAD: return "bad arguments";
    case FB_STATION_ICON_TAKEN: return "no room for the picture"; default: return "?"; }
}
