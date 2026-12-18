#!/usr/bin/env python3
"""A stopped app keeps its icon on the home screen (host.c "stopped apps keep their icons"): kept when it stops, not a
running app, started by opening it, dropped when uninstalled, switched off or when phoned/no_stopped_icons appears, and
its place given to a running app when no slot is free. Runs host.c's section with a small app table. Run from the
repo root."""
import os, re, subprocess, sys, tempfile
s = open('sdk/runtime/host.c', encoding='utf-8').read()
i = s.index('// ---- stopped apps keep their icons ----'); sec = s[i:s.index('\n}\n', s.index('static void ghost_tick(', i)) + 3]
assert re.search(r'static void app_drop\(int k, const char \*why\) \{\n    struct app \*a = &A\[k\]; if \(!a->used\) return;\n    if \(!strcmp\(why, "stopped"\) && ghost_keep\(a, k\)\) return;', s), 'app_drop: a stopped app is kept'
assert 'n += A[k].used && !A[k].ghost;' in s, 'apps_used: kept icons are not running apps'
assert 'if (A[k].used && !A[k].ghost) n += snprintf' in s, 'phoned/apps: the store sees a kept icon as stopped'
assert 'if (k >= max) k = ghost_evict(max, slug);' in s, 'cap_slot: a running app takes a kept icon\'s place'
assert 'A[k].used && !A[k].ghost && !g_stage[k].used && t - A[k].heard > PH_TIMEOUT' in s, 'no heartbeat expected from a kept icon'
assert 'struct app *a = app_run(e->d_name);' in s, 'apps_launch: a kept icon is not running (it gets launched)'
assert re.search(r'if \(a && a->ghost && !\(stg && stg->used\)\) \{[^}]*cap_admit\(apps_used\(\)', s), 'a kept icon started again: the limit applies'
d = tempfile.mkdtemp()
c = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#define APPS "%(d)s/apps"
#define PDIR "%(d)s/phoned"
#define FB_APPS APPS
#define APP_FB "fruitbasket"
#define NAPPS 4
#define L(...) (printf(__VA_ARGS__), putchar('\n'))
struct pic { int x; };
struct ring { int x; };
static struct app { int used, ready, shown, ghost, close_exit, card, flip, npics; double left, idle, waiting; unsigned token; char slug[24];
    unsigned char *screen; struct pic pic[2]; int live_picture, live_page, live_visible, live_pad, live_options; } A[NAPPS], g_stage[NAPPS];
static int g_active = -1, g_inapp, g_appsdirty, g_capdirty, g_stopped[NAPPS], g_drops;
static unsigned char scr[4];
static double g_t;
static void launch_note(const char *slug, int stopped) { for (int k = 0; k < NAPPS; k++) if (!strcmp(A[k].slug, slug)) g_stopped[k] = stopped; }
static void stage_free(struct app *s) { memset(s, 0, sizeof *s); }
static struct ring *live_ring(const struct pic *p) { (void)p; return NULL; }
static void live_end(struct ring *r, const char *w) { (void)r; (void)w; }
static void live_page_restore(struct pic *p) { (void)p; }
static void card_update(void) {}
static int ghost_keep(struct app *a, int k);
static void app_drop(int k, const char *why) {   /* host.c's first lines, then gone */
    struct app *a = &A[k]; if (!a->used) return;
    if (!strcmp(why, "stopped") && ghost_keep(a, k)) return;
    launch_note(a->slug, !strcmp(why, "stopped")); memset(a, 0, sizeof *a); g_drops++;
}
%(sec)s
static void put(const char *slug, const char *f) { char p[256]; snprintf(p, sizeof p, APPS "/%%s", slug); mkdir(p, 0777); snprintf(p, sizeof p, APPS "/%%s/%%s", slug, f); FILE *x = fopen(p, "w"); assert(x); fclose(x); }
static int has(const char *slug, const char *f) { char p[256]; struct stat st; snprintf(p, sizeof p, APPS "/%%s/%%s", slug, f); return !stat(p, &st); }
static void rm(const char *slug, const char *f) { char p[256]; snprintf(p, sizeof p, APPS "/%%s/%%s", slug, f); unlink(p); }
static void add(int k, const char *slug) { memset(&A[k], 0, sizeof A[k]); A[k].used = A[k].ready = 1; strcpy(A[k].slug, slug); A[k].screen = scr; A[k].token = 7; A[k].close_exit = 1; A[k].card = 1; put(slug, "app.elf"); }
static void tick(void) { g_t += 1.5; ghost_tick(g_t); }
int main(void) {
    mkdir("%(d)s/apps", 0777); mkdir("%(d)s/phoned", 0777);
    add(0, "fruitbasket"); add(1, "gullybird"); add(2, "fruitscape"); add(3, "digamma");
    /* stopped: kept, not running, nothing of the old run left */
    app_drop(1, "stopped"); assert(A[1].used && A[1].ghost == 1 && g_stopped[1] && !A[1].token && !A[1].close_exit && !A[1].card && g_drops == 0);
    app_drop(1, "stopped"); assert(A[1].used && A[1].ghost && g_drops == 0);          /* (said again: still kept) */
    /* other ways out are not kept: no heartbeat, the store itself, a screen that never arrived */
    app_drop(3, "no heartbeat"); assert(!A[3].used && g_drops == 1);
    app_drop(0, "stopped"); assert(!A[0].used && g_drops == 2);                         /* the store */
    add(3, "digamma"); A[3].ready = 0; app_drop(3, "stopped"); assert(!A[3].used && g_drops == 3);
    /* opened from the home screen: its start trigger, once */
    tick(); assert(!has("gullybird", "start"));
    A[1].shown = 1; tick(); assert(has("gullybird", "start") && A[1].ghost == 2);
    rm("gullybird", "start"); tick(); assert(!has("gullybird", "start"));
    A[1].shown = 0;
    /* no slot free: a kept icon gives its place, never the one on screen */
    add(0, "fruitbasket"); add(3, "digamma"); app_drop(2, "stopped"); assert(A[2].ghost);
    A[1].shown = 1; assert(ghost_evict(NAPPS, "new") == 2 && !A[2].used && g_stopped[2] == 1);   /* (still stopped: not relaunched) */
    assert(ghost_evict(NAPPS, "new") == -1);                                            /* the shown one stays */
    A[1].shown = 0; g_active = 1; g_inapp = 1; assert(ghost_evict(NAPPS, "new") == -1); g_inapp = 0;   /* the player is in it */
    assert(ghost_evict(NAPPS, "new") == 1 && !A[1].used); g_active = -1;   /* only the last one opened, back on the home screen: its place goes */
    /* uninstalled, switched off, or turned off: the icon goes */
    rm("gullybird", "app.elf"); tick(); assert(!A[1].used);
    add(1, "gullybird"); app_drop(1, "stopped"); put("gullybird", "disabled"); tick(); assert(!A[1].used); rm("gullybird", "disabled");
    add(1, "gullybird"); app_drop(1, "stopped"); assert(A[1].ghost);
    FILE *f = fopen(PDIR "/no_stopped_icons", "w"); fclose(f); tick(); assert(!A[1].used);
    add(1, "gullybird"); app_drop(1, "stopped"); assert(!A[1].used);                    /* (and none kept while it's there) */
    puts("stopped icons: ok"); return 0;
}
''' % {'d': d, 'sec': sec}
src = os.path.join(d, 't.c'); open(src, 'w').write(c)
subprocess.check_call(['cc', '-std=c11', '-Wall', '-Wno-unused-function', '-o', os.path.join(d, 't'), src])
sys.exit(subprocess.call([os.path.join(d, 't')]))
