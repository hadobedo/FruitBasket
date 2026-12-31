// How many apps phoned runs at once, and where each one goes on the home screen: the pure part (no game memory, no
// files, no sockets). host.c drives it; tests/capacity_test.py checks it. docs/architecture/capacity.md explains it.
//
// Each limit has its own name here. PH_MAXAPPS (proto.h) stays 8: it is what older hosts, apps and mixers were built
// with, and nothing on the wire carries it. The host's own table is bigger; what it admits is decided here.
// GPL-3.0-or-later; see the repository LICENSE.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAP_TABLE   18   // the host's app table (A[], its staged registrations, rows): the most it can ever run.
                         // 18 = page 1's two spots after the game's 14 apps + page 2's 16 tiles (0.3.3 and older: 16)
#define CAP_TABLE_S "18" // (CAP_TABLE in log text)
#define CAP_AUDIO16 16   // slots a v5 mixer that doesn't say it carries 18 reads (audio_proto.h): the limit with one
#define CAP_LEGACY  8    // apps at once without the more-apps switch (the store included), as every host before 0.3.0
#define CAP_GRID    8    // page 1's table of our entries (GTAB, CTL+0x340: 8 x 16 bytes; past it are the card's handles)
#define CAP_ICONS   18   // painted icon slots (owntex.c ot_area, owntex.asm). One per app slot (0.3.1 and older: 8,
                         // slots 8.. show their glyph; 0.3.3 and older: 16). An icon area a smaller host reserved keeps
                         // its slot count for that game (owntex.c ot_n)
#define CAP_TILES   16   // page 2's tiles (home_pages.h HP_SLOTS): 4 rows of 4 (0.3.1 and older: 8)
#define CAP_TILES3  8    // the three-page home screen's (HP_SLOTS3; page 3 reuses page 2's eight), or an 8-tile host's page 2
#define CAP_SEEN    36   // screens the game showed this session (g_seen), per distinct app: 2 x CAP_TABLE (0.3.3 and older: 32)
#define CAP_GOBJ    32   // home grid entry objects made this session, per distinct app id (GO[])

// Why the active limit is below CAP_TABLE (or why an app can't be admitted / shown). The words go to phoned/capacity
// as they are (the store reads them): keep them, add new ones at the end.
enum cap_why {
    CAP_WHY_NONE,      // nothing holds it back
    CAP_WHY_SETTING,   // the more-apps switch is off (phoned/eight_apps exists)
    CAP_WHY_AUDIO,     // the app audio mixer heard doesn't read state v5 (it keeps eight slots), or reads only 16 of them
    CAP_WHY_PAGES,     // home screen pages are off, or couldn't be made this game
    CAP_WHY_LAYOUT,    // the home screen has two pages (0.3.1 and older; two pages carry 18 now, see cap_limit. Kept: the words stay in place)
    CAP_WHY_HOME,      // no game home screen yet: more than 8 once the game has loaded it with three pages
    CAP_WHY_FULL,      // every slot the limit allows is in use
    CAP_WHY_HISTORY,   // the game showed CAP_SEEN other apps this session: a new one waits for the next game
    CAP_WHY_GRID,      // CAP_GOBJ grid entries were made this session: no new tile until the next game
    CAP_WHY_PLACE,     // admitted, but no page has room for it now (the limit dropped since it came in)
    CAP_WHY_N
};
static inline const char *cap_why_word(int why) {
    static const char *const w[CAP_WHY_N] = {"none", "setting", "audio", "pages", "layout", "home", "full", "history", "grid", "place"};
    return why >= 0 && why < CAP_WHY_N ? w[why] : "unknown";
}

// What the limit depends on. layout: the pages this game's home screen was served with (0 none / not loaded yet,
// 2, 3). audio: the state version the mixer reads now (audio_host_version: 0 none heard, 4, 5).
struct cap_in { int wide, pages_on, pages_failed, layout; unsigned audio; int audio_slots, game, cap; };   // audio_slots: what
// the mixer carries (audio_host_slots: 8, 16 or 18). game: the game's own apps on page 1 (0: not known yet), cap: the icons
// page 1 holds (HP_CAP): what's left of it is room for ours there
struct cap_limit { int limit, why; };
static inline struct cap_limit cap_limit(const struct cap_in *in) {
    struct cap_limit r = {CAP_LEGACY, CAP_WHY_NONE};
    if (!in->wide) r.why = CAP_WHY_SETTING;
    // (v4: slots 8.. would get no audio. No mixer heard is no reason to hold apps back: it can be minutes late, or never
    // start, and 8 of 16 apps were missing until GTA was closed once, 2026-12-31. They play once a v5 one is heard)
    else if (in->audio && in->audio != 5) r.why = CAP_WHY_AUDIO;
    else if (!in->pages_on || in->pages_failed) r.why = CAP_WHY_PAGES;
    else if (in->layout == 0) r.why = CAP_WHY_HOME;
    // 18 on the two-page home screen, the console-tested one (16 seen on a console 2026-12-17). (The three-page trial ended in a kernel panic while the
    // game loaded: that screen is never served.)
    // Page 1 takes what fits in its 4 rows after the game's own apps, page 2 the rest: its 16 tiles hold every one, so
    // neither page gets a fifth row. (A home screen an 8-tile host served this game: past 8 they go on page 1.)
    // A v5 mixer that carries only 16 slots (0.3.3 and older, until the new one takes over): 16, slots 16.. would get no audio
    else if (in->audio && in->audio_slots < CAP_TABLE) { r.limit = in->audio_slots < CAP_AUDIO16 ? CAP_LEGACY : CAP_AUDIO16; r.why = CAP_WHY_AUDIO; }
    else {   // page 2's 16 tiles + what page 1 has left after the game's apps (14 of them: 2), never a fifth row. Until the
             // count is known: 16 (page 2 alone)
        int fit = CAP_TILES, room = in->game > 0 ? in->cap - in->game : 0;
        fit += room < 0 ? 0 : room > CAP_GRID ? CAP_GRID : room;
        if (fit >= CAP_TABLE) r.limit = CAP_TABLE; else { r.limit = fit; r.why = CAP_WHY_PLACE; }
    }
    return r;
}

// May a new app take a slot? used: apps registered now (a staged re-registration reuses its app's slot: not new).
// The store (FruitBasket) always gets one: with it missing, the other apps leave it a slot, so you can always open the
// store and see why something isn't running. -> CAP_WHY_NONE, or why not.
static inline int cap_admit(int used, int store_in, int is_store, const struct cap_limit *l) {
    if (used >= CAP_TABLE) return CAP_WHY_FULL;
    int room = l->limit - used - (!store_in && !is_store ? 1 : 0);
    return room > 0 ? CAP_WHY_NONE : CAP_WHY_FULL;   // (what holds the limit down: the "limit" line)
}
// The slots a new app may take: below the limit, so with 8 every app keeps a painted icon slot and v4 audio.
static inline int cap_slot_max(const struct cap_limit *l) { return l->limit < CAP_TABLE ? l->limit : CAP_TABLE; }

// Where n apps (in grid order) go. game: the game's own apps in page 1's list (0: not known yet: no split), cap: the
// icons page 1 holds, pages: 1 (no pages), 2 or 3 (this game's home screen). Page 1 takes at most CAP_GRID of ours,
// page 2 the `tiles` this game's home screen has (page 3 as many). With up to 8 apps this is what home_pages.h hp_keep has always done.
struct cap_place { int keep, n2, n3, unplaced; };
static inline struct cap_place cap_place_tiles(int n, int game, int cap, int pages, int tiles) {
    struct cap_place p = {0, 0, 0, 0};
    if (n <= 0) return p;
    int over = pages >= 3 ? 2 * tiles : pages == 2 ? tiles : 0;
    int room = CAP_GRID;
    if (pages >= 2 && game > 0 && cap > 0) { room = cap - game; if (room < 0) room = 0; if (room > CAP_GRID) room = CAP_GRID; }
    p.keep = n < room ? n : room;
    if (n - p.keep > over) { p.keep = n - over; if (p.keep > CAP_GRID) p.keep = CAP_GRID; }   // (overflow full: the rest on page 1, past its last row, as before)
    int rest = n - p.keep;
    p.n2 = rest < tiles ? rest : tiles; if (pages < 2) p.n2 = 0;
    rest -= p.n2;
    p.n3 = pages >= 3 ? (rest < tiles ? rest : tiles) : 0;
    p.unplaced = rest - p.n3;
    return p;
}
static inline struct cap_place cap_place(int n, int game, int cap, int pages) {   // the home screens this build makes
    return cap_place_tiles(n, game, cap, pages, pages >= 3 ? CAP_TILES3 : CAP_TILES);
}

// phoned/capacity, for the store: "FBCAP 1", then
//   limit <active limit> <table> <why>      used <n>      wide <0|1>      audio <0|4|5>
//   <state> <slug> <why>   per app: refused (registration turned down just now), waiting (installed and on, not started
//                          while full), hidden (running, no place on the home screen), failed (launches gave up),
//                          stopped (it stopped itself or was stopped, and stays stopped until FruitBasket's Start; 0.3.0)
// Lines are short and words never hold spaces (slugs are [a-z0-9_]). Kept under CAP_STATUS_MAX bytes.
#define CAP_STATUS_MAX 4096
struct cap_note { char slug[24]; char state[8]; int why; };
static inline int cap_status(char *b, size_t size, const struct cap_limit *l, int used, int wide, unsigned audio,
                             const struct cap_note *notes, int nnotes) {
    int n = snprintf(b, size, "FBCAP 1\nlimit %d %d %s\nused %d\nwide %d\naudio %u\n", l->limit, CAP_TABLE, cap_why_word(l->why), used, wide ? 1 : 0, audio);
    for (int i = 0; i < nnotes && n > 0 && (size_t)n < size; i++)
        n += snprintf(b + n, size - (size_t)n, "%s %.23s %s\n", notes[i].state, notes[i].slug, cap_why_word(notes[i].why));
    return n < 0 ? 0 : (size_t)n >= size ? (int)size - 1 : n;
}

// An update reuses its slot even when the host is full. phoned/apps starts each line with the slug and a tab.
static inline int cap_registered(const char *apps, const char *slug) {
    size_t n = strlen(slug);
    while (apps && *apps) {
        if (!strncmp(apps, slug, n) && apps[n] == '\t') return 1;
        apps = strchr(apps, '\n');
        if (apps) apps++;
    }
    return 0;
}

// The store's side: phoned/capacity for one app. -> 1 and its state and why (copied, NUL-ended), else 0. lim / why_lim:
// the active limit and what holds it (may be NULL).
static inline int cap_status_app(const char *s, const char *slug, char state[8], char why[16], int *lim, char why_lim[16]) {
    if (lim) *lim = 0;
    if (why_lim) why_lim[0] = 0;
    if (!s || strncmp(s, "FBCAP 1\n", 8)) return 0;
    int found = 0;
    for (const char *l = s; *l; ) {
        const char *e = strchr(l, '\n'); size_t len = e ? (size_t)(e - l) : strlen(l);
        char line[96], a[16] = "", b[24] = "", c[16] = "", d[16] = "";
        if (len < sizeof line) {
            memcpy(line, l, len); line[len] = 0;
            int k = sscanf(line, "%15s %23s %15s %15s", a, b, c, d);
            if (k == 4 && !strcmp(a, "limit")) { if (lim) *lim = atoi(b); if (why_lim) strcpy(why_lim, d); }
            else if (k == 3 && !found && !strcmp(b, slug) && strlen(a) < 8) { strcpy(state, a); strcpy(why, c); found = 1; }
        }
        if (!e) break;
        l = e + 1;
    }
    return found;
}

// ---- more apps installed than run at once (0.3.0): dormant apps, Start / Stop, closing on exit ----
// An installed app that stopped (FruitBasket's Stop, or close-on-exit below) stays stopped: phoned doesn't launch it
// again and lists it as "stopped". It frees its slot, so an app that was waiting starts in its place. FruitBasket's
// Start (its <dir>/start) launches it again, or makes it wait if every slot is in use. Nothing here ever stops an app
// by itself: only the player's Stop, or an app that asked for it (App(close_on_exit=True)) being left by the player.

// The player left an app (shown_tick: on screen before, not now): the home grid or another app while the phone is
// still out. Not the phone put away (not live), not a phone this phoned hasn't seen yet (a takeover), not a new
// registration or a reset (a new registration starts hidden: was_shown is 0).
static inline int cap_user_left(int was_shown, int shown, int in_app, int active_is_me, int phone_live, int phone_seen) {
    return was_shown && !shown && phone_live && phone_seen && (!in_app || !active_is_me);
}
// Closing on exit waits CAP_CLOSE_S after the player left: back on screen (a page load's bounce, the app opened again)
// or the phone put away in the meantime cancels it. *left: when the player left (0: not armed). -> 1: stop it now
#define CAP_CLOSE_S 2.0
static inline int cap_close_due(double *left, int shown, int phone_live, double now) {
    if (*left <= 0) return 0;
    if (shown || !phone_live) { *left = 0; return 0; }
    if (now - *left < CAP_CLOSE_S) return 0;
    *left = 0; return 1;
}
// ... and then it closes only to give its slot to an app that waits for one (the reason close_on_exit exists: the
// 8-app limit). With nobody waiting it keeps running, idle (*idle: since when, 0 not idle), and closes once an app waits:
// the one idle longest first, one at a time CAP_IDLE_GAP apart (the waiting app takes the freed slot meanwhile). Opened
// again ends it. -> 1: stop it now (the caller picks which idle app).
#define CAP_IDLE_GAP 5.0
static inline int cap_idle_close(double idle, int shown, int waiting, double last_close, double now) {
    return idle > 0 && !shown && waiting && now - last_close >= CAP_IDLE_GAP;
}

// The store's Start / Stop for an installed app. app: an installed phone app (not a payload, not phoned, not sent
// straight to the ELF loader), store: FruitBasket itself, registered: in phoned/apps, state: its phoned/capacity state
// ("" for none), host_start: phoned has the word "start" in phoned/version (it reports stopped apps and launches them
// on Start). Stop only ever ends an ordinary phone app; payloads have their own switch.
enum { CAP_RUN_NONE, CAP_RUN_START, CAP_RUN_STOP };
static inline int cap_run_action(int app, int store, int registered, const char *state, int host_start) {
    if (!app || store || !host_start) return CAP_RUN_NONE;
    if (registered) return CAP_RUN_STOP;   // running: its slot is freed, its files and settings stay
    if (state && (!strcmp(state, "stopped") || !strcmp(state, "failed"))) return CAP_RUN_START;
    return CAP_RUN_NONE;                   // starting, waiting for a slot, or switched off
}
_Static_assert(sizeof CAP_TABLE_S == 3 && CAP_TABLE == 18, "CAP_TABLE_S");
