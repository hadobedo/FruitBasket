"""Apps' own radio stations (sdk/runtime/fbstation.c) against a fake game, two apps at once (forked), on the PC.
Also checks the song-line cave's instructions with objdump and the catalog cave against icat.asm (nasm).

Run from the repo root: python3 tests/station_test.py [-v]
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
RT = ROOT / "sdk/runtime"

EXPECT = [   # the song-line cave (fbstation.c blank_code), as objdump prints it (branch targets: offsets in the cave)
    "movabs $0x10700080,%r11", "mov    $0x10,%eax", "cmp    (%r11),%rdi", "je     0x1e", "add    $0x8,%r11", "dec    %eax",
    "jne    0xf", "jmp    0x21", "xor    %eax,%eax", "ret", "push   %rbp", "mov    %rsp,%rbp",
    "push   %r14", "push   %rbx", "jmp    0x1f482b7", "int3", "int3", "int3",
]

def main():
    with tempfile.TemporaryDirectory(prefix="station_test.") as d:
        exe = os.path.join(d, "station_test")
        cc = ["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wno-unused-function", "-I", str(RT), f'-DDIRV="{d}"',
              str(ROOT / "tests/station_test.c"), "-o", exe, "-lpthread"]
        subprocess.run(cc, check=True)
        r = subprocess.run([exe] + (["-v"] if "-v" in sys.argv else []), capture_output=True, text=True, timeout=60)
        sys.stdout.write(r.stdout)
        if r.returncode:
            sys.stderr.write(r.stderr)
            sys.exit("station_test failed")
        dis = subprocess.run(["objdump", "-D", "-b", "binary", "-m", "i386:x86-64", "--adjust-vma=0x9400100",
                              os.path.join(d, "blank.bin")], capture_output=True, text=True, check=True).stdout
        got = [l.split("\t")[2].strip() for l in dis.splitlines() if l.startswith(" ") and len(l.split("\t")) >= 3]
        got = [g.split("<")[0].strip() for g in got]
        # (relative branch targets print as absolute: shift the in-cave ones by the cave's address)
        exp = ["%s0x%x" % (e[:e.rindex("0x")], 0x9400100 + int(e[e.rindex("0x"):], 16)) if e.startswith("j") and e != EXPECT[14] else e for e in EXPECT]
        if got != exp:
            sys.exit("song-line cave:\n  got      %s\n  expected %s" % (got, exp))
        dis = subprocess.run(["objdump", "-D", "-b", "binary", "-m", "i386:x86-64", "--adjust-vma=0x9400100",
                              os.path.join(d, "blank_chain.bin")], capture_output=True, text=True, check=True).stdout
        got = [l.split("\t")[2].strip().split("<")[0].strip() for l in dis.splitlines() if l.startswith(" ") and len(l.split("\t")) >= 3]
        if got[:10] != exp[:10] or got[10] != "jmp    0x936b570" or any(g != "int3" for g in got[11:]):
            sys.exit("song-line cave (chained): %s" % got)
        print("station_test: song-line cave ok (own bytes and chained)")
        # the catalog cave: fbstation.c's bytes are sdk/runtime/icat.asm's
        subprocess.run(["nasm", "-f", "bin", "-o", os.path.join(d, "icat_asm.bin"), str(RT / "icat.asm")], check=True)
        if open(os.path.join(d, "icat.bin"), "rb").read() != open(os.path.join(d, "icat_asm.bin"), "rb").read():
            sys.exit("catalog cave: fbstation.c's ICAT_CODE isn't icat.asm (assemble it and copy the bytes)")
        sys.path.insert(0, str(ROOT / "sdk/layout"))
        from phonekit.picture import station_key
        assert station_key("fruityfish") == 0x609ce045c04c2500 and station_key("StationTest", "main") == 0x8c06328f0072180c
        print("station_test: catalog cave ok (icat.asm), picture keys match phonekit")

if __name__ == "__main__":
    main()
