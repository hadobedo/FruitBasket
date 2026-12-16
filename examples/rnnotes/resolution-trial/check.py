"""Desktop proof for the standalone owned Resolution Trial (slug rnres). Run with `make trial` (or after `make all desktop`:
    RNRES_OUT=<make OUT> python3 check.py), writes $RNRES_OUT/evidence/*, exits 1 on any failure.
Checks:
 1. layout: Resolution Trial / rnres, the 384 x 640 fallback (PIC_HD0..10 + PANEL_PortraitFallback), the eight named
    slots TXT_FRUITBASKET_S0..7 + INT_OWNED_READY, owned images IMG_Owned0..7, and owned.h's fruitbasket_s0..7 names.
 2. desktop A/B (driver.h on the real runtime.cpp, RN_SETTLE build): open == down (A idle), right == left (B idle),
    every one of the eight 128 x 128 layout cells shows its frame's marker and corner and differs between A and B,
    on the 384 x 640 fallback frame AND on the 512 x 1024 image built from the eight rn_snapshot_square squares.
 3. no network: strace of the desktop renderer shows no socket/connect calls.
 4. ELF: plain payload (not install-*.elf), built with RN_SETTLE + FB_OWNED_PORTRAIT, has the SDK owned transfer
    (phone_owned / owned_link) and its "owned: ..." log lines, no T3 origin/pairing strings. sha256 written."""
import hashlib, os, re, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FB = Path(os.environ.get("FRUITBASKET") or HERE.parents[3])
OUT = Path(os.environ.get("RNRES_OUT")
           or Path(os.environ.get("TMPDIR") or Path.home() / ".cache" / "tmp") / "rnres-build")
sys.path.insert(0, str(FB / "sdk/layout"))
from phonekit.portrait import decode_frame  # noqa: E402
from phonekit.picture import decode_bc7_mode6  # noqa: E402
from PIL import Image  # noqa: E402

B = OUT / "owned"
EV = OUT / "evidence"
EV.mkdir(parents=True, exist_ok=True)
MARK = {"A": (0xff, 0xd3, 0x4d), "B": (0x4d, 0xd2, 0xff)}
errors, notes = [], []


def ok(cond, msg):
    (notes if cond else errors).append(("ok   " if cond else "FAIL ") + msg)


# 1. layout
app = __import__("json").loads((B / "app.json").read_text())
ok(app["name"] == "Resolution Trial" and app["slug"] == "rnres", f"app.json name/slug: {app['name']} / {app['slug']}")
gen = (B / "app_gen.h").read_text()
ok(all(f"TXT_FRUITBASKET_S{i}" in gen for i in range(8)) and "INT_OWNED_READY" in gen, "eight named slots + ready int")
ok(all(f"PIC_HD{i}" in gen for i in range(11)), "fallback 384 x 640 pictures PIC_HD0..10")
rbf = (B / "rbf/screen.rbf").read_bytes()
ok(b"PANEL_PortraitFallback" in rbf and b"PANEL_PortraitOwned" in rbf, "rbf: fallback panel + owned panel")
ok(all(b"IMG_Owned%d" % i in rbf for i in range(8)), "rbf: IMG_Owned0..7")
owned_h = (FB / "sdk/react-native/owned.h").read_text()
names = re.findall(r'"(fruitbasket_s\d)"', owned_h)
ok(names == [f"fruitbasket_s{i}" for i in range(8)], f"owned.h slot names: {', '.join(names)}")

# 2. desktop A/B
run = OUT / "desktop-run"
(run / "build").mkdir(parents=True, exist_ok=True)
trace = EV / "strace-network.log"
subprocess.run(["strace", "-f", "-qq", "-e", "trace=socket,connect,bind,sendto", "-o", str(trace),
                str(B / "rn-test")], cwd=run, check=True)


def owned_image(raw):
    assert len(raw) == 8 * 65536
    img = Image.new("RGB", (512, 1024))
    for k in range(8):
        img.paste(Image.fromarray(decode_bc7_mode6(raw[k * 65536:(k + 1) * 65536], 64, 64)).convert("RGB"),
                  (k % 2 * 256, k // 2 * 256))
    return img


views = {"fallback": {}, "owned": {}}
for key in ("open", "down", "right", "left"):
    views["fallback"][key] = decode_frame((run / "build" / f"{key}.bc7").read_bytes()).convert("RGB")
    views["owned"][key] = owned_image((run / "build" / f"{key}-owned.bc7").read_bytes())
for kind, want in (("fallback", (384, 640)), ("owned", (512, 1024))):
    f = views[kind]
    ok(f["open"].size == want, f"{kind}: size {f['open'].size}")
    ok(f["open"].tobytes() == f["down"].tobytes(), f"{kind}: frame A unchanged while idle (open == down)")
    ok(f["right"].tobytes() == f["left"].tobytes(), f"{kind}: frame B unchanged while idle (right == left)")
    sx, sy = f["open"].width / 256, f["open"].height / 512
    bad = []
    for letter, img in (("A", f["open"]), ("B", f["right"])):
        for i in range(8):
            x, y = i % 2 * 128, i // 2 * 128
            for name, (u, v) in (("marker", (6, 8)), ("corner", (124, 124))):
                p = img.getpixel((int((x + u) * sx), int((y + v) * sy)))
                if not all(abs(a - b) <= 48 for a, b in zip(p, MARK[letter])):
                    bad.append(f"{letter}{i + 1} {name} {p}")
    ok(not bad, f"{kind}: all 16 markers + corners match their frame" + (f" ({bad})" if bad else ""))
    same = [i + 1 for i in range(8) if f["open"].crop(box := (round(i % 2 * 128 * sx), round(i // 2 * 128 * sy),
            round((i % 2 * 128 + 128) * sx), round((i // 2 * 128 + 128) * sy))).tobytes()
            == f["right"].crop(box).tobytes()]
    ok(not same, f"{kind}: every cell differs between A and B" + (f" (same: {same})" if same else ""))
    ab = Image.new("RGB", (want[0] * 2 + 8, want[1]), (60, 60, 60))
    ab.paste(f["open"], (0, 0)); ab.paste(f["right"], (want[0] + 8, 0))
    ab.save(EV / f"{kind}-ab.png")
ok(views["owned"]["open"].resize((384, 640), Image.BILINEAR).tobytes() != views["fallback"]["open"].tobytes(),
   "owned squares are a different (higher resolution) picture than the fallback")

# 3. network
calls = [l for l in trace.read_text().splitlines() if re.search(r"\b(socket|connect|bind|sendto)\(", l)]
ok(not calls, f"desktop renderer made no network calls ({len(calls)} socket/connect/bind/sendto)")

# 4. ELF
elf = B / "rnres.elf"
data = elf.read_bytes()
mode = (B / "rn-mode").read_text().strip()
ok(mode == "native= settle=1 provider= owned=1", f"rn-mode: {mode}")
ok(data[:4] == b"\x7fELF" and not (B / "install-rnres.elf").exists(), "plain payload ELF, no installer built")
syms = subprocess.run(["llvm-nm", str(elf)], capture_output=True, text=True).stdout
for s in ("phone_owned_submit", "phone_owned_supported", "phone_owned_status", "phone_owned_cancel",
          "owned_link_phone", "owned_link_frame", "owned_link_put", "owned_tick", "rn_snapshot_square"):
    ok(re.search(rf"\b{s}\b", syms) is not None or s.encode() in data, f"ELF links {s}")
logs = [b"owned: snapshot %u sent (512 x 1024, 8 squares)", b"owned: showing 512 x 1024",
        b"owned: back to 384 x 640", b"owned: the host takes no snapshots: 384 x 640 pictures only",
        b"owned: no snapshots from here (no host support yet): 384 x 640 pictures"]
ok(all(l in data for l in logs), "ELF has the owned transfer / fallback log lines")
for n in (b"fruitbasket_s0", b"fruitbasket_s7", b"Resolution trial", b"rnres"):
    ok(n in data, f"ELF contains {n.decode()!r}")
for n in (b"192.168.1.111", b"T3_TEST_UPLOADS", b"t3reader", b"3773"):
    ok(n not in data, f"ELF has no T3 pairing/origin string {n.decode()!r}")
sha = hashlib.sha256(data).hexdigest()
(EV / "rnres.elf.sha256").write_text(f"{sha}  rnres.elf\n")
notes.append(f"info rnres.elf {len(data)} bytes sha256 {sha}")

report = "\n".join(notes + errors)
(EV / "check.log").write_text(report + "\n")
print(report)
sys.exit(1 if errors else 0)
