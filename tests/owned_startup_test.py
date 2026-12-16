#!/usr/bin/env python3
"""phoned's startup package work in the experimental owned portrait build (FB_OWNED_PORTRAIT) against the normal one.
host.c's store_ensure, audiod_ensure and cleanup_once cut out and run on a fake /data/fruitbasket, built twice:
1. normal: as before (a missing or older FruitBasket app installed + "pending", audiod installed or replaced, the
   one-time cleanup run and "cleaned" written).
2. -DFB_OWNED_PORTRAIT: nothing under the fake root changes (names, bytes, mtimes, no new folders), what is installed
   is said in the log.
3. Static: the guards hold only the read-only report and a return; the helper writes nothing; main still hands over to
   a newer installed phoned and loads the crash guard before any of it, outside any guard.
Run from the repo root: python3 tests/owned_startup_test.py (clang)"""
import hashlib, os, re, subprocess, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / 'sdk/runtime'
host = (RT / 'host.c').read_text()
fbu = (RT / 'fbutil.h').read_text()


def cut(src, a, b):
    i = src.index(a); return src[i:src.index(b, i)]


helpers = cut(fbu, 'static int fb_vercmp(', '// the console\'s boot time') + cut(fbu, 'static int fb_put(', '// A payload already running') \
    + cut(fbu, 'static long fb_stamp_time(', '\n}\n') + '\n}\n'
store = cut(host, 'static void sha_hex(', "\n// App audio's mixer")
audiod = cut(host, 'static void audiod_ensure(void) {', '\n// Until phone dismissal')
cleanup = cut(host, '// First run of a new version:', 'int main(void) {')


def blob(name, b):
    return '#define %s_SIZE %d\nstatic const uint8_t %s[%d] = {%s};\n' % (name, len(b), name, len(b) + 1, ','.join(str(x) for x in b + b'\0'))


STORE_ELF = b'\x7fELF' + b'store build 2' * 8
AUDIOD_ELF = b'\x7fELF' + b'audiod build 2' * 8
STORE_JSON = b'{\n "name": "FruitBasket",\n "version": "9.9.9"\n}\n'
AUDIOD_JSON = b'{\n "name": "audiod",\n "version": "9.9.9"\n}\n'


def harness(root):
    return '''#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "sha256.h"
#define FB_VERSION "9.9.9"
#define PDIR "%s/phoned"
#define FB_APPS "%s/apps"
#define CLEANED PDIR "/cleaned"
static int g_logsync = 1;
#define L(...) (printf(__VA_ARGS__), printf("\\n"))
%s
%s%s%s%s
%s
%s
%s
int main(void) { cleanup_once(); store_ensure(); audiod_ensure(); return g_logsync && 0; }
''' % (root, root, helpers, blob('STORE_ELF', STORE_ELF), blob('STORE_JSON', STORE_JSON), blob('AUDIOD_ELF', AUDIOD_ELF),
       blob('AUDIOD_JSON', AUDIOD_JSON), store, audiod, cleanup.replace('#define CLEANED PDIR "/cleaned"\n', ''))


def snapshot(root):
    out = {}
    for d, dirs, files in os.walk(root):
        for n in dirs: out[os.path.relpath(os.path.join(d, n), root) + '/'] = None
        for n in files:
            p = os.path.join(d, n); st = os.stat(p)
            out[os.path.relpath(p, root)] = (hashlib.sha256(open(p, 'rb').read()).hexdigest(), st.st_mtime_ns)
    return out


def populate(root, fresh):
    def put(rel, b=b'', age=0):
        p = os.path.join(root, rel); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(b)
        if age: t = os.stat(p).st_mtime - age; os.utime(p, (t, t))
    put('phoned/phoned.log', b'log')
    if fresh: os.makedirs(os.path.join(root, 'apps'), exist_ok=True); return
    put('phoned/codetest.log', b'old')                                                  # a test leftover (cleanup)
    put('phoned/logsync')
    put('apps/listdemo/listdemo.log'); put('apps/listdemo/owner')                       # a gone app's run files (cleanup)
    put('apps/digamma/app.elf', b'\x7fELFx'); put('apps/digamma/.app.elf.tmp', age=3600)  # an old temp file (cleanup)
    put('apps/fruitbasket/app.elf', b'\x7fELF' + b'store build 1' * 8)                  # an older FruitBasket app
    put('apps/fruitbasket/app.json', b'{\n "version": "9.9.8"\n}\n')
    put('apps/audiod/app.elf', b'\x7fELF' + b'audiod build 1' * 8)                      # another audiod build
    put('apps/audiod/app.json', b'{\n "version": "9.9.9"\n}\n')


with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
    out = Path(temp)
    bins = {}
    for mode, defs in (('normal', []), ('owned', ['-DFB_OWNED_PORTRAIT'])):
        for case in ('fresh', 'old'):
            root = out / ('%s-%s.root' % (mode, case))
            src = out / ('%s-%s.c' % (mode, case)); src.write_text(harness(root))
            exe = out / ('%s-%s' % (mode, case))
            subprocess.run(['clang', '-std=gnu11', '-O1', '-Wall', '-Werror', '-Wno-unused-function', '-I' + str(RT)] + defs + ['-o', exe, src], check=True)
            bins[mode, case] = (exe, root)

    def run(mode, case):
        exe, root = bins[mode, case]; populate(root, case == 'fresh')
        before = snapshot(root)
        log = subprocess.run([exe], check=True, capture_output=True, text=True).stdout
        return before, snapshot(root), log, root

    # ---- 1. normal: unchanged behaviour ----
    b, a, log, root = run('normal', 'fresh')
    assert 'FruitBasket app missing: installed' in log and 'app audio missing -> 9.9.9: installed' in log, log
    assert open(root / 'apps/fruitbasket/app.elf', 'rb').read() == STORE_ELF and (root / 'apps/fruitbasket/pending').exists()
    assert '"sha256": "%s"' % hashlib.sha256(STORE_ELF).hexdigest() in (root / 'apps/fruitbasket/app.json').read_text()
    assert open(root / 'apps/audiod/app.elf', 'rb').read() == AUDIOD_ELF and (root / 'phoned/cleaned').read_text() == '9.9.9\n'
    b, a, log, root = run('normal', 'old')
    assert 'FruitBasket app 9.9.8 -> 9.9.9: installed' in log and 'app audio 9.9.9 -> 9.9.9: installed' in log, log
    assert 'cleanup (first run of 9.9.9): 5 old files, 1 folders' in log, log
    assert open(root / 'apps/audiod/app.elf', 'rb').read() == AUDIOD_ELF and not (root / 'apps/listdemo').exists()
    print('owned_startup: normal build installs, replaces and cleans up as before')

    # ---- 2. experimental: nothing persistent changes ----
    b, a, log, root = run('owned', 'fresh')
    assert a == b, 'experimental build changed the fake root: %s' % sorted(set(a.items()) ^ set(b.items()))
    assert 'FruitBasket app: left alone (experimental build): installed missing, built-in 9.9.9' in log, log
    assert 'app audio: left alone (experimental build): installed missing, built-in 9.9.9' in log, log
    assert 'cleanup: left to the normal phoned (experimental build)' in log and 'installed\n' not in log, log
    b, a, log, root = run('owned', 'old')
    assert a == b, 'experimental build changed the fake root: %s' % sorted(set(a.items()) ^ set(b.items()))
    assert 'FruitBasket app: left alone (experimental build): installed 9.9.8, built-in 9.9.9\n' in log, log
    assert 'app audio: left alone (experimental build): installed 9.9.9, built-in 9.9.9\n' in log, log
    # the same audiod build installed: said so
    exe, root = bins['owned', 'old']; open(root / 'apps/audiod/app.elf', 'wb').write(AUDIOD_ELF); before = snapshot(root)
    log = subprocess.run([exe], check=True, capture_output=True, text=True).stdout
    assert snapshot(root) == before and 'app audio: left alone (experimental build): installed 9.9.9, built-in 9.9.9 (the same build)' in log, log
    print('owned_startup: experimental build leaves every file and folder as it was')

# ---- 3. static ----
def guarded(src):
    lines, i, out = src.split('\n'), 0, []
    while i < len(lines):
        if lines[i].strip() == '#ifdef FB_OWNED_PORTRAIT':
            j = i + 1; depth = 1
            while depth:
                s = lines[j].strip(); depth += s.startswith('#if') - s.startswith('#endif'); j += 1
            out.append('\n'.join(lines[i + 1:j - 1]))
            i = j
        else: i += 1
    return out


for fn, body in (('store_ensure', 'owned_pkg_leave("FruitBasket app", "fruitbasket", STORE_JSON, STORE_ELF, STORE_ELF_SIZE); return;'),
                 ('audiod_ensure', 'owned_pkg_leave("app audio", "audiod", AUDIOD_JSON, AUDIOD_ELF, AUDIOD_ELF_SIZE); return;'),
                 ('cleanup_once', 'L("cleanup: left to the normal phoned (experimental build)"); return;')):
    head = host[host.index('static void %s(void) {\n' % fn):]
    g = guarded(head)[0]
    assert head.startswith('static void %s(void) {\n#ifdef FB_OWNED_PORTRAIT\n' % fn) and g.strip().startswith(body), (fn, g)
helper = cut(host, 'static void owned_pkg_leave(', '\n}\n')
assert not re.search(r'\b(fb_put|unlink|rename|rmdir|mkdir|remove|fopen|elf_send|fb_kill)\s*\(', helper), 'owned_pkg_leave must only read'
main = host[host.index('int main(void) {'):]
first = min(main.index(s) for s in ('cleanup_once();', 'store_ensure();', 'audiod_ensure();'))
assert main.index('if (handoff("start")) {') < first and 'guard_load();' in main, 'the installed-phoned handover and the crash guard stay'
for g in guarded(host):
    assert not re.search(r'\b(handoff|host_newer|host_tick|guard_\w+|install|stale_write|sym_tick|payload_\w+|apps_launch)\s*\(', g), g
print('owned_startup: guards hold only the report; handover and crash guard untouched')
