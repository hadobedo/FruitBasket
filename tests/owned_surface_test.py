#!/usr/bin/env python3
"""Owned portrait snapshots (sdk/runtime/owned_surface*.h): tests/owned_surface_test.c end to end over real UDP on
127.0.0.1 (an app process and a host process with a test provider), plain and with AddressSanitizer +
UndefinedBehaviorSanitizer when clang has them. Then: the existing messages keep their sizes (proto.h as committed vs
now), and the snapshots stay opt-in: host.c and client.c reach these headers only inside #ifdef FB_OWNED_PORTRAIT,
nothing in the SDK turns it on by itself (no #define, not in app.mk's flags). The wiring itself (the guarded code
preprocessing away, the hooks, the visible-app rules) is tests/owned_host_link_test.py and owned_client_link_test.py.
Run from the repo root: python3 tests/owned_surface_test.py (clang)"""
import re, subprocess, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STRUCTS = ['ph_hdr', 'ph_reg', 'ph_scr', 'ph_int', 'ph_text', 'ph_pic', 'ph_commit', 'ph_ack', 'ph_pad', 'ph_event',
           'ph_row', 'ph_rows', 'ph_toast', 'ph_toastack', 'ph_code', 'ph_codeack', 'ph_codew', 'ph_rodataw',
           'ph_hookw', 'ph_native', 'ph_nativeack']
CONSTS = ['PH_VER', 'PH_CHUNK', 'PH_REG_V3', 'PH_ACK_V3', 'PH_ACK_V4', 'PH_ACK_V5', 'PH_CODEACK_V1', 'PH_TOAST',
          'PH_TOASTACK', 'PH_NATIVEACK', 'PH_ROWS']


def sizes(proto_dir, out):
    src = '#include <stdio.h>\n#include "proto.h"\nint main(void) {\n'
    src += ''.join('printf("%s %%zu\\n", sizeof(struct %s));\n' % (s, s) for s in STRUCTS)
    src += ''.join('printf("%s %%zu\\n", (size_t)(%s));\n' % (c, c) for c in CONSTS)
    src += 'return 0; }\n'
    (out / 'sizes.c').write_text(src)
    subprocess.run(['clang', '-I', str(proto_dir), str(out / 'sizes.c'), '-o', str(out / 'sizes')], check=True)
    return subprocess.run([str(out / 'sizes')], check=True, capture_output=True, text=True).stdout


with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
    out = Path(temp)
    base = ['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'sdk/runtime'),
            str(ROOT / 'tests/owned_surface_test.c')]
    subprocess.run(base + ['-o', out / 'plain'], check=True)
    subprocess.run([out / 'plain'], check=True)
    san = subprocess.run(base + ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-o', out / 'san'],
                         capture_output=True)
    if san.returncode == 0:
        subprocess.run([out / 'san'], check=True)
    else:
        print('owned_surface: no sanitizers here, skipped')

    # the messages that were there keep their sizes and offsets
    old = out / 'old'
    old.mkdir()
    committed = subprocess.run(['git', 'show', 'HEAD:sdk/runtime/proto.h'], cwd=ROOT, capture_output=True, text=True)
    if committed.returncode == 0:
        (old / 'proto.h').write_text(committed.stdout)
        before, after = sizes(old, old), sizes(ROOT / 'sdk/runtime', out)
        assert before == after, 'protocol sizes changed:\n' + before + '---\n' + after
    else:
        print('owned_surface: no git here, size check skipped')

OWNED_INC = re.compile(r'^\s*#\s*include\s+"(owned_surface\w*\.h|phone_owned\.h)"')
for live in ('sdk/runtime/host.c', 'sdk/runtime/client.c'):
    depth, guard, found = 0, [], 0   # guard: is each open #if one of ours
    for no, line in enumerate((ROOT / live).read_text().split('\n'), 1):
        d = line.strip()
        if re.match(r'#\s*if', d):
            guard.append(d == '#ifdef FB_OWNED_PORTRAIT')
        elif re.match(r'#\s*endif', d):
            guard.pop()
        elif OWNED_INC.match(line):
            found += 1
            assert any(guard), '%s:%d includes %s outside #ifdef FB_OWNED_PORTRAIT' % (live, no, OWNED_INC.match(line).group(1))
    assert not guard, live + ': unbalanced #if / #endif'
    assert found, live + ' no longer includes the owned headers (wiring gone? update this test)'
for f in (ROOT / 'sdk').rglob('*'):
    if f.is_file() and f.suffix in ('.c', '.h', '.mk', '') and f.stat().st_size < 4 << 20:
        t = f.read_text(errors='replace')
        assert not re.search(r'^\s*#\s*define\s+FB_OWNED_PORTRAIT\b', t, re.M), '%s turns FB_OWNED_PORTRAIT on' % f
assert 'FB_OWNED_PORTRAIT' not in re.sub(r'#[^\n]*', '', (ROOT / 'sdk/app.mk').read_text()), 'app.mk builds apps with owned portraits on'
proto = (ROOT / 'sdk/runtime/proto.h').read_text()
assert re.search(r'#define PH_CAP_OWNED\s+0x8000', proto)
caps = [int(v, 0) for v in re.findall(r'#define PH_CAP_\w+\s+(0x[0-9A-Fa-f]+|\d+)', proto)]
assert len(caps) == len(set(caps)), 'two PH_CAP_ bits share a value'
print('owned_surface: ok')
