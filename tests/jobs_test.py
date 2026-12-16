#!/usr/bin/env python3
"""phone_job and app_stop (sdk/runtime/jobs.h): tests/jobs_test.c built with one and two workers, without app_stop (an
older app), with ThreadSanitizer when clang has it, and a job that ignores its cancel. Then client.c's wiring: done
callbacks from the main loop, and both ways out go through lifecycle_stop before settings are saved and the host is told.
Run from the repo root: python3 tests/jobs_test.py (clang)"""
import re, subprocess, tempfile
from pathlib import Path

with tempfile.TemporaryDirectory() as temp:   # (tempfile honours $TMPDIR)
    out = Path(temp)
    base = ['clang', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-pthread', '-Isdk/runtime', 'tests/jobs_test.c']
    builds = {'one': [], 'explicit_stack': ['-DPHONE_JOB_STACK_BYTES=2097152'], 'two': ['-DPHONE_JOB_WORKERS=2'], 'old': ['-DNO_APP_STOP'],
              'stuck': ['-DPHONE_JOB_STOP_WAIT_S=0.3'], 'stuck_old': ['-DPHONE_JOB_STOP_WAIT_S=0.3', '-DNO_APP_STOP']}
    for name, flags in builds.items():
        subprocess.run(base + flags + ['-o', out / name], check=True)
        subprocess.run([out / name] + (['stuck'] if name.startswith('stuck') else []), check=True)
    tsan = subprocess.run(base + ['-fsanitize=thread', '-DPHONE_JOB_WORKERS=2', '-o', out / 'tsan'], capture_output=True)
    if tsan.returncode == 0:
        subprocess.run([out / 'tsan'], check=True, env={'TSAN_OPTIONS': 'halt_on_error=1'})
    else:
        print('jobs: no ThreadSanitizer here, skipped')

src = Path('sdk/runtime/client.c').read_text()
main = src[src.index('int main(void)'):]
assert '#include "jobs.h"' in src
assert re.search(r'rx\(\); if \(ti_tick\(\)\) g_evs\+\+; if \(jobs_deliver\(PHONE_JOB_PER_PASS\)\) g_evs\+\+;', main), 'done on the main loop'
assert main.index('app_init();') < main.index('jobs_deliver(')
sup = main[main.index('superseded by a newer run'):]
assert sup.index('lifecycle_stop(') < sup.index('return 0;'), 'a newer run: app_stop before exiting'
end = main[main.rindex('lifecycle_stop('):]
assert end.index('lifecycle_stop(') < end.index('phone_pref_save()') < end.index('PH_BYE'), 'stop: app_stop, settings, then bye'
print('jobs: ok')
