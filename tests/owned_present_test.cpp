// Desktop integration check for sdk/react-native/owned.h against the real desktop SDK (sdk/desktop/phone.c), a layout
// built with phonekit.portrait.screen(app, owned=True), and paint.h's encodeNative + encodeHD of one paint.
// Built and run by tests/owned_present_test.py. argv[1]: folder for the sample frames.
#include <cassert>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
extern "C" {
#include "phone_desktop.h"
#include "app_gen.h"
}
constexpr int HEIGHT = 512;
#include "paint.h"
#include "owned.h"

static_assert(RN_SCALE == 2 && nativeWidth == 512 && nativeHeight == 1024, "assets.h needs --supersample");
static_assert(OWNED_HD_FRAME == 65536 + 11 * 16384, "canvas + hd0..hd10");
static_assert(INT_OWNED_READY >= 0 && INT_OWNED_READY < PHONE_INTS, "");

static int tick_no;
static owned *presenter = new owned;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "tick %d: %s:%d: %s\n", tick_no, __FILE__, __LINE__, #c); abort(); } } while (0)

// ---- the host as client.c feeds it: a tick's ints first, then its texts in slot order (send_values) ----
static char host_text[PHONE_TEXTS][PH_TEXTLEN];
static int32_t host_int[PHONE_INTS];
static int host_mask_prev_tick;   // what the host had when this tick started
static int dropped[OWNED_N], cleared_since_drop[OWNED_N];

// ---- the provider fixture: eight dictionaries the console doesn't have yet ----
struct dict {
    int exists, lost, refuse_until, gone_until;   // put: 0 before refuse_until, -1 before gone_until
    // asynchronous submits (delay > 0): a put of new bytes answers 0 and queues them; they land by themselves
    // `delay` ticks later, whether or not put is called again (a later put restages the newest bytes)
    int delay, queued, land_at;
    unsigned char bytes[OWNED_SQUARE], staged[OWNED_SQUARE];
};
static dict dicts[OWNED_N];
static int puts_this_tick[OWNED_N], drops_this_tick[OWNED_N], drops_total[OWNED_N];

static void check_host() {
    uint32_t mask = (uint32_t)host_int[INT_OWNED_READY];
    CHECK(mask <= OWNED_ALL);
    for (int i = 0; i < OWNED_N; i++) {
        if (!(mask & (1u << i))) continue;
        // a set bit always has its own name and a live dictionary behind it
        CHECK(!strcmp(host_text[owned_text[i]], owned_name[i]));
        CHECK(dicts[i].exists && !dicts[i].lost && !dicts[i].queued);
        // ...holding the presenter's current frame (never a square from before a close)
        CHECK(!memcmp(dicts[i].bytes, presenter->frame + (size_t)i * OWNED_SQUARE, OWNED_SQUARE));
    }
}

static void host_sync() {
    const struct desktop_screen *s = desktop_screen();
    host_mask_prev_tick = host_int[INT_OWNED_READY];
    for (int i = 0; i < PHONE_INTS; i++)
        if (s->ints[i] != host_int[i]) {
            uint32_t was = (uint32_t)host_int[i];
            host_int[i] = s->ints[i];
            if (i == INT_OWNED_READY)
                for (int k = 0; k < OWNED_N; k++)
                    if (!(was & (1u << k)) && (host_int[i] & (1u << k)) && dropped[k]) {
                        // a dictionary made again: the host saw its name cleared, so it looks the new one up
                        CHECK(cleared_since_drop[k]);
                        dropped[k] = cleared_since_drop[k] = 0;
                    }
            check_host();
        }
    for (int i = 0; i < PHONE_TEXTS; i++)
        if (strcmp(s->texts[i], host_text[i])) {
            for (int k = 0; k < OWNED_N; k++)
                if (owned_text[k] == i && !strcmp(host_text[i], owned_name[k])) {
                    // a name only goes away after its bit is clear
                    CHECK(!(host_int[INT_OWNED_READY] & (1u << k)));
                    CHECK(!(host_mask_prev_tick & (1u << k)));
                }
            memcpy(host_text[i], s->texts[i], PH_TEXTLEN);
            for (int k = 0; k < OWNED_N; k++)
                if (owned_text[k] == i && !host_text[i][0] && dropped[k]) cleared_since_drop[k] = 1;
            check_host();
        }
}

static void land() {   // the host side finishing queued submits, before the app's tick
    for (int i = 0; i < OWNED_N; i++) {
        dict &d = dicts[i];
        if (!d.queued || tick_no < d.land_at) continue;
        d.queued = 0;
        d.exists = 1;
        d.lost = 0;
        memcpy(d.bytes, d.staged, OWNED_SQUARE);
    }
}
static int put(void *, int i, const unsigned char *square) {
    puts_this_tick[i]++;
    dict &d = dicts[i];
    if (tick_no < d.gone_until) return -1;
    if (tick_no < d.refuse_until) return 0;
    if (d.delay) {
        if (d.exists && !d.queued && !memcmp(d.bytes, square, OWNED_SQUARE)) return 1;
        if (!d.queued) d.land_at = tick_no + d.delay;
        d.queued = 1;
        memcpy(d.staged, square, OWNED_SQUARE);
        return 0;
    }
    d.exists = 1;
    d.lost = 0;
    memcpy(d.bytes, square, OWNED_SQUARE);
    return 1;
}
static int alive(void *, int i) { return dicts[i].exists && !dicts[i].lost; }
static void drop(void *, int i) {
    // the host had the bit clear before this tick (host_sync runs after it)
    CHECK(!(host_int[INT_OWNED_READY] & (1u << i)));
    drops_this_tick[i]++;
    drops_total[i]++;
    dicts[i].exists = 0;
    dicts[i].queued = 0;   // (a queued submit is cancelled; one in flight is retired once it's in)
    dropped[i] = 1;
    // the host must see the name cleared before it binds again, if it had the name at all
    cleared_since_drop[i] = strcmp(host_text[owned_text[i]], owned_name[i]) != 0;
}
static const owned_provider provider = {put, alive, drop, nullptr};

// ---- the app: client.c's HD display, a render job, the presenter ----
static int hd_draws;
static void display(const unsigned char *frame) {   // (client.c's display() for PIC_HD0 layouts)
    hd_draws++;
    phone_picture(PIC_CANVAS, frame, 65536);
    for (int i = 0; i < 11; i++) phone_picture(PIC_HD0 + i, frame ? frame + 65536 + i * 16384 : NULL, 16384);
}

struct render {
    int kind;
    unsigned session;
    int gate;   // the worker waits for release() first
    int accepted;
    unsigned char native[OWNED_FRAME], hd[OWNED_HD_FRAME];
};
static std::mutex lock;
static std::condition_variable cv;
static int released_gate;
static int busy;

static void paint(int kind) {
    // a fixed gradient, then what the frame adds: kind 1 a box in square 5, kind 2 a box in square 0, kind 3 a
    // full-screen tint, kind 4 another tint (each one paint, as runtime.cpp does before its encode)
    for (int y = 0; y < nativeHeight; y++)
        for (int x = 0; x < nativeWidth; x++)
            pixels[y][x] = unsigned(x / 2) << 16 | unsigned(y / 4) << 8 | 0x40;
    if (kind == 1) rect({300, 560, 460, 700}, {0, 0, nativeWidth, nativeHeight}, 12, 0xf0c020);
    if (kind == 2) rect({20, 30, 200, 120}, {0, 0, nativeWidth, nativeHeight}, 0, 0x20f040);
    if (kind >= 3)
        for (int y = 0; y < nativeHeight; y++)
            for (int x = 0; x < nativeWidth; x++) pixels[y][x] ^= kind == 3 ? 0x804000 : 0x008080;
}
static void *work(void *arg) {
    auto *r = static_cast<render *>(arg);
    if (r->gate) {
        std::unique_lock<std::mutex> l(lock);
        cv.wait(l, [] { return released_gate; });
    }
    paint(r->kind);
    CHECK(encodeNative(r->native) == 512 * 1024 / 16);
    CHECK(encodeHD(r->hd, nullptr) == 384 * 640 / 16);
    return r;
}
static void done(void *, int status, void *arg) {
    auto *r = static_cast<render *>(arg);
    busy = 0;
    CHECK(status == PHONE_JOB_DONE);
    r->accepted = owned_frame(presenter, r->session, r->native, r->hd) == 0;
}
static void start(render *r, int kind, int gate = 0) {
    memset(r, 0, sizeof *r);
    r->kind = kind;
    r->gate = gate;
    r->session = owned_session(presenter);   // (taken when the render starts, as the app would)
    CHECK(!busy && phone_job(work, r, done) > 0);
    busy = 1;
}

extern "C" void app_init(void) { owned_init(presenter, &provider, display); }
extern "C" void app_event(int) {}
extern "C" void app_tick(double) { owned_tick(presenter, phone_live_picture_visible()); }

static void step() {
    tick_no++;
    memset(puts_this_tick, 0, sizeof puts_this_tick);
    memset(drops_this_tick, 0, sizeof drops_this_tick);
    land();
    desktop_advance(16);
    host_sync();
}
static void finish(render *r) {   // let the job finish, then the tick that delivers it
    CHECK(!desktop_wait_jobs(10000));
    step();
    CHECK(!busy);
}
static int mask() { return host_int[INT_OWNED_READY]; }
static int hd_shows(const unsigned char *hd) {
    auto &p = desktop_screen()->pictures;
    if (!p[PIC_CANVAS].data || memcmp(p[PIC_CANVAS].data, hd, 65536)) return 0;
    for (int i = 0; i < 11; i++)
        if (!p[PIC_HD0 + i].data || memcmp(p[PIC_HD0 + i].data, hd + 65536 + i * 16384, 16384)) return 0;
    return 1;
}
static int hd_clear() {
    auto &p = desktop_screen()->pictures;
    for (int i = 0; i <= 11; i++)
        if (p[i].data) return 0;
    return 1;
}
static int dict_holds(int i, const unsigned char *native) {
    return dicts[i].exists && !memcmp(dicts[i].bytes, native + (size_t)i * OWNED_SQUARE, OWNED_SQUARE);
}
static int names_bound() {
    for (int i = 0; i < OWNED_N; i++)
        if (strcmp(host_text[owned_text[i]], owned_name[i])) return 0;
    return 1;
}
static void save(const char *dir, const char *name, const void *data, size_t n) {
    std::string path = std::string(dir) + "/" + name;
    FILE *f = fopen(path.c_str(), "wb");
    CHECK(f && fwrite(data, 1, n, f) == n);
    fclose(f);
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    static render a, b, c, d, e;
    desktop_caps(PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_LIVE_PAGE | PH_CAP_LIVE_VISIBLE);
    desktop_start();
    desktop_phone(1, 1, 1);
    CHECK(phone_live_picture_visible());

    // open, nothing rendered: no binding, no fallback picture yet
    step();
    CHECK(mask() == 0 && hd_draws == 0 && !host_text[owned_text[0]][0]);

    // frame A, squares 4..7 late: the fallback shows A throughout, the mask fills only from bound squares
    for (int i = 4; i < 8; i++) dicts[i].refuse_until = tick_no + 4;
    start(&a, 0);
    finish(&a);
    CHECK(a.accepted);
    save(argv[1], "a.native", a.native, OWNED_FRAME);
    save(argv[1], "a.hd", a.hd, OWNED_HD_FRAME);
    CHECK(hd_shows(a.hd) && hd_draws == 1);
    for (int i = 0; i < 4; i++) CHECK(puts_this_tick[i] == 1 && dict_holds(i, a.native));
    CHECK(mask() == 0);   // names out this tick, bits next
    for (int i = 0; i < 8; i++) CHECK(!strcmp(host_text[owned_text[i]], i < 4 ? owned_name[i] : ""));
    step();
    CHECK(mask() == 0x0F && hd_shows(a.hd));
    while (!(dicts[7].exists)) {
        step();
        CHECK(mask() == 0x0F && hd_shows(a.hd));   // partial: the fallback stays
    }
    CHECK(names_bound() && mask() == 0x0F);   // the late names went out, their bits wait a tick
    step();
    CHECK(mask() == (int)OWNED_ALL && names_bound());
    for (int i = 0; i < 8; i++) CHECK(dict_holds(i, a.native));
    step();
    for (int i = 0; i < 8; i++) CHECK(puts_this_tick[i] == 0);   // nothing new: nothing put

    // frame B changes square 5 only: just that square is replaced, the mask stays, the fallback waits
    start(&b, 1);
    finish(&b);
    CHECK(b.accepted && mask() == (int)OWNED_ALL);
    for (int i = 0; i < 8; i++) CHECK(puts_this_tick[i] == (i == 5) && dict_holds(i, b.native));
    CHECK(memcmp(a.native + 5 * OWNED_SQUARE, b.native + 5 * OWNED_SQUARE, OWNED_SQUARE));
    CHECK(hd_shows(a.hd) && !hd_shows(b.hd) && hd_draws == 1);

    // square 2 lost: its bit clears first and the fallback catches up to B; the name and dictionary go a tick later
    dicts[2].lost = 1;
    step();
    CHECK(mask() == 0xFB && hd_shows(b.hd) && hd_draws == 2);
    CHECK(!strcmp(host_text[owned_text[2]], owned_name[2]) && drops_this_tick[2] == 0);
    step();   // name cleared and dropped; not put again in this tick
    CHECK(!host_text[owned_text[2]][0] && drops_this_tick[2] == 1 && puts_this_tick[2] == 0 && mask() == 0xFB);
    step();   // made again: name out now, bit next
    CHECK(puts_this_tick[2] == 1 && dict_holds(2, b.native) && !strcmp(host_text[owned_text[2]], owned_name[2]));
    CHECK(mask() == 0xFB);
    step();
    CHECK(mask() == (int)OWNED_ALL && hd_draws == 2);

    // frame C changes square 0 but its dictionary refuses for a while: fallback at once (with C), back when it's in
    dicts[0].refuse_until = tick_no + 3;
    start(&c, 2);
    finish(&c);
    CHECK(c.accepted && mask() == 0xFE && hd_shows(c.hd));
    step();
    CHECK(mask() == 0xFE && puts_this_tick[0] == 1);
    step();
    CHECK(mask() == (int)OWNED_ALL && dict_holds(0, c.native));   // still named: no rebind needed
    for (int i = 0; i < 8; i++) CHECK(dict_holds(i, c.native));

    // a dictionary that's gone (put < 0) while shown: handled as a loss
    start(&e, 3);
    dicts[6].gone_until = tick_no + 2;
    finish(&e);
    CHECK(e.accepted && mask() == 0xBF && hd_shows(e.hd));
    step();
    CHECK(!host_text[owned_text[6]][0] && drops_this_tick[6] == 1);
    step();
    step();
    CHECK(mask() == (int)OWNED_ALL);
    for (int i = 0; i < 8; i++) CHECK(dict_holds(i, e.native));

    // close with a render in flight (D): bits clear, fallback cleared, then names and dictionaries go
    start(&d, 4, /*gate=*/1);
    desktop_phone(1, 1, 0);
    CHECK(!phone_live_picture_visible());
    step();
    CHECK(mask() == 0 && names_bound() && hd_clear());
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == 0);
    step();
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == 1 && !dicts[i].exists && !host_text[owned_text[i]][0]);
    step();
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == 0);

    // reopen; D finishes now: it belongs to the closed session and is refused
    desktop_phone(1, 1, 1);
    step();
    {
        std::lock_guard<std::mutex> l(lock);
        released_gate = 1;
    }
    cv.notify_all();
    finish(&d);
    CHECK(!d.accepted && mask() == 0 && hd_clear());
    for (int i = 0; i < 8; i++) CHECK(puts_this_tick[i] == 0 && !dicts[i].exists);

    // a fresh render (the same picture as E) is put whole again and bound again
    static render f;
    start(&f, 3);
    finish(&f);
    CHECK(f.accepted && hd_shows(f.hd) && mask() == 0);
    for (int i = 0; i < 8; i++) CHECK(puts_this_tick[i] == 1 && dict_holds(i, f.native));
    step();
    CHECK(mask() == (int)OWNED_ALL && names_bound());

    // ---- asynchronous dictionaries: a put that answers 0 is queued in the provider and lands later by itself ----
    static render g, h, k;
    desktop_phone(1, 1, 0);
    step();
    step();
    for (int i = 0; i < 8; i++) CHECK(!dicts[i].exists && !dicts[i].queued);

    // closed before any square is confirmed: every queued submit is dropped once, and nothing lands afterwards
    for (int i = 0; i < 8; i++) dicts[i].delay = 6;
    desktop_phone(1, 1, 1);
    step();
    start(&g, 2);
    finish(&g);
    CHECK(g.accepted && mask() == 0 && hd_shows(g.hd));
    for (int i = 0; i < 8; i++)
        CHECK(puts_this_tick[i] == 1 && dicts[i].queued && !dicts[i].exists && !host_text[owned_text[i]][0]);
    step();   // still queued: asked again, nothing named
    CHECK(mask() == 0 && !host_text[owned_text[0]][0]);
    memset(drops_total, 0, sizeof drops_total);
    desktop_phone(1, 1, 0);
    step();
    CHECK(mask() == 0 && hd_clear());
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == 0);
    step();
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == 1 && !dicts[i].queued);
    for (int t = 0; t < 10; t++) step();   // well past when they would have landed
    for (int i = 0; i < 8; i++) CHECK(drops_total[i] == 1 && !dicts[i].exists && !dicts[i].queued);

    // some confirmed, some queued, one queued square gone (a loss before it was ever named): dropped at once, and
    // the close drops every square exactly once more
    for (int i = 0; i < 8; i++) dicts[i].delay = i < 4 ? 0 : 6;
    desktop_phone(1, 1, 1);
    step();
    memset(drops_total, 0, sizeof drops_total);
    start(&h, 1);
    finish(&h);
    CHECK(h.accepted && mask() == 0);
    for (int i = 0; i < 8; i++) CHECK(i < 4 ? dict_holds(i, h.native) : dicts[i].queued && !dicts[i].exists);
    dicts[6].gone_until = tick_no + 2;
    step();
    CHECK(mask() == 0x0F && drops_this_tick[6] == 1 && !dicts[6].queued);
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == (i == 6));
    step();   // square 6 back: queued again
    CHECK(mask() == 0x0F && dicts[6].queued);
    desktop_phone(1, 1, 0);
    step();
    CHECK(mask() == 0);
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == 0);
    step();
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == 1 && !host_text[owned_text[i]][0]);
    for (int t = 0; t < 10; t++) step();
    for (int i = 0; i < 8; i++) CHECK(drops_total[i] == 1 + (i == 6) && !dicts[i].exists && !dicts[i].queued);

    // reopened in the very tick the drops go out: the old session's submits never reach the new one, which binds
    // only its own frame (check_host compares every set bit's bytes with the presenter's frame)
    for (int i = 0; i < 8; i++) dicts[i].delay = 3;
    desktop_phone(1, 1, 1);
    step();
    start(&g, 2);
    finish(&g);
    for (int i = 0; i < 8; i++) CHECK(dicts[i].queued);
    desktop_phone(1, 1, 0);
    step();
    memset(drops_total, 0, sizeof drops_total);
    desktop_phone(1, 1, 1);
    step();
    for (int i = 0; i < 8; i++) CHECK(drops_this_tick[i] == 1 && puts_this_tick[i] == 0 && !dicts[i].queued);
    start(&k, 4);
    finish(&k);
    CHECK(k.accepted && mask() == 0 && hd_shows(k.hd));
    for (int i = 0; i < 8; i++) CHECK(puts_this_tick[i] == 1 && dicts[i].queued);
    while (!dicts[7].exists) {
        step();
        CHECK(hd_shows(k.hd));
    }
    CHECK(names_bound() && mask() == 0);   // names in the landing tick, bits next
    step();
    CHECK(mask() == (int)OWNED_ALL);
    for (int i = 0; i < 8; i++) CHECK(dict_holds(i, k.native) && drops_total[i] == 1);
    for (int i = 0; i < 8; i++) dicts[i].delay = 0;

    // no provider: the fallback alone, nothing bound
    desktop_phone(1, 1, 0);
    step();
    step();
    CHECK(mask() == 0 && hd_clear());
    for (int i = 0; i < 8; i++) CHECK(!dicts[i].exists && !host_text[owned_text[i]][0]);
    owned_init(presenter, nullptr, display);
    hd_draws = 0;
    desktop_phone(1, 1, 1);
    step();
    start(&a, 1);
    finish(&a);
    CHECK(a.accepted && hd_shows(a.hd) && mask() == 0 && hd_draws == 1);
    for (int i = 0; i < 8; i++) CHECK(!host_text[owned_text[i]][0] && puts_this_tick[i] == 0);

    desktop_stop();
    printf("owned presenter: %d ticks ok\n", tick_no);
    return 0;
}
