#!/usr/bin/env python3
"""host.c's owned portrait wiring (FB_OWNED_PORTRAIT, opt-in).
1. The section (host.c "owned portrait snapshots") cut out and run against tests/owned_host_link_test.c: real UDP on
   127.0.0.1, owned_surface_client.h apps, tests/owned_host_link_provider.h as the provider, host.c's own
   live_page_visible (who may hold the names: on screen, not just g_active; the models there). Plain, then ASan + UBSan.
2. Without FB_OWNED_PORTRAIT the section preprocesses to nothing, and every hook in host.c is inside the guard.
3. The hooks are where the section needs them (net_poll before the app lookup, once per loop, app_drop, stage_swap,
   the game changing, both exits, reply's caps).
4. With the PS5 payload SDK: phoned built three ways (normal, guarded, guarded + the test provider) from scratch copies
   of the generated headers, the normal one checked against host.c with the guarded blocks cut out (same size, no
   owned symbols), and the size difference printed. Skipped without the SDK or sdk/build's generated headers.
Run from the repo root: python3 tests/owned_host_link_test.py (clang)"""
import os, re, shutil, subprocess, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / 'sdk/runtime'
host = (RT / 'host.c').read_text()
START = '// ---- owned portrait snapshots'
END = '#endif\nstatic int ft_cap(void), ft_popups(void);'
sec = host[host.index(START):host.index(END) + len('#endif\n')]
VIS = 'static int live_page_visible(const struct app *a) {'
vis = host[host.index(VIS):host.index('\n}\n', host.index(VIS)) + 3]


def guarded_blocks(src):
    """every #ifdef FB_OWNED_PORTRAIT ... #endif (nesting followed): [(start, end)]"""
    out, lines, i = [], src.split('\n'), 0
    while i < len(lines):
        if lines[i].strip() == '#ifdef FB_OWNED_PORTRAIT':
            depth, j = 1, i + 1
            while depth:
                s = lines[j].strip()
                if s.startswith('#if'): depth += 1
                elif s.startswith('#endif'): depth -= 1
                j += 1
            out.append((i, j)); i = j
        else:
            i += 1
    return out


def strip_guarded(src):
    lines = src.split('\n')
    for a, b in reversed(guarded_blocks(src)):
        del lines[a:b]
    return '\n'.join(lines)


with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
    out = Path(temp)
    # ---- 1. the section, run ----
    (out / 'owned_host_link_test.c').write_text((ROOT / 'tests/owned_host_link_test.c').read_text().replace('/*@OWNED@*/', sec).replace('/*@VISIBLE@*/', vis))
    base = ['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-I' + str(RT),
            '-DFB_OWNED_PORTRAIT', '-DFB_OWNED_PORTRAIT_PROVIDER="%s"' % (ROOT / 'tests/owned_host_link_provider.h'),
            str(out / 'owned_host_link_test.c')]
    subprocess.run(base + ['-o', out / 'plain'], check=True)
    subprocess.run([out / 'plain'], check=True)
    san = subprocess.run(base + ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-o', out / 'san'], capture_output=True)
    if san.returncode == 0:
        subprocess.run([out / 'san'], check=True, stdout=subprocess.DEVNULL)
        print('owned_host_link: sanitizers ok')
    else:
        print('owned_host_link: no sanitizers here, skipped')

    # ---- 2. off by default ----
    (out / 'sec.c').write_text(sec)
    pre = subprocess.run(['clang', '-E', '-P', '-I' + str(RT), str(out / 'sec.c')], check=True, capture_output=True, text=True).stdout
    assert not pre.strip(), 'the section compiles to something without FB_OWNED_PORTRAIT:\n' + pre[:400]
    rest = strip_guarded(host)
    code = re.sub(r'//[^\n]*', '', rest)   # (the section's notes sit above its guard)
    left = re.findall(r'\b(?:owned_\w+|fb_owned_\w+|ows_\w+|OWS_\w+|PH_OWN_\w+|PH_CAP_OWNED|FB_OWNED_PORTRAIT\w*)\b', code)
    assert not left, 'outside #ifdef FB_OWNED_PORTRAIT: %s' % sorted(set(left))

    # ---- 3. the hooks ----
    def fn(name, nxt):
        return host[host.index(name):host.index(nxt, host.index(name))]
    net = fn('static void net_poll(double t) {', 'static void apps_timeout(')
    assert net.index('owned_receive(') < net.index('struct app *a = app_find(m.h.slug);'), 'net_poll: PH_OWN_* before the app lookup'
    assert re.search(r'if \(m\.h\.type == PH_OWN_BEGIN \|\| m\.h\.type == PH_OWN_CHUNK \|\| m\.h\.type == PH_OWN_CANCEL\) \{ owned_receive\(&m, \(size_t\)n, &from, t\); continue; \}', net)
    assert 'owned_app_gone(a_slug);' in fn('static void app_drop(int k', 'static void vpage_set(int n, const char *why);')
    assert 'owned_app_gone(o->slug);' in fn('static void stage_swap(int k)', 'static void app_drop(')
    assert 'm.caps |= owned_caps();' in fn('static void reply(struct app *a', '// ---- pictures:')
    main = host[host.index('int main(void) {'):]
    loop = main[main.index('while (stat(PDIR "/stop", &st)) {'):]
    assert loop.index('owned_tick(t);') < loop.index('if (p < 0) continue;'), 'owned_tick: every pass (before any continue)'
    assert 'owned_drop_all("the game changed");' in loop[loop.index('if (p != g_pid) {'):loop.index('if (p < 0) continue;')]
    assert 'owned_drop_all("a newer host took over");' in loop[:loop.index('---- superseded')]
    assert 'owned_drop_all("phoned stopping");' in main[main.index('ot_stop();'):]
    for a, b in guarded_blocks(host):
        assert b - a >= 3, 'an empty guard'
    mk = (ROOT / 'sdk/Makefile').read_text()
    assert '-DFB_OWNED_PORTRAIT' not in mk.split('# experimental, opt-in: phoned with owned portrait')[0], 'phoned.elf stays without it'

    # ---- 4. cross builds ----
    sdk = os.environ.get('PS5_PAYLOAD_SDK') or next((p for p in (Path.home() / '.local/opt/ps5-payload-sdk', Path('/opt/ps5-payload-sdk')) if p.exists()), None)
    gen = ROOT / 'sdk/build'
    need = ['files.h', 'caves.h', 'store.h', 'rest.h', 'gamesyms.h']
    if not sdk or not all((gen / n).exists() for n in need):
        print('owned_host_link: no PS5 payload SDK or generated headers (sdk/build), cross builds skipped')
    else:
        cc = Path(sdk) / 'bin/prospero-clang'
        if shutil.which('llvm-config'):   # (the SDK's linker wrapper finds ld.lld through it, as sdk/Makefile exports it)
            os.environ.setdefault('LLVM_CONFIG', shutil.which('llvm-config'))
        b = out / 'b'; b.mkdir()
        for n in need: shutil.copy(gen / n, b / n)
        (out / 'rt').mkdir()
        stripped = out / 'rt/host.c'
        stripped.write_text(rest)
        flags = ['-target', 'x86_64-sie-ps5', '-Wl,--build-id=sha1', '-O2', '-Wall', '-Wno-unused-function', '-I' + str(RT), '-I' + str(b),
                 '-DPHONED_VERSION="test"', '-DFB_STAMP="PHSTAMP:test"']
        def build(name, src, extra=()):
            r = subprocess.run([str(cc)] + flags + list(extra) + ['-o', str(out / name), str(src), '-lkernel_sys', '-lpthread'], capture_output=True, text=True)
            if r.returncode:
                raise SystemExit(name + ' failed:\n' + r.stderr[-3000:])
            warn = [l for l in r.stderr.splitlines() if 'warning' in l and ('owned' in l or 'ows_' in l)]
            assert not warn, '\n'.join(warn)
            return out / name
        def sizes(elf):
            tool = shutil.which('llvm-size') or shutil.which('size')
            t = subprocess.run([tool, '-A', str(elf)], check=True, capture_output=True, text=True).stdout
            s = {m.group(1): int(m.group(2)) for m in re.finditer(r'^(\.\S+)\s+(\d+)', t, re.M)}
            return {k: s.get(k, 0) for k in ('.text', '.rodata', '.data', '.bss')}, os.path.getsize(elf)
        def syms(elf):
            nm = shutil.which('llvm-nm') or shutil.which('nm')
            return subprocess.run([nm, str(elf)], capture_output=True, text=True).stdout
        normal = build('phoned.elf', RT / 'host.c')
        bare = build('phoned-bare.elf', stripped)
        owned = build('phoned-owned.elf', RT / 'host.c', ['-DFB_OWNED_PORTRAIT'])
        prov = build('phoned-owned-prov.elf', RT / 'host.c', ['-DFB_OWNED_PORTRAIT', '-DFB_OWNED_PORTRAIT_PROVIDER="%s"' % (ROOT / 'tests/owned_host_link_provider.h')])
        sn, sb, so, sp = sizes(normal), sizes(bare), sizes(owned), sizes(prov)
        assert sn[0] == sb[0], 'the normal build differs from host.c without the guarded blocks: %s vs %s' % (sn, sb)
        assert not re.search(r'\b(owned_|ows_)', syms(normal)), 'owned symbols in the normal build'
        def delta(x):
            return ', '.join('%s %+d' % (k, x[0][k] - sn[0][k]) for k in x[0]) + ', file %+d bytes' % (x[1] - sn[1])
        print('owned_host_link: normal phoned %s, file %d bytes (same as host.c without the guarded blocks)' % (sn[0], sn[1]))
        print('owned_host_link: guarded, no provider: ' + delta(so))
        print('owned_host_link: guarded + test provider: ' + delta(sp))
print('owned_host_link: ok')
