#!/usr/bin/env python3
"""Repo Replaces (FruitBasket 0.3.6), compiled from apps/fruitbasket/app.c: the field is read from Packages, an
installed app no list has any more gets the app that Replaces it as its update (best, newer_pkg), its own package
wins while a list still has it, and a newer build of the same app is still an update.
Run from the repo root: python3 tests/replaces_test.py"""
import os, subprocess, sys
a = open('apps/fruitbasket/app.c').read()
def part(start, end): return a[a.index(start):a.index(end)]
pkg = [l for l in a.splitlines() if l.startswith('struct pkg {')][0]
inst = [l for l in a.splitlines() if l.startswith('struct inst {')][0]
parse = part('static int field(const char *line', 'static char *slurp(')
hasdep = part('static int has_dep(', '// ---- the lists ----')
best = part('static int newer_pkg(', 'static int by_date(')
os.makedirs('tests/build', exist_ok=True)
open('tests/build/replaces_test.c', 'w').write(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define MAXPKG 16
static int vercmp(const char *a, const char *b) { return strcmp(a, b); }
''' + pkg + '\n' + inst + r'''
static void copy(char *d, size_t n, const char *s) { snprintf(d, n, "%s", s); }
static struct pkg g_view[MAXPKG]; static int g_nview;
''' + parse + hasdep + best + r'''
int main(void) {
    char text[] = "Package: fgng\nName: FGNG\nVersion: 1.0.0\nFilename: apps/fgng/x.elf\nDepends: ps5_fgng\nReplaces: mvfg, old_one\nHost: 0.3.6\n\n"
                  "Package: other\nName: Other\nVersion: 0.2\nFilename: apps/other/x.elf\n";
    g_nview = parse_packages(text, 0, g_view, MAXPKG);
    assert(g_nview == 2 && !strcmp(g_view[0].replaces, "mvfg, old_one") && !g_view[1].replaces[0]);
    assert(!strcmp(g_view[0].host, "0.3.6") && !g_view[1].host[0]);                     // Host: the FruitBasket it needs
    const struct pkg *p = best("mvfg"); assert(p && !strcmp(p->slug, "fgng"));        // replaced: FGNG is its update
    assert(best("old_one") == p && !best("mvf") && !best("missing"));
    struct inst in; memset(&in, 0, sizeof in); copy(in.slug, sizeof in.slug, "mvfg"); copy(in.version, sizeof in.version, "9.9");
    assert(newer_pkg(p, &in));                                                         // (whatever the versions)
    copy(in.slug, sizeof in.slug, "other"); copy(in.version, sizeof in.version, "0.2");
    assert(!newer_pkg(best("other"), &in));
    copy(in.version, sizeof in.version, "0.1"); assert(newer_pkg(best("other"), &in));
    char again[] = "Package: mvfg\nName: MVFG\nVersion: 0.1.1\nFilename: apps/mvfg/x.elf\n";   // its own entry wins while a list has it
    g_nview += parse_packages(again, 0, g_view + g_nview, MAXPKG - g_nview);
    assert(!strcmp(best("mvfg")->slug, "mvfg"));
    puts("replaces: ok"); return 0;
}
''')
r = subprocess.run(['cc', '-Wall', '-Werror', '-Wno-unused-function', '-o', 'tests/build/replaces_test', 'tests/build/replaces_test.c'])
if r.returncode: sys.exit(r.returncode)
sys.exit(subprocess.run(['tests/build/replaces_test']).returncode)
