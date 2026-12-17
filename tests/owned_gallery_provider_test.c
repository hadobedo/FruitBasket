// owned_gallery_provider.h on the desktop: the real provider, og (owned_gallery.h), owned_surface_host.h, owntex.c
// (all of it, included AFTER the provider as host.c does) and an ELF64 build of owntex.asm, against a simulated
// gallery manager (tests/owntex_test.c's fixture, widened to 64 entries and 64 store rows). The game is simulated:
// the manager, its decode worker, the texture copy (shown[]), the name store and the native-call channel's pickup.
// Built and run by tests/owned_gallery_provider_test.py.
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/types.h>
#include "copy_bounds.h"
#include "proto.h"
#include "capacity.h"
#define NAPPS CAP_TABLE
#pragma clang diagnostic ignored "-Wunused-function"

#ifndef PDIR
#define PDIR "tests/build/owned_gallery_provider"
#endif
#define OWNER PDIR "/owner"
#include <fcntl.h>
#include <netinet/in.h>
#include "files.h"
#include "pictures.h"
#include "screen.h"
#include "app.h"
#include "edit.c"
#define L(...) (printf(__VA_ARGS__), putchar('\n'))
#define ADDR(p) ((uint64_t)(uintptr_t)(p))
#define CTL ADDR(ctl)
#define BUF (CTL + 8)
#define READY CTL
#define SESSION (CTL + 0x7f4)
#define TOTAL 0x400
#define APPAREA 0x200000
#define OWNTEX_HEX ""
#define NE 64
enum { H_PP = 4 };
static int fx_alive = 1, game_io, proc_reads, proc_writes, kill_after;
static uint8_t ctl[0x1080] __attribute__((aligned(16))), arena[TOTAL + APPAREA] __attribute__((aligned(64)));
static uint8_t mgr[2][0x7e90], dict[NE][64], texture[NE][64], node[NE][0x28];
static uint64_t g_abump, slots, members[NE], dictionaries[NE];
static uint32_t g_session = 33, g_hmask = 1u << H_PP, member_key[NE], bucket;
static int g_pid = 42, g_phoneseen, g_build_known = 1, g_gdirty, g_icons, g_icon_tile, g_icon_edit;
static struct { uint64_t fn; } g_warm;
static double now;
static double phone_now(void) { return now; }
static int live(void) { return 1; }
static uint32_t session_new(void) { static unsigned n; return ++n; }
static int txp(uint64_t p) { return p != 0; }
static int hexb(const char *h, uint8_t *out, int n) { (void)h; (void)n; out[0] = 1; return 1; }
static int cp_alloc(const char *tag, int len, int near, uint64_t *fn) {
    assert(!strcmp(tag, "fb.icons.v1") && len == 1 && !near); *fn = 123; return 0;
}
static int cp_write(const char *tag, int off, uint8_t *buf, void *old, int n, uint64_t *fn) {
    assert(!strcmp(tag, "fb.icons.v1") && !off && buf[0] && !old && n == 1 && *fn == 123); return 0;
}
static char *fb_slurp(const char *path, size_t max, size_t *n) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    char *b = calloc(1, max + 1); size_t len = fread(b, 1, max, f); if (n) *n = len; fclose(f); return b;
}
static int fb_put(const char *path, const void *p, size_t n) {
    FILE *f = fopen(path, "wb"); assert(f && fwrite(p, 1, n, f) == n); return fclose(f);
}
// Symbols used by the ELF64 test build of owntex.asm.
uint8_t native_lock;
uint64_t manager, companion, heads, nodes;
uint32_t buckets = 1, capacity = NE;
static struct { uint64_t key; uint32_t value, next; } row[NE];
#define PROC_A 0x9000
static int dr(uint64_t a, void *out, size_t n);
static int dw(uint64_t a, const void *data, size_t n);
intptr_t kernel_get_proc(pid_t pid) { return fx_alive && pid == g_pid ? PROC_A : 0; }
int kernel_proc_copyout(pid_t pid, intptr_t addr, void *buf, size_t len) { (void)pid; proc_reads++; return dr((uint64_t)addr, buf, len); }
static int fail_proc_write;   // phoned's process writes fail from the Nth on (the fixture's own writes never do)
int kernel_proc_copyin(pid_t pid, const void *buf, intptr_t addr, size_t len) { (void)pid; if (fail_proc_write && ++proc_writes >= fail_proc_write) return -1; if (!fail_proc_write) proc_writes++; return dw((uint64_t)addr, buf, len); }
int mdbg_copyout(pid_t pid, intptr_t addr, void *buf, size_t len) { return kernel_proc_copyout(pid, addr, buf, len); }
int mdbg_copyin(pid_t pid, const void *buf, intptr_t addr, size_t len) { return kernel_proc_copyin(pid, buf, addr, len); }
static int dr(uint64_t a, void *out, size_t n) {
    game_io++;
    switch (a) {
        case 0xc71ecc0: a = ADDR(&companion); break;
        case 0xc4710b0: a = ADDR(&manager); break;
        case 0xeb92428: a = ADDR(&nodes); break;
        case 0xeb92430: a = ADDR(&capacity); break;
        case 0xeb92438: a = ADDR(&heads); break;
        case 0xeb92440: a = ADDR(&buckets); break;
        case 0xeb923bc: assert(n == 4); *(uint32_t *)out = 4; return 0;
        case 0xeb923e8: a = ADDR(&slots); break;
        case 0xeb923f0: assert(n == 4); *(uint32_t *)out = 8; return 0;
    }
    assert(a < ADDR(mgr) || a >= ADDR(mgr) + sizeof mgr);              // phoned never reads the manager
    assert(a < ADDR(texture) || a >= ADDR(texture) + sizeof texture);  // or a texture
    memcpy(out, (void *)a, n); return 0;
}
static int write_count, fail_write;
static int dw(uint64_t a, const void *data, size_t n) {
    game_io++;
    if (++write_count == fail_write) return -1;
    memcpy((void *)a, data, n); return 0;
}
static int w32(uint64_t a, uint32_t v) { return dw(a, &v, 4); }
static int w64(uint64_t a, uint64_t v) { return dw(a, &v, 8); }
static uint32_t rdw(uint64_t a) { uint32_t v; dr(a, &v, 4); return v; }
static uint64_t rq(uint64_t a) { uint64_t v; dr(a, &v, 8); return v; }
static void advance(unsigned usec);
#define usleep advance

// ---- as host.c: owned_surface_host.h (one stage), the provider, and owntex.c further down ----
#define OWS_HOST_STAGES 1
#include "owned_surface_host.h"
#include "owned_gallery_provider.h"
#include "registration.h"
static const char *held_slug; static int ft_holds(const char *slug, double t) { (void)t; return held_slug && !strcmp(slug, held_slug); }
#include "owntex.c"

// the provider's copy of owntex.asm's records is owntex.c's
#define SAME(a, b, f) _Static_assert(offsetof(struct a, f) == offsetof(struct b, f), #a "." #f)
SAME(ogp_record, ot_record, manager); SAME(ogp_record, ot_record, entries); SAME(ogp_record, ot_record, companion);
SAME(ogp_record, ot_record, session); SAME(ogp_record, ot_record, pid); SAME(ogp_record, ot_record, key);
SAME(ogp_record, ot_record, index); SAME(ogp_record, ot_record, handle); SAME(ogp_record, ot_record, result);
SAME(ogp_record, ot_record, retired); SAME(ogp_record, ot_record, snapshot); SAME(ogp_record, ot_record, serial);
SAME(ogp_record, ot_record, name); SAME(ogp_record, ot_record, slug); SAME(ogp_record, ot_record, crc);
SAME(ogp_entry, ot_entry, state); SAME(ogp_entry, ot_entry, kind); SAME(ogp_entry, ot_entry, key);
SAME(ogp_entry, ot_entry, handle); SAME(ogp_entry, ot_entry, input); SAME(ogp_entry, ot_entry, size);
SAME(ogp_entry, ot_entry, texture); SAME(ogp_entry, ot_entry, format); SAME(ogp_entry, ot_entry, width);
SAME(ogp_entry, ot_entry, height); SAME(ogp_entry, ot_entry, mips); SAME(ogp_entry, ot_entry, worker);
SAME(ogp_entry, ot_entry, index); SAME(ogp_entry, ot_entry, retire); SAME(ogp_entry, ot_entry, borrowed);
SAME(ogp_snapshot, ot_snapshot, entry); SAME(ogp_snapshot, ot_snapshot, active); SAME(ogp_slot, ot_slot, dds);
SAME(ogp_id, ot_id, at); SAME(ogp_id, ot_id, session); SAME(ogp_id, ot_id, pid);
_Static_assert(sizeof(struct ogp_record) == sizeof(struct ot_record) && sizeof(struct ogp_entry) == sizeof(struct ot_entry) &&
               sizeof(struct ogp_snapshot) == sizeof(struct ot_snapshot) && sizeof(struct ogp_slot) == sizeof(struct ot_slot) &&
               sizeof(struct ogp_id) == sizeof(struct ot_id) && OG_INVALID == OT_INVALID && OG_DDS == OT_DDS &&
               OGP_SUBMIT == OT_SUBMIT && OGP_RETIRE == OT_RETIRE && OGP_SNAPSHOT == OT_SNAPSHOT, "owntex.asm ABI");

// ---- the simulated gallery (owntex.asm calls these) ----
static struct ot_entry lists[2][NE], *list;
static uint8_t shown[NE][OT_DDS], staged[NE][OT_DDS];   // what each entry's texture got / its input at submit
static int locks, freeze, hold_ours, held, test_gen, entry_gen[NE];
static int icon_calls, surf_calls, icon_retires, surf_retires, surf_snaps, order_bad;
static char order[256]; static int norder;
static uint32_t serials[4096]; static int nserials;
void take(void *p) { assert(ADDR(p) == (locks ? manager + 0x7e70 : ADDR(&native_lock))); locks++; }
void drop(void *p) { assert(ADDR(p) == (locks == 2 ? manager + 0x7e70 : ADDR(&native_lock))); locks--; }
struct ctx { uint64_t *args, *ret; uint32_t argc, pad; uint64_t reserved[3]; };
void owntex_nc(struct ctx *);
void gallery(struct ctx *c) { assert(c->args[0] == 0 && c->args[1] == 1); c->ret[0] = 0xfc112024802f922dull; c->ret[1] = 0x942ec71a; }
static int surface_of(uint64_t key) { for (int k = 0; k < OG_SLOTS; k++) if (OG_NAMES[k].key == key) return k; return -1; }
static int icon_of(uint64_t key) { for (int k = 0; k < CAP_ICONS; k++) if (ICONS[k].key == key) return k; return -1; }
uint64_t hash2(int type, const char *s) {
    assert(type == 2);
    for (int k = 0; k < CAP_ICONS; k++) if (!strcmp(s, ICONS[k].name)) return ICONS[k].key;
    for (int k = 0; k < OG_SLOTS; k++) if (!strcmp(s, OG_NAMES[k].name)) return OG_NAMES[k].key;
    abort();
}
void init(void *p, const char *s, int n) { assert(!s && !n); memset(p, 0, 16); }
void clear(void *p) { memset(p, 0, 16); }
void assign(char *p, const char *s) { assert(strlen(s) == 14); strcpy(p, s); p[15] = (char)0x8e; }
static int ours(uint64_t at) { return ogp.id.at && at >= ogp.id.at && at < ogp.id.at + sizeof(struct ogp_area); }
int submit(void *m, int *index, const uint8_t *req) {
    struct ot_record *r = (void *)(ADDR(index) - 40);
    int s = surface_of(r->key);
    assert(ADDR(m) == manager && locks == 2 && *index == -1 && !access(s >= 0 ? OGP_FILE : OT_FILE, F_OK));
    uint8_t expected[64] = {0};
    w64(ADDR(expected), r->key); assign((char *)expected + 8, r->name);
    w64(ADDR(expected) + 0x18, ADDR(r + 1)); w32(ADDR(expected) + 0x20, OT_DDS);
    expected[0x24] = expected[0x28] = 1;
    assert(!memcmp(req, expected, 64));
    int i = 0;
    while (i < NE && list[i].state != 10) i++;
    assert(i < NE);
    for (int j = 0; j < NE; j++) {   // static: no entry still reads this input; a new snapshot only once the old one's gone
        if (list[j].state == 10) continue;
        assert(list[j].input != ADDR(r + 1));
        if (s >= 0 && surface_of(list[j].key) >= 0 && entry_gen[j] != test_gen) order_bad++;
    }
    if (s >= 0) { surf_calls++; entry_gen[i] = test_gen; assert(ours(ADDR(r))); } else icon_calls++;
    if (norder < (int)sizeof order - 1) order[norder++] = s >= 0 ? (char)('0' + s) : 'i';
    *index = i;
    list[i] = (struct ot_entry){.index = i, .key = r->key, .state = 2, .handle = OT_INVALID, .size = OT_DDS, .borrowed = 1, .input = ADDR(r + 1)};
    memcpy(staged[i], r + 1, OT_DDS);
    return 4;
}
static void tables(void) {
    bucket = UINT32_MAX; uint64_t prev = manager + 0x7dc0;
    for (int i = 0; i < NE; i++) if (row[i].key) {
        row[i].next = bucket; bucket = i; row[i].value = i;
        w64(prev, ADDR(node[i])); prev = ADDR(node[i]) + 0x20;
        w32(ADDR(node[i]), (4u << 22) + i);
    }
    w64(prev, manager + 0x7dc8);
}
static void publish(int i) {
    struct ot_entry *e = list + i;
    assert(!memcmp((void *)e->input, staged[i], OT_DDS));
    memcpy(shown[i], (void *)e->input, OT_DDS);   // the decode: the texture gets the borrowed input
    e->state = 9; e->worker = 0; e->format = 0x62; e->kind = 2; e->mips = 1;
    e->width = e->height = 256; e->handle = (4u << 22) + i; e->texture = members[i] = ADDR(texture[i]);
    row[i].key = e->key;
    int k = icon_of(e->key), s = surface_of(e->key);
    member_key[i] = k >= 0 ? ICONS[k].member : OG_NAMES[s].member;
    uint64_t d = dictionaries[i] = ADDR(dict[i]);
    w64(d + 0x20, ADDR(member_key + i)); w32(d + 0x28, 1); w64(d + 0x30, ADDR(members + i));
    tables();
}
static void reset(int i) { list[i] = (struct ot_entry){.state = 10, .index = UINT32_MAX, .handle = OT_INVALID}; }
static void rebuild(int which) {
    companion = 77 + which; manager = ADDR(mgr[which]); list = lists[which];
    w64(manager + 0x3b90, ADDR(list)); w32(manager + 0x3b8c, 64);
    w64(manager + 0x7e10, manager + 0x7df0);
    for (int i = 0; i < NE; i++) reset(i);
    memset(row, 0, sizeof row); tables();
}
static int posted(void) {
    uint32_t via = rdw(CTL + FB_NC_REQ);
    if (via != 1 && via != 4) return -1;
    return rdw(CTL + FB_NC_ARGS + 40);
}
static void pump(void) {
    int op = posted();
    assert(op >= 0 && rq(CTL + FB_NC_FN) == 123);
    struct ctx c = {.args = (uint64_t *)(CTL + FB_NC_ARGS), .ret = (uint64_t *)(CTL + FB_NC_RET), .argc = rdw(CTL + FB_NC_ARGC)};
    struct ot_record *r = (void *)c.args[2];
    int mine = ours(ADDR(r));
    if (mine && op == OT_SUBMIT) assert(!ot.pending);   // icons first: no surface submit while the icons wait for their snapshot's answer
    uint32_t serial = (uint32_t)c.args[4];
    for (int i = 0; i < nserials; i++) assert(serials[i] != serial || op != OT_SNAPSHOT);   // a fresh serial for every snapshot
    if (op == OT_SNAPSHOT && nserials < 4096) serials[nserials++] = serial;
    w32(CTL + FB_NC_REQ, 2); owntex_nc(&c); w32(CTL + FB_NC_REQ, 3); assert(!locks);
    assert(!c.ret[0] && !c.ret[1]);
    if (op == OT_RETIRE && r->retired == 1) { if (mine) surf_retires++; else icon_retires++; }
    if (op == OT_RETIRE && mine && kill_after && !--kill_after) fx_alive = 0;   // (the game goes right after this one)
    if (op == OT_SNAPSHOT && mine) surf_snaps++;
}
static void advance(unsigned usec) {
    now += usec / 1e6;
    for (int i = 0; i < NE; i++)   // static staging: an input is never rewritten while an entry still has it
        if (list[i].state != 10 && list[i].input) assert(!memcmp((void *)list[i].input, staged[i], OT_DDS));
    if (posted() >= 0) {
        if (hold_ours && ours(rq(CTL + FB_NC_ARGS + 16)) && posted() == OT_SUBMIT) { held = 1; return; }
        pump();
    }
    if (freeze) return;
    for (int i = 0; i < NE; i++) {
        if (list[i].retire) { reset(i); row[i].key = 0; tables(); }
        else if (list[i].state == 2) publish(i);
    }
}

// ---- host.c's owned_tick (minus the acks) and one app ----
static struct ows_host H;
static const struct ows_provider *cur;
static int vis = 1, swaps;
static struct ph_own_status st; static int nst;
static uint32_t keep_gen; static uint8_t *keep_tiles; static double keep_at;
static int app_ok(void *c, const char *slug, uint32_t tok) { (void)c; return vis && !strcmp(slug, "portrait") && tok == 7; }
static void reply_fn(void *c, const struct sockaddr_in *to, const void *m, size_t n) { (void)c; (void)to; assert(n == sizeof st); memcpy(&st, m, n); nst++; }
static void drop_all(void) { for (int i = 0; i < OWS_HOST_STAGES; i++) if (H.st[i].used) ows_stage_free(&H, &H.st[i]); }
static void host_owned(double t) {
    const struct ows_provider *p = fb_owned_provider(t);
    if (p != cur || !H.reply) { swaps += p != cur; drop_all(); ows_host_init(&H, p, app_ok, reply_fn, NULL); cur = p; }
    ows_host_tick(&H, t);
}
static void begin(uint32_t gen, const uint8_t *tiles) {
    struct ph_own_begin b; memset(&b, 0, sizeof b);
    ows_hdr(&b.h, PH_OWN_BEGIN, sizeof b, "portrait", 7);
    b.gen = gen; b.tiles = OWS_TILES; b.fmt = OWS_FMT_BC7; b.tile_w = OWS_TILE_W; b.tile_h = OWS_TILE_H;
    b.chunk = OWS_CHUNK; b.tile_bytes = OWS_TILE_BYTES;
    for (int k = 0; k < OWS_TILES; k++) b.hash[k] = ows_hash(tiles + (size_t)k * OWS_TILE_BYTES, OWS_TILE_BYTES);
    struct sockaddr_in from = {.sin_family = AF_INET};
    assert(ows_host_receive(&H, &b, sizeof b, &from, now));
}
static void send_snapshot(uint32_t gen, uint8_t *tiles) {
    static struct ph_own_chunk c;
    struct sockaddr_in from = {.sin_family = AF_INET};
    test_gen = (int)gen; keep_gen = gen; keep_tiles = tiles; keep_at = now;
    begin(gen, tiles);
    for (int t = 0; t < OWS_TILES; t++) for (int i = 0; i < OWS_TILE_CHUNKS; i++) {
        memset(&c, 0, sizeof c); ows_hdr(&c.h, PH_OWN_CHUNK, sizeof c, "portrait", 7);
        c.gen = gen; c.tile = (uint8_t)t; c.idx = (uint8_t)i; c.n = OWS_CHUNK;
        memcpy(c.data, tiles + (size_t)t * OWS_TILE_BYTES + (size_t)i * OWS_CHUNK, OWS_CHUNK);
        assert(ows_host_receive(&H, &c, sizeof c, &from, now));
    }
}
static void cancel(uint32_t gen) {
    struct ph_own_cancel c; memset(&c, 0, sizeof c); ows_hdr(&c.h, PH_OWN_CANCEL, sizeof c, "portrait", 7); c.gen = gen;
    struct sockaddr_in from = {.sin_family = AF_INET};
    assert(ows_host_receive(&H, &c, sizeof c, &from, now)); keep_gen = 0;
}
static void tick(void) {
    advance(20000);
    if (keep_gen && now - keep_at > 1) { keep_at = now; begin(keep_gen, keep_tiles); }   // the app's keepalive
    host_owned(now); ot_tick(now);
}
static void run(int n) { while (n--) tick(); }
static int until_state(uint32_t gen, int state, int limit) {
    for (int n = 0; n < limit; n++) { if (st.gen == gen && st.state == state) return n; tick(); }
    return -1;
}
static void add(int k) {
    A[k] = (struct app){.used = 1, .ready = 1, .fallback = 0x1080 + k, .id = 0x1080 + k, .npics = 1};
    snprintf(A[k].slug, 24, "app%d", k);
    A[k].pic[0] = (struct pic){.icon = 1, .done = 1, .size = 65536, .data = (uint8_t *)PIC1, .crc = crc32c(PIC1, sizeof PIC1)};
}
static int surface_entries(void) { int n = 0; for (int i = 0; i < NE; i++) n += list[i].state != 10 && surface_of(list[i].key) >= 0; return n; }
static int receipts_in_game(void) {   // our area's receipts as the game memory holds them
    int n = 0;
    for (int k = 0; ogp.id.at && k < OG_SLOTS; k++) n += ((struct ogp_record *)ogp_slot(k))->serial != 0;
    return n;
}
static void fresh_provider(void) {   // a new phoned process: nothing in memory, the host's stage empty
    memset(&ogp, 0, sizeof ogp); memset(&H, 0, sizeof H); cur = NULL; keep_gen = 0;
}
static void setup(int icons) {
    unlink(OT_FILE); unlink(OGP_FILE); unlink(OGP_LEFT); unlink(PDIR "/stop");
    memcpy(ot_owner, "fixture", 8); fb_put(OWNER, ot_owner, strlen(ot_owner));
    memset(&ot, 0, sizeof ot); ot_proc = 0; fx_alive = 1; g_icons = icons;
    memset(A, 0, sizeof A); memset(ctl, 0, sizeof ctl); memset(arena, 0, sizeof arena); g_abump = TOTAL;
    freeze = hold_ours = held = fail_write = fail_proc_write = kill_after = 0; g_phoneseen = 1; g_build_known = 1; g_session++; g_pid = 42;
    icon_calls = surf_calls = icon_retires = surf_retires = surf_snaps = order_bad = norder = 0; memset(order, 0, sizeof order);
    memset(&st, 0, sizeof st); nst = 0; swaps = 0; vis = 1;
    slots = ADDR(dictionaries); nodes = ADDR(row); heads = ADDR(&bucket);
    w64(BUF, ADDR(arena)); w32(READY, 1); w32(SESSION, g_session); w32(CTL + FB_NC_BEAT, 55);
    rebuild(0); fresh_provider(); ot_attach(); host_owned(now);
}
static int off_is(const char *why, int logs) {   // the provider's diagnostic: this reason now, logged this many times
    return (why ? ogp.off && !strcmp(ogp.off, why) && ogp.off_said == ogp.off : !ogp.off) && ogp.off_logs == logs;
}
static int stop_host(void) { ot_stop(); drop_all(); return fb_owned_stop(); }   // host.c's normal exit
static void handover(void) {   // a newer phoned takes over: both its icon adapter and its provider start from the files
    ot_handoff(); drop_all(); memset(&ot, 0, sizeof ot); ot_proc = 0; g_icon_tile = 0;
    fresh_provider(); ot_attach(); assert(!ot.blocked); host_owned(now);
}
static void check_shown(const uint8_t *tiles) {   // fruitbasket_s<k> shows tile k, exactly as owntex.c stages a tile
    static uint8_t want[OT_DDS];
    for (int k = 0; k < OG_SLOTS; k++) {
        int found = 0;
        ot_dds(want, tiles + (size_t)k * OWS_TILE_BYTES);
        for (int i = 0; i < NE; i++)
            if (list[i].state == 9 && list[i].key == OG_NAMES[k].key) {
                found++; assert(!memcmp(shown[i], want, OT_DDS)); assert(list[i].input == ogp_slot(k) + 128);
            }
        assert(found == 1);
    }
}
static void dump_shown(const char *tag) {
    for (int k = 0; k < OG_SLOTS; k++) for (int i = 0; i < NE; i++)
        if (list[i].state == 9 && list[i].key == OG_NAMES[k].key) {
            char path[256]; snprintf(path, sizeof path, PDIR "/%s_s%d.dds", tag, k); fb_put(path, shown[i], OT_DDS);
        }
}

static uint8_t frames[3][OWS_BYTES];
static void load_frames(int argc, char **argv) {
    uint32_t x = 12345;
    for (int f = 0; f < 3; f++) {
        FILE *fp = f + 1 < argc ? fopen(argv[f + 1], "rb") : NULL;
        if (fp) { assert(fread(frames[f], 1, OWS_BYTES, fp) == OWS_BYTES); fclose(fp); printf("frame %d: %s\n", f, argv[f + 1]); continue; }
        for (size_t i = 0; i < OWS_BYTES; i++) { x = x * 1103515245u + 12345u; frames[f][i] = (uint8_t)(x >> 16); }
    }
}

int main(int argc, char **argv) {
    load_frames(argc, argv);
    int n;
    // 1. Home icons off: no provider, nothing reserved, nothing asked.
    setup(0); run(30); assert(!cur && !ogp.id.at && access(OGP_FILE, F_OK) && !surf_snaps);
    assert(off_is("home icons off", 1));   // said once, at the first look, not on every tick
    send_snapshot(1, frames[0]); assert(st.state == OWS_S_FAILED && st.code == OWS_C_REFUSED);
    assert(off_is("home icons off", 1));
    // Icons on, but no app has used the gallery yet: the provider is there, idle costs nothing in the game.
    setup(1); run(30); assert(cur && !ogp.id.at && !surf_snaps && access(OGP_FILE, F_OK));
    assert(off_is(NULL, 0));   // usable from the start: nothing to say
    // No game yet, then one: the first reason, then the recovery.
    setup(1); g_pid = -1; run(30); assert(!cur && off_is("no game yet", 1));
    g_pid = 42; ot_attach(); run(30); assert(cur && off_is(NULL, 2));
    puts("ok: off / idle");

    // 2. Eight icons coming and a portrait at once: the icons get their entries first, then the eight surfaces.
    setup(1); for (int k = 0; k < 8; k++) add(k);
    run(2); send_snapshot(1, frames[0]);
    n = until_state(1, OWS_S_READY, 2000); assert(n >= 0);
    printf("ready after %d ticks: order %s\n", n, order);
    assert(icon_calls == 8 && surf_calls == 8 && !order_bad && !strncmp(order, "iiiiiiii", 8));
    for (int k = 0; k < 8; k++) assert(ot.ready[k]);
    assert(st.ready == OWS_ALL && surface_entries() == 8 && receipts_in_game() == 8 && !access(OGP_FILE, F_OK));
    check_shown(frames[0]); dump_shown("gen1");
    assert(g_abump == TOTAL + sizeof(struct ot_area) + ((sizeof(struct ogp_area) + 63) & ~63ull) ||
           g_abump == ((TOTAL + sizeof(struct ot_area) + 63) & ~63ull) + sizeof(struct ogp_area));
    printf("staging: icons %zu bytes, surfaces %zu bytes, app area used %lu of %u\n", sizeof(struct ot_area),
           sizeof(struct ogp_area), (unsigned long)(g_abump - TOTAL), APPAREA);
    uint64_t bump = g_abump;
    run(100); assert(st.state == OWS_S_READY && surf_calls == 8 && !surf_retires);   // (held: refreshes only, no requests beyond snapshots)

    // 3. A new snapshot: the old eight retired and gone before any new one is staged. Static, no in-place update.
    send_snapshot(2, frames[1]);
    n = until_state(2, OWS_S_READY, 3000); assert(n >= 0);
    assert(surf_retires == 8 && surf_calls == 16 && !order_bad && g_abump == bump);
    check_shown(frames[1]); dump_shown("gen2");
    for (int k = 0; k < 8; k++) assert(ot.ready[k]);
    printf("replaced after %d ticks\n", n);

    // 4. Cancel: every entry retired, every receipt cleared, the icons untouched.
    cancel(2); run(200);
    assert(surf_retires == 16 && !surface_entries() && !receipts_in_game() && !og_receipts(&ogp.o) && !ogp.o.draining);
    for (int k = 0; k < 8; k++) assert(ot.ready[k]);
    assert(icon_retires == 0 && icon_calls == 8);
    // The app going off screen (host.c's owned_app_ok) drops it the same way.
    send_snapshot(3, frames[2]); assert(until_state(3, OWS_S_READY, 3000) >= 0);
    vis = 0; run(200); vis = 1;
    assert(!surface_entries() && !receipts_in_game() && surf_retires == 24);
    puts("ok: icons first, ready, replace, cancel, hidden");

    // 5. Icons short of entries: the surfaces give theirs back (the app hears LOST), the icons get them.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    for (int i = 0, fill = 0; i < NE && fill < NE - 8 - 4; i++)   // the game's own pictures: 4 entries left free
        if (list[i].state == 10) { list[i] = (struct ot_entry){.state = 9, .index = i, .key = 0x1000 + i, .handle = OT_INVALID}; fill++; }
    for (int k = 0; k < 8; k++) add(k);
    n = until_state(1, OWS_S_FAILED, 2000); assert(n >= 0 && st.code == OWS_C_LOST);
    run(300);
    assert(!surface_entries() && !receipts_in_game() && surf_retires == 8 && icon_calls == 8 && !ot.blocked);
    for (int k = 0; k < 8; k++) assert(ot.ready[k]);
    assert(ogp.o.yields == 1);
    puts("ok: icons take entries back");

    // 6. The gallery replaced under a held snapshot: receipts cleared without a retirement, the app hears LOST,
    // the next snapshot goes to the new gallery.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    rebuild(1); run(200);
    assert(st.gen == 1 && st.state == OWS_S_FAILED && st.code == OWS_C_LOST && !surf_retires && !receipts_in_game() && !og_receipts(&ogp.o));
    send_snapshot(2, frames[1]); assert(until_state(2, OWS_S_READY, 3000) >= 0); check_shown(frames[1]);
    // The manager going away for a moment (companion cleared) changes nothing held until a new one answers.
    puts("ok: gallery replaced");

    // 7. A dictionary that doesn't hold our texture: not ready, the snapshot lost and retired.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    for (int i = 0; i < NE; i++) if (list[i].key == OG_NAMES[3].key && list[i].state == 9) member_key[i] ^= 1;
    n = until_state(1, OWS_S_FAILED, 500); assert(n >= 0 && st.code == OWS_C_LOST);
    run(200); assert(!surface_entries() && !receipts_in_game() && surf_retires == 8);
    puts("ok: dictionary mismatch");

    // 8. Handover with a snapshot held: the new host adopts the receipts from the inventory and retires them all,
    // then takes a new snapshot as usual.
    setup(1); for (int k = 0; k < 8; k++) add(k);
    send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 3000) >= 0);
    bump = g_abump; handover(); run(200);
    assert(ogp.adopts == 8 && surf_retires == 8 && !surface_entries() && !receipts_in_game() && !og_receipts(&ogp.o));
    assert(icon_retires == 0 && g_abump == bump && ogp.id.at);   // (the same area again: nothing reserved twice)
    send_snapshot(2, frames[1]); assert(until_state(2, OWS_S_READY, 3000) >= 0); check_shown(frames[1]);
    assert(g_abump == bump);
    // A host leaving between staging a tile and posting it: cleared once a snapshot shows it never ran.
    setup(1); hold_ours = 1; send_snapshot(1, frames[0]);
    for (int i = 0; i < 400 && !held; i++) tick();
    assert(held && receipts_in_game() == 1); w32(CTL + FB_NC_REQ, 0); hold_ours = held = 0;
    handover(); run(100);
    assert(ogp.adopts == 1 && ogp.unposted == 1 && !ogp.o.broken && !receipts_in_game() && !surf_calls);
    send_snapshot(2, frames[1]); assert(until_state(2, OWS_S_READY, 3000) >= 0); check_shown(frames[1]);
    // A host leaving with its submit posted but not picked up yet: the new host sees it run and retires it.
    setup(1); hold_ours = 1; send_snapshot(1, frames[0]);
    for (int i = 0; i < 400 && !held; i++) tick();
    hold_ours = held = 0; handover(); run(200);
    assert(surf_calls == 1 && surf_retires == 1 && !surface_entries() && !receipts_in_game() && !ogp.o.broken);
    puts("ok: handover");

    // 9. phoned stopping (host.c's normal exit: ot_stop, every snapshot released, then fb_owned_stop).
    // No snapshot ever: nothing asked, nothing written, nothing marked.
    setup(1); run(30); n = proc_writes;
    assert(stop_host() == 0 && proc_writes == n && !surf_snaps && access(OGP_LEFT, F_OK));
    // A snapshot held to the end (READY): retired right away, the icons' too.
    setup(1); add(0); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    assert(stop_host() == 0 && !surface_entries() && !receipts_in_game() && surf_retires == 8 && icon_retires == 1);
    assert(access(OGP_LEFT, F_OK) && !access(OGP_FILE, F_OK));   // (the area stays this game's, for the next host)
    // Still queued (submitted, not decoded yet): the stop waits for the decode, then retires them.
    setup(1); freeze = 1; send_snapshot(1, frames[0]);
    for (int i = 0; i < 2000 && surface_entries() < 8; i++) tick();
    assert(surface_entries() == 8 && receipts_in_game() == 8);
    for (int i = 0; i < NE; i++) if (surface_of(list[i].key) >= 0) assert(list[i].state == 2);
    freeze = 0; assert(stop_host() == 0 && !surface_entries() && !receipts_in_game() && surf_retires == 8);
    // Released earlier (cancel) and still retiring when the stop comes: no snapshot is held any more, so the release
    // at exit has nothing to say; fb_owned_stop finishes them. (Before it, all eight could stay.)
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    cancel(1); for (int i = 0; i < 400 && surf_retires < 2; i++) tick();
    n = og_receipts(&ogp.o);
    printf("stop while retiring: %d retired, %d receipts out, nothing held\n", surf_retires, n);
    assert(surf_retires >= 2 && n >= 2 && n <= 7 && !og_held(&ogp.o) && ogp.o.draining && !H.st[0].used);
    assert(stop_host() == 0 && !surface_entries() && !receipts_in_game() && surf_retires == 8 && access(OGP_LEFT, F_OK));
    // Halfway: retirements flagged but the worker hasn't freed them yet (gallery paused), then it goes on.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    freeze = 1; cancel(1); for (int i = 0; i < 400 && surf_retires < 3; i++) tick();
    n = 0; for (int i = 0; i < NE; i++) n += list[i].retire;
    assert(n >= 3 && receipts_in_game() == 8);
    freeze = 0; assert(stop_host() == 0 && !surface_entries() && !receipts_in_game() && surf_retires == 8);
    // The provider gone NULL under a held snapshot (lost capability): host.c released it, og retires in the
    // background, the stop finishes it.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    g_icons = 0; for (int i = 0; i < 100 && cur; i++) tick();
    assert(!cur && og_receipts(&ogp.o) == 8 && ogp.o.draining && !og_held(&ogp.o));
    assert(stop_host() == 0 && !surface_entries() && !receipts_in_game() && surf_retires == 8);
    // No active stage at all: receipts adopted from an earlier host, the stop comes before they're done.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    handover(); assert(ogp.adopts == 8 && og_receipts(&ogp.o) == 8 && !H.st[0].used);
    assert(stop_host() == 0 && !surface_entries() && !receipts_in_game() && surf_retires == 8);
    // Timeout (the gallery never lets go): bounded, receipts kept, marked; a later owned host adopts them, retires
    // them and takes the mark away.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    freeze = 1; double t0 = now;
    assert(stop_host() == 8 && receipts_in_game() == 8 && !access(OGP_FILE, F_OK));
    printf("stop timed out after %.1f s\n", now - t0);
    assert(now - t0 >= OGP_STOP_S && now - t0 < OGP_STOP_S + 1);
    { char want[160]; snprintf(want, sizeof want, "pid 42 session %u receipts 8: fruitbasket_s0 fruitbasket_s1 fruitbasket_s2 "
        "fruitbasket_s3 fruitbasket_s4 fruitbasket_s5 fruitbasket_s6 fruitbasket_s7\n", g_session);
      char *got = fb_slurp(OGP_LEFT, 512, NULL); assert(got && !strcmp(got, want)); free(got); }
    freeze = 0; handover(); run(200);
    assert(!receipts_in_game() && !surface_entries() && ogp.adopts == 8 && access(OGP_LEFT, F_OK));
    // og stopped (a failed write while retiring): nothing posted at stop, kept and marked.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    cancel(1); fail_proc_write = proc_writes + 1; for (int i = 0; i < 400 && !ogp.o.broken; i++) tick();
    assert(ogp.o.broken); fail_proc_write = 0;
    n = proc_writes; int left = stop_host();
    assert(left > 0 && left == receipts_in_game() && proc_writes == n && !access(OGP_LEFT, F_OK));
    // The icons' adapter blocked: the same.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    ot.blocked = 1; n = proc_writes;
    assert(stop_host() == 8 && proc_writes == n && receipts_in_game() == 8 && !access(OGP_LEFT, F_OK));
    // The game gone at the stop: nothing touched, nothing marked (its gallery went with it).
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    fx_alive = 0; n = game_io; assert(stop_host() == 0 && game_io == n && access(OGP_LEFT, F_OK)); fx_alive = 1;
    // ... and going while it retires: it stops asking at once.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    kill_after = 3; n = surf_retires; assert(stop_host() == 0 && access(OGP_LEFT, F_OK)); kill_after = 0;
    assert(surf_retires - n <= 3 && receipts_in_game() > 0); fx_alive = 1;
    // Superseded (another host wrote the owner file): from then on the provider writes nothing into the game, not
    // in its loop and not at exit; the receipts go to the new host, which retires them (an owned one does).
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    fb_put(OWNER, "phoned 99-1.0", 13); n = proc_writes;
    for (int i = 0; i < 200; i++) { advance(20000); host_owned(now); }   // (the ~1 s before host.c's owner check)
    assert(proc_writes == n);
    ot_handoff(); drop_all(); assert(fb_owned_stop() == 8 && proc_writes == n && access(OGP_LEFT, F_OK) && receipts_in_game() == 8);
    fb_put(OWNER, ot_owner, strlen(ot_owner)); handover(); run(200);
    assert(!receipts_in_game() && !surface_entries() && ogp.adopts == 8);
    puts("ok: stop");

    // 10. The game gone: no game memory touched by the provider after, a new game drops the stale inventory.
    setup(1); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0);
    fx_alive = 0; ot_game_gone(); drop_all(); g_pid = -1;
    int io = game_io; for (int i = 0; i < 50; i++) { now += 0.02; host_owned(now); } assert(game_io == io && !cur);
    fx_alive = 1; g_pid = 43; g_session++; g_build_known = 1; w32(SESSION, g_session); rebuild(1); ot_attach(); run(20);
    assert(access(OGP_FILE, F_OK) && !ogp.id.at && cur);
    send_snapshot(2, frames[1]); assert(until_state(2, OWS_S_READY, 3000) >= 0); check_shown(frames[1]);
    puts("ok: game gone");

    // 11. Failures refuse the capability instead of claiming success.
    setup(1); g_abump = TOTAL + APPAREA - 4096; run(20); assert(!cur);   // no room for independent staging
    assert(off_is("no room for the staging", 1));
    send_snapshot(1, frames[0]); assert(st.state == OWS_S_FAILED && st.code == OWS_C_REFUSED && !ogp.id.at);
    setup(1); fb_put(OGP_FILE, "bad", 3); handover(); run(20); assert(!cur && ogp.refused);   // an inventory that can't be trusted
    assert(off_is(ogp.why, 1) && !strcmp(ogp.why, "short inventory"));
    setup(1); send_snapshot(1, frames[0]); for (int i = 0; i < 400 && !ogp.id.at; i++) tick();
    fail_proc_write = proc_writes + 1; run(100);   // a failed write: og stops, nothing more posted, the app hears it
    assert(ogp.o.broken && !cur && !surf_calls && st.state == OWS_S_FAILED);
    assert(ogp.off && ogp.off == ogp.o.why && ogp.off_said == ogp.off && ogp.off_logs == 1);   // usable before: the stop is the first reason
    setup(1); ot.blocked = 1; run(20); assert(!cur);   // the icons' adapter blocked: no provider
    assert(off_is("the icons' gallery adapter is not up or blocked", 1));
    ot.blocked = 0; run(20); assert(cur && off_is(NULL, 2));   // unblocked: back, said once
    // The gallery not found (its manager unreadable): its own reason.
    setup(1); { uint64_t keep = manager; manager = 0;
      run(20); assert(!cur && off_is("game gallery not found", 1)); manager = keep; run(20); assert(cur && off_is(NULL, 2)); }
    puts("ok: refusals");

    // 12. Swaps of the provider stay rare: one on, none while working.
    setup(1); run(10); send_snapshot(1, frames[0]); assert(until_state(1, OWS_S_READY, 2000) >= 0); run(300);
    assert(swaps == 1);
    unlink(OWNER); unlink(OGP_FILE); unlink(OGP_LEFT); unlink(OT_FILE);
    assert(nst && proc_reads && proc_writes);
    printf("owned gallery provider: ok (%d snapshot serials, all fresh; %d status messages; game copies %d in, %d out; tile edits %d)\n",
           nserials, nst, proc_writes, proc_reads, g_gdirty);
    return 0;
}
