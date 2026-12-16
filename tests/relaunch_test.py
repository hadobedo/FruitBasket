#!/usr/bin/env python3
"""An app that stopped starts again once it's installed again (host.c apps_launch / launch_note): relaunch_test.c with
host.c's launch code. Run from the repo root."""
import os, subprocess, sys
s = open('sdk/runtime/host.c').read()
def cut(a, b): i = s.index(a); return s[i:s.index(b, i)]
body = cut('#define LAUNCH_TRIES', 'static int launch_failures')
body += cut('static struct launch *launch_get', 'static int elf_send')
body += cut('static void apps_launch', '// ---- phoned updates')
c = open('tests/relaunch_test.c').read().replace('/*@HOST@*/', body)
os.makedirs('tests/build', exist_ok=True); open('tests/build/relaunch_test.c', 'w').write(c)
subprocess.check_call(['cc', '-O1', '-Wall', '-Wno-unused-function', '-Wno-unused-value', '-Wno-format-truncation', '-o', 'tests/build/relaunch_test', 'tests/build/relaunch_test.c'])
sys.exit(subprocess.call(['tests/build/relaunch_test']))
