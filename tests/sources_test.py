#!/usr/bin/env python3
"""FruitBasket's sources.txt parser (apps/fruitbasket/app.c add_source), compiled from the real source: blank and
CRLF lines, whitespace, comments and lines with an empty scheme or host are skipped (a blank line used to crash it).
Run from the repo root: python3 tests/sources_test.py"""
import os, subprocess, sys
a = open('apps/fruitbasket/app.c').read()
parser = a[a.index('// ---- sources ----'):a.index('static void load_sources(void)')]
src = [l for l in a.splitlines() if l.startswith('struct src ')][0]
os.makedirs('tests/build', exist_ok=True)
open('tests/build/sources_test.c', 'w').write(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#define MAXSRC 8
''' + src + r'''
static struct src g_src[MAXSRC]; static int g_nsrc;
static void copy(char *d, size_t n, const char *s) { snprintf(d, n, "%s", s); }
''' + parser + r'''
static void reset(void) { g_nsrc = 0; memset(g_src, 0, sizeof g_src); }
static void none(const char *l) { reset(); add_source(l); if (g_nsrc) { printf("FAIL: kept [%s] as %s\n", l, g_src[0].url); assert(0); } }
static void one(const char *l, const char *url, const char *shown) {
    reset(); add_source(l);
    if (g_nsrc != 1 || strcmp(g_src[0].url, url) || strcmp(g_src[0].shown, shown)) {
        printf("FAIL: [%s] -> %d [%s] [%s]\n", l, g_nsrc, g_nsrc ? g_src[0].url : "", g_nsrc ? g_src[0].shown : ""); assert(0); }
}
int main(void) {
    const char *skip[] = { "", "\n", "\r\n", "\r", " \t\n", " \t\r\n", "\t \r", "# comment\n", "  # c\r\n",
                           "://\n", "://example.com\n", "https://\n", "https://\r\n", "https:// \n", "https:///\n",
                           "https:////x\n", "/\n", "///\r\n", "http://\t/\n" };
    for (size_t i = 0; i < sizeof skip / sizeof *skip; i++) none(skip[i]);
    one("example.com/repo\n", "https://example.com/repo/", "example.com/repo");
    one("  example.com/repo/ \r\n", "https://example.com/repo/", "example.com/repo");
    one("http://host:8080/r//\r\n", "http://host:8080/r/", "host:8080/r");
    one("https://h\n", "https://h/", "h");
    one("https://github.com/u/r.git\r\n", "https://raw.githubusercontent.com/u/r/HEAD/", "github.com/u/r.git");
    one("github.com/u/r/tree/dev/\n", "https://raw.githubusercontent.com/u/r/dev/", "github.com/u/r/tree/dev");
    // duplicates and the limit
    reset(); add_source("a.com\n"); add_source("https://a.com/\r\n"); add_source("\n"); assert(g_nsrc == 1);
    reset(); char b[32]; for (int i = 0; i < 20; i++) { snprintf(b, sizeof b, "h%d.com\n", i); add_source(b); } assert(g_nsrc == MAXSRC);
    // a sources.txt with blank / CRLF lines between real ones (load_sources feeds fgets lines)
    reset(); const char *file[] = { "# FruitBasket sources\n", "\n", "one.com\r\n", "\r\n", "   \n", "two.com/x/\n" };
    for (size_t i = 0; i < 6; i++) add_source(file[i]);
    assert(g_nsrc == 2 && !strcmp(g_src[0].url, "https://one.com/") && !strcmp(g_src[1].url, "https://two.com/x/"));
    // a line longer than url[] does not overflow
    char longl[400]; memset(longl, 'a', sizeof longl - 2); longl[sizeof longl - 2] = '\n'; longl[sizeof longl - 1] = 0;
    reset(); add_source(longl); assert(g_nsrc == 1 && strlen(g_src[0].url) < sizeof g_src[0].url);
    puts("sources: ok"); return 0;
}
''')
subprocess.check_call(['cc', '-O1', '-g', '-Wall', '-Werror', '-Wno-unused-function', '-Wno-format-truncation', '-fsanitize=address,undefined',
                       '-o', 'tests/build/sources_test', 'tests/build/sources_test.c'])
sys.exit(subprocess.call(['tests/build/sources_test']))
