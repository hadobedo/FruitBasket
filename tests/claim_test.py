#!/usr/bin/env python3
"""sdk/runtime/fbclaim.h (one app at a time: phone_claim): claim_test.c, with real processes. Run from the repo root."""
import os, subprocess, sys, tempfile
os.makedirs('tests/build', exist_ok=True)
subprocess.check_call(['cc', '-O1', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-Isdk/runtime', '-o',
                       'tests/build/claim_test', 'tests/claim_test.c'])
with tempfile.TemporaryDirectory() as d:
    sys.exit(subprocess.call(['tests/build/claim_test', os.path.join(d, 'claims')]))
