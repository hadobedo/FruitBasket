#!/usr/bin/env python3
"""run.py [NAME...]: run tests/*_test.py (make test), or only the ones with a NAME in their file name (make test T="owned rn_").

JOBS=n runs n at a time. The default is one for every 4 CPUs, at most 4: some tests check timing and fail on a busy PC.
Every test runs even after one fails; a failed one's output is shown. Exits 1 if any failed."""
import concurrent.futures, os, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ALONE = ['springboard_test']   # keeps several CPUs busy the whole time: runs after the others
# these write the same files in tests/build: one after another
SHARED = ['area_test', 'game_toast_test', 'hookwrite_test']


def run(names):
    failed = []
    for n in names:
        t = time.monotonic()
        r = subprocess.run([sys.executable, 'tests/%s.py' % n], cwd=ROOT, env=ENV, stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
        print('%s %s (%.1f s)' % ('FAILED:' if r.returncode else 'ok', n, time.monotonic() - t), flush=True)
        if r.returncode: failed.append((n, r.stdout))
    return failed


ENV = dict(os.environ, PYTHONPATH=str(ROOT / 'sdk/layout'))
tests = sorted(p.stem for p in (ROOT / 'tests').glob('*_test.py'))
if sys.argv[1:]: tests = [t for t in tests if any(a in t for a in sys.argv[1:])]
if not tests: sys.exit('no test matches: ' + ' '.join(sys.argv[1:]))
jobs = int(os.environ.get('JOBS') or max(1, min(4, len(os.sched_getaffinity(0)) // 4)))
shared = [t for t in tests if t in SHARED]
groups = [[t] for t in tests if t not in SHARED + ALONE] + ([shared] if shared else [])
with concurrent.futures.ThreadPoolExecutor(jobs) as pool: failed = [f for r in pool.map(run, groups) for f in r]
failed += run([t for t in tests if t in ALONE])
for n, out in failed: print('\n==== %s\n%s' % (n, out))
if failed: sys.exit('FAILED: ' + ' '.join(n for n, _ in failed))
print('all tests passed (%d)' % len(tests))
