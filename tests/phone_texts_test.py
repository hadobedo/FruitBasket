#!/usr/bin/env python3
"""The phone's values and texts (nt.asm NT_SVC): the cave run on this PC against stand-ins for the game functions it
calls, which check the stack (phone_texts_cave_test.c).
Run from the repo root: python3 tests/phone_texts_test.py (x86-64 Linux, clang, nasm)"""
import os, subprocess, sys
out = 'tests/build/phone_texts'; os.makedirs(out, exist_ok=True)
subprocess.run([sys.executable, 'sdk/runtime/mkcaves.py', out], check=True, stdout=subprocess.DEVNULL)
subprocess.run(['clang', '-O1', '-Wall', '-Werror', '-mno-red-zone', '-o', out + '/test', 'tests/phone_texts_cave_test.c'], check=True)
if subprocess.call([out + '/test', out + '/nt.bin']): sys.exit('FAIL: the cave test')
