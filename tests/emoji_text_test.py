#!/usr/bin/env python3
"""sdk/runtime/emoji_text.h (emoji out of text for the game): emoji_text_test.c. Run from the repo root."""
import os, subprocess, sys
os.makedirs('tests/build', exist_ok=True)
subprocess.check_call(['cc', '-O1', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-Isdk/runtime', '-o',
                       'tests/build/emoji_text_test', 'tests/emoji_text_test.c'])
sys.exit(subprocess.call(['tests/build/emoji_text_test']))
