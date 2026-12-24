// FGNG - FGNG's frame generation settings on the phone (FruitBasket app, see docs/apps.md).
// FGNG serves its settings as a web page on the console (web=1, its loader/web.c); this app asks that page over
// loopback, as the page's own script does (ngweb.h): the settings table from the page, the values from api/state,
// a change through api/set. Its address and key are in /data/ps5-fg-ng/web.txt, so nothing is typed in. Nothing
// about FGNG's settings is in this app: a row FGNG adds shows here from its next page.
// The phone's four pages (layout.py TABS) take FGNG's sections by their id (TAB_OF); a section this app doesn't know
// goes on Tuning. Each page is one list (ui.list_view): a section's title (Cross folds it), then its settings, each a
// switch, a number or a choice (a segmented control) Left / Right / Cross step, with FGNG's short text under the name.
// Text 0 is the live line; what a change did comes as a PS5 toast (and in text 1, unshown, for the test). Row kinds and
// values: layout.py K_*.
// Copyright (C) 2026 hadobedo. GPL-3.0-or-later.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "phone.h"
#include "app_gen.h"
#include "ngweb.h"
#ifndef __linux__   // (the desktop test has no ps5-mvfg)
#include "fbutil.h"
#else
#define fb_running(spec) 0
#endif

#define NPAGES 4
#define MAXROWS 21                 // layout.py MAXROWS: list rows, settings and section titles
enum { K_SWITCH_D2 = 1, K_SWITCH_D, K_SWITCH, K_NUMBER, K_NUMBER_D, K_CHOICE, K_OPEN, K_SHUT };   // layout.py K_*: what a row is (its icon)
// a switch's text longer than this gets a second line (a taller row): one line holds about this much (measured on the
// phone). A number has no two-line row (the 512 KB): its text must fit one line, about 34 characters
#define LINE_SW 37
static const struct { const char *id; int tab; } TAB_OF[] = {
    {"fg", 0}, {"overlay", 0}, {"tuning", 1}, {"start", 1}, {"tools", 1}, {"patches", 2}, {"more", 2}, {"upscaling", 3}, {"taa", 3},
};
// rows left off the phone: turning the page off (or moving it) would cut this app off from FGNG
static const char *const HIDDEN[] = {"web", "web_port"};

static const char *ng_dir(void) { const char *d = getenv("FGNG_DIR"); return d && *d ? d : "/data/ps5-fg-ng"; }   // (the desktop test's)
static struct ng_table g_t;
static struct ng_state g_st;
static int g_port, g_have_t, g_ok, g_page, g_focus;
static unsigned char g_shut[NG_MAXS];   // sections folded (Cross on their title)
static char g_key[16], g_note[200];
static double g_now, g_note_t = -100, g_next_t;
static char g_buf[192 * 1024]; static uint8_t g_unz[512 * 1024];

static int tab_of(int sec) {
    if (sec < 0) return -1;
    for (size_t i = 0; i < sizeof TAB_OF / sizeof TAB_OF[0]; i++) if (!strcmp(TAB_OF[i].id, g_t.s[sec].id)) return TAB_OF[i].tab;
    return 1;
}
// the PS5 Pro's own settings, hidden on a base PS5 (FGNG's state/console.txt: "pro" or "base", from the game's start)
static const char *const PRO_ONLY[] = {"upscaler", "graphics"};
static int g_base;
// our own line under a switch or a number, only where its name doesn't say enough (one line on the phone: a switch's
// fits about 40 characters a line, a number's about 34: two lines at most); any other row has none
static const char *const DESC[][2] = {
    {"sharpen", "0 off, 40 low, 68 medium, 92 high"},
    {"anti_lag", "Less input delay"},
    {"queue", "Low: less delay. High: smoother"},
    {"counter_box", "The box behind the counter, in %"},
    {"game_fps", "The game's own FPS, CPU and GPU counter"},
    {"auto_launch", "Off: the next start skips FGNG, once"},
    {"live_taa", "Not tested on a console yet"},
    {"live_output", "Outputs at 4K. Needs TAA Live Sizes"},
    {"lod_bias", "Sharper textures. Needs TAA Live Sizes"},
    {"live_keep", "Keeps the TAA rows after a restart"},
    {"no_blur", "The blur smears the added frames"},
    {"vi_no_bloom", "Doesn't work with Game FPS Counter on"},
    {"vi_no_motion_blur", "Catches blur No Motion Blur misses"},
    {"vi_720p", "Faster. Beats Launch Render Size"},
    {"vi_uncensored", "For Australian and NZ copies"},
    {"web_qr", "Shows a QR code in the game's menus"},
    {"report", "For bug reports. No personal data"},
    {"graphics_forget", "Resets your FGNG Graphics changes"},
};
static const char *desc_of(const char *name) {
    for (size_t i = 0; i < sizeof DESC / sizeof DESC[0]; i++) if (!strcmp(DESC[i][0], name)) return DESC[i][1];
    return "";
}   // 1: FGNG saw a base PS5
static int hidden(const char *name) {
    for (size_t i = 0; i < sizeof HIDDEN / sizeof HIDDEN[0]; i++) if (!strcmp(HIDDEN[i], name)) return 1;
    for (size_t i = 0; g_base && i < sizeof PRO_ONLY / sizeof PRO_ONLY[0]; i++) if (!strcmp(PRO_ONLY[i], name)) return 1;
    return 0;
}
static void note(const char *s) { snprintf(g_note, sizeof g_note, "%s", s); g_note_t = g_now; phone_text(1, g_note); phone_toast("FGNG", g_note); }

// web.txt, then the page (its table) once per FGNG version: 0 ok
static int connect_page(void) {
    char p[160], txt[512]; snprintf(p, sizeof p, "%s/web.txt", ng_dir());
    FILE *f = fopen(p, "r"); if (!f) return -1;
    size_t n = fread(txt, 1, sizeof txt - 1, f); txt[n] = 0; fclose(f);
    if (ng_webtxt(txt, &g_port, g_key)) return -1;
    return 0;
}
static int load_table(void) {
    char *body; size_t bl;
    int st = ng_http(g_port, "GET", "/", g_buf, sizeof g_buf, &body, &bl, g_unz, sizeof g_unz);
    if (st != 200 || ng_table_parse(body, &g_t)) {
        static double said; if (g_now - said > 30 || !said) { said = g_now + 0.001; phone_log("page: status %d, no settings table in it", st); }
        return -1;
    }
    phone_log("page: %d settings in %d sections", g_t.nr, g_t.ns);
    return 0;
}
static int ask(const char *method, const char *path) {   // api/state or api/set: 0 ok (the state taken)
    char *body; size_t bl; struct ng_state st;
    int code = ng_http(g_port, method, path, g_buf, sizeof g_buf, &body, &bl, g_unz, sizeof g_unz);
    if (code < 0 || ng_state_parse(body, &g_t, &st)) {
        static double said; if (g_now - said > 30 || !said) { said = g_now + 0.001; phone_log("%s %.24s: %s", method, path, code < 0 ? "no answer" : "not FGNG's state"); }
        return -1;
    }
    if (code != 200) { if (st.error[0]) note(st.error); phone_log("%s %s: %d %s", method, path, code, st.error); return code == 403 ? -2 : -1; }
    char was[32]; snprintf(was, sizeof was, "%s", g_st.version);
    g_st = st;
    if (strcmp(was, st.version) && was[0]) { phone_log("FGNG %s -> %s: its table again", was, st.version); g_have_t = 0; }
    return 0;
}
static void refresh(void) {
    char path[160], said[8] = "";
    snprintf(path, sizeof path, "%s/state/console.txt", ng_dir());
    FILE *f = fopen(path, "r"); if (f) { if (!fgets(said, sizeof said, f)) said[0] = 0; fclose(f); }
    g_base = !strncmp(said, "base", 4);
    if (!g_port && connect_page()) { g_ok = 0; return; }
    if (!g_have_t) { if (load_table()) { g_ok = 0; g_port = 0; return; } g_have_t = 1; }
    snprintf(path, sizeof path, "/api/state?k=%s", g_key);
    int r = ask("GET", path);
    if (r == -1) { g_port = 0; g_ok = 0; return; }   // (moved, or off: web.txt again next time)
    g_ok = r == 0;
}

// ---- the page's rows ----
// the page's rows: a setting's index, or -1 - s for section s's title (its settings follow unless it's folded)
static double g_blank_t;   // a tab change: the list is empty until then, so the page scrolls back to its top
static int g_ontab, g_refocus;   // the selector is on the tab bar; the tab change puts it on row 0 (L1 / R1 from the list)
static int page_rows(int out[MAXROWS]) {
    int n = 0;
    if (!g_ok || g_blank_t) return 0;
    for (int s = 0; s < g_t.ns && n < MAXROWS; s++) {
        if (tab_of(s) != g_page) continue;
        int any = 0;
        for (int j = 0; j < g_t.s[s].n; j++) { int k = g_t.s[s].row[j]; if (k >= 0 && g_t.r[k].has && !hidden(g_t.r[k].name)) any = 1; }
        if (!any) continue;
        out[n++] = -1 - s;
        for (int j = 0; j < g_t.s[s].n && n < MAXROWS && !g_shut[s]; j++) {
            int k = g_t.s[s].row[j];
            if (k >= 0 && g_t.r[k].has && !hidden(g_t.r[k].name)) out[n++] = k;
        }
    }
    return n;
}
static int is_switch(const struct ng_row *r) { return !r->nopt && r->min == 0 && r->max == 1; }
static void clean(char *t) { for (; *t; t++) if (*t == '~') *t = '-'; }   // (a stray ~ breaks the codes after it)
static void upper(char *d, size_t n, const char *s) {
    size_t k = 0; for (; *s && k + 1 < n; s++) d[k++] = (char)(*s >= 'a' && *s <= 'z' ? *s - 32 : *s);
    d[k] = 0;
}
// a choice's options as one line, the chosen one gold, the others gray
static void options_text(const struct ng_row *r, char *o, size_t n) {
    size_t k = 0; char lab[48]; o[0] = 0;
    for (int i = 0; i < r->nopt && k < n; i++) {
        snprintf(lab, sizeof lab, "%s", r->opt[i].label); clean(lab);
        k += (size_t)snprintf(o + k, n - k, r->opt[i].v == r->val ? "%s~COLOR_VALUE_WARNING~%s~s~" : "%s~COLOR_GRAY_MID~%s~s~", i ? "     " : "", lab);
    }
}
static int chosen(const struct ng_row *r) { for (int i = 0; i < r->nopt; i++) if (r->opt[i].v == r->val) return i; return -1; }
static int step_of(const struct ng_row *r) { int span = r->max - r->min; return span > 20 ? (span + 10) / 20 : 1; }
static int next_value(const struct ng_row *r, int dir) {
    if (r->nopt) {   // the next option, wrapping
        int i = 0; while (i < r->nopt && r->opt[i].v != r->val) i++;
        if (i == r->nopt) i = dir > 0 ? -1 : 0;
        return r->opt[((i + dir) % r->nopt + r->nopt) % r->nopt].v;
    }
    if (r->min == 0 && r->max == 1) return !r->val;
    int v = r->val + dir * step_of(r);
    return v < r->min ? r->min : v > r->max ? r->max : v;
}

static const char *game_text(const char *g) {
    static const char *const m[][2] = {{"running", "Frame gen running"}, {"paused", "Frame gen paused"}, {"unlocked", "Unlocked"},
        {"waiting-for-game", "Waiting for the game"}, {"starting", "Starting"}, {"stopped", "Stopped"}, {"left-alone", "Game left alone"}};
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) if (!strcmp(m[i][0], g)) return m[i][1];
    return g[0] ? g : "?";
}
static int web_off(void) {   // web=0 in FGNG's settings.txt: it runs, but its page is off
    char p[160], line[96]; int off = 0; snprintf(p, sizeof p, "%s/settings.txt", ng_dir());
    FILE *f = fopen(p, "r"); if (!f) return 0;
    while (fgets(line, sizeof line, f)) { char *l = line; while (*l == ' ' || *l == '\t') l++;
        if (!strncmp(l, "web", 3)) { l += 3; while (*l == ' ') l++; if (*l == '=') { l++; while (*l == ' ') l++; off = *l == '0'; } } }
    fclose(f); return off;
}
static int mvfg_on(void) {   // ps5-mvfg still runs: FGNG leaves the game alone while it does (its loader/life.c)
    static double t0 = -10; static int on;
    if (g_now - t0 >= 2) { t0 = g_now; on = fb_running("name auto-ps5-mvfg.elf; name ps5-mvfg.elf; lock /data/ps5-fg/state/auto.pid"); }
    return on;
}
// FruitBasket ended FGNG's loader (it serves the page) for Rest Mode with the game open: its part in the game runs on, and
// the loader is started again, and this file removed, once the game closes (sdk/runtime/host.c rest_leave, payload_once)
static int rested(void) {
#ifdef __linux__
    char p[160]; snprintf(p, sizeof p, "%s/rested", ng_dir()); return !access(p, F_OK);
#else
    return !access("/data/fruitbasket/apps/ps5_fgng/rested", F_OK);
#endif
}
static void show(void) {
    #define LB "~COLOR_PURPLE~"
    char live[240], t[64];
    struct stat st;
    if (stat(ng_dir(), &st)) snprintf(live, sizeof live, "~COLOR_VALUE_NEGATIVE~FGNG ISN'T ON THIS CONSOLE~s~~n~" LB "Send FGNG's .elf to port 9021, then start the game~s~");
    else if (!g_ok && g_st.auth < 0) snprintf(live, sizeof live, "~COLOR_VALUE_NEGATIVE~LOCKED FOR A MINUTE~s~~n~" LB "FGNG's page took too many wrong keys~s~");
    else if (!g_ok && web_off()) snprintf(live, sizeof live, "~COLOR_VALUE_NEGATIVE~NO ANSWER~s~~n~" LB "Turn on FGNG's settings page: web=1 in %s/settings.txt~s~", ng_dir());
    else if (!g_ok && rested()) snprintf(live, sizeof live, "~COLOR_VALUE_WARNING~SETTINGS PAUSED AFTER REST MODE~s~~n~" LB "Restart the game to change them~s~");
    else if (!g_ok) snprintf(live, sizeof live, "~COLOR_VALUE_NEGATIVE~FGNG ISN'T RUNNING~s~~n~" LB "Send FGNG's .elf to port 9021 to start it again~s~");
    else if (strcmp(g_st.game, "running") && mvfg_on())
        snprintf(live, sizeof live, "~COLOR_VALUE_NEGATIVE~PS5-MVFG IS STILL ON~s~~n~" LB "FGNG won't start with it. Turn it off in FruitBasket > Installed~s~");
    else if (!strcmp(g_st.game, "running") && g_st.fps[1] > 0)
        snprintf(live, sizeof live, "~COLOR_VALUE_WARNING~%d FPS~s~  " LB "FROM %d~s~~n~" LB "Frame gen running \xc2\xb7 FGNG %s~s~", (int)(g_st.fps[1] + 0.5), (int)(g_st.fps[0] + 0.5), g_st.version);
    else snprintf(live, sizeof live, "%s~n~" LB "FGNG %s~s~", game_text(g_st.game), g_st.version);
    #undef LB
    phone_text(0, live);
    int idx[MAXROWS], n = page_rows(idx);
    for (int k = 0; k < n; k++) {
        char v[256];
        if (idx[k] < 0) {   // a section's title, in caps
            int sec = -1 - idx[k]; upper(t, sizeof t, g_t.s[sec].title[0] ? g_t.s[sec].title : g_t.s[sec].id); clean(t);
            phone_list_row(0, k, g_shut[sec] ? K_SHUT : K_OPEN, t, ""); phone_list_value(0, k, 0);
            continue;
        }
        const struct ng_row *r = &g_t.r[idx[k]];
        snprintf(t, sizeof t, "%s", r->label[0] ? r->label : r->name); clean(t);
        if (r->nopt) {
            options_text(r, v, sizeof v);
            phone_list_row(0, k, K_CHOICE, t, v); phone_list_value(0, k, chosen(r));
        } else {
            const char *d = desc_of(r->name);
            size_t dl = strlen(d);
            int kind = is_switch(r) ? (!dl ? K_SWITCH : dl > LINE_SW ? K_SWITCH_D2 : K_SWITCH_D)
                                    : (!dl ? K_NUMBER : K_NUMBER_D);
            phone_list_row(0, k, kind, t, d); phone_list_value(0, k, r->val);
        }
    }
    phone_list_count(0, n);
}

void app_init(void) { phone_int(2, 0); refresh(); show(); }
void app_tick(double t) {
    g_now = t;
    if (g_blank_t && t >= g_blank_t) { g_blank_t = 0; show(); if (g_refocus) phone_list_focus(0, 0); }
    if (t >= g_next_t) { g_next_t = t + 1.0; refresh(); show(); }
}
void app_event(int ev) {
    static const int tab_ev[NPAGES] = {EV_NG_TAB0, EV_NG_TAB1, EV_NG_TAB2, EV_NG_TAB3};   // the tabs (one screen: layout.py TAB)
    if (ev == EV_NG_TABF) { g_ontab = 1; return; }
    int key = ev == PHONE_EV_TAB_L1 || ev == PHONE_EV_TAB_R1;
    if (key) ev = tab_ev[(g_page + (ev == PHONE_EV_TAB_R1 ? 1 : NPAGES - 1)) % NPAGES];   // L1 / R1: the tab before / after
    for (int k = 0; k < NPAGES; k++) if (ev == tab_ev[k]) { if (g_page != k) { g_page = k; g_focus = 0; phone_int(2, k); g_blank_t = g_now + 0.3; g_refocus = key && !g_ontab; show(); } return; }   // (Cross on a tab, or L1 / R1 there: the selector stays on the tabs)
    int idx[MAXROWS], n = page_rows(idx), i = PHONE_EV_ROW_OF(ev);
    if (!PHONE_EV_IS_ROW(ev) && !PHONE_EV_IS_ROW_LEFT(ev) && !PHONE_EV_IS_ROW_FOCUS(ev)) return;
    if (i >= n) return;
    if (PHONE_EV_IS_ROW_FOCUS(ev)) { g_focus = i; g_ontab = 0; return; }
    if (idx[i] < 0) {   // a title: Cross (or Left / Right) folds or opens its section
        g_shut[-1 - idx[i]] ^= 1; g_focus = i; show(); return;
    }
    struct ng_row *r = &g_t.r[idx[i]];
    int v = next_value(r, PHONE_EV_IS_ROW_LEFT(ev) ? -1 : 1);
    if (v == r->val) return;
    char path[160]; snprintf(path, sizeof path, "/api/set?k=%s&name=%s&value=%d", g_key, r->name, v);
    int was = r->val;
    if (ask("POST", path)) { if (!g_note[0] || g_now - g_note_t > 0.1) note("FGNG didn't take that change"); }
    else if (r->start) note("Saved. It takes effect at the game's next start.");
    phone_log("set %s %d -> %d (now %d)", r->name, was, v, r->val);
    show();
}
