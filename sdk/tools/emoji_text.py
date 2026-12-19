#!/usr/bin/env python3
"""sdk/runtime/emoji_bmp.h: the characters below U+10000 that are emoji on their own (Emoji_Presentation, from
Unicode's emoji-test.txt: fully-qualified with no U+FE0F). emoji_text.h drops them from text bound for the game, whose
fonts draw every emoji as a box. Everything from U+1F000 up is dropped without a table.

  python3 sdk/tools/emoji_text.py [emoji-test.txt]     (Debian / Ubuntu: unicode-data)
"""
import re, sys
src = sys.argv[1] if len(sys.argv) > 1 else '/usr/share/unicode/emoji/emoji-test.txt'
ver, cps = '?', set()
for line in open(src, encoding='utf-8'):
    if line.startswith('# Version:'): ver = line.split(':')[1].strip()
    m = re.match(r'([0-9A-F ]+); fully-qualified', line)
    if m:
        c = [int(x, 16) for x in m.group(1).split()]
        if len(c) == 1 and c[0] < 0x10000: cps.add(c[0])
cps = sorted(cps)
with open('sdk/runtime/emoji_bmp.h', 'w', newline='\n') as f:
    f.write('// made by sdk/tools/emoji_text.py from Unicode emoji-test.txt %s: do not edit\n#pragma once\n#include <stdint.h>\n' % ver)
    f.write('#define FB_EMOJI_BMP_N %d\nstatic const uint16_t FB_EMOJI_BMP[FB_EMOJI_BMP_N] = {\n' % len(cps))
    for i in range(0, len(cps), 12): f.write('   ' + ''.join(' 0x%04X,' % c for c in cps[i:i + 12]) + '\n')
    f.write('};\n')
print(len(cps), 'characters, Unicode emoji', ver)
