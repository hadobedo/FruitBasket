#!/usr/bin/env python3
"""audiod_ensure (sdk/runtime/host.c) and an installed audiod whose app.json label is behind its build.
A 0.3.0 trial (be8b4974) installed the new mixer as "0.2.8"; the next 0.3.0 host carries the same build as "0.2.9".
Before: the same sha meant "keep", so app.json stayed 0.2.8 and the installed 0.2.9 host (595bd83, same 0.2.8 label,
another build) put its old mixer back on the next boot. Now:
1. same build, older (or missing) label: only app.json is rewritten (built-in version + sha256); app.elf keeps its
   bytes and mtime, so payload_changed sees no change and the running mixer isn't restarted.
2. same build, same or newer label; another build with a newer label: nothing is touched.
3. another build with an older or the same label: installed as before.
4. relabelled, then the 0.2.9 host's own audiod_ensure (from 595bd83) runs: it keeps the new mixer.
Run from the repo root: python3 tests/audiod_label_test.py (clang)"""
import hashlib, os, subprocess, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / 'sdk/runtime'
fbu = (RT / 'fbutil.h').read_text()


def cut(src, a, b):
    i = src.index(a); return src[i:src.index(b, i)]


helpers = cut(fbu, 'static int fb_vercmp(', '// the console\'s boot time') + cut(fbu, 'static int fb_put(', '// A payload already running')
SHA_HEX = 'static void sha_hex(const void *b, size_t n, char h[65]) { struct sha256 s; sha256_init(&s); sha256_update(&s, b, n); sha256_hex(&s, h); }\n'


def ensure_of(host):
    return cut(host, 'static void audiod_ensure(void) {', '\n// Until phone dismissal')


def blob(name, b):
    return '#define %s_SIZE %d\nstatic const uint8_t %s[%d] = {%s};\n' % (name, len(b), name, len(b) + 1, ','.join(str(x) for x in b + b'\0'))


def json(ver):
    return ('{\n "name": "FruitBasket audio",\n "slug": "audiod",\n "version": "%s",\n "kind": "payload",\n "update": "live",\n "stop": "clean"\n}\n' % ver).encode()


# audiod_ensure as 0.2.9 (595bd83) ships it, word for word: what runs on a console after a reboot
H029_ENSURE = r'''static void audiod_ensure(void) {
    char ver[16], have[16] = "", sha[65] = "", bsha[65];
    fb_json_str((const char *)AUDIOD_JSON, "version", ver, sizeof ver);
    mkdir(FB_APPS "/audiod", 0777);
    size_t n = 0; char *elf = fb_slurp(FB_APPS "/audiod/app.elf", 16 << 20, &n), *j = fb_slurp(FB_APPS "/audiod/app.json", 8192, NULL);
    fb_json_str(j, "version", have, sizeof have);
    sha_hex(AUDIOD_ELF, AUDIOD_ELF_SIZE, bsha);
    int got = elf && n >= 4 && !memcmp(elf, "\x7f" "ELF", 4);
    if (got) sha_hex(elf, n, sha);
    free(elf); free(j);
    if (got && have[0] && (fb_vercmp(have, ver) > 0 || !strcmp(sha, bsha))) return;
    char js[AUDIOD_JSON_SIZE + 128]; size_t jn = AUDIOD_JSON_SIZE; while (jn && AUDIOD_JSON[jn - 1] != '}') jn--;
    if (jn) { jn--; while (jn && (AUDIOD_JSON[jn - 1] == '\n' || AUDIOD_JSON[jn - 1] == ' ')) jn--; }
    int jl = snprintf(js, sizeof js, "%.*s,\n \"sha256\": \"%s\"\n}\n", (int)jn, (const char *)AUDIOD_JSON, bsha);
    int r = fb_put(FB_APPS "/audiod/app.elf", AUDIOD_ELF, AUDIOD_ELF_SIZE) || fb_put(FB_APPS "/audiod/app.json", js, (size_t)jl);
    L("app audio %s -> %s: %s", have[0] ? have : "missing", ver, r ? "install failed" : "installed");
}
'''

NEW, OLD = b'\x7fELF' + b'mixer v5' * 16, b'\x7fELF' + b'mixer v4' * 16


def harness(root, elf, js, ensure):
    return '''#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "sha256.h"
#define FB_APPS "%s/apps"
#define L(...) (printf(__VA_ARGS__), printf("\\n"))
%s
%s%s%s
%s
int main(void) { audiod_ensure(); return 0; }
''' % (root, helpers, SHA_HEX, blob('AUDIOD_ELF', elf), blob('AUDIOD_JSON', js), ensure)


with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
    out = Path(temp); root = out / 'root'; d = root / 'apps/audiod'

    def build(name, elf, js, ensure):
        src = out / (name + '.c'); src.write_text(harness(root, elf, js, ensure))
        subprocess.run(['clang', '-std=gnu11', '-O1', '-Wall', '-Werror', '-Wno-unused-function', '-I' + str(RT), '-o', out / name, src], check=True)
        return out / name

    staged = build('h030', NEW, json('0.2.9'), ensure_of((RT / 'host.c').read_text()))   # this host: new mixer, 0.2.9
    h029 = build('h029', OLD, json('0.2.8'), H029_ENSURE)                              # the installed 0.2.9 host: old mixer, 0.2.8

    def put(elf, js):
        d.mkdir(parents=True, exist_ok=True)
        for n, b in (('app.elf', elf), ('app.json', js)):
            p = d / n
            if b is None:
                if p.exists(): p.unlink()
                continue
            p.write_bytes(b); os.utime(p, (1e9, 1e9))   # (an old mtime: a rewrite shows)

    def state():
        e, j = d / 'app.elf', d / 'app.json'
        return (e.read_bytes() if e.exists() else None, e.stat().st_mtime_ns if e.exists() else None, j.read_bytes() if j.exists() else None)

    def run(exe):
        return subprocess.run([exe], check=True, capture_output=True, text=True).stdout

    def label():
        v = (d / 'app.json').read_text(); return v.split('"version": "')[1].split('"')[0]

    nsha = hashlib.sha256(NEW).hexdigest()

    # ---- 1. the console case: the new mixer under the old label ----
    for have in (json('0.2.8'), None):
        put(NEW, have); e0, m0, _ = state()
        log = run(staged); e1, m1, j1 = state()
        assert e1 == e0 and m1 == m0, 'app.elf rewritten (would restart the mixer): ' + log
        assert label() == '0.2.9' and ('"sha256": "%s"' % nsha) in j1.decode(), j1
        assert log == 'app audio %s -> 0.2.9: same build, label updated\n' % ('0.2.8' if have else 'missing'), log
        before = state(); log = run(staged)
        assert state() == before and log == '', 'second run changed something: ' + log
    print('audiod_label: same build under an older label gets its label, app.elf untouched')

    # ---- 2. left alone ----
    for elf, ver in ((NEW, '0.2.9'), (NEW, '0.3.1'), (OLD, '0.3.1')):
        put(elf, json(ver)); before = state(); log = run(staged)
        assert state() == before and log == '', (ver, log)
    print('audiod_label: same label, newer label and newer builds left alone')

    # ---- 3. installed as before ----
    for ver in ('0.2.8', '0.2.9'):
        put(OLD, json(ver)); log = run(staged)
        assert state()[0] == NEW and label() == '0.2.9' and log == 'app audio %s -> 0.2.9: installed\n' % ver, log
    put(None, None); log = run(staged)
    assert state()[0] == NEW and log == 'app audio missing -> 0.2.9: installed\n', log
    print('audiod_label: other builds at the same or an older label replaced as before')

    # ---- 4. send + reboot cycles with the installed 0.2.9 host ----
    put(NEW, json('0.2.8'))   # what be8b4974 left on the console
    for boot in range(3):
        run(staged); assert state()[0] == NEW and label() == '0.2.9'
        log = run(h029); assert state()[0] == NEW and label() == '0.2.9' and log == '', 'the 0.2.9 host put its mixer back: ' + log
    print('audiod_label: after the relabel the 0.2.9 host keeps the new mixer across reboots')
