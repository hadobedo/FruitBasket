"""make check (sdk/tools/check_app.py): slug, version, icon and app.json checks on small throwaway apps, without the PS5
payload SDK. Also the root Makefile's list of apps it checks.

Usage: python tests/check_app_test.py
Temporary files go to $TMPDIR.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

root = Path(__file__).resolve().parents[1]
tool = root / 'sdk/tools/check_app.py'
sys.path.insert(0, str(root / 'sdk/tools'))
import check_app

LAYOUT = '''import sys
sys.path.insert(0, %(layout)r)
from phonekit import App
from phonekit.ui import *
app = App(%(args)s)

@app.screen
def screen():
    return stack('STACK_T', [label('TXT_T', 'Hi', 'WIDGET_HEADER_TEXT', LP())], LP())

if __name__ == '__main__':
    app.main()
'''
DEFAULTS = dict(name='Check Test', slug='checktest', glyph='APP_ICON_AI_ASSISTANT_SMALL', version='1.0',
                description='A test app', author='Tester')
NOENV = dict(os.environ, PS5_PAYLOAD_SDK='')   # no PS5 toolchain: make check must not need it
NOENV.pop('MAKEFLAGS', None); NOENV.pop('MAKELEVEL', None)


def make_app(base, folder, icon=None, **kw):
    d = base / folder
    d.mkdir()
    args = dict(DEFAULTS, **kw)
    if icon:
        from PIL import Image
        Image.new('RGBA', icon, (200, 40, 40, 255)).save(d / 'icon.png')
        args['icon'] = str(d / 'icon.png')
    (d / 'layout.py').write_text(LAYOUT % {'layout': str(root / 'sdk/layout'), 'args': ', '.join('%s=%r' % kv for kv in args.items())})
    (d / 'Makefile').write_text('APP := %s\ninclude %s\n' % (args['slug'] if isinstance(args['slug'], str) else folder, root / 'sdk/app.mk'))
    return d


def run(*args, env=NOENV):
    p = subprocess.run([sys.executable, str(tool), *map(str, args)], capture_output=True, text=True, env=env)
    return p.returncode, p.stdout + p.stderr


def expect(code, out, want_code, *want):
    assert code == want_code, 'exit %d, wanted %d:\n%s' % (code, want_code, out)
    for w in want: assert w in out, 'missing %r in:\n%s' % (w, out)
    assert 'Traceback' not in out, out


def main():
    base = Path(tempfile.mkdtemp(prefix='check_app_test.'))
    try:
        # a good app with an icon: builds its layout through make (no PS5 SDK) and passes
        good = make_app(base, 'good', icon=(256, 256))
        p = subprocess.run(['make', '-s', '-C', str(good), 'check', 'PS5_PAYLOAD_SDK='], capture_output=True, text=True, env=NOENV)
        expect(p.returncode, p.stdout + p.stderr, 0, 'good: ok: checktest 1.0, icon icon.png', 'check: 1 app ok')
        assert (good / 'build/icon.bc7').stat().st_size == 128 * 128
        j = json.loads((good / 'build/app.json').read_text())
        assert j['slug'] == 'checktest' and j['version'] == '1.0', j

        # the icon picture changed after the build (make doesn't track it): stale icon
        t = time.time() + 5
        os.utime(good / 'icon.png', (t, t))
        expect(*run(good), 1, "icon.png changed after build/icon.bc7 was made")
        os.utime(good / 'icon.png', (t - 10, t - 10))

        # a stale app.json (--no-build): the layout says another version
        j['version'] = '0.9'; (good / 'build/app.json').write_text(json.dumps(j))
        expect(*run('--no-build', good), 1, 'build/app.json is older than layout.py (version)', 'run make layout')

        # a layout that writes its own file into the out dir before app.main() (like Gully Bird's geom.h): the
        # check loads it with a real throwaway folder in $TMPDIR, cleans it up, and make layout still writes build/
        d = make_app(base, 'ownfile', slug='ownfile')
        (d / 'layout.py').write_text((d / 'layout.py').read_text().replace("if __name__ == '__main__':\n",
            "if __name__ == '__main__':\n    import os\n    out = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else 'build')\n"
            "    os.makedirs(out, exist_ok=True)\n    open(os.path.join(out, 'geom.h'), 'w').write('#define W 1\\n')\n"))
        tmp = base / 'tmpdir'; tmp.mkdir()
        expect(*run(d, env=dict(NOENV, TMPDIR=str(tmp))), 0, 'ownfile: ok: ownfile 1.0')
        assert (d / 'build/geom.h').read_text() == '#define W 1\n'
        assert not list(tmp.iterdir()), list(tmp.iterdir())

        # a Makefile with its own build folder (override B := build/audio, like Gully Bird): make check looks there
        d = make_app(base, 'ownbuild', slug='ownbuild', icon=(128, 128))
        (d / 'Makefile').write_text('APP := ownbuild\noverride B := build/sub\ninclude %s\n' % (root / 'sdk/app.mk'))
        p = subprocess.run(['make', '-s', '-C', str(d), 'check', 'PS5_PAYLOAD_SDK='], capture_output=True, text=True, env=NOENV)
        expect(p.returncode, p.stdout + p.stderr, 0, 'ownbuild: ok: ownbuild 1.0, icon icon.png')
        assert (d / 'build/sub/app.json').exists() and not (d / 'build/app.json').exists()
        expect(*run('--no-build', '--build', 'build/sub', d), 0, 'ownbuild: ok')
        expect(*run('--no-build', d), 1, 'build/app.json is missing')

        # bad App() arguments: plain messages, no traceback, no build
        d = make_app(base, 'badslug', slug='Check-Test')
        expect(*run(d), 1, "badslug: error: slug 'Check-Test': use 1 to 23 lowercase letters")
        assert not (d / 'build').exists()
        expect(*run(make_app(base, 'badver', slug='badver', version='v1.0-beta')), 1, "version 'v1.0-beta': use numbers and dots")
        expect(*run(make_app(base, 'badglyph', slug='badglyph', glyph='APP_ICON_CONTACT')), 1, "glyph 'APP_ICON_CONTACT' is not one of", 'APP_ICON_CONTACTS_SMALL')
        expect(*run(make_app(base, 'longname', slug='longname', name='N' * 48)), 1, 'is 48 bytes, the phone fits 47')
        d = make_app(base, 'noicon', slug='noicon')
        (d / 'layout.py').write_text((d / 'layout.py').read_text().replace("author='Tester'", "author='Tester', icon='missing.png'"))
        expect(*run(d), 1, 'icon missing.png not found')

        # app.json content
        expect(*run(make_app(base, 'nodesc', slug='nodesc', description='')), 1, 'nodesc: error: description is empty')
        expect(*run(make_app(base, 'twolines', slug='twolines', description='one\ntwo')), 1, 'description has a line break')
        expect(*run(make_app(base, 'longdesc', slug='longdesc', description='d' * 96, author='')), 0,
               'longdesc: warning: description is 96 characters', 'longdesc: warning: no author', 'glyph APP_ICON_AI_ASSISTANT_SMALL (no icon)')
        expect(*run(make_app(base, 'selfdep', slug='selfdep', depends=['selfdep'])), 1, 'depends names the app itself')
        expect(*run('--no-build', make_app(base, 'unbuilt', slug='unbuilt')), 1, 'build/app.json is missing')

        # slugs: taken by a package, or by another app in the same check
        expect(*run(make_app(base, 'phoned', slug='phoned')), 1, 'slug phoned is taken by the FruitBasket system package')
        a, b = make_app(base, 'dup1', slug='dupe'), make_app(base, 'dup2', slug='dupe')
        expect(*run(a, b), 1, 'dup2: error: slug dupe is also used by dup1', 'check: 1 app ok, 1 with errors')
        warn = make_app(base, 'folder', slug='other')
        (warn / 'Makefile').write_text('APP := folder\ninclude %s\n' % (root / 'sdk/app.mk'))
        expect(*run(warn), 0, 'slug other differs from APP := folder')

        # against a repo: a newer version there fails, the same one warns, its mirrors' slugs are taken
        repo = base / 'repo'; repo.mkdir()
        (repo / 'Packages').write_text('Package: older\nVersion: 1.10\n\nPackage: same\nVersion: 1.0\n')
        (repo / 'mirrors.json').write_text(json.dumps([{'slug': 'mirrored', 'github': 'someone/app', 'app': 'x.elf'}]))
        expect(*run('--repo', repo, make_app(base, 'older', slug='older', version='1.9')), 1, 'version 1.9 is older than 1.10')
        expect(*run('--repo', repo, make_app(base, 'same', slug='same')), 0, 'same: warning: version 1.0 is already in')
        expect(*run('--repo', repo, make_app(base, 'newer', slug='newer', version='2.0')), 0, 'newer: ok')
        expect(*run('--repo', repo, make_app(base, 'mirrored', slug='mirrored')), 1, 'slug mirrored is taken by a package from github.com/someone/app')
    finally:
        shutil.rmtree(base, ignore_errors=True)

    # the store's version order (fb_vercmp)
    assert check_app.vercmp('0.10', '0.9') > 0 and check_app.vercmp('1.0', '1.0') == 0 and check_app.vercmp('1.2', '1.2.1') < 0

    # the root Makefile checks the served apps only
    p = subprocess.run(['make', '-n', '-s', 'check'], cwd=root, capture_output=True, text=True, env=NOENV)
    assert p.returncode == 0, p.stdout + p.stderr
    line = next(l for l in p.stdout.splitlines() if 'check_app.py' in l)
    words = line.split()
    assert 'apps/hello' in words and 'apps/fruitbasket' in words, line
    for skip in ('apps/listdemo', 'apps/mvfg_main', 'apps/starter', 'apps/beeptest'): assert skip not in words, line
    p = subprocess.run(['make', '-n', '-s', 'check', 'APP=listdemo'], cwd=root, capture_output=True, text=True, env=NOENV)
    assert p.returncode == 0 and 'apps/listdemo check' in p.stdout, p.stdout + p.stderr
    print('check_app tests passed')


main()
