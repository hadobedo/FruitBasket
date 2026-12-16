#!/usr/bin/env python3
"""Owned snapshots in the game's gallery (sdk/runtime/owned_gallery.h): tests/owned_gallery_test.c, the real
owned_surface client and host with og as the provider over a simulated gallery, plain and with AddressSanitizer +
UndefinedBehaviorSanitizer when clang has them. Then: og's names and keys are phonekit's fruitbasket_s0..7 (and none
is an icon's), the header asks the game for nothing itself, and nothing live uses it yet.
Run from the repo root: PYTHONPATH=sdk/layout python3 tests/owned_gallery_test.py (clang)"""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'sdk/layout'))
from phonekit import framework, game, picture
from phonekit.portrait import OWNED_SLOTS

with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
    out = Path(temp)
    base = ['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'sdk/runtime'),
            str(ROOT / 'tests/owned_gallery_test.c')]
    subprocess.run(base + ['-o', out / 'plain'], check=True)
    subprocess.run([out / 'plain'], check=True)
    subprocess.run(base + ['-DOWS_HOST_STAGES=1', '-o', out / 'one'], check=True)   # (host.c's FB_OWNED_PORTRAIT build)
    subprocess.run([out / 'one'], check=True)
    san = subprocess.run(base + ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-o', out / 'san'],
                         capture_output=True)
    if san.returncode == 0:
        subprocess.run([out / 'san'], check=True)
    else:
        print('owned_gallery: no sanitizers here, skipped')

header = (ROOT / 'sdk/runtime/owned_gallery.h').read_text()
rows = re.findall(r'\{"(fruitbasket_s\d)", 0x([0-9a-f]{16})ull, 0x([0-9a-f]{8})u\}', header)
assert [n for n, _, _ in rows] == list(OWNED_SLOTS), rows
for name, key, member in rows:
    assert int(key, 16) == picture.key(name), name + ': key is not phonekit picture.key'
    assert int(member, 16) == game.joaat(name), name + ': member is not game.joaat'
keys = {picture.key(n) for n in OWNED_SLOTS} | {picture.key(n) for n in framework.ICON_NAMES}
assert len(keys) == len(OWNED_SLOTS) + len(framework.ICON_NAMES), 'a surface key collides with an icon key'

# the provider only goes through struct og_gallery: no process memory, no native calls, no files of its own
code = re.sub(r'//[^\n]*', '', header)
for word in ('kernel_', 'copyin', 'copyout', 'ot_dr', 'ot_dw', 'ot_post', 'FB_NC', 'mmap', 'ptrace', 'open(', 'socket('):
    assert word not in code, 'owned_gallery.h uses ' + word

for live in ('sdk/runtime/host.c', 'sdk/runtime/client.c', 'sdk/runtime/owntex.c'):
    assert 'owned_gallery' not in (ROOT / live).read_text(), live + ' uses owned_gallery (not integrated yet)'
# Its one user is the opt-in provider header (host.c only with FB_OWNED_PORTRAIT_PROVIDER; tests/owned_gallery_provider_test.py),
# and no default build names it.
users = [f.relative_to(ROOT).as_posix() for d in ('sdk', 'apps', 'examples') if (ROOT / d).exists()
         for f in (ROOT / d).rglob('*') if f.suffix in ('.c', '.h', '.mk') and f.name != 'owned_gallery.h'
         and '#include "owned_gallery.h"' in f.read_text(errors='ignore')]
assert users == ['sdk/runtime/owned_gallery_provider.h'], users
for mk in ('Makefile', 'sdk/app.mk'):
    assert 'owned_gallery' not in (ROOT / mk).read_text(), mk + ' builds the gallery provider by default'
# sdk/Makefile: only the opt-in phoned-owned.elf rule lists owned_gallery.h (a rebuild dependency); no provider by default
for line in (ROOT / 'sdk/Makefile').read_text().splitlines():
    if 'owned_gallery' in line and not line.lstrip().startswith('#'):
        assert line.startswith('$(B)/phoned-owned.elf:') and 'owned_gallery_provider' not in line, 'sdk/Makefile: ' + line
assert re.search(r'^OWNED_PORTRAIT_PROVIDER \?=\s*$', (ROOT / 'sdk/Makefile').read_text(), re.M), 'sdk/Makefile: a provider by default'
print('owned_gallery: ok')
