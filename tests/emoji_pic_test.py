#!/usr/bin/env python3
"""sdk/emoji/fb_emoji.c (emoji as a picture): emoji_pic_test.c with a table from sdk/emoji/emoji.py. Needs the Noto
Color Emoji font and emoji-test.txt (Debian / Ubuntu: fonts-noto-color-emoji unicode-data); skipped without them.
Run from the repo root."""
import os, subprocess, sys
if not os.path.exists('/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf') or not os.path.exists('/usr/share/unicode/emoji/emoji-test.txt'):
    print('emoji pictures: skipped (no Noto Color Emoji or emoji-test.txt)'); sys.exit(0)
os.makedirs('tests/build', exist_ok=True)
if not os.path.exists('tests/build/fb_emoji_data.h') or os.path.getmtime('tests/build/fb_emoji_data.h') < os.path.getmtime('sdk/emoji/emoji.py'):
    subprocess.check_call([sys.executable, 'sdk/emoji/emoji.py', 'tests/build/fb_emoji_data.h'])
subprocess.check_call(['cc', '-O1', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-Isdk/runtime', '-Isdk/emoji', '-Itests/build',
                       '-o', 'tests/build/emoji_pic_test', 'tests/emoji_pic_test.c', 'sdk/emoji/fb_emoji.c', '-lm'])
sys.exit(subprocess.call(['tests/build/emoji_pic_test']))
