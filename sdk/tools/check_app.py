#!/usr/bin/env python3
"""check_app.py [--repo DIR] [--no-build] APP_DIR...: check apps before a release (make check, make check APP=<app>).

For each app folder (its Makefile includes sdk/app.mk): loads layout.py without building it and checks what it gives
App(...) (slug, version, name, glyph, icon, description), then builds the layout (make layout, quietly) and checks
what a release would carry: build/app.json and build/icon.bc7. Needs python3, numpy and Pillow; no PS5 payload SDK.

  --repo DIR   also compare with a FruitBasket repo folder: DIR/Packages (a newer version there is an error, the same
               version a warning, as stores would not offer an update) and DIR/mirrors.json (its slugs are taken)
  --no-build   check build/ as it is (no make layout)
  --make CMD   the make to run (default: $MAKE, else make)
  --build DIR  the app's build folder, relative to its folder (default: build; make check passes $(B))

Prints one line per problem ("<app>: error: ..."), and exits 1 if any app has an error. Warnings don't fail the check."""
import contextlib, inspect, io, json, os, re, runpy, subprocess, sys, tempfile, traceback

HERE = os.path.dirname(os.path.abspath(__file__))
SDK = os.path.dirname(HERE)
LAYOUT = os.path.join(SDK, 'layout')
ROOT = os.path.dirname(SDK)

SLUG_RE = re.compile(r'^[a-z0-9_]{1,23}$')
VERSION_RE = re.compile(r'^[0-9]+(\.[0-9]+)*$')
GAME_RE = re.compile(r'^[0-9]+(\.[0-9]+)*$')
ICON_BYTES = 128 * 128   # build/icon.bc7: 128 x 128 BC7 (one byte a pixel)
DESC_MAX = 95            # the store's lists show this much
RESERVED = {'phoned': 'the FruitBasket system package', 'audiod': 'FruitBasket audio'}
PROBE_KEYS = ('name', 'slug', 'glyph', 'card_art', 'icon', 'version', 'description', 'author', 'game', 'requires', 'depends')


# ---- probe: load layout.py with App.main() switched off, report what App() was given (a child process per app) ----
def probe(app_dir):
    sys.path.insert(0, LAYOUT)
    from phonekit import app as pa, framework
    rec = {'kw': None, 'error': None, 'printed': '', 'icon_src': None, 'main': False}
    init, sig = pa.App.__init__, inspect.signature(pa.App.__init__)
    def record(self, *a, **kw):
        try:
            b = sig.bind(self, *a, **kw); b.apply_defaults()
            rec['kw'] = {k: _plain(b.arguments.get(k)) for k in PROBE_KEYS}
        except TypeError: pass   # (init raises it again, with Python's own message)
        init(self, *a, **kw)
        rec['icon_src'] = self.icon_src
    def main(self):
        rec['main'] = True
        rec['icon_src'] = self.icon_src
    pa.App.__init__, pa.App.main = record, main
    layout = os.path.join(os.path.abspath(app_dir), 'layout.py')
    out = io.StringIO()
    cwd, argv = os.getcwd(), sys.argv
    # the layout's out dir: a throwaway folder (in $TMPDIR), as layouts may write their own files there before
    # app.main() (build/ itself is left alone)
    tmp = tempfile.TemporaryDirectory(prefix='check_app.')
    try:
        os.chdir(app_dir); sys.argv = [layout, tmp.name]
        with contextlib.redirect_stdout(out): runpy.run_path(layout, run_name='__main__')
    except BaseException as e:   # (SystemExit too: the layout's own exit)
        tb = traceback.extract_tb(e.__traceback__)
        where = next(('%s:%d' % (os.path.relpath(f.filename, app_dir), f.lineno) for f in reversed(tb)
                      if os.path.abspath(f.filename).startswith(os.path.abspath(app_dir))), 'layout.py')
        rec['error'] = '%s: %s%s' % (where, type(e).__name__, (': %s' % e) if str(e) else '')
    finally:
        os.chdir(cwd); sys.argv = argv
        tmp.cleanup()
    rec['printed'] = out.getvalue()
    rec['glyphs'] = list(framework.GLYPHS)
    json.dump(rec, sys.stdout)

def _plain(v):
    if isinstance(v, (list, tuple)): return [_plain(x) for x in v]
    if v is None or isinstance(v, (str, int, float, bool)): return v
    return repr(v)


# ---- the checks ----
class Report:
    def __init__(self, name): self.name, self.errors, self.warnings, self.summary = name, [], [], None
    def error(self, msg): self.errors.append(msg)
    def warn(self, msg): self.warnings.append(msg)
    def show(self):
        if self.summary and not self.errors: print('%s: ok: %s' % (self.name, self.summary))
        for m in self.errors: print('%s: error: %s' % (self.name, m))
        for m in self.warnings: print('%s: warning: %s' % (self.name, m))

def makefile_app(app_dir):
    try: m = re.search(r'^\s*APP\s*:?=\s*(\S+)', open(os.path.join(app_dir, 'Makefile')).read(), re.M)
    except OSError: return None
    return m.group(1) if m else None

def check_args(r, kw, glyphs):
    """What App(...) was given: the same rules phonekit asserts, said plainly."""
    slug, name, version = kw.get('slug'), kw.get('name'), kw.get('version')
    if not isinstance(slug, str) or not SLUG_RE.match(slug):
        r.error('slug %r: use 1 to 23 lowercase letters, digits or _ (it names the app\'s folder on the console, '
                '/data/fruitbasket/apps/<slug>)' % (slug,))
    if not isinstance(name, str) or not name.strip():
        r.error('name is empty: it shows under the app\'s icon and in its header')
    elif len(name.encode()) > 47:
        r.error('name %r is %d bytes, the phone fits 47' % (name, len(name.encode())))
    if not isinstance(version, str) or not version:
        r.error('version is empty: set App(version=\'1.0\')')
    elif not VERSION_RE.match(version) or len(version) > 15:
        r.error('version %r: use numbers and dots, like 1.2.0 (up to 15 characters). Stores compare versions number by '
                'number, so letters (v1.0, 1.0-beta) can hide an update' % version)
    glyph = kw.get('glyph')
    if glyph not in glyphs:
        close = [g for g in glyphs if isinstance(glyph, str) and glyph.lower().replace('app_icon_', '') in g.lower()][:3]
        r.error('glyph %r is not one of phonekit.framework.GLYPHS%s' % (glyph, ' (did you mean %s?)' % ', '.join(close) if close else ''))
    if kw.get('card_art') not in (None, *glyphs):
        r.error('card_art %r is not one of phonekit.framework.GLYPHS' % (kw.get('card_art'),))
    game = kw.get('game')
    if game and (not isinstance(game, str) or not GAME_RE.match(game) or len(game) > 15):
        r.error('game %r: use the game\'s build number, like \'01.002.001\'' % (game,))
    icon = kw.get('icon')
    if icon and isinstance(icon, str) and not os.path.exists(icon):
        r.error('icon %s not found: the app would ship with its glyph as the icon (put the picture there, or drop icon=)' % icon)

def check_icon_source(r, src):
    try:
        from PIL import Image
        with Image.open(src) as im: w, h = im.size
    except Exception as e:
        r.error('icon %s could not be read (%s)' % (src, e)); return
    if w < 128 or h < 128: r.warn('icon %s is %d x %d: stores show it at 128 x 128, so it will look blurry' % (src, w, h))
    elif abs(w - h) > max(w, h) // 50: r.warn('icon %s is %d x %d, not square: it gets stretched to 128 x 128' % (src, w, h))

def fb_versions():
    proto = open(os.path.join(SDK, 'runtime', 'proto.h')).read()
    return (re.search(r'#define FB_VERSION\s+"([^"]+)"', proto).group(1), re.search(r'#define FB_SDK_VERSION\s+"([^"]+)"', proto).group(1))

def check_build(r, app_dir, kw, icon_src, make_hint, build_dir='build'):
    """build/app.json and build/icon.bc7: what make release puts in the installer and make repo in the store."""
    b = os.path.join(app_dir, build_dir)
    aj, ic = (os.path.join(os.path.normpath(build_dir), f) for f in ('app.json', 'icon.bc7'))   # (as messages name them)
    try: j = json.load(open(os.path.join(b, 'app.json')))
    except OSError: r.error('%s is missing: run %s' % (aj, make_hint)); return None
    except ValueError as e: r.error('%s is not valid JSON (%s): run %s' % (aj, e, make_hint)); return None
    if not isinstance(j, dict): r.error('%s is not an object: run %s' % (aj, make_hint)); return None
    for k, t in (('name', str), ('slug', str), ('version', str), ('fruitbasket', str), ('sdk', str), ('description', str),
                 ('changes', str), ('requires', list), ('depends', list)):
        if not isinstance(j.get(k), t): r.error('%s: "%s" is missing or not a %s' % (aj, k, 'list' if t is list else 'string'))
    if r.errors: return None
    stale = [k for k in ('name', 'slug', 'version', 'description') if kw and isinstance(kw.get(k), str) and j[k] != kw[k]]
    fb, sdk = fb_versions()
    if j['fruitbasket'] != fb or j['sdk'] != sdk: stale.append('fruitbasket %s / sdk %s (this SDK: %s / %s)' % (j['fruitbasket'], j['sdk'], fb, sdk))
    if stale: r.error('%s is older than layout.py (%s): run %s' % (aj, ', '.join(stale), make_hint))
    for k in ('name', 'description', 'changes'):
        if '\n' in j[k] or '\r' in j[k]: r.error('%s has a line break: stores take one line (longer text goes in depiction=)' % k)
    if not j['description'].strip():
        r.error('description is empty: stores show it in their lists (App(description=\'...\'), up to %d characters)' % DESC_MAX)
    elif len(j['description']) > DESC_MAX:
        r.warn('description is %d characters, store lists cut it at %d (put the rest in depiction=)' % (len(j['description']), DESC_MAX))
    if not j.get('author'): r.warn('no author: stores show it next to the version (App(author=\'...\'))')
    if len(j['requires']) > 8: r.error('%d requirements, the Needs screen fits 8' % len(j['requires']))
    for q in j['requires']:
        if not isinstance(q, dict) or not str(q.get('name', '')).strip(): r.error('%s: a requirement has no name: %r' % (aj, q))
    for d in j['depends']:
        if not isinstance(d, str) or not SLUG_RE.match(d): r.error('depends: %r is not a package slug' % (d,))
        elif d == j['slug']: r.error('depends names the app itself (%s)' % d)
    ib = os.path.join(b, 'icon.bc7')
    if icon_src:
        if not os.path.exists(ib): r.error('%s is missing (the icon is %s): run %s' % (ic, icon_src, make_hint))
        else:
            n = os.path.getsize(ib)
            if n != ICON_BYTES: r.error('%s is %d bytes, not %d (128 x 128 BC7): run %s' % (ic, n, ICON_BYTES, make_hint))
            if os.path.getmtime(icon_src) > os.path.getmtime(ib):
                r.error('%s changed after %s was made (make doesn\'t track it): touch layout.py, then run %s'
                        % (os.path.relpath(icon_src, app_dir), ic, make_hint))
    elif os.path.exists(ib):
        r.error('%s is left over, but layout.py has no icon: run %s' % (ic, make_hint))
    return j


def repo_packages(repo):
    sys.path.insert(0, HERE)
    import repo as repo_py
    pk, taken = {}, {}
    p = os.path.join(repo, 'Packages')
    if os.path.exists(p):
        for d in repo_py.stanzas(open(p, encoding='utf-8').read()): pk[d['Package']] = d
    m = os.path.join(repo, 'mirrors.json')
    if os.path.exists(m):
        for e in json.load(open(m)): taken[e.get('slug')] = 'a package from github.com/%s (%s/mirrors.json)' % (e.get('github', '?'), repo)
    return pk, taken

def vercmp(a, b):   # fb_vercmp (sdk/runtime/fbutil.h): what the store and phoned use
    i = k = 0
    while i < len(a) or k < len(b):
        if i < len(a) and k < len(b) and a[i].isdigit() and b[k].isdigit():
            x = re.match(r'\d+', a[i:]).group(); y = re.match(r'\d+', b[k:]).group()
            if int(x) != int(y): return -1 if int(x) < int(y) else 1
            i += len(x); k += len(y)
        else:
            ca, cb = (a[i] if i < len(a) else ''), (b[k] if k < len(b) else '')
            if ca != cb: return -1 if ca < cb else 1
            i += 1; k += 1
    return 0

def local_taken():
    """Package slugs this checkout already uses for payloads (repo/*.json, sdk/*/app.json): an app can't reuse one."""
    taken = dict(RESERVED)
    rd = os.path.join(ROOT, 'repo')
    for f in sorted(os.listdir(rd)) if os.path.isdir(rd) else []:
        if f.endswith('.json') and f != 'local.json':
            try:
                for e in json.load(open(os.path.join(rd, f))): taken.setdefault(e.get('slug'), '%s in repo/%s' % (e.get('name', 'a package'), f))
            except (ValueError, OSError, AttributeError): pass
    return taken


def check(app_dirs, repo=None, build=True, make=None, build_dir='build'):
    make = make or os.environ.get('MAKE') or 'make'
    pk, taken = repo_packages(repo) if repo else ({}, {})
    taken = dict(local_taken(), **taken)
    reports, slugs = [], {}
    for d in app_dirs:
        d = d.rstrip('/') or '.'
        name = os.path.basename(os.path.abspath(d))
        r = Report(name); reports.append(r)
        app = makefile_app(d)
        hint = 'make layout APP=%s' % name if os.path.abspath(os.path.dirname(os.path.abspath(d))) == os.path.join(ROOT, 'apps') else 'make layout'
        if not os.path.exists(os.path.join(d, 'layout.py')): r.error('no layout.py in %s' % d); continue
        p = subprocess.run([sys.executable, os.path.abspath(__file__), '--probe', d], capture_output=True, text=True)
        try: rec = json.loads(p.stdout)
        except ValueError:
            r.error('could not load layout.py:\n%s' % (p.stderr.strip() or p.stdout.strip())); continue
        kw = rec['kw']
        if kw: check_args(r, kw, rec['glyphs'])
        if rec['error'] and not r.errors: r.error('layout.py failed: %s' % rec['error'])
        if not r.errors and not kw: r.error('layout.py made no App(...)')
        if not r.errors and not rec['main']: r.error('layout.py never calls app.main() (end it with: if __name__ == \'__main__\': app.main())')
        if r.errors: continue
        if rec['icon_src']: check_icon_source(r, rec['icon_src'])
        if build:
            q = subprocess.run([make, '--no-print-directory', '-C', d, 'layout'], capture_output=True, text=True)
            if q.returncode:
                r.error('make layout failed:\n%s' % '\n'.join((q.stdout + q.stderr).strip().splitlines()[-25:])); continue
        j = check_build(r, d, kw, rec['icon_src'], hint, build_dir)
        if not j: continue
        slug = j['slug']
        if app and app != slug: r.warn('slug %s differs from APP := %s in the Makefile (%s installs as %s)' % (slug, app, os.path.join(os.path.normpath(build_dir), app + '.elf'), slug))
        if slug in taken: r.error('slug %s is taken by %s' % (slug, taken[slug]))
        if slug in slugs: r.error('slug %s is also used by %s' % (slug, slugs[slug]))
        else: slugs[slug] = name
        r.summary = '%s %s, %s' % (slug, j['version'], 'icon %s' % os.path.relpath(rec['icon_src'], d) if rec['icon_src'] else 'glyph %s (no icon)' % kw['glyph'])
        old = pk.get(slug)
        if old and old.get('Version'):
            c = vercmp(j['version'], old['Version'])
            if c < 0: r.error('version %s is older than %s in %s: stores keep the newer one' % (j['version'], old['Version'], repo))
            elif c == 0: r.warn('version %s is already in %s: if the app changed, bump it, or stores won\'t offer the update' % (j['version'], repo))
    bad = 0
    for r in reports:
        r.show(); bad += bool(r.errors)
    ok = len(reports) - bad
    print('check: %d app%s ok%s' % (ok, '' if ok == 1 else 's', ', %d with errors' % bad if bad else ''))
    return 1 if bad else 0

def main(argv):
    if len(argv) == 2 and argv[0] == '--probe': probe(argv[1]); return 0
    repo, build, make, build_dir, dirs = None, True, None, 'build', []
    it = iter(argv)
    for a in it:
        if a == '--repo': repo = next(it, None)
        elif a == '--no-build': build = False
        elif a == '--make': make = next(it, None)
        elif a == '--build': build_dir = next(it, None) or 'build'
        elif a in ('-h', '--help'): print(__doc__); return 0
        elif a.startswith('-'): print('check_app.py: unknown option %s (see --help)' % a); return 2
        else: dirs.append(a)
    if not dirs: print(__doc__); return 2
    return check(dirs, repo, build, make, build_dir)

if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
