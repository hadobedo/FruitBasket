#!/usr/bin/env python3
"""sdk/runtime/owned_gallery_provider.h (host.c's FB_OWNED_PORTRAIT_PROVIDER for the game's gallery).
1. tests/owned_gallery_provider_test.c: the provider, og, owned_surface_host.h, the whole of owntex.c (after the
   provider, as in host.c) and an ELF64 build of owntex.asm, against a simulated gallery manager. Plain, then ASan +
   UBSan. Optional BC7 frames (OWS_BYTES each) as arguments: OWNED_FRAMES=a.bc7:b.bc7:c.bc7.
2. The header asks the game for nothing itself: only owntex.c's gated pieces, no addresses of its own.
3. With the PS5 payload SDK and sdk/build's generated headers: phoned built normal and with this provider
   (FB_OWNED_PORTRAIT + FB_OWNED_PORTRAIT_PROVIDER), no warnings from it, sizes printed. Skipped without them.
Run from the repo root: python3 tests/owned_gallery_provider_test.py (clang, nasm)"""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / 'sdk/runtime'
sys.path.insert(0, str(ROOT / 'sdk/layout'))
from phonekit import framework, ui
from phonekit.app import App
import numpy as np
from PIL import Image

PROVIDER = RT / 'owned_gallery_provider.h'
frames = [f for f in os.environ.get('OWNED_FRAMES', '').split(':') if f]

with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
    out = Path(os.environ.get('OWNED_BUILD') or temp)   # OWNED_BUILD: a folder to keep the build in
    out.mkdir(parents=True, exist_ok=True)
    # ---- 1. run ----
    framework.build(out)
    y, x = np.indices((256, 256))
    px = np.zeros((256, 256, 4), dtype=np.uint8); px[:, :, :3] = ((x ^ y) & 255)[:, :, None]; px[:, :, 3] = 255
    Image.fromarray(px).save(out / 'icon.png')
    app = App('Fixture', 'fixture', 'audio_play', icon=str(out / 'icon.png'), icon_corner=0)
    app.picture(str(out / 'icon.png'), 256, slot='field')
    @app.screen
    def screen():
        return ui.image('IMG_Logo', app.icon_texture, ui.CENTER(256, 256))
    app.build(str(out))
    host = (RT / 'host.c').read_text()
    def piece(s, start, end):
        return s[s.index(start):s.index(end, s.index(start))]
    (out / 'registration.h').write_text(piece(host, 'static int icon_registration(', 'static void icon_screen('))
    (out / 'app.h').write_text(piece(host, 'struct app {', 'static int g_sock') +
                               piece(host, 'static uint32_t crc32c(', 'static int game_build_ok(') +
                               piece(host, '#define EDIT_WORK', 'static void edit_poll('))
    pdir = out / 'phoned'; shutil.rmtree(pdir, ignore_errors=True); pdir.mkdir()
    obj = out / 'owntex.o'
    subprocess.run(['nasm', '-Werror', '-f', 'elf64', str(RT / 'owntex.asm'), '-o', str(obj)], check=True)
    base = ['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-no-pie', '-Wl,-z,noexecstack',
            '-I' + str(RT), '-I' + str(out), '-DPDIR="%s"' % pdir, str(ROOT / 'tests/owned_gallery_provider_test.c'), str(obj)]
    subprocess.run(base + ['-o', str(out / 'plain')], check=True)
    subprocess.run([str(out / 'plain'), *frames], check=True)
    san = subprocess.run(base + ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-o', str(out / 'san')], capture_output=True)
    if san.returncode == 0:
        subprocess.run([str(out / 'san'), *frames], check=True, stdout=subprocess.DEVNULL)
        print('owned_gallery_provider: sanitizers ok')
    else:
        print('owned_gallery_provider: no sanitizers here, skipped')
    if frames:   # real frames: Pillow's BC7 decoder on what each fruitbasket_s<k> texture got vs phonekit's decode of square k
        from phonekit import picture
        for tag, path in (('gen1', frames[0]), ('gen2', frames[1])):
            raw = Path(path).read_bytes()
            worst = 0
            for k in range(8):
                dds = (pdir / ('%s_s%d.dds' % (tag, k))).read_bytes()
                got = np.asarray(Image.frombytes('RGBA', (256, 256), dds[128:], 'bcn', (7, 'BC7')), dtype=int)
                want = picture.decode_bc7_mode6(raw[65536 * k:65536 * (k + 1)], 64, 64).astype(int)
                worst = max(worst, int(np.abs(got - want).max()))
            assert worst <= 1, (tag, worst)
            print('owned_gallery_provider: %s (%s): 8 surfaces shown as their squares, max error %d' % (tag, Path(path).name, worst))
    keep = os.environ.get('OWNED_EVIDENCE')   # a folder: the shown surfaces as DDS + PNG, for a look
    if keep:
        k = Path(keep); k.mkdir(parents=True, exist_ok=True)
        for f in sorted(pdir.glob('gen*_s*.dds')):
            shutil.copy(f, k / f.name)
            Image.frombytes('RGBA', (256, 256), f.read_bytes()[128:], 'bcn', (7, 'BC7')).save(k / (f.stem + '.png'))

    # ---- 2. what the header may touch ----
    code = re.sub(r'//[^\n]*', '', PROVIDER.read_text())
    for word in ('kernel_', 'copyin', 'copyout', 'mmap', 'ptrace', 'socket(', 'FB_NC', 'NCREQ', ' dr(', ' dw(', 'rq(', 'w32(', 'w64(', 'prw('):
        assert word not in code, 'owned_gallery_provider.h uses ' + word
    hexes = set(re.findall(r'0x[0-9a-fA-F]{5,}', code)) - {'0x5342474f'}
    assert not hexes, 'addresses in owned_gallery_provider.h: %s' % sorted(hexes)
    # host.c calls the stop only in an owned build whose provider asks for it, after every snapshot is released
    host_src = (RT / 'host.c').read_text()
    calls = [m.start() for m in re.finditer(r'\bfb_owned_stop\(\);', host_src)]
    assert len(calls) == 2, 'fb_owned_stop: a normal stop and a superseded exit'
    for at in calls:
        before = host_src[:at]
        assert before.rstrip().endswith('#ifdef FB_OWNED_PROVIDER_STOP'), 'fb_owned_stop outside FB_OWNED_PROVIDER_STOP'
        assert before.rfind('#ifdef FB_OWNED_PORTRAIT\n') > before.rfind('#endif'), 'fb_owned_stop outside FB_OWNED_PORTRAIT'
        assert at - before.rfind('owned_drop_all(') < 200, 'fb_owned_stop right after the snapshots are released'
    assert host_src.index('ot_stop();') < calls[1], 'the normal stop: icons first'

    # ---- 3. cross builds ----
    sdk = os.environ.get('PS5_PAYLOAD_SDK') or next((p for p in (Path.home() / '.local/opt/ps5-payload-sdk', Path('/opt/ps5-payload-sdk')) if p.exists()), None)
    gen = ROOT / 'sdk/build'
    need = ['files.h', 'caves.h', 'store.h', 'rest.h', 'gamesyms.h']
    if not sdk or not all((gen / n).exists() for n in need):
        print('owned_gallery_provider: no PS5 payload SDK or generated headers (sdk/build), cross builds skipped')
    else:
        cc = Path(sdk) / 'bin/prospero-clang'
        if shutil.which('llvm-config'):
            os.environ.setdefault('LLVM_CONFIG', shutil.which('llvm-config'))
        b = out / 'b'; b.mkdir(exist_ok=True)
        for n in need: shutil.copy(gen / n, b / n)
        flags = ['-target', 'x86_64-sie-ps5', '-Wl,--build-id=sha1', '-O2', '-Wall', '-Wno-unused-function', '-I' + str(RT), '-I' + str(b),
                 '-DPHONED_VERSION="test"', '-DFB_STAMP="PHSTAMP:test"']
        def build(name, extra=()):
            r = subprocess.run([str(cc)] + flags + list(extra) + ['-o', str(out / name), str(RT / 'host.c'), '-lkernel_sys', '-lpthread'], capture_output=True, text=True)
            if r.returncode:
                raise SystemExit(name + ' failed:\n' + r.stderr[-4000:])
            warn = [l for l in r.stderr.splitlines() if 'warning' in l]
            return out / name, warn
        def size(elf):
            tool = shutil.which('llvm-size') or shutil.which('size')
            t = subprocess.run([tool, '-A', str(elf)], check=True, capture_output=True, text=True).stdout
            s = {m.group(1): int(m.group(2)) for m in re.finditer(r'^(\.\S+)\s+(\d+)', t, re.M)}
            return {k: s.get(k, 0) for k in ('.text', '.rodata', '.data', '.bss')}
        normal, wn = build('phoned.elf')
        prov, wp = build('phoned-owned-gallery.elf', ['-DFB_OWNED_PORTRAIT', '-DFB_OWNED_PORTRAIT_PROVIDER="%s"' % PROVIDER])
        new = [l for l in wp if l not in wn]
        assert not new, 'warnings only with the provider:\n' + '\n'.join(new)
        nm = shutil.which('llvm-nm') or shutil.which('nm')
        syms = subprocess.run([nm, str(normal)], capture_output=True, text=True).stdout
        assert not re.search(r'\b(ogp_|og_|owned_|fb_owned_)', syms), 'provider symbols in the normal build'
        psyms = subprocess.run([nm, str(prov)], capture_output=True, text=True).stdout
        assert re.search(r'\bogp\b', psyms) and 'ogp_answer' in psyms, 'the provider is not in the opt-in build'
        sn, sp = size(normal), size(prov)
        print('owned_gallery_provider: cross build normal %s' % sn)
        print('owned_gallery_provider: cross build owned + gallery provider %s (%s)' % (sp, ', '.join('%s %+d' % (k, sp[k] - sn[k]) for k in sn)))
        keepelf = os.environ.get('OWNED_ELF_DIR')
        if keepelf:
            Path(keepelf).mkdir(parents=True, exist_ok=True)
            for e in (normal, prov): shutil.copy(e, Path(keepelf) / e.name)
print('owned_gallery_provider: ok')
