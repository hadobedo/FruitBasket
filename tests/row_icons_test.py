#!/usr/bin/env python3
"""FruitBasket's list rows never show another row's icon, even for a moment, and end up with the right ones.

Paging the Apps / Installed lists fast used to show the last page's icons beside the new names: the names go to the
game at once, the icons (phone_picture) only at the client's next resend tick (0.4 s) and phoned's next picture pass
(0.5 s). Now each row's icon shows only once phoned says the game has that row's current picture (PH_PICS_SHOWN,
client.c phone_picture_shown, app.c row_icons, INT(6) in layout.py).

1. The real host code (host.c pic_chunk, pic_paint .. pics_tick, pics_shown_send): a new picture's pieces, painted by
   the next pass and only then reported, late pieces of an older one ignored, a failed write not reported.
2. The real client code (client.c phone_picture .. pics_tick, rx) and app.c's rows (row_want, row_icons, rows_show)
   against a model of phoned and the game, paging fast (pages of 6, 6, 6 and 2 rows; some rows without an icon;
   generations wrapping; through another page and back): the old way shows wrong icons (the bug, reproduced), the new
   way never does, with a 0.3.0 phoned (with and without lost pieces) and with an older one (no PH_PICS_SHOWN: a
   timer), and every row has its own icon once paging stops.
   The game takes the names and INT(6) a moment after phoned paints (its script thread): sending a row's new pixels
   with the INT(6) that hides it showed them beside the old name (on the PS5: the built-in tile of rows about to empty
   over FruitBasket's and PedSwitcher's icons). Reproduced against the first fix; the rows now hide first, and an
   empty row's pixels are left alone.
   The game also takes the names (long texts) later than INT(6): R1 / L1 fast between Apps and Installed showed Hello
   World's tile beside ps5-mvfg's name (its pixels never changed: back on Apps before they did). A row that gets another
   app now stays hidden ROW_TEXT_S even when its pixels are the same; one that keeps its app keeps its icon throughout.
   Reproduced without row_label.
3. layout.py binds the rows' icons to INT(6) as app.c writes it.
Run from the repo root: python3 tests/row_icons_test.py"""
import os, re, subprocess, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'sdk/runtime'
HOST = (RUNTIME / 'host.c').read_text(encoding='utf-8')
CLIENT = (RUNTIME / 'client.c').read_text(encoding='utf-8')
APP = (ROOT / 'apps/fruitbasket/app.c').read_text(encoding='utf-8')
LAYOUT = (ROOT / 'apps/fruitbasket/layout.py').read_text(encoding='utf-8')
CC = os.environ.get('CC', 'cc')


def part(text, start, stop):
    first = text.index(start)
    return text[first:text.index(stop, first)]


# ---- 1. phoned: the generation it reports is the one in the texture ----
HOST_TEST = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include "proto.h"
#include "sha256.h"
#define NAPPS 2
struct sockaddr_in { int unused; };
struct sockaddr { int unused; };
''' + part(HOST, 'struct pic {', '} pic[PH_MAXPICS]') + '''};
static struct app { int used, npics, live_picture, card_art, shown, legacy_page; uint32_t token; char slug[24]; struct sockaddr_in addr;
                    struct pic pic[1]; } A[NAPPS];
enum { SIZE = 2 * PH_CHUNK };
static uint8_t pixels[SIZE];
static unsigned writes, write_failure, sent;
static const uint64_t GLYPH_KEYS[] = {5};
static int g_pid = 1, g_picnow, g_card = -1, g_active = -1, g_sock;
static double g_now;
static struct ph_pics_shown last;
static double phone_now(void) { return g_now; }
static void say(const char *f, ...) { (void)f; }
#define L(...) say(__VA_ARGS__)   /* (quiet, but its arguments run: a repaint is inside one) */
static int live(void) { return 1; }
static uint32_t crc32c(const uint8_t *b, size_t n) { (void)b; (void)n; return 0; }
static int live_page_visible(const struct app *a) { (void)a; return 0; }
static uint64_t rq(uint64_t a) { (void)a; return 0; }
static int txp(uint64_t p) { (void)p; return 0; }
static void tex_probe(void) {}
static int pic_shared(uint64_t key) { (void)key; return 0; }
static struct pic *pic_other(uint64_t key, const struct app *except) { (void)key; (void)except; return NULL; }
static int pic_painted_by_other(const struct pic *p, const uint8_t first[16]) { (void)p; (void)first; return 0; }
static int tex_taken(uint64_t tex, const struct pic *self) { (void)tex; (void)self; return 0; }
static uint64_t tex_find(const struct pic *p) { (void)p; return 1; }
static int tex_check(uint64_t tex, const struct pic *p, uint64_t *mem) { (void)p; *mem = 0x100000; return tex == 1; }
static int dr(uint64_t mem, void *dst, size_t n) { assert(mem == 0x100000 && n <= SIZE); memcpy(dst, pixels, n); return 0; }
static int dw(uint64_t mem, const void *src, size_t n) {
    assert(mem == 0x100000 && n == SIZE); writes++;
    if (write_failure) { memcpy(pixels, src, n / 2); return -1; }
    memcpy(pixels, src, n); return 0; }
static int dw_pixels(uint64_t mem, const void *src, size_t n) { return dw(mem, src, n); }
static int dr_pixels(uint64_t mem, void *dst, size_t n) { return dr(mem, dst, n); }
static int w32(uint64_t a, uint32_t v) { (void)a; (void)v; return -1; }
static int gm_get(int k, uint64_t *va, uint64_t *entry) { (void)k; (void)va; (void)entry; return -1; }
static void gm_entry_lost(int k) { (void)k; }
static int gm_busy(void) { return 0; }
static long sendto(int fd, const void *b, size_t n, int flags, const struct sockaddr *to, size_t tl) {
    (void)fd; (void)flags; (void)to; (void)tl;
    assert(n == sizeof last && ((const struct ph_hdr *)b)->type == PH_PICS_SHOWN);
    memcpy(&last, b, n); sent++; return (long)n; }
''' + part(HOST, 'static int pic_gen_newer(', '// ---- code space') + part(HOST, 'static int pic_paint(', 'static void launch_note(') \
    + part(HOST, '// PH_PICS_SHOWN: which generation', 'static void reply(') + r'''
static void piece(uint8_t gen, uint32_t chunk, uint8_t value) {
    static struct ph_pic m; memset(&m, 0, sizeof m);
    m.h.type = PH_PIC; m.idx = 0; m.gen = gen; m.off = chunk * PH_CHUNK; m.n = PH_CHUNK; memset(m.data, value, PH_CHUNK);
    pic_chunk(&A[0], &m, (ssize_t)(offsetof(struct ph_pic, data) + PH_CHUNK));
}
static void pass(void) { g_now += 0.01; pics_tick(g_now); pics_shown_tick(); }   /* (the main loop: picture pass, then the reports) */
static int shown(uint8_t gen) { pics_shown_send(&A[0], &A[0].addr, A[0].slug, A[0].token); return (last.shown & 1) && last.gen[0] == gen; }
int main(void) {
    memset(pixels, 0x11, sizeof pixels);
    struct app *a = &A[0]; a->used = a->npics = a->shown = 1; strcpy(a->slug, "fruitbasket"); a->token = 7;
    struct pic *p = &a->pic[0]; p->key = 5; p->size = SIZE; p->got = calloc(2, 1); p->data = malloc(SIZE);
    piece(0, 0, 0xEE); piece(0, 1, 0xEE);                     /* the registered image */
    assert(p->done && !shown(0));                             /* arrived, not painted yet: not shown */
    g_picnow = 0; pass(); assert(writes == 0 && !shown(0));   /* (the pass is due in 0.5 s) */
    unsigned before = sent; g_now += 1; pass();
    assert(writes == 1 && pixels[0] == 0xEE && sent == before + 1 && (last.shown & 1) && !last.gen[0]);   /* painted: reported at once */

    piece(1, 0, 0xA1);                                        /* half of a new one: the old one stays, and is what's reported */
    assert(p->data[0] == 0xEE && shown(0));
    piece(1, 1, 0xA1);                                        /* complete: painted by the very next pass (g_picnow), reported then */
    assert(g_picnow && p->data[0] == 0xA1 && pixels[0] == 0xEE && shown(0));
    before = sent; pass();
    assert(writes == 2 && pixels[0] == 0xA1 && sent == before + 1 && (last.shown & 1) && last.gen[0] == 1);
    assert(last.h.token == 7 && !strcmp(last.h.slug, "fruitbasket"));

    piece(2, 0, 0xA2); piece(2, 1, 0xA2); piece(1, 1, 0xA1);  /* a late piece of the older one: ignored */
    pass(); assert(pixels[0] == 0xA2 && pixels[SIZE - 1] == 0xA2 && shown(2));
    before = sent; pass(); assert(sent == before);            /* (nothing new painted: nothing sent) */

    piece(3, 0, 0xA3); piece(3, 1, 0xA3); write_failure = 1;  /* a write that fails part-way: not reported as shown */
    pass(); assert(!shown(3) && !shown(2));
    write_failure = 0; g_now += 6; pass(); assert(pixels[SIZE - 1] == 0xA3 && shown(3));   /* painted again later */
    a->legacy_page = 1; piece(4, 0, 0xA4); piece(4, 1, 0xA4); before = sent; pass(); assert(sent == before);   /* (#9 builds: never) */
    puts("row_icons host: phoned reports only what it painted");
    return 0;
}
'''

# ---- 2. the client and FruitBasket's rows, against phoned and the game ----
CLIENT_PARTS = '\n'.join((
    part(CLIENT, '#ifndef PHONE_LIVE_OPTIONS', '_Static_assert(sizeof APP_SLUG'),
    part(CLIENT, 'int phone_live(void)', '// ---- the host link ----'),
    part(CLIENT, '// phone_picture():', 'static void send_values(int all)'),
    part(CLIENT, 'static void rx(void)', 'int main(void)'),
))
ROW_ICONS = part(APP, '#define ROW_ICONS', 'static int g_light;')
SIM = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "proto.h"
#include "phone.h"
#include "pad_input.h"
#define APP_SLUG "fruitbasket"
#define APP_NPICS 6
#define APP_MUTABLE_PICS APP_NPICS
#define APP_NEVENTS 1
#define APP_REQ_HOST (-1)
#define PHONE_LIVE_PAGE (-1)
#define PHONE_LIVE_PAD 0
#define MSG_DONTWAIT 0
#define ROWS 6
#define PIC 16384
#define ICON_SIZE PIC
#define NCHUNK (PIC / PH_CHUNK)
#define TILE 0xEE   /* the built-in tile (no icon) */
enum { PIC_ROW0, PIC_ROW1, PIC_ROW2, PIC_ROW3, PIC_ROW4, PIC_ROW5 };
static const char *APP_EVENTS[1];
static uint8_t tile[PIC];
static const struct { uint64_t key; unsigned size, w, h, fmt; const uint8_t *data; } APP_PICS[APP_NPICS] = {
    {1, PIC, 128, 128, 0x62, tile}, {2, PIC, 128, 128, 0x62, tile}, {3, PIC, 128, 128, 0x62, tile},
    {4, PIC, 128, 128, 0x62, tile}, {5, PIC, 128, 128, 0x62, tile}, {6, PIC, 128, 128, 0x62, tile}};
static int g_needs, g_reg, g_live, g_focused, g_shown, g_screen_ok, g_capsknown, g_gameknown, g_game, g_sock, g_evs;
static unsigned g_unmet;
static uint32_t g_token = 9, g_app_id, g_caps, g_picture_acks;
static double now = 1, g_acked, g_live_retry;
static struct fb_pad_input g_pad;
double phone_now(void) { return now; }
static void L(const char *fmt, ...) { (void)fmt; }
static void send_screen(void) { abort(); }
static void send_values(int all) { (void)all; }   /* (the model takes INT(6) and the texts straight from app_tick) */
static unsigned g_tdirty[1];
void phone_require(int i, int met) { (void)i; (void)met; }
static void screen_tick(double t) { (void)t; }
static void note_repeat(int event) { (void)event; }
static void links(int event) { (void)event; }
void app_event(int event) { (void)event; }
static void usleep(int us) { (void)us; }
static void hdr(struct ph_hdr *h, int type, size_t len) {
    *h = (struct ph_hdr){ .type = type, .len = (uint16_t)len, .token = g_token, .ver = PH_VER, .slug = APP_SLUG };
}
static uint8_t inbox[512]; static size_t inbox_n;
static ssize_t recv(int fd, void *p, size_t cap, int flags) {
    (void)fd; (void)flags; if (!inbox_n) return -1;
    assert(inbox_n <= cap); size_t n = inbox_n; memcpy(p, inbox, n); inbox_n = 0; return (ssize_t)n;
}

/* ---- phoned and the game (a model): pieces assembled per generation, painted by phoned's next picture pass ---- */
static int new_host, lossy;                 /* new_host: a 0.3.0 phoned (PH_PICS_SHOWN, paints at its next loop pass) */
static struct { uint8_t gen, dgen, sgen, sok, got, stage, data, painted, done; double paint_at; } H[ROWS];
static int game_mask, game_ipage, game_page, game_filled; /* INT(6) (sent for which page), and the names (TEXT(0) / (4)) of
                                                           which page, how many rows */
static double vlag, tlag;                    /* how long after the app sent them the game shows INT(6); the names: tlag more */
static struct { double at; int mask, page, filled; } vq[4096], tq[4096]; static unsigned vq_in, vq_out, tq_in, tq_out;
static unsigned pieces, lost;
static int newer(uint8_t g, uint8_t cur) { if (!g) return 0; if (!cur) return 1; unsigned d = ((unsigned)g + 255 - cur) % 255; return d && d < 128; }
static double next_pass(void) {              /* an older phoned: every 0.5 s; 0.3.0: its next loop pass (g_picnow) */
    if (new_host) return now + 0.012;
    double t = (double)(long)(now / 0.5) * 0.5 + 0.5; return t;
}
static void deliver(const void *m, size_t n) { assert(n <= sizeof inbox); memcpy(inbox, m, n); inbox_n = n; rx(); }
static void report(void) {
    if (!new_host) return;
    struct ph_pics_shown m; memset(&m, 0, sizeof m); hdr(&m.h, PH_PICS_SHOWN, sizeof m);
    for (int i = 0; i < ROWS; i++) if (H[i].sok) { m.shown |= 1u << i; m.gen[i] = H[i].sgen; }
    deliver(&m, sizeof m);
}
static void ack(void) {
    struct ph_ack a; memset(&a, 0, sizeof a); hdr(&a.h, PH_ACK, sizeof a);
    a.app_id = 1; a.have_screen = 1; a.live = 1; a.shown = 1; a.pics = (1u << ROWS) - 1;
    a.caps = PH_CAP_EXT | PH_CAP_SHOWN | (new_host ? PH_CAP_PICS_SHOWN : 0);
    deliver(&a, sizeof a); report();
}
static void tx(const void *p, size_t n) {
    const struct ph_hdr *h = p; assert(h->len == n);
    if (h->type == PH_PING) { ack(); return; }
    assert(h->type == PH_PIC);
    const struct ph_pic *m = p; int i = m->idx; assert(i < ROWS && ph_pic_chunk_valid(m, n, PIC));
    pieces++;
    if (lossy && pieces % 5 == 0) { lost++; return; }    /* (UDP: a piece now and then never arrives) */
    if (m->gen != H[i].gen) { if (!newer(m->gen, H[i].gen) && H[i].done) return; H[i].gen = m->gen; H[i].got = 0; H[i].stage = m->data[0]; }
    if (m->data[0] != H[i].stage) abort();               /* (one generation: one picture) */
    H[i].got |= 1u << (m->off / PH_CHUNK);
    if (H[i].got == (1u << NCHUNK) - 1 && (H[i].data != H[i].stage || H[i].dgen != m->gen || !H[i].done)) {
        H[i].done = 1; H[i].data = H[i].stage; H[i].dgen = m->gen; H[i].paint_at = next_pass(); }
}
static void host_tick(void) {
    int painted = 0;
    for (int i = 0; i < ROWS; i++) if (H[i].paint_at && now >= H[i].paint_at) {
        H[i].paint_at = 0; H[i].painted = H[i].data; H[i].sgen = H[i].dgen; H[i].sok = 1; painted = 1; }
    if (painted) report();
}

/* ---- FruitBasket (apps/fruitbasket/app.c row_icons; render_list as it sets the rows' pictures) ---- */
static int g_filled, g_nopics, old_way;   /* old_way 1: before row_icons; 2: row_icons, every row's pixels at once;
                                             3: rows_show, no row_label (a row's new app shown at once if its pixels match) */
static int g_intv[7];
void phone_int(int i, int32_t v) { g_intv[i] = v; }
''' + ROW_ICONS + r'''
static const int fills[] = {6, 6, 6, 2, 6};      /* pages of the list: the last one partly filled; 4: the other tab */
static int page, list = 1;                       /* list 0: on another page (INT(6) is its own: the rows hidden) */
static int app_of(int pg, int row) {              /* page 4 (Installed beside page 0, Apps): row 0 and 4 the same apps, */
    static const int other[ROWS] = {0, 2, 1, 7, 4, 9};   /* 1 / 2 swapped, 3 another app with the built-in tile too */
    return pg == 4 ? other[row] : pg * ROWS + row;
}
static uint8_t icon_id(int pg, int row) {         /* each app's own icon; every 4th app has none (the built-in tile) */
    int app = app_of(pg, row); return app % 4 == 3 ? TILE : (uint8_t)(0x10 + app);
}
static uint8_t expect(int pg, int row) { return row < fills[pg] ? icon_id(pg, row) : TILE; }
static void values(int mask) {                  /* to the game: INT(6) shown vlag later, the names tlag after that */
    assert(vq_in - vq_out < 4096 && tq_in - tq_out < 4096);
    vq[vq_in % 4096].at = now + vlag; vq[vq_in % 4096].mask = mask; vq[vq_in % 4096].page = page; vq_in++;
    tq[tq_in % 4096].at = now + vlag + tlag; tq[tq_in % 4096].page = list ? page : -1; tq[tq_in % 4096].filled = g_filled; tq_in++;
}
static void game_tick(void) {
    for (; vq_out != vq_in && now >= vq[vq_out % 4096].at; vq_out++) { game_mask = vq[vq_out % 4096].mask; game_ipage = vq[vq_out % 4096].page; }
    for (; tq_out != tq_in && now >= tq[tq_out % 4096].at; tq_out++) { game_page = tq[tq_out % 4096].page; game_filled = tq[tq_out % 4096].filled; }
}
static void fb_tick(void) {                      /* render_list's pictures, then the values: INT(6), then the texts */
    static uint8_t icons[ROWS][PIC];
    g_filled = fills[page];
    if (!old_way || old_way == 3) {               /* app.c: render_list (on a list page), then rows_show */
        if (list) for (int i = 0; i < ROWS; i++) {
            char name[8]; snprintf(name, sizeof name, i < g_filled ? "app%d" : "", app_of(page, i));
            if (old_way != 3) row_label(i, name);
            if (i >= g_filled) continue;
            uint8_t id = expect(page, i); memset(icons[i], id, PIC); row_want(i, id == TILE ? NULL : icons[i]); }
        g_intv[6] = 1; rows_show(now, list);
        values(list ? g_intv[6] : 1); return;     /* (off the lists: INT(6) is that page's, e.g. Uninstall pressable) */
    }
    for (int i = 0; i < ROWS; i++) {
        uint8_t id = expect(page, i);
        if (id == TILE) phone_picture(g_rowpic[i], NULL, PIC);
        else { memset(icons[i], id, PIC); phone_picture(g_rowpic[i], icons[i], PIC); }
    }
    int m = 0;
    for (int i = 0; i < g_filled; i++) if (old_way == 1 || phone_picture_shown(g_rowpic[i])) m |= 1 << i;
    values(list ? ROW_ICONS | m : 1);             /* (the old way: every filled row's icon) */
}
static unsigned wrong, wrong_rows, checks, stable_hidden;
static void look(void) {                          /* what the game shows now: an icon only beside its own app's name */
    for (int i = 0; i < ROWS; i++) {
        int visible = (game_mask & ~63) == ROW_ICONS && (game_mask >> i & 1);
        checks++;
        if (visible && (game_page < 0 || i >= game_filled || H[i].painted != expect(game_page, i) ||
                        app_of(game_page, i) != app_of(game_ipage, i))) {
            if (!wrong++ && !old_way) fprintf(stderr, "t %.3f row %d: page %d wants %#x, the game has %#x (gen %d, client %d)\n",
                                                now, i, game_page < 0 ? 0 : game_page, game_page < 0 ? 0 : expect(game_page, i), H[i].painted, H[i].sgen, g_pgen[i]);
            wrong_rows |= 1u << i; }
    }
}
/* tabs 1: through another page and back to the list's next page; 2: R1 / L1 between Apps (page 0) and Installed (page
   4), now and then straight back (one flip, then the next one only 40 ms later) */
static unsigned run_tl(int host, int loss, int old, int flips, double every, double lag, double text_lag, int tabs) {
    for (int i = 0; i < APP_NPICS; i++) { free(g_pdata[i]); g_pdata[i] = NULL; g_pgen[i] = g_presend[i] = 0; }   /* (a fresh run) */
    for (int i = 0; i < ROWS; i++) { free(g_rowwant[i]); free(g_rowhas[i]); g_rowwant[i] = g_rowhas[i] = NULL; g_rowhid[i] = 0; }
    memset(g_rowlab, 0, sizeof g_rowlab); memset(g_rowlabt, 0, sizeof g_rowlabt);
    g_psentmask = g_pshown = g_pwatch = 0; g_reg = 0; g_evs = 0; g_rowvis = 0; vlag = lag; tlag = text_lag; list = 1;
    vq_in = vq_out = tq_in = tq_out = 0; stable_hidden = 0;
    memset(H, 0, sizeof H); memset(tile, TILE, sizeof tile);
    for (int i = 0; i < ROWS; i++) { H[i].sok = 1; H[i].painted = H[i].data = H[i].stage = TILE; H[i].done = 1; }
    new_host = host; lossy = loss; old_way = old; wrong = wrong_rows = checks = 0; page = 0; game_mask = game_ipage = game_page = game_filled = 0;
    ack();                                        /* registered: phoned has every row's built-in tile up */
    double tick = now, ping = now, flip = now + (tabs == 2 ? 1.5 : 0.2); int left = flips, dir = 1, shown0 = 0;
    for (double end = 1e9; now < end; now += 0.005) {
        if (!left && end > 1e8) end = now + 3;   /* (then 3 s without paging) */
        host_tick(); game_tick();
        if (left && now >= flip) {                /* Right (Left at the ends): an event pass, now */
            left--; flip = now + (tabs == 2 && left % 3 == 1 ? 0.04 : every);
            if (tabs == 2) page = page ? 0 : 4;
            else if (tabs && list) list = 0;      /* (tabs: to another page, and back to the list's next page) */
            else {
                list = 1;
                if (page + dir < 0 || page + dir > 3) dir = -dir;
                page += dir;
            }
            fb_tick(); pics_tick(now);           /* (old_way: never asked, so the old 0.4 s resend tick sends them) */
        } else if (g_evs) { g_evs = 0; fb_tick(); if (g_pwatch) pics_tick(now); }   /* (a picture on screen: its tick now) */
        if (now - tick >= 0.09) { tick = now; fb_tick(); pics_tick(now); }
        if (now - ping >= 1) { ping = now; struct ph_hdr p; hdr(&p, PH_PING, sizeof p); tx(&p, sizeof p); }
        look();
        if (tabs == 2) {                          /* rows 0 and 4 keep their apps: once shown, never hidden */
            int both = (game_mask & ~63) == ROW_ICONS && (game_mask & 0x11) == 0x11;
            if (both) shown0 = 1; else if (shown0) stable_hidden++;
        }
    }
    for (int i = 0; i < ROWS; i++) {              /* paging stopped: every filled row shows its own icon, the rest none */
        int visible = (game_mask & ~63) == ROW_ICONS && (game_mask >> i & 1);
        if (!old && i >= fills[page]) { assert(!visible); continue; }   /* (an empty row: hidden, its pixels whatever they were) */
        if (visible != (i < fills[page]) || H[i].painted != expect(page, i))
            fprintf(stderr, "host %d loss %d: row %d of page %d: shown %d, the game has %#x gen %d (sok %d), wants %#x gen %d; presend %d\n",
                    host, loss, i, page, visible, H[i].painted, H[i].sgen, H[i].sok, expect(page, i), g_pgen[i], g_presend[i]);
        assert(visible == (i < fills[page]));
        assert(H[i].painted == expect(page, i));
    }
    return wrong;
}
static unsigned run_ex(int host, int loss, int old, int flips, double every, double lag, int tabs) {
    return run_tl(host, loss, old, flips, every, lag, 0, tabs); }
static unsigned run(int host, int loss, int old, int flips, double every) { return run_ex(host, loss, old, flips, every, 0, 0); }
static void emptied(void) {                       /* a full page, then one with 2 rows: the other 4 rows' pixels stay */
    run_ex(1, 0, 0, 0, 1, 0.06, 0);               /* (page 0 up: its 6 icons painted, shown) */
    for (int i = 0; i < ROWS; i++) assert(H[i].painted == expect(0, i) && (game_mask >> i & 1));
    unsigned before = pieces; uint8_t gen[ROWS]; for (int i = 0; i < ROWS; i++) gen[i] = H[i].dgen;
    page = 3; fb_tick(); pics_tick(now);          /* (Left from the first page goes to the last: 2 rows) */
    double tick = now, ping = now;
    for (double end = now + 3; now < end; now += 0.005) {
        host_tick(); game_tick();
        if (g_evs) { g_evs = 0; fb_tick(); pics_tick(now); }
        if (now - tick >= 0.09) { tick = now; fb_tick(); pics_tick(now); }
        if (now - ping >= 1) { ping = now; struct ph_hdr p; hdr(&p, PH_PING, sizeof p); tx(&p, sizeof p); }
        look();
    }
    for (int i = 2; i < ROWS; i++) assert(H[i].dgen == gen[i] && H[i].painted == expect(0, i) && !(game_mask >> i & 1));
    for (int i = 0; i < 2; i++) assert(H[i].painted == expect(3, i) && (game_mask >> i & 1));
    assert(pieces > before && !wrong);
}
int main(void) {
    memset(tile, TILE, sizeof tile);
    unsigned before = run(1, 0, 1, 40, 0.03);
    fprintf(stderr, "row_icons: the old way showed a wrong icon in %u of %u looks (rows %#x)\n", before, checks, wrong_rows);
    assert(before > 0);                           /* the bug, reproduced */
    assert(run(1, 0, 0, 40, 0.03) == 0);          /* paging fast (every 30 ms) */
    assert(run(1, 0, 0, 12, 0.25) == 0);          /* paging at a reading pace */
    assert(run(1, 0, 0, 600, 0.02) == 0);         /* long enough for the generations to wrap (1..255) */
    assert(run(1, 1, 0, 60, 0.03) == 0 && lost);  /* pieces lost now and then: resent every 0.4 s */
    assert(run(0, 0, 0, 40, 0.03) == 0);          /* an older phoned (no PH_PICS_SHOWN): about 0.7 s after they went out */
    /* the game takes the values a moment after phoned paints (the PS5 photos: the built-in tile beside the old names) */
    unsigned first = run_ex(1, 0, 2, 40, 0.03, 0.06, 0);
    fprintf(stderr, "row_icons: the first fix, values 60 ms late: a wrong icon in %u of %u looks (rows %#x)\n", first, checks, wrong_rows);
    assert(first > 0);                            /* that bug, reproduced */
    assert(run_ex(1, 0, 0, 40, 0.03, 0.06, 0) == 0);
    assert(run_ex(1, 0, 0, 12, 0.25, 0.06, 0) == 0);
    assert(run_ex(1, 0, 0, 40, 0.03, 0.2, 0) == 0);   /* (up to ROW_HIDE_S late) */
    assert(run_ex(1, 1, 0, 60, 0.03, 0.06, 0) == 0);
    assert(run_ex(0, 0, 0, 40, 0.03, 0.06, 0) == 0);
    assert(run_ex(1, 0, 0, 40, 0.03, 0.06, 1) == 0);  /* through another page (INT(6) its own) and back */
    assert(run_ex(1, 0, 0, 12, 0.25, 0.06, 1) == 0);
    emptied();
    /* R1 / L1 fast, the names 150 ms after INT(6) (the PS5 photos: Hello World's tile beside ps5-mvfg's name) */
    unsigned tabs = run_tl(1, 0, 3, 30, 0.12, 0.06, 0.15, 2);
    fprintf(stderr, "row_icons: without row_label, names 150 ms late: a wrong icon in %u of %u looks (rows %#x)\n", tabs, checks, wrong_rows);
    assert(tabs > 0 && (wrong_rows & 0x0e));   /* that bug, reproduced */
    assert(run_tl(1, 0, 0, 30, 0.12, 0.06, 0.15, 2) == 0 && !stable_hidden);
    assert(run_tl(1, 0, 0, 30, 0.3, 0.06, 0.3, 2) == 0 && !stable_hidden);
    assert(run_tl(1, 0, 0, 60, 0.05, 0.2, 0.25, 2) == 0 && !stable_hidden);
    assert(run_tl(1, 0, 0, 40, 0.03, 0.06, 0.15, 1) == 0);   /* (through another page and back, the names late too) */
    puts("row_icons: paging fast never shows another row's icon, and every row ends with its own");
    return 0;
}
'''

with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
    out = Path(temp)
    for name, src in (('host', HOST_TEST), ('client', SIM)):
        c = out / f'row_icons_{name}.c'
        if name == 'client':   # the client's code after the harness's declarations, before the model that answers it
            head, tail = src.split('/* ---- phoned and the game')
            src = head + 'static void tx(const void *p, size_t n);\n' + CLIENT_PARTS + '\n/* ---- phoned and the game' + tail
        c.write_text(src, encoding='utf-8')
        exe = out / f'row_icons_{name}'
        subprocess.run([CC, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter',
                        '-I', str(RUNTIME), str(c), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)

# ---- 3. layout.py: the rows' icons read INT(6) as app.c writes it ----
a = re.search(r'#define ROW_ICONS (0x[0-9a-fA-F]+)', APP).group(1)
l = re.search(r'^ROW_ICONS = (0x[0-9a-fA-F]+)', LAYOUT, re.M).group(1)
assert int(a, 16) == int(l, 16), 'ROW_ICONS: app.c %s, layout.py %s' % (a, l)
assert int(a, 16) & 63 == 0 and int(a, 16) > 500, 'ROW_ICONS clear of the row bits and of INT(6) elsewhere (Settings: up to 500)'
assert re.search(r"bind_alpha\(INT\(6\), \{ROW_ICONS \| m: 100 for m in range\(1 << ROWS\) if m >> i & 1\}, default=0\)", LAYOUT), \
    "layout.py: each row's IMG_Icon shows only while INT(6) is ROW_ICONS with its bit"
assert re.search(r"image\('IMG_Icon', .*binding=shown\(\)\)", LAYOUT)
print('row_icons: layout.py and app.c agree on INT(6)')
