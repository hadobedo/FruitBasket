/* station_test.c - fbstation.c (apps' own radio stations) against a fake game: its radio object and station list, the
 * UI row table, a text dictionary, the station factory's game functions, and a fake phoned (data / code space, hook
 * writes, native calls). The fake game lives in shared memory, so two forked processes act as two apps.
 * tests/station_test.py builds and runs it (DIRV: a scratch folder for the lock file). */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include "proto.h"
#include "fbcode.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fflush(stdout); _exit(1); } } while (0)
static int g_verbose;
static void logf_(const char *fmt, ...) { if (!g_verbose) return; va_list a; va_start(a, fmt); printf("  [%d] ", getpid()); vprintf(fmt, a); putchar('\n'); va_end(a); }

/* ---- the fake game's memory: globals (0xA000000..0xF000000) and a heap (0x10000000..0x10800000), shared ---- */
#define G1_LO 0xA000000ull
#define G1_HI 0xF000000ull
#define H_LO  0x10000000ull
#define H_HI  0x10800000ull
#define DATA_SPACE 0x10700000ull
static uint8_t *g1, *hp;
static uint8_t *at(uint64_t a, size_t n) {
    if (a >= G1_LO && a + n <= G1_HI) return g1 + (a - G1_LO);
    if (a >= H_LO && a + n <= H_HI) return hp + (a - H_LO);
    return NULL;
}
static int fake_rd(uint64_t a, void *v, size_t n) { uint8_t *p = at(a, n); if (!p) return -1; memcpy(v, p, n); return 0; }
static int fake_wr(uint64_t a, const void *v, size_t n) { uint8_t *p = at(a, n); if (!p) return -1; memcpy(p, v, n); return 0; }
static uint64_t R64(uint64_t a) { uint64_t v = 0; fake_rd(a, &v, 8); return v; }
static uint32_t R32(uint64_t a) { uint32_t v = 0; fake_rd(a, &v, 4); return v; }
static uint16_t R16(uint64_t a) { uint16_t v = 0; fake_rd(a, &v, 2); return v; }
static uint8_t R8(uint64_t a) { uint8_t v = 0; fake_rd(a, &v, 1); return v; }
static void W64(uint64_t a, uint64_t v) { CHECK(!fake_wr(a, &v, 8)); }
static void W32(uint64_t a, uint32_t v) { CHECK(!fake_wr(a, &v, 4)); }
static void W16(uint64_t a, uint16_t v) { CHECK(!fake_wr(a, &v, 2)); }
static void W8(uint64_t a, uint8_t v) { CHECK(!fake_wr(a, &v, 1)); }

/* ---- the fake phoned (state shared between the "apps") ---- */
struct fake { volatile int mu; uint64_t bump, heap; int nd; struct { char tag[32]; uint64_t at; uint32_t len; } d[64];
              int nc; struct { char tag[32]; uint64_t at; uint32_t len; uint8_t bytes[512]; } c[16];
              uint8_t site[8]; char site_tag[32]; int calls, cwrites, nslots, nreq, icat_calls; };
static struct fake *F;
static void flock_(void) { while (__sync_lock_test_and_set(&F->mu, 1)) usleep(10); }
static void funlock(void) { __sync_lock_release(&F->mu); }
static uint64_t st_data_alloc(const char *tag, uint32_t len, int *st) {
    flock_(); uint64_t a = 0;
    for (int i = 0; i < F->nd; i++) if (!strcmp(F->d[i].tag, tag) && len <= F->d[i].len) a = F->d[i].at;
    if (!a && F->bump + len <= DATA_SPACE + 0x10000) {
        a = F->bump; F->bump = (F->bump + len + 15) & ~15ull; memset(at(a, len), 0, len);
        snprintf(F->d[F->nd].tag, 32, "%s", tag); F->d[F->nd].at = a; F->d[F->nd].len = len; F->nd++;
    }
    funlock(); *st = a ? PH_CODE_OK : PH_CODE_FULL; return a;
}
static uint64_t st_code_alloc(const char *tag, uint32_t len, uint64_t near, int *st) {
    flock_(); uint64_t a = 0;
    for (int i = 0; i < F->nc; i++) if (!strcmp(F->c[i].tag, tag)) a = F->c[i].at;
    if (!a) { a = 0x9400000ull + F->nc * 0x200; snprintf(F->c[F->nc].tag, 32, "%s", tag); F->c[F->nc].at = a; F->c[F->nc].len = len; memset(F->c[F->nc].bytes, 0, 512); F->nc++; }
    funlock(); *st = PH_CODE_OK; return a;
}
static int st_code_write(const char *tag, uint32_t off, const void *b, uint32_t n, const void *old) {
    flock_(); int r = PH_CODE_NOBLOCK;   // (phoned's rule: each byte replaced is filler (0 here), the same, or the old one sent)
    for (int i = 0; i < F->nc; i++) if (!strcmp(F->c[i].tag, tag) && off + n <= 512) {
        r = PH_CODE_OK;
        for (uint32_t k = 0; k < n; k++) { uint8_t h = F->c[i].bytes[off + k], w = ((const uint8_t *)b)[k];
            if (h && h != w && !(old && h == ((const uint8_t *)old)[k])) r = PH_CODE_BUSY; }
        if (!r) { memcpy(F->c[i].bytes + off, b, n); memcpy((void *)(F->c[i].at + off), b, n); F->cwrites++; }   // (and where it runs)
    }
    funlock(); return r;
}
#define TRACK_SITE_ 0x1F482B0ull
static int st_code_read(int pid, uint64_t a, void *v, size_t n) {   // (the site, or a code-space block)
    if (a == TRACK_SITE_ && n == 8) { memcpy(v, F->site, 8); return 0; }
    for (int i = 0; i < F->nc; i++) if (a >= F->c[i].at && a + n <= F->c[i].at + 512) { memcpy(v, F->c[i].bytes + (a - F->c[i].at), n); return 0; }
    return -1;
}
#define TRACK_SITE 0x1F482B0ull
static int st_hook_write(const char *tag, uint64_t site, const void *bytes, const void *old, uint32_t n) {
    flock_(); int r;
    if (site != TRACK_SITE || n != 8) r = PH_CODE_RANGE;
    else if (!memcmp(F->site, bytes, 8)) r = PH_CODE_OK;
    else if (memcmp(F->site, old, 8) || (F->site_tag[0] && strcmp(F->site_tag, tag))) r = PH_CODE_BUSY;
    else { memcpy(F->site, bytes, 8); snprintf(F->site_tag, 32, "%s", tag); r = PH_CODE_OK; }
    funlock(); return r;
}
static uint64_t g_call;   // (the call cave's address, for the fake script thread)
static int fake_request(uint64_t keys, uint64_t n, uint64_t *entry);
#define ALLOC_G 0x10A110Cull
static int st_native(const char *slug, uint64_t fn, const uint64_t *a, int argc, uint64_t ret[3], unsigned flags, uint32_t script, uint64_t *ao, uint32_t *ran) {
    flock_(); F->calls++;
    for (int i = 0; i < F->nc; i++) if (!strcmp(F->c[i].tag, "fb.radio.call")) g_call = F->c[i].at;
    funlock();
    if (fn != g_call || argc != 7) return PH_NATIVE_BAD;
    ret[0] = 0; ret[1] = ALLOC_G;
    if (a[0] == 0x46B700ull) {   // operator new
        flock_(); uint64_t s = F->heap; F->heap += (a[1] + 15) & ~15ull; funlock();
        memset(at(s, a[1]), 0, a[1]); ret[0] = s;
    } else if (a[0] == 0x48CE060ull) {   // the constructor
        uint64_t s = a[1]; W64(s + 0x18, s + 0x20); W64(s + 0x10, 0x20); W64(s + 0x368, a[2]); W64(s + 0x600, 0);
    } else if (a[0] == 0x29360F0ull) {   // a track list: the map and (as the game, a frame later) tracks
        W32(a[1] + 0x3C8, 1); W32(a[1] + 0x14, 3);
    } else if (a[0] >= 0x9400000ull && a[0] < 0x9410000ull) {   // our own code (the catalog cave): run for real
        flock_(); F->icat_calls++; funlock();
        ret[0] = ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))a[0])(a[1], a[2], a[3], a[4], a[5], a[6]);
    } else if (a[0] == 0x1BAC2F0ull) {   // the game's request: the "streamer" loads at once
        if (a[3] != 3 || a[4] != 8 || a[5] != 0 || fake_request(a[1], a[2], &ret[0])) return PH_NATIVE_BAD;
    } else if (a[0]) return PH_NATIVE_BAD;
    return PH_NATIVE_OK;
}
static int st_game_pid(void) { return 77; }
static int st_game_version(char *out, size_t n) { snprintf(out, n, "01.002.001"); return 0; }
static int st_pid_alive(int pid) { return pid > 0 && (kill(pid, 0) == 0 || errno == EPERM); }
static int st_game_alive(int pid) { return pid == 77; }
#define st_sym(pid, name) 0

#define FBST_OPS
#define FB_STATION_DIR DIRV
#define st_rd(a, v, n) fake_rd((a), (v), (n))
#define st_wr(a, v, n) fake_wr((a), (v), (n))
#include "fbstation.c"

/* ---- the fake game's data ---- */
#define RADIO   0x10000000ull
#define STN(i)  (0x10010000ull + (uint64_t)(i) * 0x700)
#define ASSET(i) (0x10080000ull + (uint64_t)(i) * 0x80 + 4)   // (+4: the template's address mod 16 is kept in the copy)
#define ROWS0   0x10200000ull
#define DICT    0x10300000ull
#define GROUPS  0x10300100ull
#define NGAME   141
#define NROWS   24
#define DONOR_I 100
#define MUD_I   101
static const uint8_t VIPATCH[8] = { 0xE9, 0xBB, 0x32, 0x42, 0x07, 0x90, 0x90, 0x48 };   // (the console's site: another mod's jmp 0x936B570)
static uint32_t game_text_key(int i) { return 0x11110000u + (uint32_t)i * 0x9E3779B1u; }
static void dict_add(uint32_t key, uint64_t obj) {   // a plain insert, as the game's loader makes them
    for (uint32_t g = (key >> 7) & 15; ; g = (g + 1) & 15) {
        uint64_t gb = GROUPS + g * 0x110ull;
        for (int s = 0; s < 16; s++) if (*at(gb + s, 1) & 0x80) { W32(gb + 0x10 + s * 16, key); W64(gb + 0x18 + s * 16, obj); W8(gb + s, key & 0x7F); return; }
    }
}
/* the asset catalog: one game page (The Vault's picture and three others), buckets made on demand, a slot table */
#define CAT_LOCK_ 0xE776BD0ull
#define CPAGE0  0x10640000ull
#define CRECS0  0x10640100ull
#define CKEYS0  0x10640200ull
#define COFFS0  0x10640300ull
#define CFILE0  0x10640400ull
#define CSLOTS  0x10641000ull
#define CTEXS   0x10642000ull
#define CREQS   0x10643000ull
#define CBUCK   0x10660000ull   // (64 buckets of 0x400)
#define GUARD   0x03202DD82B10ull   // what follows a block: the next one's header
#define CPIX(i) (0x10100000ull + (uint64_t)(i) * 0x10000)
#define VAULT_I 2
#define VAULT_OFF 0x34445u
static int nbuckets;
static uint64_t bucket_make(uint64_t key) {   // key's bucket with 3 game entries: below, above and far above ours
    uint32_t b = key & 0xFFF; uint64_t at = R64(ICON_BUCKETS + b * 8ull);
    if (at) return at;
    CHECK(nbuckets < 64); at = CBUCK + nbuckets++ * 0x400ull;
    uint64_t k = key >> 23, lo = k ? k - 1 : 0, hi = k + 1 < (1ull << 41) ? k + 1 : k;
    uint64_t e[3] = { lo | (3ull << 49), hi | (3ull << 49), ((1ull << 41) - 1) | (3ull << 49) };   // (record 3: not a picture)
    CHECK(!fake_wr(at, e, sizeof e)); W64(at + sizeof e, GUARD);   // (as the game's build leaves it: a block of exactly its count)
    W64(ICON_BUCKETS + b * 8ull, at); W16(ICON_COUNTS + b * 2ull, 3);
    return at;
}
// the game's operator new and free as the catalog cave calls them: blocks with a size in front and a header behind
static int nnew, nfree, new_fails;
static uint64_t game_new(uint64_t n) {
    CHECK(!(n & 7) && R32(CAT_LOCK_) >> 24 == 0);   // (never with the lock held)
    if (new_fails) return 0;
    flock_(); uint64_t b = F->heap + 16; F->heap += (n + 24 + 15) & ~15ull; nnew++; funlock();
    memset(at(b, n), 0xEE, n); W64(b - 8, n); W64(b + n, GUARD); return b;
}
static void game_free(uint64_t b) {   // (the game stops when the block's neighbour lost its header)
    CHECK(b && R32(CAT_LOCK_) >> 24 == 0); nfree++;
    if (b >= CBUCK && b < CBUCK + 64 * 0x400) CHECK(R64(b + 24) == GUARD);
    else CHECK(R64(b + R64(b - 8)) == GUARD);
    W64(b, 0xDDDDDDDDDDDDDDDDull);   // (nothing may read it again)
}
static void code_stub(uint64_t page, uint64_t fn, void *to) {   // the game's function at fn: a jump to ours
    uint8_t *m = mmap((void *)page, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    CHECK(m == (uint8_t *)page); uint64_t t = (uint64_t)(uintptr_t)to;
    m += fn - page; m[0] = 0x48; m[1] = 0xB8; memcpy(m + 2, &t, 8); m[10] = 0xFF; m[11] = 0xE0;   // mov rax, to; jmp rax
}
static void catalog_make(void) {
    nbuckets = 0;
    W8(CAT_BUILT, 1); W32(CAT_NPAGES, 1); W32(CAT_LOCK_, 0);
    uint64_t pg[7] = { CRECS0, CFILE0, CKEYS0, COFFS0, 4 | (0xEAF5B5ADull << 32), 0x10645000ull, 1 };
    CHECK(!fake_wr(CPAGE0, pg, sizeof pg)); W64(ICON_PAGES, CPAGE0); W64(CAT_HANDLES + 8, CRECS0); W64(CFILE0, 0x12);
    for (int i = 0; i < 4; i++) { W32(CRECS0 + i * 8, i == VAULT_I ? 0x10 : 1); W8(CRECS0 + i * 8 + 4, 0); W16(CRECS0 + i * 8 + 6, 0); }
    W64(CKEYS0 + VAULT_I * 8, VAULT_ICON);
    W64(COFFS0, (uint64_t)VAULT_OFF << (VAULT_I * 21) | 0x1234);   // (record 0's offset 0x1234; The Vault's is record 2)
    uint64_t vb = bucket_make(VAULT_ICON), ve = (VAULT_ICON >> 23) | ((uint64_t)VAULT_I << 49);
    W64(vb + 8, ve);   // (below, The Vault, top)
    bucket_make(fb_station_icon_key("appa", NULL)); bucket_make(fb_station_icon_key("appb", NULL)); bucket_make(fb_station_icon_key("appa", "two"));
    W64(ICON_SLOTS, CSLOTS); F->nslots = 0; F->nreq = 0; F->icat_calls = 0;
    // The Vault's picture loaded (the wheel preloads it): slot 1
    uint64_t e = 0; int pid = G.pid; G.pid = 77;   // (fbstation.c's reads need a game pid)
    CHECK(!fake_request(CKEYS0 + VAULT_I * 8, 1, &e) && R16(CRECS0 + VAULT_I * 8 + 6) == 1); G.pid = pid;
    memset(at(CPIX(1), FB_STATION_ICON_BYTES), 0x55, FB_STATION_ICON_BYTES); F->nreq = 0;
}
// the game's request, as its streamer would end up: the record of the key gets a slot and a texture whose pixels are
// read from its page's file at its offset (here: a copy of The Vault's pixels when that's what the record points at)
static int fake_request(uint64_t keys, uint64_t n, uint64_t *entry) {
    if (n != 1) return -1;
    uint64_t key = R64(keys), ent = 0, obj = icon_obj(key, &ent);
    flock_(); F->nreq++; int sl = 0; funlock();
    *entry = CREQS + F->nreq * 16ull;
    if (!obj || R16(obj + 6)) return 0;   // (unknown key: nothing comes; loaded: nothing to do)
    uint32_t page = (ent >> 41) & 0xFF, idx = (uint32_t)(ent >> 49);
    uint64_t pg = R64(ICON_PAGES + page * 8ull);
    CHECK(pg && R64(pg) + idx * 8ull == obj && R64(CAT_HANDLES + (page + 1) * 8ull) == R64(pg));   // (the handle table too)
    CHECK(R8(obj + 4) == page && R32(obj) == 0x10 && R64(pg + 8) == CFILE0 && R64(R64(pg + 0x10) + idx * 8ull) == key);
    uint32_t off = (uint32_t)(R64(R64(pg + 0x18) + (idx / 3) * 8ull) >> ((idx % 3) * 21)) & 0x1FFFFF;
    CHECK(off == VAULT_OFF);   // (the record's file offset: The Vault's picture)
    flock_(); sl = ++F->nslots; funlock(); CHECK(sl < 16);
    uint64_t tex = CTEXS + sl * 0x80ull;
    W64(tex, TEX_VTABLE); W16(tex + 0x38, 256); W16(tex + 0x3A, 256); W8(tex + 0x3F, TEX_BC7); W64(tex + 0x18, CPIX(sl));
    if (sl > 1) memcpy(at(CPIX(sl), FB_STATION_ICON_BYTES), at(CPIX(1), FB_STATION_ICON_BYTES), FB_STATION_ICON_BYTES);
    W64(CSLOTS + sl * 16ull, tex); W16(obj + 6, (uint16_t)sl);
    return 0;
}
static void game_make(void) {
    memset(g1 + (0xE000000 - G1_LO), 0, 0x1000000); memset(hp, 0, 0x700000);
    F->heap = 0x10400000ull; F->bump = DATA_SPACE; F->nd = F->nc = 0; memset(F->site, 0, 8); F->site_tag[0] = 0;
    memcpy(F->site, VIPATCH, 8);
    { int st; uint64_t cv = st_code_alloc(BLANK_TAG, BLANK_LEN, TRACK_SITE, &st);   // (the console run: the cave written
      blank_code(F->c[F->nc - 1].bytes, cv, DATA_SPACE + FBR_BLANK, 0); }              //  unchained, the hook refused)
    W64(RADIO_PTR, RADIO); W32(RADIO + R_COUNT, NGAME); W32(RADIO + R_WHEEL, NROWS);
    for (int i = 0; i < NGAME; i++) {
        uint64_t s = STN(i), a = ASSET(i);
        W64(RADIO + R_LIST + i * 8ull, s); W64(s + ST_ASSET, a); W32(s + ST_TRACKS, 2);
        W8(a, 0x10); W8(a + AS_FLAGS, i < NROWS ? 0x00 : 0x10); W32(a + AS_ORDER, (uint32_t)i * 10);
        uint32_t h = i == DONOR_I ? DONOR_HASH : i == MUD_I ? MUDCLUB_HASH : 0x50000000u + (uint32_t)i; W32(a + AS_HASH, h);
    }
    // the template: one rule -> a track list (class 0x11) through the handle tables
    uint64_t A = ASSET(DONOR_I); W32(A + AS_RULES, 1); W32(A + 0x40, 0); W8(A + 0x48, 0x5); W64(STN(DONOR_I) + 0x388, 0x10600000ull);
    uint64_t T = 0x10500000ull, C = 0x10500100ull, E = 0x10500300ull, M = 0x10500400ull, C2 = 0x10500500ull, LIST = 0x10500700ull;
    W64(HANDLE_TABS, T); W16(T + 0x60, 1); W64(T + 0x58, C); W8(C + 0xF1, 1); W32(C + 0x94, 1); W64(C + 0x98, E); W32(E, 0); W32(E + 4, 0x100);
    W64(ASSET_MGR, M); W16(M + 0x60, 1); W64(M + 0x58, C2); W8(C2 + 0xF1, 1); W32(C2 + 0x18, 0x1000); W64(C2 + 0x10, LIST - 0x100);
    W32(M + 0xB0, 0xFFFFFFFFu); W8(M + 0xD4, 0); W8(LIST, 0x11);
    W64(ALLOC_GLOBAL, ALLOC_G);
    // the text store: one set, one dictionary (16 groups), the game rows' names in it
    W32(TX_ORDER_N, 1); W64(TX_ORDER, 0x10310000ull); W64(0x10310000ull, 0); W64(TX_SETS, 0x10310100ull); W64(0x10310100ull, 0x10310200ull);
    W32(0x10310200ull + 4, 1); W64(0x10310200ull + 8, 0x10310300ull); W32(0x10310300ull + 4, 0);
    W32(TX_ID_BASE, 0); W32(TX_ID_GEN, 0); W32(TX_COUNT, 1); W64(TX_LOADED, 0x10310400ull); W8(0x10310400ull, 1);
    W64(TX_POOL, 0x10310500ull); W32(TX_STRIDE, 8); W64(0x10310500ull, 0x10310600ull); W64(0x10310600ull, DICT);
    W32(DICT, 16); W64(DICT + 8, GROUPS);
    for (int g = 0; g < 16; g++) memset(at(GROUPS + g * 0x110ull, 16), 0x80, 16);
    uint64_t vt[8] = { TX_DTOR, TX_DTOR_DEL, TX_GET, TX_NOP, TX_NOP, TX_NOP, TX_NOP, 0x8FC5CC0 }; CHECK(!fake_wr(TEXT_VT, vt, sizeof vt));
    // the UI rows: the 24 visible stations, then Mud Club's (hidden, with its picture)
    for (int i = 0; i <= NROWS; i++) {
        int k = i < NROWS ? i : MUD_I; uint64_t r = ROWS0 + i * 0x18ull;
        W32(r, R32(ASSET(k) + AS_HASH)); W32(r + 4, game_text_key(k)); W64(r + 8, k == MUD_I ? MUDCLUB_ICON : 0x7000000000000000ull + (uint64_t)k);
        W32(r + 0x10, k == MUD_I ? 7 : 3);
        uint64_t obj = 0x10320000ull + (uint64_t)k * 0x20; W64(obj, TEXT_VT); W64(obj + 8, 0x10330000ull);
        dict_add(game_text_key(k), obj);
    }
    W64(RADIO + R_UI_ROWS, ROWS0); W16(RADIO + R_UI_COUNT, NROWS + 1); W16(RADIO + R_UI_CAP, NROWS + 1);
    catalog_make();
}
static void reset_process(void) {   // this process as a freshly started app (its own state gone, the game's kept)
    for (int k = 0; k < 8; k++) g_open[k] = NULL;
    g_icat = 0;
    if (G.lock_fd >= 0) close(G.lock_fd);
    memset(&G, 0, sizeof G); G.lock_fd = -1;
}
static fb_station *open_ok(const char *slug, const char *id, const char *name, unsigned flags) {
    fb_station_desc d = { .slug = slug, .id = id, .name = name, .flags = flags, .log = logf_ };
    fb_station *s = NULL; int r = fb_station_open(&d, &s);
    if (r) printf("open %s.%s: %s\n", slug, id ? id : "main", fb_station_err(r));
    CHECK(r == FB_STATION_OK && s);
    return s;
}
static int open_rc(const char *slug, const char *id) {
    fb_station_desc d = { .slug = slug, .id = id, .name = "x", .log = logf_ }; fb_station *s = NULL;
    int r = fb_station_open(&d, &s); if (!r) fb_station_close(s); return r;
}
static int list_has(uint64_t st) { uint32_t n = R32(RADIO + R_COUNT); for (uint32_t i = 0; i < n; i++) if (R64(RADIO + R_LIST + i * 8ull) == st) return 1; return 0; }
static uint64_t row_of(uint32_t h) {
    uint64_t rows = R64(RADIO + R_UI_ROWS); uint16_t n = R16(RADIO + R_UI_COUNT);
    for (uint16_t i = 0; i < n; i++) if (R32(rows + i * 0x18ull) == h) return rows + i * 0x18ull;
    return 0;
}
static const char *name_of(uint32_t h, char *buf) {   // the wheel's name for station h: row text key -> object -> string
    uint64_t row = row_of(h); buf[0] = 0; if (!row) return buf;
    uint64_t o = dict_find(DICT, R32(row + 4)); if (!o) return buf;
    uint64_t str = R64(o + 8); fake_rd(str, buf, 64); buf[63] = 0; return buf;
}
static void dict_sound(void) {   // every group keeps a bit-7 control byte (no game key's lookup moved)
    for (int g = 0; g < 16; g++) { int e = 0; for (int s = 0; s < 16; s++) e |= *at(GROUPS + g * 0x110ull + s, 1) & 0x80; CHECK(e); }
    for (int k = 0; k <= MUD_I; k++) if (k < NROWS || k == MUD_I) CHECK(dict_find(DICT, game_text_key(k)) == 0x10320000ull + (uint64_t)k * 0x20);
}
static void run_ticks(fb_station *s, int n) { fb_station_event ev; for (int i = 0; i < n; i++) { s->tick_t = 0; s->chk_t = -100; while (fb_station_poll(s, &ev) > 0) {} } }

__attribute__((noinline)) static uint64_t track_stand_in(uint64_t st) { return st + 1; }   // (the cave test)
int main(int argc, char **argv) {
    g_verbose = argc > 1;
    // the fake game at its own addresses (the catalog cave runs for real and uses them), the code space and the game's
    // write unlock (0x1BADE80: clears the writer bit) executable
    g1 = mmap((void *)G1_LO, G1_HI - G1_LO, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    hp = mmap((void *)H_LO, H_HI - H_LO, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    uint8_t *code = mmap((void *)0x9400000ull, 0x10000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_SHARED | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    uint8_t *unl = mmap((void *)0x1BAD000ull, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    F = mmap(NULL, sizeof *F, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    CHECK(g1 == (uint8_t *)G1_LO && hp == (uint8_t *)H_LO && code == (uint8_t *)0x9400000ull && unl == (uint8_t *)0x1BAD000ull && F != MAP_FAILED);
    { static const uint8_t u[] = { 0xF0, 0x81, 0x27, 0xFF, 0xFF, 0xFF, 0xFE, 0xC3 }; memcpy(unl + 0xE80, u, sizeof u); }   // lock and dword [rdi], ~bit 24; ret

    code_stub(0x46B000ull, 0x46B700ull, (void *)game_new); code_stub(0x7A4000ull, 0x7A4CA0ull, (void *)game_free);

    // hashes: FruityMusic's (console-checked names) and ours
    CHECK(joaat("fruitymusic") == 0x9BEB24AFu && joaat("fruitymusic.name") == 0xBECA3ADCu);
    CHECK(fb_station_hash("myapp", NULL) == joaat("fb.myapp.main") && fb_station_hash("MyApp", "main") == joaat("fb.myapp.main"));

    // the song-line cave, for objdump (station_test.py checks the instructions)
    { uint8_t c[BLANK_LEN]; blank_code(c, 0x9400100ull, 0x10700080ull, 0); FILE *f = fopen(DIRV "/blank.bin", "wb"); fwrite(c, 1, sizeof c, f); fclose(f);
      blank_code(c, 0x9400100ull, 0x10700080ull, 0x936B570ull); f = fopen(DIRV "/blank_chain.bin", "wb"); fwrite(c, 1, sizeof c, f); fclose(f); }

    // the song-line cave run for real (chained on to a stand-in for the game's function): a listed station gets NULL,
    // every other station goes on to the function (the first version answered NULL for every station)
    { static uint64_t list[FBR_SLOTS]; list[3] = 0x5000;
      uint8_t *m = mmap((void *)(((uintptr_t)&track_stand_in) & ~0xFFFull) + 0x10000000, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      CHECK(m != MAP_FAILED);
      int64_t d = (int64_t)(uintptr_t)&track_stand_in - (int64_t)(uintptr_t)(m + BLANK_HEAD + 5); CHECK(d == (int32_t)d);
      blank_code(m, (uint64_t)(uintptr_t)m, (uint64_t)(uintptr_t)list, (uint64_t)(uintptr_t)&track_stand_in);
      uint64_t (*cave)(uint64_t) = (uint64_t (*)(uint64_t))(void *)m;
      CHECK(cave(0x5000) == 0 && cave(0x6000) == 0x6001 && cave(0x5008) == 0x5009);
      munmap(m, 4096); }
    { FILE *f = fopen(DIRV "/icat.bin", "wb"); fwrite(ICAT_CODE, 1, sizeof ICAT_CODE, f); fclose(f); }   // (station_test.py: = icat.asm)
    game_make();
    int pstat;
    // 1. app A opens its station: made by the "game", appended, own row (on our table), own name, song line hooked
    fb_station *a = open_ok("appa", NULL, "Station A", FB_STATION_PAD | FB_STATION_BLANK_SONG);
    uint32_t ha = fb_station_hash("appa", "main"); char nb[64];
    CHECK(R32(RADIO + R_COUNT) == NGAME + 1 && list_has(a->station) && R32(station_asset(a->station) + AS_HASH) == ha);
    CHECK((station_asset(a->station) & 0xF) == 4);
    CHECK(R8(station_asset(a->station) + AS_FLAGS) == 0 && R8(RADIO + R_LIST_DIRTY) == 1);
    CHECK((int32_t)R32(station_asset(a->station) + AS_ORDER) == (NROWS - 1) * 10 + 1);   // after the last visible game station
    CHECK(R64(RADIO + R_UI_ROWS) == G.shared + FBR_ROWS && R16(RADIO + R_UI_COUNT) == NROWS + 2 && R16(RADIO + R_UI_CAP) == FBR_ROWN);
    CHECK(row_of(ha) && R64(row_of(ha) + 8) == MUDCLUB_ICON && R32(row_of(ha) + 0x10) == 7);
    CHECK(!strcmp(name_of(ha, nb), "Station A"));
    for (int k = 0; k < NROWS; k++) CHECK(!memcmp(at(ROWS0 + k * 0x18ull, 0x18), at(G.shared + FBR_ROWS + k * 0x18ull, 0x18), 0x18));   // the game's rows first, as they were
    CHECK(R64(G.shared + FBR_BLANK) == a->station && F->site[0] == 0xE9 && !strcmp(F->site_tag, BLANK_TAG_OLD));
    { int32_t rel; memcpy(&rel, F->site + 1, 4); uint64_t cave = 0; for (int i = 0; i < F->nc; i++) if (!strcmp(F->c[i].tag, BLANK_TAG)) cave = F->c[i].at;
      CHECK(TRACK_SITE + 5 + rel == cave && F->site[5] == 0x90 && F->site[6] == 0x90 && F->site[7] == 0x48);
      uint8_t *cb = NULL; for (int i = 0; i < F->nc; i++) if (!strcmp(F->c[i].tag, BLANK_TAG)) cb = F->c[i].bytes;
      int32_t back; memcpy(&back, cb + BLANK_HEAD + 1, 4);
      CHECK(cb[BLANK_HEAD] == 0xE9 && cave + BLANK_HEAD + 5 + back == 0x936B570ull); }   // (chained on to the other mod's target)
    { int w = F->cwrites; CHECK(blank_hook() == 0 && F->cwrites == w); }   // (in already: nothing written again)
    CHECK(R64(G.shared + FBR_VT) == TX_NOP && R64(G.shared + FBR_VT + 8) == TX_NOP && R64(G.shared + FBR_VT + 16) == TX_GET);
    dict_sound();
    // 2. its label: the other buffer, then the pointer; the first buffer gets it too (sync), the wheel's name is it
    { fb_station_state st; CHECK(!fb_station_state_get(a, &st) && st.object == a->station && st.hash == ha && st.index == NGAME && st.tracks == 3 && st.song_blanked); }
    CHECK(fb_station_label(a, "Station A~n~Song") == 0 && !strcmp(name_of(ha, nb), "Station A~n~Song"));
    { char x[64], y[64]; fake_rd(a->blk + SB_LBL_A, x, 64); fake_rd(a->blk + SB_LBL_B, y, 64); CHECK(!strcmp(x, y) && !strcmp(x, "Station A~n~Song")); }   // (at once, no sync wait)
    CHECK(fb_station_song(a, "Title", "Art~ist", "~INPUT_SCRIPT_RT~ Skip") == 0 && !strcmp(a->label, "Station A~n~Title~n~Art-ist~n~~n~~INPUT_SCRIPT_RT~ Skip"));
    { char big[600]; memset(big, 'x', 599); big[599] = 0; fb_station_song(a, big, big, "FOOT");
      size_t n = strlen(a->label); CHECK(n <= 191 && !strcmp(a->label + n - 4, "FOOT")); }
    { char big[300]; memset(big, 'y', 299); big[299] = 0; big[190] = '~'; fb_station_label(a, big); CHECK(strlen(a->label) == 190); }   // (never inside ~token~)
    CHECK(open_rc("appa", NULL) == FB_STATION_TAKEN);   // (open already, in this app)

    // 3. app B (another process) opens its station alongside; tries A's too; dies without closing
    pid_t c = fork();
    if (!c) {
        reset_process();
        fb_station *b = open_ok("appb", NULL, "Station B", FB_STATION_BLANK_SONG);
        CHECK(open_rc("appa", NULL) == FB_STATION_TAKEN);   // (open in A)
        CHECK(fb_station_icon(b, (uint8_t[FB_STATION_ICON_BYTES]){1}) == 0);   // B shows its own picture
        _exit(R32(RADIO + R_COUNT) == NGAME + 2 && R16(RADIO + R_UI_COUNT) == NROWS + 3 ? 0 : 3);   // (crash: nothing closed)
    }
    CHECK(waitpid(c, &pstat, 0) == c && WIFEXITED(pstat) && WEXITSTATUS(pstat) == 0);
    uint32_t hb = fb_station_hash("appb", "main");
    uint64_t kb = fb_station_icon_key("appb", NULL), ka = fb_station_icon_key("appa", NULL);
    CHECK(row_of(hb) && !strcmp(name_of(hb, nb), "Station B") && R64(row_of(hb) + 8) == kb);   // B's own picture, painted
    CHECK(icon_texture(kb) && R8(R64(icon_texture(kb) + 0x18)) == 1 && R8(CPIX(1)) == 0x55);    // (The Vault's untouched)
    CHECK(R64(G.shared + FBR_BLANK + 8) != 0);
    dict_sound();
    CHECK(fb_station_icon(a, (uint8_t[FB_STATION_ICON_BYTES]){2}) == 0);   // A's own picture beside B's
    CHECK(R64(row_of(ha) + 8) == ka && R64(row_of(hb) + 8) == kb && icon_texture(ka) != icon_texture(kb));
    CHECK(R8(R64(icon_texture(ka) + 0x18)) == 2 && R8(R64(icon_texture(kb) + 0x18)) == 1);
    run_ticks(a, 1);   // A's checks close B for its dead app
    CHECK(!row_of(hb) && R16(RADIO + R_UI_COUNT) == NROWS + 2 && R64(G.shared + FBR_BLANK + 8) == 0);
    { uint64_t sb = 0; fbr_slot sl; for (int i = 0; i < (int)FBR_SLOTS; i++) if (!slot_get(i, &sl) && sl.hash == hb) sb = sl.station;
      CHECK(sb && list_has(sb) && R8(station_asset(sb) + AS_FLAGS) == 0x10); }   // hidden, never taken out of the list
    dict_sound();

    // 4. B again (its app restarted): the same station, shown again, nothing made
    c = fork();
    if (!c) {
        reset_process(); int calls = F->calls, nreq = F->nreq, ic = F->icat_calls;
        fb_station *b = open_ok("appb", NULL, "Station B2", 0);
        CHECK(F->calls == calls && R32(RADIO + R_COUNT) == NGAME + 2 && R8(station_asset(b->station) + AS_FLAGS) == 0);
        CHECK(R64(row_of(hb) + 8) == MUDCLUB_ICON);   // (closed for its dead app: the plain picture until painted)
        CHECK(fb_station_icon(b, (uint8_t[FB_STATION_ICON_BYTES]){3}) == 0);   // the same record and texture: nothing asked
        CHECK(F->nreq == nreq && F->icat_calls == ic && R64(row_of(hb) + 8) == kb && R8(R64(icon_texture(kb) + 0x18)) == 3);
        char n2[64]; CHECK(!strcmp(name_of(hb, n2), "Station B2"));
        fb_station_close(b);
        _exit(row_of(hb) ? 4 : 0);
    }
    CHECK(waitpid(c, &pstat, 0) == c && WIFEXITED(pstat) && WEXITSTATUS(pstat) == 0);

    // 5. three more stations in A; the middle one closed: the last row moves into its place
    fb_station *x = open_ok("appa", "x", "X", 0), *y = open_ok("appa", "y", "Y", 0), *z = open_ok("appa", "z", "Z", 0);
    CHECK(R16(RADIO + R_UI_COUNT) == NROWS + 5);
    uint32_t hx = x->hash, hy = y->hash, hz = z->hash;
    fb_station_close(y);
    CHECK(R16(RADIO + R_UI_COUNT) == NROWS + 4 && !row_of(hy) && row_of(hx) && row_of(hz) && !strcmp(name_of(hz, nb), "Z"));
    dict_sound();
    // 6. all closed: the game's own table back, no name of ours left, the song line list empty
    fb_station_close(x); fb_station_close(z);
    uint64_t sa = a->station; fb_station_close(a);
    CHECK(R64(RADIO + R_UI_ROWS) == ROWS0 && R16(RADIO + R_UI_COUNT) == NROWS + 1 && R16(RADIO + R_UI_CAP) == NROWS + 1);
    CHECK(R8(station_asset(sa) + AS_FLAGS) == 0x10 && R64(G.shared + FBR_BLANK) == 0);
    { fbr_slot sl; for (int i = 0; i < (int)FBR_SLOTS; i++) if (!slot_get(i, &sl) && sl.hash) CHECK(!sl.open && !sl.tx_dict); }
    for (int g = 0; g < 16; g++) for (int s = 0; s < 16; s++) {   // only the game's names in the dictionary
        uint8_t ctl = *at(GROUPS + g * 0x110ull + s, 1); if (ctl & 0x80) continue;
        uint32_t k = R32(GROUPS + g * 0x110ull + 0x10 + s * 16); int game = 0;
        for (int i = 0; i <= MUD_I; i++) game |= k == game_text_key(i);
        CHECK(game);
    }
    // 7. refusals: a name the game uses; another version of the library; no room
    W32(ROWS0 + 3 * 0x18, fb_station_hash("gamey", NULL)); CHECK(open_rc("gamey", NULL) == FB_STATION_TAKEN); W32(ROWS0 + 3 * 0x18, 0x50000003u);
    W32(G.shared + 4, 1); CHECK(open_rc("appc", NULL) == FB_STATION_VERSION); W32(G.shared + 4, FBR_LAYOUT);
    { int r = 0, k; char id[8]; for (k = 0; k < 20 && !r; k++) { snprintf(id, sizeof id, "n%d", k); r = open_rc("appd", id); } CHECK(r == FB_STATION_FULL); }
    CHECK(R32(RADIO + R_COUNT) < LIST_MAX - 1);
    // 8. the game closed: the station says GONE once, then refuses
    reset_process(); { fb_station *g = open_ok("appa", NULL, "A", 0); fb_station_event ev; W64(RADIO_PTR, 0x10000100ull);
      g->tick_t = 0; g->alive_t = 0; CHECK(fb_station_poll(g, &ev) == 1 && ev.type == FB_STATION_EV_GONE);
      CHECK(fb_station_label(g, "x") == FB_STATION_NOGAME); fb_station_close(g); W64(RADIO_PTR, RADIO); }
    // 9. pictures: the catalog page (a copy of The Vault's), the cave's sorted insert, a rebuild, the game's reload
    game_make(); reset_process();
    { uint8_t mine[FB_STATION_ICON_BYTES]; memset(mine, 0x11, sizeof mine);
      CHECK(tex_key("audio_mix_the_vault") == VAULT_ICON && tex_key("radio_mudclub") == MUDCLUB_ICON);   // (phonekit's key)
      CHECK(fb_station_icon_key("fruityfish", NULL) == 0x609ce045c04c2500ull && fb_station_icon_key("StationTest", "main") == 0x8c06328f0072180cull);   // (picture.station_key)
      fb_station *p = open_ok("appa", NULL, "A", 0); uint64_t kp = p->ikey; fb_station_state st;
      CHECK(kp == fb_station_icon_key("AppA", "main"));
      uint64_t bk = bucket_make(kp);   // (the game's: one just below ours, one just above, one at the top)
      CHECK(!fb_station_state_get(p, &st) && !st.has_icon && st.icon_key == kp);
      W32(CAT_LOCK_, 1);   // a reader in the catalog: the cave waits, then says busy; the 5-second check tries again
      CHECK(fb_station_icon(p, mine) == 0 && !icon_obj(kp, NULL) && R16(ICON_COUNTS + (kp & 0xFFF) * 2) == 3 && R32(CAT_LOCK_) == 1);
      W32(CAT_LOCK_, 0); run_ticks(p, 1);
      uint64_t pg = R64(ICON_PAGES + 200 * 8), ent = 0, obj = icon_obj(kp, &ent);
      CHECK(pg == g_icat + ICAT_PAGE && R64(CAT_HANDLES + 201 * 8) == g_icat + ICAT_RECS && R32(CAT_LOCK_) == 0);
      CHECK(R64(pg + 8) == CFILE0 && R32(pg + 0x20) == ICAT_N && R32(pg + 0x24) == 0xEAF5B5ADu && !R64(pg + 0x28) && R8(pg + 0x30) == 1);
      CHECK(obj == g_icat + ICAT_RECS + p->slot * 8ull && ent == ((kp >> 23) | (200ull << 41) | ((uint64_t)p->slot << 49)));
      CHECK(R16(ICON_COUNTS + (kp & 0xFFF) * 2) == 4);
      CHECK(R64(bk + 24) == GUARD && R64(bk) == 0xDDDDDDDDDDDDDDDDull);   // the heap past the old block untouched, the block freed
      CHECK(nnew == nfree && R64(ICON_BUCKETS + (kp & 0xFFF) * 8) != bk);   // (as many freed as made: the busy try's too)
      bk = R64(ICON_BUCKETS + (kp & 0xFFF) * 8);
      for (int i = 1; i < 4; i++) CHECK((R64(bk + i * 8) & ((1ull << 41) - 1)) > (R64(bk + (i - 1) * 8) & ((1ull << 41) - 1)));   // sorted
      CHECK(R64(bk + 8) == ent);   // (between the game's two)
      CHECK(icon_texture(kp) && R8(R64(icon_texture(kp) + 0x18)) == 0x11 && R8(CPIX(1)) == 0x55 && R64(row_of(p->hash) + 8) == kp);
      CHECK(!fb_station_state_get(p, &st) && st.has_icon);
      // the cave by hand: in already; another record's key; no memory; not a bucket's count; not built; a full 128
      uint64_t cave = 0; CHECK(!icat_cave(&cave));
      uint64_t (*icat)(uint64_t, uint64_t) = (uint64_t (*)(uint64_t, uint64_t))cave;
      CHECK(icat(ent, kp) == 2 && (int64_t)icat(ent ^ (1ull << 49), kp) == -3);
      uint64_t k2 = kp ^ 0x800000ull;
      new_fails = 1; CHECK((int64_t)icat(1, k2) == -4); new_fails = 0;
      W16(ICON_COUNTS + (kp & 0xFFF) * 2, 512); CHECK((int64_t)icat(1, k2) == -4); W16(ICON_COUNTS + (kp & 0xFFF) * 2, 4);
      { uint64_t f = game_new(128 * 8), e = 0;
        for (int i = 0; i < 128; i++) W64(f + i * 8, (uint64_t)i * 2);
        W64(ICON_BUCKETS + 0x123 * 8, f); W16(ICON_COUNTS + 0x123 * 2, 128);
        for (int i = 0; i < 3; i++) {   // at the start (0 is there: after it), in the middle, at the end
          uint64_t k = (uint64_t)(i == 0 ? 1 : i == 1 ? 101 : 999) << 23 | 0x123; CHECK(icat(k >> 23, k) == 1); }
        uint64_t g = R64(ICON_BUCKETS + 0x123 * 8); CHECK(g != f && R16(ICON_COUNTS + 0x123 * 2) == 131);
        for (int i = 0; i < 131; i++) { uint64_t v = R64(g + i * 8); CHECK(!i || v > e); e = v; }
        CHECK(R64(g + 8) == 1 && e == 999); }
      W8(CAT_BUILT, 0); CHECK((int64_t)icat(ent, k2) == -1); W8(CAT_BUILT, 1);
      CHECK(R32(CAT_LOCK_) == 0);
      // a rebuild (a mount) drops our entry: put back by the check; the record kept its texture (nothing asked again)
      int nreq = F->nreq; W16(ICON_COUNTS + (kp & 0xFFF) * 2, 3); W64(bk + 8, R64(bk + 16)); W64(bk + 16, R64(bk + 24));
      CHECK(!icon_obj(kp, NULL)); run_ticks(p, 1); CHECK(icon_obj(kp, NULL) == obj && F->nreq == nreq && R64(row_of(p->hash) + 8) == kp);
      // the game reloads the texture into new memory: ours again there
      uint64_t tex = icon_texture(kp); W64(tex + 0x18, CPIX(9)); memset(at(CPIX(9), FB_STATION_ICON_BYTES), 0x55, FB_STATION_ICON_BYTES);
      p->icon_t = -100; run_ticks(p, 1); CHECK(R8(CPIX(9)) == 0x11);
      // a new picture: painted at once
      mine[0] = 0x22; CHECK(fb_station_icon(p, mine) == 0 && R8(CPIX(9)) == 0x22);
      // a second station: its own record, the same page
      fb_station *q = open_ok("appa", "two", "Two", 0); CHECK(fb_station_icon(q, mine) == 0);
      CHECK(icon_texture(q->ikey) && icon_texture(q->ikey) != icon_texture(kp) && R64(row_of(q->hash) + 8) == q->ikey && R64(ICON_PAGES + 200 * 8) == pg);
      // off: the plain picture again (record and texture kept)
      CHECK(fb_station_icon(p, NULL) == 0 && R64(row_of(p->hash) + 8) == MUDCLUB_ICON && icon_obj(kp, NULL) == obj);
      CHECK(!fb_station_state_get(p, &st) && !st.has_icon);
      fb_station_close(q); fb_station_close(p);
      // page 200 taken by something else in a new game run: the next free one
      game_make(); reset_process(); W64(ICON_PAGES + 200 * 8, 0x10645100ull);
      p = open_ok("appa", NULL, "A", 0); bucket_make(p->ikey); CHECK(fb_station_icon(p, mine) == 0);
      CHECK(R64(ICON_PAGES + 201 * 8) == g_icat + ICAT_PAGE && icon_texture(p->ikey) && R64(row_of(p->hash) + 8) == p->ikey);
      fb_station_close(p); }
    printf("station_test: all checks passed\n");
    return 0;
}
