// owned_gallery_provider.h - the FB_OWNED_PORTRAIT_PROVIDER for host.c: owned_gallery.h's og on owntex.c's gallery
// adapter (the same owntex.asm requests, receipts, staging, channel and checks the home icons use). Opt-in, experimental:
//     make -C sdk owned OWNED_PORTRAIT_PROVIDER=runtime/owned_gallery_provider.h   (build/phoned-owned.elf)
// phoned.elf never includes it. It touches the game only through owntex.c's gated pieces (ot_dr / ot_dw /
// ot_dw_pixels / ot_dr_pixels: the session's process only, ot_post: the shared native-call channel) and reads no
// address owntex.c doesn't already read.
//
// host.c includes this before owntex.c (which comes much later in the file), so owntex.c's functions are declared
// ahead here and the records are owntex.asm's ABI under names of their own (struct ogp_record = owntex.c's
// struct ot_record, checked against it by tests/owned_gallery_provider_test.c).
//
// Staging is its own: one area in the app arena next to the icons' (reserved the first time a snapshot needs it,
// 543,936 bytes: 8 receipts + DDS, one snapshot answer), and its own inventory file (OGP_FILE) like the icons' OT_FILE:
//   - a new host (handover, phoned restarted) adopts the area and retires whatever receipts it finds before it takes
//     anything new. A receipt staged but never posted (the old host left in between) is cleared once a snapshot shows
//     it never ran.
//   - phoned stopping normally (PDIR/stop): host.c calls fb_owned_stop() once, after ot_stop and after every snapshot
//     is released. Whatever receipts are still out are retired there, bounded (OGP_STOP_S, as ot_stop): a snapshot
//     held to the end, one released earlier and still retiring, one the provider went NULL under (lost capability),
//     receipts adopted from an earlier host and not done yet. Only while this host still owns the channel
//     (ot_owner_ok), the game is the one the receipts belong to (pid, session, ot_game_ok), the icons' adapter isn't
//     blocked and og isn't stopped (og_break) or refused: otherwise nothing is posted at all.
//   - the area sits in an arena buffer that is never freed or written again (append-only, as the icons' area).
// No provider (NULL) while: home icons are off or blocked, the icon path isn't up this game, the inventory can't be
// trusted, the app area has no room for the staging, og stopped (og_break), or the gallery manager isn't there.
// og_tick still runs while the provider is NULL, so a released snapshot keeps retiring in the background.
// Icons first: no submit while an icon snapshot is out or an icon is on its way or wants an entry (owntex.c
// ot_gallery_turn), and og gives its entries back when the icons are short. Its snapshots and retirements don't wait
// on the icons' snapshot: with icons short of entries the icons poll without a break, and waiting on them kept the
// entries they wait for (a livelock tests/owned_gallery_provider_test.c caught).
// The channel still takes one request at a time; og posts at most one per 40 ms, only while it has work.
//
// What is NOT drained (the limits, and how they show):
//   - superseded (another host wrote PDIR/owner): by the time this host sees it, the channel is the new host's, so
//     nothing is posted (ot_post checks the owner too). The receipts stay in OGP_FILE's area for the new host. A host
//     with this provider adopts and retires them; a normal phoned (or any host without this provider) never reads
//     OGP_FILE, so fruitbasket_s0..7 keep up to 8 gallery entries (and the names) until the game restarts. Their
//     staging stays valid (never freed), so that's a leak, not a fault. host.c's own handoff() (a newer phoned
//     installed) isn't drained ahead either: it would mean dropping the app's snapshot and stalling the loop up to
//     OGP_STOP_S before a takeover that may not happen, and a takeover started from outside (a phoned sent by hand)
//     gives no notice at all.
//   - stop timed out (the gallery's worker didn't free them in OGP_STOP_S, the script hook not running, the gallery
//     manager away), og stopped (og_break), the provider refused for this game, the icons' adapter blocked: kept.
//   - the game gone or changed: nothing to do (its gallery went with it); nothing posted, nothing marked.
// Undrained, this host (still the owner) writes OGP_LEFT ("pid <p> session <s> receipts <n>: <names>") and logs
// "owned portrait: NOT RETIRED: ...". A later host with this provider removes OGP_LEFT once it has retired what it
// adopted (or finds the inventory belongs to an earlier game). A superseded host only logs (the file is the new
// owner's to keep).
// Supported way back to a normal phoned (rollback) with the game still running:
//   1. stop this host normally: create PDIR/stop (/data/fruitbasket/phoned/stop) and wait for "---- phoned stop";
//   2. check the log for "owned portrait: gallery entries released" (or nothing to release) and that OGP_LEFT is
//      not there. Then send / start the normal phoned.
//   3. if it says NOT RETIRED (OGP_LEFT is there): start this owned build again so it adopts and retires them, then
//      do 1 again; or restart the game (not the console) before the normal phoned, which clears the entries.
// Sending a normal phoned over a running owned one (no stop first) skips all of this: see "superseded" above.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "owned_gallery.h"

#define OGP_FILE PDIR "/owned-surfaces"
#define OGP_LEFT PDIR "/owned-surfaces.left"   // written at a stop that left receipts out (see above)
#ifndef OGP_STOP_S
#define OGP_STOP_S 15.0   // fb_owned_stop gives up after this (as ot_stop)
#endif
#define OGP_GATE_S 0.25   // how often the provider's own conditions are looked at again
#ifndef OGP_DIAG
#define OGP_DIAG 1        // log why the provider is unavailable: the first reason, each change, and when it's back (0: quiet)
#endif
enum { OGP_SUBMIT = 0, OGP_RETIRE = 1, OGP_SNAPSHOT = 2 };   // owntex.asm's ops (owntex.c OT_SUBMIT, OT_RETIRE, OT_SNAPSHOT)

// owntex.c, defined further down in host.c
static int ot_dr(uint64_t a, void *b, size_t n);
static int ot_dw(uint64_t a, const void *b, size_t n);
static int ot_dw_pixels(uint64_t a, const void *b, size_t n);
static int ot_dr_pixels(uint64_t a, void *b, size_t n);
static int ot_post(uint64_t at, uint32_t serial, int op);
static void ot_dds(uint8_t *out, const uint8_t *pixels);
static int ot_game_ok(void);
static int ot_owner_ok(void);
static int ot_store_key(uint64_t key, uint32_t *handle);
static uint64_t ot_member_key(uint64_t key, uint32_t member, uint32_t handle);
static int ot_gallery_pair(uint64_t *m, uint64_t *peer);
static int ot_gallery_turn(int submit, int *wanted);
static int txp(uint64_t p);

// owntex.asm's records (owntex.c struct ot_record / ot_entry / ot_snapshot / ot_slot / ot_id)
struct ogp_record {
    uint64_t manager, entries, companion;
    uint32_t session, pid;
    uint64_t key;
    int32_t index;
    uint32_t handle;
    int32_t result, retired, snapshot;
    uint32_t serial;
    char name[16], slug[24];
    uint32_t crc, reserved[5];
};
struct ogp_entry {
    uint32_t state, kind;
    uint64_t key;
    uint8_t member[16], pad20[0x70];
    uint32_t handle, pad94;
    uint64_t input;
    uint32_t size;
    uint8_t pada4[0x34];
    uint64_t texture;
    uint32_t format, width, height, mips, size2, offset, worker, index, pad100;
    uint8_t retire, borrowed, pad106[2];
};
struct ogp_snapshot { struct ogp_record r; struct ogp_entry entry[OG_ENTRIES]; uint32_t active[OG_ACTIVE]; };
struct ogp_slot { struct ogp_record r; uint8_t dds[OG_DDS]; };
struct ogp_id { uint64_t arena, at; uint32_t session, pid; };
struct ogp_area {
    struct ogp_id id;
    uint32_t magic, reserved[9];
    struct ogp_snapshot snap;
    struct ogp_slot slot[OG_SLOTS];
};
#define OGP_MAGIC 0x5342474fu   // "OGBS"
_Static_assert(sizeof(struct ogp_record) == 128 && offsetof(struct ogp_record, index) == 40 &&
               offsetof(struct ogp_record, handle) == 44 && offsetof(struct ogp_record, result) == 48 &&
               offsetof(struct ogp_record, retired) == 52 && offsetof(struct ogp_record, snapshot) == 56 &&
               offsetof(struct ogp_record, serial) == 60 && offsetof(struct ogp_record, name) == 64, "owntex.asm receipt");
_Static_assert(sizeof(struct ogp_entry) == 0x108 && offsetof(struct ogp_entry, handle) == 0x90 &&
               offsetof(struct ogp_entry, input) == 0x98 && offsetof(struct ogp_entry, size) == 0xa0 &&
               offsetof(struct ogp_entry, worker) == 0xf8 && offsetof(struct ogp_entry, index) == 0xfc &&
               offsetof(struct ogp_entry, retire) == 0x104 && offsetof(struct ogp_entry, borrowed) == 0x105, "owntex.asm entry");
_Static_assert(offsetof(struct ogp_snapshot, entry) == 128 && offsetof(struct ogp_slot, dds) == 128 &&
               offsetof(struct ogp_area, snap) == 64 && sizeof(struct ogp_area) % 64 == 0, "owntex.asm layout");
_Static_assert(OG_DDS == 65664 && OG_SLOTS == 8 && sizeof OG_NAMES[0].name == 16, "owntex.asm sizes");

static struct ogp {
    struct og o;
    int pid; uint32_t session;    // the game this state belongs to (pid 0: none)
    int attached, refused;        // OGP_FILE looked at this game / no provider for the rest of this game
    const char *why, *said;       // why refused / the last og reason logged
    struct ogp_id id;             // the staging area (at 0: none yet)
    uint64_t triple[3], token;    // the gallery (manager, entries, companion) the last answer came from, og's name for it
    uint8_t adopted[OG_SLOTS];    // receipts taken over from an earlier host
    struct ogp_record last;       // the last answer's record (the manager a submit goes to)
    double gate_at; int gate;
    int adopts, unposted;         // counts, for logs and tests
    int left_done;                // OGP_LEFT removed after the adopted receipts were retired
    const char *off, *off_said;   // why the gate is shut (NULL: open) / the last such reason logged (OGP_DIAG)
    int off_logs;                 // lines logged for it (tests)
} ogp;
static struct ogp_snapshot ogp_answer;   // (17.5 KiB: not on the stack)

static uint64_t ogp_slot(int k) { return ogp.id.at + offsetof(struct ogp_area, slot) + (uint64_t)k * sizeof(struct ogp_slot); }
static uint64_t ogp_snap(void) { return ogp.id.at + offsetof(struct ogp_area, snap); }
static void ogp_refuse(const char *why) {
    if (!ogp.refused) L("owned portrait: gallery provider off for this game (%s)", why);
    ogp.refused = 1; ogp.why = why; ogp.gate = 0;
}

// The inventory: an earlier host's area for this game (adopt it and retire what it left), or a stale one (gone).
static void ogp_attach(void) {
    struct stat st;
    if (stat(OGP_FILE, &st)) { if (errno != ENOENT) ogp_refuse("inventory unreadable"); return; }
    struct ogp_id id, check;
    int fd = open(OGP_FILE, O_RDONLY);
    if (fd < 0) return ogp_refuse("inventory unreadable");
    ssize_t n = read(fd, &id, sizeof id); close(fd);
    if (n != (ssize_t)sizeof id) return ogp_refuse("short inventory");
    if (id.pid != (uint32_t)g_pid || id.session != g_session) {   // an earlier game's: its gallery went with it
        if (!ot_owner_ok() || unlink(OGP_FILE)) ogp_refuse("previous inventory still present");
        else unlink(OGP_LEFT);   // (whatever it said was left went with that game)
        return;
    }
    uint32_t magic = 0;
    if (!txp(id.arena) || id.at < id.arena + TOTAL || id.at > id.arena + TOTAL + APPAREA - sizeof(struct ogp_area) ||
        ot_dr(id.at, &check, sizeof check) || memcmp(&check, &id, sizeof id) ||
        ot_dr(id.at + offsetof(struct ogp_area, magic), &magic, 4) || magic != OGP_MAGIC) return ogp_refuse("invalid inventory");
    ogp.id = id;
    int first = 1;
    for (int k = 0; k < OG_SLOTS; k++) {
        struct ogp_record r;
        if (ot_dr(ogp_slot(k), &r, sizeof r)) return ogp_refuse("unreadable receipt");
        if (!r.serial) continue;
        if (r.session != id.session || r.pid != id.pid || r.key != OG_NAMES[k].key || memcmp(r.name, OG_NAMES[k].name, 16))
            return ogp_refuse("invalid receipt");
        uint64_t t[3] = {r.manager, r.entries, r.companion};
        if (first) { memcpy(ogp.triple, t, sizeof t); first = 0; }
        else if (memcmp(ogp.triple, t, sizeof t)) return ogp_refuse("receipts from two galleries");
        ogp.o.r[k] = (struct og_receipt){r.serial, r.result, r.index, r.retired, r.handle};
        ogp.adopted[k] = 1; ogp.adopts++;
    }
    if (!first) {   // og retires them (they're nobody's snapshot) before taking anything new
        ogp.token = 1; ogp.o.manager = 1; ogp.o.draining = 1;
        L("owned portrait: adopted %d gallery receipts from the last host, retiring them", ogp.adopts);
    }
}
// The staging area, in the app arena (as owntex.c ot_reserve). 1 reserved, 0 not now, negative: refused.
static int ogp_reserve(void) {
    uint64_t arena = 0; uint32_t ready = 0;
    if (ot_dr(BUF, &arena, 8) || ot_dr(READY, &ready, 4) || !txp(arena) || ready != 1 || !ot_owner_ok()) return 0;
    uint64_t off = (g_abump + 63) & ~63ull;
    if (g_abump < TOTAL || off + sizeof(struct ogp_area) > TOTAL + APPAREA) { ogp_refuse("app area full"); return -1; }
    struct ogp_id id = {arena, arena + off, g_session, (uint32_t)g_pid};
    g_abump = off + sizeof(struct ogp_area);
    // Header, receipts and the answer's record cleared; each DDS is written and read back before it's used.
    struct ogp_record empty = {0};
    uint32_t magic = OGP_MAGIC;
    if (ot_dw(id.at, &id, sizeof id) || ot_dw(id.at + offsetof(struct ogp_area, magic), &magic, 4) ||
        ot_dw(id.at + offsetof(struct ogp_area, snap), &empty, sizeof empty)) { ogp_refuse("arena header failed"); return -1; }
    for (int k = 0; k < OG_SLOTS; k++)
        if (ot_dw(id.at + offsetof(struct ogp_area, slot) + (uint64_t)k * sizeof(struct ogp_slot), &empty, sizeof empty)) {
            ogp_refuse("arena initialization failed"); return -1;
        }
    int fd = open(OGP_FILE, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) { ogp_refuse("inventory exists or unavailable"); return -1; }
    int ok = write(fd, &id, sizeof id) == (ssize_t)sizeof id && !fsync(fd);
    close(fd);
    if (!ok) { unlink(OGP_FILE); ogp_refuse("inventory write failed"); return -1; }
    ogp.id = id;
    L("owned portrait: gallery staging reserved, %zu bytes at +%lx", sizeof(struct ogp_area), (unsigned long)off);
    return 1;
}

// ---- og's gallery (owned_gallery.h struct og_gallery) ----
// Every op that writes checks the owner first, as ot_post does before it posts: a host superseded (PDIR/owner is
// another host's now) writes nothing more into the staging, which the new host adopts (its receipts, its DDS).
static int ogp_g_snapshot(void *ctx, uint32_t serial) {
    (void)ctx;
    int turn = ot_gallery_turn(0, NULL);
    if (turn || !ot_owner_ok()) return 0;
    if (!ogp.id.at) { int r = ogp_reserve(); if (r <= 0) return r; }
    uint64_t m, peer;
    if (ot_gallery_pair(&m, &peer) || !txp(m) || !txp(peer)) return 0;
    struct ogp_record q = {.manager = m, .companion = peer, .session = g_session, .pid = (uint32_t)g_pid, .serial = serial};
    if (ot_dw(ogp_snap(), &q, sizeof q)) return -1;
    return ot_post(ogp_snap(), serial, OGP_SNAPSHOT) ? 1 : 0;
}
static int ogp_g_view(void *ctx, uint32_t serial, struct og_view *v) {
    (void)ctx;
    struct ogp_snapshot *s = &ogp_answer;
    if (!ogp.id.at || ot_dr(ogp_snap(), &s->r, sizeof s->r)) return -1;
    if (s->r.serial != serial || !s->r.snapshot) return 0;   // (not run yet)
    if (s->r.snapshot != 1) { ogp.o.snap = 0; return 0; }      // (refused: the manager moved under it; asked again)
    if (ot_dr(ogp_snap(), s, sizeof *s)) return -1;
    if (s->r.serial != serial || s->r.snapshot != 1 || s->r.session != g_session || (unsigned)s->r.index > OG_ACTIVE ||
        !txp(s->r.manager) || !txp(s->r.companion) || !txp(s->r.entries)) { ogp.o.snap = 0; return 0; }
    uint64_t t[3] = {s->r.manager, s->r.entries, s->r.companion};
    if (memcmp(t, ogp.triple, sizeof t)) { memcpy(ogp.triple, t, sizeof t); ogp.token++; }   // (another gallery)
    ogp.last = s->r;
    memset(v, 0, sizeof *v);
    v->serial = serial; v->manager = ogp.token; v->active = (int)s->r.index;
    ot_gallery_turn(0, &v->icons_wanted);
    for (int k = 0; k < OG_SLOTS; k++) {   // receipts after the snapshot: whatever ran before it is in them
        struct ogp_record r;
        if (ot_dr(ogp_slot(k), &r, sizeof r)) return -1;
        v->r[k] = (struct og_receipt){r.serial, r.result, r.index, r.retired, r.handle};
    }
    for (int i = 0; i < OG_ENTRIES; i++) {
        const struct ogp_entry *e = &s->entry[i];
        struct og_entry *d = &v->e[i];
        *d = (struct og_entry){.state = e->state, .kind = e->kind, .format = e->format, .width = e->width,
                               .height = e->height, .mips = e->mips, .handle = e->handle, .worker = e->worker,
                               .index = e->index, .key = e->key, .retire = e->retire, .borrowed = e->borrowed, .slot = -1};
        for (int k = 0; k < OG_SLOTS; k++)
            if (e->input == ogp_slot(k) + offsetof(struct ogp_slot, dds) && e->size == OG_DDS) d->slot = (int8_t)k;
        if (d->slot >= 0 && e->state == 9 && e->key == OG_NAMES[d->slot].key)
            d->member_ok = txp(e->texture) && ot_member_key(e->key, OG_NAMES[d->slot].member, e->handle) == e->texture;
    }
    for (int k = 0; k < OG_SLOTS; k++) {
        uint32_t h;
        int named = ot_store_key(OG_NAMES[k].key, &h) != 0;   // (-1: unsure, counts as there)
        for (int j = 0; j < v->active && !named; j++) named = v->r[k].serial && v->r[k].handle != OG_INVALID && s->active[j] == v->r[k].handle;
        v->named[k] = (uint8_t)named;
        // An adopted receipt staged but never posted (its host left in between): this snapshot went through the same
        // channel after it, so a request still -1 never ran. Cleared here, as owntex.c does for its own.
        if (ogp.adopted[k] && ogp.o.r[k].serial && v->r[k].serial == ogp.o.r[k].serial && v->r[k].result == -1 &&
            v->r[k].index == -1 && !named && !og_queued(v, k) && ot_owner_ok()) {
            struct ogp_record r;
            uint32_t zero = 0;
            if (ot_dr(ogp_slot(k), &r, sizeof r) || r.serial != v->r[k].serial ||
                ot_dw(ogp_slot(k) + offsetof(struct ogp_record, serial), &zero, 4)) return -1;
            memset(&ogp.o.r[k], 0, sizeof ogp.o.r[k]); v->r[k].serial = 0; ogp.adopted[k] = 0; ogp.unposted++;
            L("owned portrait: %s was staged but never posted, cleared", OG_NAMES[k].name);
        }
    }
    return 1;
}
static int ogp_g_submit(void *ctx, int k, uint32_t serial, const uint8_t *tile) {
    (void)ctx;
    static uint8_t dds[OG_DDS], check[OG_DDS];
    if (ot_gallery_turn(1, NULL) || !ogp.id.at || k < 0 || k >= OG_SLOTS || !ot_owner_ok()) return 0;
    struct ogp_record r = {.manager = ogp.last.manager, .entries = ogp.last.entries, .companion = ogp.last.companion,
        .session = g_session, .pid = (uint32_t)g_pid, .key = OG_NAMES[k].key, .index = -1, .handle = OG_INVALID,
        .result = -1, .serial = serial, .crc = ows_hash(tile, OWS_TILE_BYTES)};
    memcpy(r.name, OG_NAMES[k].name, sizeof r.name); memcpy(r.slug, "owned portrait", 15);
    ot_dds(dds, tile);
    uint64_t at = ogp_slot(k);
    if (ot_dw_pixels(at + sizeof r, dds, sizeof dds) || ot_dr_pixels(at + sizeof r, check, sizeof check) ||
        memcmp(check, dds, sizeof dds) || ot_dw(at, &r, sizeof r)) return -1;
    if (ot_post(at, serial, OGP_SUBMIT)) { ogp.adopted[k] = 0; return 1; }
    uint32_t zero = 0;   // not posted: withdrawn (nothing can run it)
    return ot_dw(at + offsetof(struct ogp_record, serial), &zero, 4) ? -1 : 0;
}
static int ogp_g_retire(void *ctx, int k, uint32_t serial) {
    (void)ctx;
    if (ot_gallery_turn(0, NULL) || !ogp.id.at || k < 0 || k >= OG_SLOTS) return 0;
    return ot_post(ogp_slot(k), serial, OGP_RETIRE) ? 1 : 0;
}
static int ogp_g_commit(void *ctx, int k, const struct og_receipt *r) {
    (void)ctx;
    if (!ogp.id.at || k < 0 || k >= OG_SLOTS || !ot_owner_ok()) return -1;   // (og stops: not ours to write now)
    uint64_t at = ogp_slot(k);
    if (ot_dw(at + offsetof(struct ogp_record, handle), &r->handle, 4) ||
        ot_dw(at + offsetof(struct ogp_record, retired), &r->retired, 4) ||
        ot_dw(at + offsetof(struct ogp_record, serial), &r->serial, 4)) return -1;
    if (!r->serial) ogp.adopted[k] = 0;
    return 0;
}
static uint32_t ogp_g_serial(void *ctx) { (void)ctx; return session_new(); }
static const struct og_gallery ogp_gallery = {ogp_g_snapshot, ogp_g_view, ogp_g_submit, ogp_g_retire, ogp_g_commit,
                                              ogp_g_serial, NULL};

// phoned stopping: host.c calls this once, after ot_stop and after every snapshot is released (owned_drop_all), at a
// normal stop and when superseded. Retires whatever receipts are still out, bounded, only while this host may (see
// the top). Returns the receipts left out in the game's gallery (0: none, or the game is gone and they went with it).
#define FB_OWNED_PROVIDER_STOP 1
static void ogp_left(int n, const char *why, int mark) {
    char names[OG_SLOTS * 16 + 1] = "", line[sizeof names + 96];
    for (int k = 0; k < OG_SLOTS; k++)
        if (ogp.o.r[k].serial) { strcat(names, names[0] ? " " : ""); strncat(names, OG_NAMES[k].name, 15); }
    L("owned portrait: NOT RETIRED: %d gallery receipt%s still out (%s) at stop: %s. Kept in " OGP_FILE " for the next host "
      "with the gallery provider; a normal phoned leaves them in the game until it restarts", n, n == 1 ? "" : "s", names, why);
    if (!mark) return;
    int len = snprintf(line, sizeof line, "pid %d session %u receipts %d: %s\n", ogp.pid, ogp.session, n, names);
    if (len > 0) fb_put(OGP_LEFT, line, (size_t)len);
}
static int fb_owned_stop(void) {
    struct og *o = &ogp.o;
    if (!o->g) return 0;   // (never asked)
    int n = og_receipts(o);
    if (!n) { if (ogp.id.at && ot_owner_ok()) unlink(OGP_LEFT); return 0; }
    if (ogp.pid <= 0 || ogp.pid != (int)g_pid || ogp.session != g_session || !ot_game_ok()) {
        L("owned portrait: the game is gone or changed, its %d gallery receipt%s went with it", n, n == 1 ? "" : "s");
        return 0;
    }
    if (!ot_owner_ok()) { ogp_left(n, "another host owns the gallery channel now, nothing posted", 0); return n; }
    if (ogp.refused) { ogp_left(n, ogp.why ? ogp.why : "provider refused", 1); return n; }
    if (o->broken) { ogp_left(n, o->why ? o->why : "stopped", 1); return n; }
    if (ot_gallery_turn(0, NULL) < 0) { ogp_left(n, "the icons' gallery adapter is blocked", 1); return n; }
    if (og_held(o)) og_p_release(o, o->stage, o->gen);   // (host.c released it already: this only makes sure)
    o->draining = 1; o->next = 0;
    double until = phone_now() + OGP_STOP_S;
    while (og_receipts(o) && !o->broken && phone_now() < until && ot_game_ok() && ot_owner_ok()) {
        og_tick(o, phone_now()); usleep(10000);
    }
    int left = og_receipts(o);
    if (!left) { unlink(OGP_LEFT); L("owned portrait: gallery entries released (%d at stop)", n); return 0; }
    if (!ot_game_ok()) { L("owned portrait: the game went while retiring, its gallery receipts went with it"); return 0; }
    ogp_left(left, !ot_owner_ok() ? "another host took over while retiring" : o->broken ? o->why : "the gallery didn't let go in time",
             ot_owner_ok());
    return left;
}

// NULL: usable; else why not. The same checks, in the same order, as ever: the reason costs no extra look.
static const char *ogp_off(void) {
    if (ogp.refused) return ogp.why ? ogp.why : "provider refused";
    if (ogp.o.broken) return ogp.o.why ? ogp.o.why : "gallery stopped";
    if (!g_icons) return "home icons off";
    if (!ogp.attached) return "no game yet";
    if (!ot_game_ok()) return "game not reachable";
    if (ot_gallery_turn(0, NULL) < 0) return "the icons' gallery adapter is not up or blocked";
    uint64_t m, peer;
    if (ot_gallery_pair(&m, &peer) || !txp(m) || !txp(peer)) return "game gallery not found";
    if (!ogp.id.at && ((g_abump + 63) & ~63ull) + sizeof(struct ogp_area) > TOTAL + APPAREA) return "no room for the staging";
    return NULL;
}
static void ogp_say_off(struct ogp *a) {   // only when the reason changes: never once per tick
    if (!OGP_DIAG || a->off == a->off_said) return;
    if (a->off) L("owned portrait: gallery provider unavailable (%s)", a->off);
    else L("owned portrait: gallery provider available");
    a->off_said = a->off; a->off_logs++;
}
static const struct ows_provider *fb_owned_provider(double now) {
    struct ogp *a = &ogp;
    if (!a->o.g) og_init(&a->o, &ogp_gallery);
    int pid = g_pid > 0 ? (int)g_pid : 0;
    if (pid != a->pid || (pid && g_session != a->session)) {   // another game (or none): its gallery entries went with it
        og_reset(&a->o);
        a->pid = pid; a->session = g_session; a->attached = a->refused = 0; a->why = a->said = NULL;
        memset(&a->id, 0, sizeof a->id); memset(a->triple, 0, sizeof a->triple); a->token = 0;
        memset(a->adopted, 0, sizeof a->adopted); a->gate_at = 0; a->gate = 0; a->left_done = 0;
    }
    if (pid && !a->attached && g_session && ot_game_ok()) { a->attached = 1; ogp_attach(); }
    og_tick(&a->o, now);
    if (a->adopts && !a->o.draining && !og_receipts(&a->o) && !a->left_done && ot_owner_ok()) {
        a->left_done = 1; unlink(OGP_LEFT);   // (what an earlier host left out is retired now)
    }
    if (a->o.why && a->o.why != a->said) { a->said = a->o.why; L("owned portrait: gallery %s (%s)", a->o.broken ? "stopped" : "snapshot lost", a->o.why); }
    if (a->o.broken || a->refused) { a->gate = 0; a->off = ogp_off(); }   // (answered before any look into the game)
    else if (now >= a->gate_at) { a->off = ogp_off(); a->gate = !a->off; a->gate_at = now + OGP_GATE_S; }
    ogp_say_off(a);
    return a->gate ? og_provider(&a->o) : NULL;
}
