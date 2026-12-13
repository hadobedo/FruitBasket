#!/usr/bin/env python3
"""phoned's hook-site writes (PH_HOOKW, fbcode.h fb_hook_write): hookwrite_test.c with host.c's cp_* / hk_* code in it,
on a made-up game. Run from the repo root."""
import os, subprocess, sys
s = open('sdk/runtime/host.c').read()
defs = s[s.index('// ---- eboot sites / caves'):s.index('static const uint8_t ORIG')]
defs += s[s.index('// The code space (fbcode.h, cp_*)'):s.index('static int cp_module')]
mod = s[s.index('static int cp_module'):]; mod = mod[:mod.index('\n}\n') + 3]
body = defs + mod + s[s.index('// ---- code space for payloads'):s.index('// ---- GPU memory of our own')] + s[s.index('// CODEW (fbcode.h'):s.index('static void dp_tick')]
os.makedirs('tests/build', exist_ok=True)
open('tests/build/hookwrite_test.c', 'w').write(open('tests/hookwrite_test.c').read().replace('/*@BODY@*/', body))
subprocess.check_call(['cc', '-O1', '-Wall', '-Wno-unused-function', '-Isdk/runtime', '-o', 'tests/build/hookwrite_test', 'tests/build/hookwrite_test.c'])
sys.exit(subprocess.call(['tests/build/hookwrite_test']))
