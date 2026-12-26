"""Build and run the springboard test (springboard_test.c) on this machine (x86-64 Linux; no console).
Assembles two notify bodies of different instruction lengths, then runs the protocol test, and the same swaps without
the protocol (the control, expected to fail: it shows the test can see torn code).
It keeps up to 17 threads busy for 20 to 40 seconds, so on a PC it runs once for each version of the code: when the
same test program and the same hook code already passed here, it is skipped. --force runs it anyway; CI always runs it.
usage: python tests/springboard_test.py [--seconds 20] [--cc clang] [--force]"""
import argparse, hashlib, os, subprocess, sys
from pathlib import Path
ap = argparse.ArgumentParser(); ap.add_argument('--seconds', default='20'); ap.add_argument('--cc', default='clang'); ap.add_argument('--no-control', action='store_true')
ap.add_argument('--force', action='store_true')
args = ap.parse_args()
root = Path(__file__).resolve().parents[1]; rt = root / 'sdk/runtime'; out = root / 'tests/build'; out.mkdir(parents=True, exist_ok=True)
subprocess.run([sys.executable, str(rt / 'mkcaves.py'), str(out)], check=True, stdout=subprocess.DEVNULL)
head = 'BITS 64\nDEFAULT REL\n%define THIS_ORG NT_BODY\n%include "ctl.inc"\n%include "spring.inc"\nORG NT_BODY\n    push rax\n    push rcx\n'
tail = '    pop rcx\n    pop rax\n    jmp SB_NT+SB_TAIL\n'
# A: counts at CTL+0x100, then 1-byte-ish ops; B: counts at CTL+0x110, then 5..10-byte ops (A's bytes mid-B are garbage)
a = head + '    lock inc dword [CTL+0x100]\n' + '    inc eax\n    dec ecx\n    nop\n' * 40 + tail
b = head + '    lock inc dword [CTL+0x110]\n' + '    mov eax, 0x0b0b0b0b\n    mov rcx, 0x0f0f0f0f0f0f0f0f\n' * 12 + tail
for n, src in (('body_a', a), ('body_b', b)):
    (out / (n + '.asm')).write_text(src)
    subprocess.run(['nasm', '-f', 'bin', '-I', str(rt) + '/', str(out / (n + '.asm')), '-o', str(out / (n + '.bin'))], check=True)
exe = out / 'springboard_test'
subprocess.run([args.cc, '-O2', '-Wall', '-Wextra', '-Werror', '-pthread', str(root / 'tests/springboard_test.c'), '-o', str(exe)], check=True)
bins = [str(out / (name + '.bin')) for name in ('sb', 'body_a', 'body_b', 'sb2', 'pp')]
# what runs, byte for byte: the test program, the springboards and the hook code
passed = out / 'springboard_test.passed'
key = hashlib.sha256(b''.join(hashlib.sha256(Path(p).read_bytes()).digest() for p in (exe, *bins))).hexdigest()
if not args.force and not os.environ.get('CI') and passed.exists() and passed.read_text() == key:
    print('skipped: this same code already passed here (--force runs it again)'); sys.exit()
passed.unlink(missing_ok=True)
r = subprocess.run([str(exe), *bins, args.seconds])
if r.returncode: sys.exit('protocol test failed (%d)' % r.returncode)
if not args.no_control:
    for mode, what in (('unsafe', 'live rewrite without the protocol'), ('nosettle', 'the hook on again right after the rewrite')):
        c = subprocess.run([str(exe), *bins, args.seconds, mode], stdout=subprocess.DEVNULL)
        print('control (%s): %s' % (what, 'failed as expected (%d)' % c.returncode if c.returncode else 'did not fail this run'))
if float(args.seconds) >= 20: passed.write_text(key)
