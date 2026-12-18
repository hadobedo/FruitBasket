#!/usr/bin/env python3
"""Two apps whose pictures landed in the same game texture (both builds picked the same picture.POOL texture: Digamma's
and FruitBasket's row icons) take turns cleanly, and an app is never told a picture is shown while the texture holds
the other app's pixels.

On the PS5 (0.3.0, after updating Digamma, closing FruitBasket and opening it again) FruitBasket's store rows showed
Digamma's pictures. phoned's log had Digamma's pictures "painted again" over FruitBasket's while neither app was on
screen: both apps still claimed the texture (only FruitBasket's home icon handed off), so the lower app slot kept
repainting it, and FruitBasket, which had lost it, was never told (PH_PICS_SHOWN), so its rows showed at once on reopen.

Runs the real host code (host.c pic_other .. pics_release) on one simulated texture with three apps: Digamma (slot 0)
and FruitBasket (slot 1) share it, FruityMusic (slot 2) does not. What each app was last told (PH_PICS_SHOWN) must
always match what is in the texture, and at most one app claims it. Run from the repo root (HOST=path tests another
copy of host.c, e.g. the one before the fix, which fails)."""
import os, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
host = Path(os.environ.get('HOST', ROOT / 'sdk/runtime/host.c')).read_text(encoding='utf-8')


def part(start, stop):
    first = host.index(start)
    return host[first:host.index(stop, first)]


pic = part('struct pic {', '} pic[PH_MAXPICS]') + '};'
functions = part('static struct pic *pic_other(', 'static int pic_paint(') + part('static int pic_paint(', 'static void launch_note(')
stubs = r'''
#define NAPPS 3
#define PH_MAXPICS 1
#define PH_CHUNK 4096
static struct app { int used, npics, live_picture, card_art, shown; char slug[24]; struct pic pic[1]; } A[NAPPS];
enum { SIZE = 4096 };
static uint8_t pixels[SIZE];
static unsigned writes;
static const uint64_t GLYPH_KEYS[] = {5};
static int g_pid = 1, g_picnow, g_card = -1, g_active = -1;
static double g_now;
static double phone_now(void) { return g_now; }
#define L(...) (printf(__VA_ARGS__), putchar('\n'))
static int live(void) { return 1; }
static uint64_t rq(uint64_t a) { (void)a; return 0; }
static int txp(uint64_t p) { (void)p; return 0; }
static void tex_probe(void) {}
static int pic_shared(uint64_t key) { (void)key; return 0; }
static uint64_t tex_find(const struct pic *p) { return p->key == 5 ? 1 : 0; }
static int tex_check(uint64_t tex, const struct pic *p, uint64_t *mem) { if (tex != 1 || p->key != 5) return 0; *mem = 0x100000; return 1; }
static int dr(uint64_t mem, void *dst, size_t n) { assert(mem >= 0x100000 && mem - 0x100000 + n <= SIZE); memcpy(dst, pixels + (mem - 0x100000), n); return 0; }
static int dw(uint64_t mem, const void *src, size_t n) { assert(mem == 0x100000 && n == SIZE); writes++; memcpy(pixels, src, n); return 0; }
static int dw_pixels(uint64_t mem, const void *src, size_t n) { return dw(mem, src, n); }
static int dr_pixels(uint64_t mem, void *dst, size_t n) { return dr(mem, dst, n); }
static int w32(uint64_t a, uint32_t v) { (void)a; (void)v; return -1; }
static int gm_get(int k, uint64_t *va, uint64_t *entry) { (void)k; (void)va; (void)entry; return -1; }
static void gm_entry_lost(int k) { (void)k; }
static int gm_busy(void) { return 0; }
'''
cases = r'''
enum { DIGAMMA, FRUITBASKET, FRUITYMUSIC };
static int told[NAPPS];   /* what each app was last told: its picture is shown (PH_PICS_SHOWN, sent after a pass) */
static void add(int k, const char *slug, uint64_t key, uint8_t value) {
    A[k].used = A[k].npics = 1; snprintf(A[k].slug, sizeof A[k].slug, "%s", slug); struct pic *p = &A[k].pic[0];
    memset(p, 0, sizeof *p); p->key = key; p->size = SIZE; p->w = p->h = 128; p->done = 1;
    p->data = malloc(SIZE); memset(p->data, value, SIZE); }
static void send_shown(void) {   /* pics_shown_tick */
    for (int k = 0; k < NAPPS; k++) if (g_shown_due >> k & 1) { g_shown_due &= ~(1u << k); told[k] = A[k].pic[0].sok; } }
static void check(const char *when) {
    int claims = 0;
    for (int k = 0; k < NAPPS; k++) { const struct pic *p = &A[k].pic[0];
        if (p->key == 5 && p->mem) claims++;
        if (told[k] && memcmp(pixels, p->data, SIZE)) { printf("FAIL %s: %s is told its picture is shown, the texture holds %02x\n", when, A[k].slug, pixels[0]); exit(1); } }
    if (claims > 1) { printf("FAIL %s: %d apps claim the texture\n", when, claims); exit(1); } }
static void pass(void) { g_now += 6; g_picnow = 1; pics_tick(g_now); send_shown(); }
static void one(int k) { g_now += 6; pic_tick(k, 0); send_shown(); }   /* only app k's turn came before the screen changed */
static void screen(int k) { g_active = k; for (int j = 0; j < NAPPS; j++) A[j].shown = j == k; }
int main(void) {
    memset(pixels, 0x11, sizeof pixels);
    add(DIGAMMA, "digamma", 5, 0xD1); add(FRUITBASKET, "fruitbasket", 5, 0xFB); add(FRUITYMUSIC, "fruityfish", 9, 0x77);

    screen(FRUITBASKET); pass(); check("FruitBasket open");                 /* its store rows */
    assert(pixels[0] == 0xFB && told[FRUITBASKET]);

    screen(DIGAMMA); one(DIGAMMA); check("Digamma opened after its update");   /* Digamma paints over FruitBasket's row icon */
    assert(pixels[0] == 0xD1 && told[DIGAMMA] && !told[FRUITBASKET]);         /* FruitBasket hides that row until it's back */

    screen(FRUITBASKET); one(FRUITBASKET); check("FruitBasket's tile");       /* the home screen passes over FruitBasket */
    screen(DIGAMMA); one(DIGAMMA); check("Digamma's tile");
    screen(FRUITBASKET); one(FRUITBASKET); check("FruitBasket's tile again");
    screen(FRUITYMUSIC);                                                      /* neither on screen: whoever painted last keeps it */
    unsigned w = writes;
    for (int i = 0; i < 8; i++) { pass(); check("neither on screen"); }
    assert(writes == w && pixels[0] == 0xFB && told[FRUITBASKET] && !told[DIGAMMA]);   /* no repainting in turns */

    screen(DIGAMMA); pass(); check("Digamma open"); assert(pixels[0] == 0xD1 && told[DIGAMMA] && !told[FRUITBASKET]);
    screen(-1); for (int i = 0; i < 4; i++) { pass(); check("home screen"); }
    screen(FRUITBASKET); pass(); check("FruitBasket reopened");              /* its own icons, and told so */
    assert(pixels[0] == 0xFB && told[FRUITBASKET] && !told[DIGAMMA]);

    /* any order of screens and partial passes */
    unsigned seed = 1;
    for (int i = 0; i < 4000; i++) {
        seed = seed * 1103515245u + 12345u; int r = seed >> 16;
        if (r % 3 == 0) screen(r / 3 % 4 - 1);
        else if (r % 3 == 1) one(r / 3 % NAPPS);
        else pass();
        check("random");
        if (g_active == DIGAMMA || g_active == FRUITBASKET) { pass(); check("settled");
            assert(pixels[0] == A[g_active].pic[0].data[0] && told[g_active]); }   /* the app on screen has its own */
    }
    /* The highlighted tile can stay active on Home after its app closes. */
    screen(-1); g_active = DIGAMMA; g_card = FRUITYMUSIC;
    A[g_card].card_art = 1; A[g_card].pic[0].key = 5;
    pass(); assert(pixels[0] == 0x77);
    screen(DIGAMMA); pass(); assert(pixels[0] == 0xD1);
    A[DIGAMMA].shown = 0; pass(); assert(pixels[0] == 0x77);
    g_active = FRUITBASKET; one(FRUITBASKET); assert(pixels[0] == 0x77);
    screen(FRUITBASKET); pass(); assert(pixels[0] == 0xFB);
    screen(-1); pass(); assert(pixels[0] == 0x77);
    /* An app being opened: its screen file just loaded (pics_open), a few frames before the game draws it and before it
       counts as on screen. The widget's art is gone by then: it flashed as Gully Bird, FruitScape, FruitSurf... opened. */
    screen(-1); g_active = DIGAMMA; pass(); assert(pixels[0] == 0x77);        /* Digamma's tile focused on Home: the widget keeps its art */
    pics_open(DIGAMMA); send_shown(); check("opening");
    assert(pixels[0] == 0xD1 && told[DIGAMMA]);                              /* ours before the first frame */
    g_now += 0.5; g_picnow = 1; pics_tick(g_now); send_shown(); check("opening, a pass");
    assert(pixels[0] == 0xD1);                                               /* the widget's turn doesn't take it back */
    screen(DIGAMMA); pass(); assert(pixels[0] == 0xD1);                      /* then on screen as before */
    screen(-1); g_opening = -1; pass(); assert(pixels[0] == 0x77);           /* left (shown_tick ends the opening): the widget's again */
    pics_open(DIGAMMA); send_shown(); assert(pixels[0] == 0xD1);              /* a load that never came on screen: */
    pass(); assert(pixels[0] == 0x77);                                       /* back to the widget after OPENING_S */
    puts("picture_owner: all passed"); return 0;
}
'''
os.makedirs(ROOT / 'tests/build', exist_ok=True)
src = ('#include <assert.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <stdint.h>\n#include "sha256.h"\n'
       + pic + stubs + functions + cases)
c = ROOT / 'tests/build/picture_owner_test.c'
exe = ROOT / 'tests/build/picture_owner_test'
c.write_text(src, encoding='utf-8')
subprocess.check_call([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wno-unused-function', '-I' + str(ROOT / 'sdk/runtime'),
                       '-o', str(exe), str(c)])
sys.exit(subprocess.call([str(exe)]))
