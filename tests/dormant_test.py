"""More apps installed than run at once: stopped (dormant) apps, the store's Start / Stop, and App(close_on_exit=True).

Checks the pure rules in sdk/runtime/capacity.h with a C harness, then how host.c, client.c, the SDK's layout tools and
the store use them (by text, as capacity_test.py does: host.c and client.c only build for the PS5).

Usage: python tests/dormant_test.py [--cc clang]
No game files, PS5 calls or game addresses are used. Temporary files go to $TMPDIR.
"""
import argparse
import contextlib
import io
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

p = argparse.ArgumentParser()
p.add_argument('--cc', default=os.environ.get('CC', 'clang'))
args = p.parse_args()
root = Path(__file__).resolve().parents[1]
rt = root / 'sdk/runtime'
sys.path.insert(0, str(root / 'sdk/layout'))

harness = r'''
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include "proto.h"
#include "capacity.h"

int main(void) {
    /* flags2 sits in what was padding: the registration's layout is unchanged for older hosts and clients */
    assert(offsetof(struct ph_reg, flags2) == offsetof(struct ph_reg, nev_ext) + 1);
    assert(offsetof(struct ph_reg, ev_ext) == offsetof(struct ph_reg, nev_ext) + 4);
    assert(offsetof(struct ph_reg, version) == offsetof(struct ph_reg, ev_ext) + 4 * (PH_MAXEV_ALL - PH_MAXEV));

    /* the player left: was on screen, now not, the phone still out and seen by this phoned */
    assert(cap_user_left(1, 0, 0, 1, 1, 1));   /* Circle back to the home grid */
    assert(cap_user_left(1, 0, 1, 0, 1, 1));   /* straight into another app (the card's Triangle) */
    assert(!cap_user_left(1, 0, 1, 1, 0, 1));  /* the phone put away from inside the app */
    assert(!cap_user_left(1, 0, 0, 1, 0, 1));  /* the phone put away, the home grid on its way out */
    assert(!cap_user_left(1, 0, 0, 1, 1, 0));  /* a phone this phoned hasn't seen open (a takeover) */
    assert(!cap_user_left(0, 0, 0, 1, 1, 1));  /* a new registration, a reset, a re-registration: never shown */
    assert(!cap_user_left(1, 1, 1, 1, 1, 1));  /* still on screen */
    assert(!cap_user_left(0, 1, 1, 1, 1, 1));  /* opened */

    /* closing waits CAP_CLOSE_S; back on screen or the phone away cancels it */
    double left = 0;
    assert(!cap_close_due(&left, 0, 1, 5));    /* not armed */
    left = 10;
    assert(!cap_close_due(&left, 0, 1, 11) && left == 10);
    assert(!cap_close_due(&left, 1, 1, 11.5) && left == 0);   /* a page load's bounce, or opened again */
    assert(!cap_close_due(&left, 0, 1, 20));
    left = 20;
    assert(!cap_close_due(&left, 0, 0, 21) && left == 0);     /* the phone put away: it keeps running */
    assert(!cap_close_due(&left, 0, 1, 30));
    left = 30;
    assert(cap_close_due(&left, 0, 1, 30 + CAP_CLOSE_S) && left == 0);   /* once */
    assert(!cap_close_due(&left, 0, 1, 40));

    /* ... then only for an app waiting for a slot: idle until one waits, the longest idle first, CAP_IDLE_GAP apart */
    assert(!cap_idle_close(0, 0, 1, -100, 50));      /* not idle (never left, or opened again) */
    assert(!cap_idle_close(40, 0, 0, -100, 50));     /* idle, nobody waiting: keeps running */
    assert(cap_idle_close(40, 0, 1, -100, 50));      /* an app waits: closes */
    assert(!cap_idle_close(40, 1, 1, -100, 50));     /* on screen again */
    assert(!cap_idle_close(40, 0, 1, 48, 50));       /* another one just closed: the waiting app takes that slot first */
    assert(cap_idle_close(40, 0, 1, 50 - CAP_IDLE_GAP, 50));

    /* the store's Start / Stop */
    assert(cap_run_action(1, 0, 1, "", 1) == CAP_RUN_STOP);
    assert(cap_run_action(1, 0, 1, "hidden", 1) == CAP_RUN_STOP);      /* running, no place on the home screen */
    assert(cap_run_action(1, 0, 0, "stopped", 1) == CAP_RUN_START);
    assert(cap_run_action(1, 0, 0, "failed", 1) == CAP_RUN_START);
    assert(cap_run_action(1, 0, 0, "waiting", 1) == CAP_RUN_NONE);     /* it starts by itself once there's room */
    assert(cap_run_action(1, 0, 0, "refused", 1) == CAP_RUN_NONE);
    assert(cap_run_action(1, 0, 0, "", 1) == CAP_RUN_NONE);            /* starting */
    assert(cap_run_action(1, 0, 0, NULL, 1) == CAP_RUN_NONE);
    assert(cap_run_action(1, 1, 1, "", 1) == CAP_RUN_NONE);            /* never the store */
    assert(cap_run_action(1, 1, 0, "stopped", 1) == CAP_RUN_NONE);
    assert(cap_run_action(0, 0, 1, "", 1) == CAP_RUN_NONE);            /* payloads, phoned, sent apps */
    assert(cap_run_action(1, 0, 1, "", 0) == CAP_RUN_NONE);            /* an older phoned: neither */
    assert(cap_run_action(1, 0, 0, "stopped", 0) == CAP_RUN_NONE);

    /* "stopped" in phoned/capacity, and what the store reads back */
    struct cap_limit l = {8, CAP_WHY_SETTING};
    struct cap_note n[2] = {{"gullybird", "stopped", CAP_WHY_NONE}, {"hello", "waiting", CAP_WHY_FULL}};
    char b[CAP_STATUS_MAX], st[8], why[16], wl[16]; int lim;
    cap_status(b, sizeof b, &l, 8, 0, 4, n, 2);
    assert(cap_status_app(b, "gullybird", st, why, &lim, wl) && !strcmp(st, "stopped") && !strcmp(why, "none") && lim == 8);
    assert(cap_status_app(b, "hello", st, why, NULL, NULL) && !strcmp(st, "waiting") && !strcmp(why, "full"));
    puts("ok");
    return 0;
}
'''

scratch = os.environ.get('TMPDIR') or str(Path.home() / '.cache' / 'tmp')
os.makedirs(scratch, exist_ok=True)
with tempfile.TemporaryDirectory(dir=scratch) as d:
    src, exe = Path(d) / 'dormant.c', Path(d) / 'dormant'
    src.write_text(harness)
    r = subprocess.run([args.cc, '-std=c11', '-Wall', '-Werror', '-Wno-unused-function', '-I', str(rt), '-o', str(exe), str(src)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    r = subprocess.run([str(exe)], capture_output=True, text=True)
    assert r.returncode == 0 and r.stdout.strip() == 'ok', r.stdout + r.stderr

# ---- host.c ----
host = (rt / 'host.c').read_text()

# Start and the stopped list, run: host.c's launch table and launch_wake / launch_dormant against a folder of apps
def cut(a, b): i = host.index(a); return host[i:host.index(b, i)]
launch = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "capacity.h"
@UTIL@
#define FB_APPS APPS
#define APP_FB "fruitbasket"
#define L(...) (printf(__VA_ARGS__), putchar('\n'))
static const char *g_running;   /* the one registered app */
static int *app_find(const char *slug) { static int a; return g_running && !strcmp(slug, g_running) ? &a : NULL; }
#define app_run app_find   /* (no kept icons here: running = registered) */
@TABLE@
@WAKE@
static void put(const char *slug, const char *file, const char *text) {
    char p[256]; snprintf(p, sizeof p, APPS "/%s", slug); mkdir(p, 0777);
    snprintf(p, sizeof p, APPS "/%s/%s", slug, file); FILE *f = fopen(p, "w"); assert(f); fputs(text, f); fclose(f);
}
static int has(const char *slug, const char *file) { char p[256]; struct stat st; snprintf(p, sizeof p, APPS "/%s/%s", slug, file); return !stat(p, &st); }
static struct launch *ln(const char *slug) { for (int i = 0; i < 32; i++) if (!strcmp(g_ln[i].slug, slug)) return &g_ln[i]; return NULL; }
static struct launch *add(const char *slug, int stopped, int tries) {
    for (int i = 0; i < 32; i++) if (!g_ln[i].slug[0]) { strcpy(g_ln[i].slug, slug); g_ln[i].stopped = stopped; g_ln[i].tries = tries; g_ln[i].last = 99; return &g_ln[i]; }
    return NULL;
}
static int listed(struct cap_note *n, int c, const char *slug) { for (int i = 0; i < c; i++) if (!strcmp(n[i].slug, slug)) return !strcmp(n[i].state, "stopped"); return 0; }
int main(void) {
    put("menu", "app.elf", "x"); put("menu", "app.json", "{\"name\": \"Menu\"}"); add("menu", 1, 0);           /* stopped (closed on exit) */
    put("radio", "app.elf", "x"); put("radio", "app.json", "{\"kind\": \"payload\"}"); add("radio", 1, 1);  /* a payload */
    put("gone", "app.json", "{}"); add("gone", 1, 0);                                                       /* uninstalled */
    put("off", "app.elf", "x"); put("off", "disabled", ""); add("off", 1, 0);                               /* switched off */
    put("live", "app.elf", "x"); add("live", 1, 0); g_running = "live";                                     /* running again */
    put("fruitbasket", "app.elf", "x"); add("fruitbasket", 1, 0);                                           /* the store */
    put("broke", "app.elf", "x"); put("broke", "app.json", "{}"); add("broke", 0, LAUNCH_TRIES);            /* gave up */
    put("idle", "app.elf", "x"); put("idle", "app.json", "{}"); add("idle", 0, 1);                          /* starting */
    struct cap_note n[64]; int c = launch_dormant(n, 64);
    assert(c == 1 && listed(n, c, "menu"));
    assert(launch_dormant(n, 0) == 0);

    launch_wake();   /* no start files: nothing changes */
    assert(ln("menu")->stopped && ln("broke")->tries == LAUNCH_TRIES);

    put("menu", "start", ""); put("radio", "start", ""); put("broke", "start", ""); put("idle", "start", "");
    launch_wake();
    assert(!ln("menu")->stopped && ln("menu")->tries == 0 && ln("menu")->last == 0);     /* launched at the next pass */
    assert(!ln("broke")->stopped && ln("broke")->tries == 0 && ln("broke")->last == 0);  /* tried again */
    assert(ln("radio")->stopped && ln("radio")->tries == 1);                             /* payloads: apps_launch's own */
    assert(ln("idle")->tries == 1 && ln("idle")->last == 99);                            /* already on its way */
    assert(has("menu", "start") && has("radio", "start"));                               /* apps_launch removes them */
    assert(launch_dormant(n, 64) == 0);
    puts("ok");
    return 0;
}
"""
with tempfile.TemporaryDirectory(dir=scratch) as d:
    apps = Path(d) / 'apps'; apps.mkdir()
    util = (rt / 'fbutil.h').read_text()   # (its json and file readers: the rest of fbutil.h is PS5-only)
    util = util[util.index('static void fb_json_str'):util.index('// the console\'s boot time')]
    c = launch.replace('@UTIL@', util).replace('@TABLE@', cut('#define LAUNCH_TRIES', 'static int launch_failures')) \
              .replace('@WAKE@', cut("// FruitBasket's Start (0.3.0)", '\n// ---- '))
    src, exe = Path(d) / 'launch.c', Path(d) / 'launch'
    src.write_text(c)
    r = subprocess.run([args.cc, '-std=gnu11', '-Wall', '-Werror', '-Wno-unused-function', '-DAPPS="%s"' % apps, '-I', str(rt), '-o', str(exe), str(src)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    r = subprocess.run([str(exe)], capture_output=True, text=True)
    assert r.returncode == 0 and r.stdout.strip().endswith('ok'), r.stdout + r.stderr
code = re.sub(r'//[^\n]*', '', host)
reg = re.search(r'a->close_exit = (n >= [^;]+);', code)
assert reg, 'host.c: close_exit is set from the registration'
assert 'offsetof(struct ph_reg, version)' in reg.group(1) and 'PH_REG2_CLOSE_ON_EXIT' in reg.group(1) and 'APP_FB' in reg.group(1), \
    'close_exit: only from a registration that carries flags2, and never for the store'
assert re.search(r'if \(a->close_exit\) close_tick\(a, was, s, g_active == k\);', code), 'shown_tick: only opted-in apps are closed'
ct = re.search(r'static void close_tick\(.*?\n}\n', code, re.S).group(0)
assert 'cap_user_left(was, s, g_inapp, active, live(), g_phoneseen)' in ct and 'cap_close_due(&a->left, s, live(), t)' in ct
assert ct.index('cap_close_due') < ct.index('close_now('), 'close_tick: closed only once the close is due'
assert ct.index('cap_waiting(t)') < ct.index('close_now('), 'close_tick: closed only for an app waiting for a slot'
cn = re.search(r'static void close_now\(.*?\n}\n', code, re.S).group(0)
it = re.search(r'static void idle_tick\(.*?\n}\n', code, re.S).group(0)
assert '"/%s/stop"' in cn and 'cap_idle_close(' in it and 'close_now(' in it and 'a->close_exit' in it, 'idle_tick: an idle close_on_exit app closes once an app waits'
# nothing else stops a phone app: the stop files phoned writes are the store's own restart, payloads and too-old apps
assert len(re.findall(r'"/%s/stop"', code)) == len(re.findall(r'"/%s/stop"', code.replace(cn, ''))) + 1
assert 'nn += launch_dormant(n + nn, 64 - nn);' in code, 'cap_write: stopped apps go to phoned/capacity'
dormant = re.search(r'static int launch_dormant\(struct cap_note \*n, int max\) \{.*?\n}\n', code, re.S).group(0)
for want in ('g_ln[i].stopped', '!app_run(g_ln[i].slug)', 'strcmp(g_ln[i].slug, APP_FB)', '/app.elf', '/disabled', '"payload"', '"stopped"'):
    assert want in dormant, 'launch_dormant: ' + want
wake = re.search(r'static void launch_wake\(void\) \{.*?\n}\n', code, re.S).group(0)
assert '/start' in wake and '"payload"' in wake and 'l->stopped = 0; l->tries = 0; l->last = 0;' in wake
assert 'unlink' not in wake, 'launch_wake leaves <dir>/start to apps_launch (payloads use it too)'
assert 'launch_wake(); apps_launch(t);' in code, 'Start is seen before the launch pass'
assert re.search(r'"/version", PHONED_VERSION " [^"]*\bstart\\n"', code), 'phoned/version says "start"'

# ---- client.c, phone.h ----
client = re.sub(r'[ \t]*//[^\n]*', '', (rt / 'client.c').read_text())
assert re.search(r'#ifndef PHONE_CLOSE_ON_EXIT\b.*?#ifdef APP_CLOSE_ON_EXIT\s+#define PHONE_CLOSE_ON_EXIT APP_CLOSE_ON_EXIT\s+#else\s+#define PHONE_CLOSE_ON_EXIT 0', client, re.S)
assert 'if (PHONE_CLOSE_ON_EXIT) m.flags2 |= PH_REG2_CLOSE_ON_EXIT;' in client
assert client.index('#include "app_gen.h"') < client.index('#ifndef PHONE_CLOSE_ON_EXIT'), 'app_gen.h first (APP_CLOSE_ON_EXIT)'
assert 'close_on_exit' in (rt / 'phone.h').read_text()

# ---- App(close_on_exit=...) -> app_gen.h ----
from phonekit import App, ui
for registry in (ui.EVENTS, ui.LINKS, ui.EXT, ui.ROWS, ui.PAGE_MAP): registry.clear()
with tempfile.TemporaryDirectory(dir=scratch) as d, contextlib.redirect_stdout(io.StringIO()):
    for on in (False, True):
        kw = {'close_on_exit': True} if on else {}
        app = App('Closes', 'closes', 'APP_ICON_CONTACTS_SMALL', **kw)
        app.screen(lambda: ui.stack('Home', [ui.label('Hi')]))
        out = Path(d) / str(on)
        app.build(out)
        assert '#define APP_CLOSE_ON_EXIT %d ' % on in (out / 'app_gen.h').read_text()
        for registry in (ui.EVENTS, ui.LINKS, ui.EXT, ui.ROWS, ui.PAGE_MAP): registry.clear()
try:
    App('FruitBasket', 'fruitbasket', 'APP_ICON_CRYPTO_SMALL', close_on_exit=True)
    raise SystemExit('the store took close_on_exit')
except AssertionError:
    pass

# only the MVFG menu opts in here (apps/mvfg_main builds the same layout)
for lay in sorted((root / 'apps').glob('*/layout.py')):
    t = re.sub(r'#[^\n]*', '', lay.read_text())
    assert ('close_on_exit=True' in t) == (lay.parent.name in ('mvfg', 'fgng')), lay

# ---- the store ----
store = re.sub(r'//[^\n]*', '', (root / 'apps/fruitbasket/app.c').read_text())
ra = re.search(r'static int run_action\(const char \*slug\) \{.*?\n}\n', store, re.S).group(0)
for want in ('host_start()', 'in->payload', 'in->sent', '"phoned"', 'APP_SLUG', 'g_rm', 'job_pct(slug)', 'cap_registered', 'cap_run_action('):
    assert want in ra, 'run_action: ' + want
rb = re.search(r'static void run_button\(void\) \{.*?\n}\n', store, re.S).group(0)
assert 'CAP_RUN_START ? "start" : "stop"' in rb and 'CAP_RUN_NONE' in rb
assert 'case EV_FB_RUN: run_button();' in store
assert 'phone_int(4, run_action(g_sel))' in store, 'page 4: INT(4) says Start / Stop'
assert '"stopped"' in re.search(r'static const char \*cap_text\(.*?\n}\n', store, re.S).group(0)
lay = (root / 'apps/fruitbasket/layout.py').read_text()
assert "event('FB_RUN')" in lay and "bind_if('Visible', RUN, 0, op='GREATER')" in lay and "enabled_if((RUN, 0, 'GREATER'))" in lay
print('dormant: ok')
