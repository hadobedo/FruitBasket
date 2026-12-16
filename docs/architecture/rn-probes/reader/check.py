"""Run the real renderer against synthetic T3 or gateway responses."""

import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "sdk/layout"))
from phonekit.picture import decode_bc7_mode6

standalone = sys.argv[1] == "--standalone"
direct = standalone or sys.argv[1] == "--direct"
build = "build/" if standalone else "build/direct/" if direct else "build/reader/"


def frame(seq, action, text=b"", scroll=0):
    if standalone:
        keys = ["open", "up", "down", "left", "right", "", "draft", "cancel", "failed"]
        if scroll:
            keys[1:3] = (
                ["pageUp", "pageDown"] if scroll == 2 else ["fastUp", "fastDown"]
            )
        renderer.stdin.write(struct.pack("16s768s", keys[action].encode(), text))
        renderer.stdin.flush()
        raw = renderer.stdout.read(131072)
        assert len(raw) == 131072
        return raw
    missing = 0xFFFFFFFF
    data = bytearray(131072)
    for _ in range(10):
        sock.sendto(
            struct.pack("=IIHH768s", seq, missing, action, scroll, text),
            ("127.0.0.1", 48372 if direct else 49180),
        )
        while missing:
            try:
                part = sock.recv(8192)
            except TimeoutError:
                break
            tag, i = struct.unpack_from("=II", part)
            i &= 0x3FFFFFFF
            if tag == seq:
                data[i * 4096 : (i + 1) * 4096] = part[8:]
                missing &= ~(1 << i)
        if not missing:
            return bytes(data)
    raise RuntimeError("Frame timeout")


def portrait(raw):
    image = Image.new("RGB", (256, 512))
    for top in (0, 256):
        block = raw[top * 256 : top * 256 + 65536]
        image.paste(Image.fromarray(decode_bc7_mode6(block, 64, 64)), (0, top))
    return image


with (
    tempfile.TemporaryDirectory() as tmp,
    socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock,
):
    for name in [] if direct else ["cert.pem", "key.pem"]:
        (Path(tmp) / name).symlink_to(Path(sys.argv[1]).resolve() / name)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 524288)
    sock.settimeout(0.25)
    proxy = subprocess.Popen(
        [sys.executable, "../reader/direct_fixture.py"]
        if direct
        else [sys.executable, "../reader/gateway.py", tmp, "--desktop", "--sample"]
    )
    renderer = (
        subprocess.Popen(
            [build + "rn-test"], stdin=subprocess.PIPE, stdout=subprocess.PIPE
        )
        if standalone
        else subprocess.Popen([build + "renderer"])
    )
    try:
        time.sleep(0.3)
        assert proxy.poll() is None and renderer.poll() is None
        keys = [0, 2, 1, 4, 5, 1, 5] + [1] * 25 + [4, 3, 3, 3]
        offset = 0
        if direct:
            # B x 12 receives an excessive grant. The phone must stay on pairing
            # until A x 12 receives the exact requested scopes.
            for key in [0] + [4, 2, 4] * 12 + [4] + [4, 4] * 12 + [4]:
                offset += 1
                frame(offset, key)
        frames = [frame(offset + i + 1, key) for i, key in enumerate(keys)]
        for label, i in zip(
            ["threads", "messages", "updated", "history"], [0, 3, 4, -5]
        ):
            portrait(frames[i]).save(build + label + ".png")
        if direct:
            r, g, b = np.asarray(portrait(frames[-5])).transpose(2, 0, 1)
            assert np.count_nonzero((r < 40) & (g > 215) & (b > 215)) > 3000
        assert frames[0] == frames[2] == frames[-3] != frames[1]
        assert frames[0] == frames[-1]
        assert frames[3] != frames[4] == frames[-4]
        assert frames[5] == frames[6]
        assert frames[-5] != frames[4]
        print("Live updates, scroll, history and navigation passed")
        seq = offset + len(keys)

        def step(key, label=None, text=b"", scroll=0):
            global seq
            seq += 1
            raw = frame(seq, key, text, scroll)
            if label:
                portrait(raw).save(build + label + ".png")
            return raw

        if direct:
            assert step(2, scroll=2) != frames[0]
            assert step(1, scroll=2) == frames[0]
            step(3)
            for _ in range(3):
                step(2)
            project_filter = step(2)
            projects = step(4, "projects")
            assert projects != frames[0]
            assert step(3) == project_filter
            assert step(4) == projects
            assert step(4) != frames[0]
            step(3)
            step(1)
            assert step(4) == frames[0]
            for _ in range(7):
                step(2)
            assert step(2, "last") != frames[0]
            assert step(2) == frames[0]
            assert frames[4] != frames[5]
        step(3)
        step(4, "search")
        result = step(6, "filtered", b"Phone layout")
        assert result != frames[0]
        step(3)
        step(1)
        assert step(4) == frames[0]
        chat = step(4)
        menu = step(4, "actions")
        assert menu != chat
        if standalone:
            for _ in range(3):
                diff_action=step(2)
            assert step(4,"thread-diff")!=diff_action and step(3)==diff_action
            files_action=step(2)
            root=step(4,"workspace")
            folder=step(4,"directory")
            document=step(4,"workspace-file")
            assert len({files_action,root,folder,document,step(4,"workspace-next")})==5
            assert step(3)==folder and step(3)==root and step(3)==files_action
            assert step(3)==chat and step(4)==menu
            print("Thread diff, workspace browsing and paged file passed")
            for _ in range(3):
                step(1)
            shell = step(4, "terminal")
            actions = step(4)
            step(2)
            step(4)
            step(6, "command-review", b"echo fixture")
            step(4)
            step(2)
            assert step(4,"terminal-output") != shell
            step(3)
            step(3)
            assert step(4)==menu
        if direct:
            step(1)
            step(1)
            files = step(4, "attachments")
            first = step(4, "markdown-file")
            assert first != files and step(4, "markdown-file-next") != first
            assert step(3) == files
            step(2)
            image = step(4, "image-file")
            r, g, b = np.asarray(portrait(image)).transpose(2, 0, 1)
            assert np.count_nonzero((r < 40) & (g > 215) & (b > 215)) > 20000
            step(3)
            step(3)
            step(3)
            assert step(4) == menu
            print("Attachment list, paginated Markdown and image preview passed")
        step(2)
        step(2)
        expanded = step(4, "expanded")
        assert expanded != chat
        step(4)
        step(2)
        step(2)
        assert step(4) == chat
        step(4)
        step(4)
        assert step(7) == chat
        step(4)
        step(4)
        step(8, "keyboard")
        for key in [2, 2, 2, 4, 4, 4]:
            draft = step(key)
        assert draft != chat
        assert step(3) == chat
        step(4)
        step(4)
        if direct:
            assert step(7) == chat
            step(4)
            step(1)
            picker = step(4, "models")
            assert picker != chat
            assert step(2) != picker
            previous = chat
            chat = step(4, "chosen")
            assert chat != previous
            assert step(5) == chat
            step(4)
            step(4)
        preview = step(6, "draft", b"Hello from the phone")
        cancel = step(4, "confirm")
        assert step(4) == chat
        step(4)
        step(4)
        assert step(6, text=b"Hello from the phone") == preview
        assert step(4) == cancel
        step(2)
        step(2)
        step(4)
        assert step(7) == preview
        assert step(4) == cancel
        assert step(2, scroll=2) == cancel
        step(2)
        sent = step(4, "sent")
        assert frame(seq, 5 if standalone else 4) == sent
        assert sent != chat and sent == step(5)
        step(4)
        step(2)
        review = step(4, "review")
        assert step(3) == sent
        step(4)
        step(2)
        assert step(4) == review
        step(4)
        step(2)
        step(2, "allow")
        approved = step(4, "approved")
        assert frame(seq, 5 if standalone else 4) == approved
        assert approved != sent and approved == step(5)
        print("Draft, cancel, simulated send and one-time approval passed")
        if direct:
            home = step(3)
            focus = step(1, "navigation")
            assert focus != home and step(3) == home
            # New, Settings, Usage, Issues, Pulls, Chats.
            for key in (1, 1, 1):
                step(key)
            usage = step(4, "usage")
            assert usage != home
            assert step(4, "usage-models") != usage
            assert step(3) == usage
            step(3)
            step(2)
            month = step(4, "usage-month")
            assert month != usage
            # Shoulders at a list boundary focus the bar. From the bar they
            # switch tabs directly and retain the previous list and period.
            step(1, scroll=2)
            assert step(2, scroll=2) == home
            step(2, scroll=2)
            last_chat = step(2, scroll=2)
            step(2, scroll=2)
            assert step(1, scroll=2) == month
            step(1, scroll=2)
            assert step(2, scroll=2) == last_chat
            step(1, scroll=2)
            assert step(1, scroll=2) == home
            step(1, scroll=2)
            assert step(1, scroll=2) == month
            print("Shoulder switching, retained selection and Usage period passed")
            for key in (1, 1, 1, 1):
                step(key)
            issues = step(4, "issues")
            detail = step(4, "issue-detail")
            assert detail != issues
            actions = step(4, "issue-actions")
            step(4)
            preview = step(6, "comment-preview", b"**Works**")
            confirm = step(4, "comment-confirm")
            assert step(4) == detail
            assert step(4) == actions
            step(4)
            assert step(6, text=b"**Works**") == preview
            assert step(4) == confirm
            step(2)
            posted = step(4, "comment-posted")
            assert posted != detail and posted == frame(seq, 5 if standalone else 4)
            step(4)
            step(2)
            assert step(4, "comment-body") != posted
            step(4)
            step(2)
            step(2)
            step(4, "issue-states")
            step(4, "issue-confirm")
            step(2)
            changed = step(4, "issue-completed")
            assert changed != detail
            assert step(3) == issues
            step(3)
            step(2)
            assert step(4, "closed") != issues
            step(1)
            step(1)
            for key in (1, 1, 1):
                step(key)
            pulls = step(4, "pulls")
            pr = step(4, "pull-detail")
            assert pulls != home and pr != pulls
            step(4)
            step(2)
            assert step(4, "discussion") != pr
            step(4)
            step(2)
            step(2)
            assert step(4, "changes") != pr
            assert step(3) == pulls
            assert step(4) == pr
            for action, body in [(0, b"PR feedback"), (3, b"Review feedback")]:
                step(4)
                for _ in range(action):
                    step(2)
                step(4)
                step(6, text=body)
                step(4)
                step(2)
                saved = step(4, "pr-posted-" + str(action))
                assert saved != pr
            print("Provider usage, issue states, PR comments, review and diff passed")
            assert step(3) == pulls
            for key in (1, 1, 1, 1, 1, 1):
                step(key)
            assert step(4) == home
            for key in (1, 1):
                step(key)
            settings = step(4, "settings")
            assert settings != home
            for _ in range(4):
                step(2)
            assert step(4, "providers") != settings
            step(3)
            step(2)
            step(4, "connection")
            step(3)
            if standalone:
                step(2)
                step(4, "save-sign-in")
                for key in ([4,4]*12+[4])*2:
                    step(key)
                saved = Path(build,"test-session.bin")
                assert saved.exists() and b"fixture" not in saved.read_bytes()
                renderer.terminate()
                renderer.wait()
                renderer = subprocess.Popen([build+"rn-test"],stdin=subprocess.PIPE,stdout=subprocess.PIPE)
                assert step(0, "unlock") != home
                for key in [4,4]*12:
                    step(key)
                assert step(4,"restored")==home
                print("Encrypted sign-in restored in fresh process")
            else:
                assert step(3) == home

            def start_draft():
                step(1)
                assert step(4, "new-project") != home
                step(2)
                providers = step(4, "new-provider")
                models = step(4, "new-model")
                assert providers != models and step(3) == providers
                assert step(4) == models
                step(2)
                step(4, "new-editor")
                return step(6, "new-review", b"Fixture launch")

            first = start_draft()
            step(4)
            assert step(4) == home
            assert start_draft() == first
            confirm = step(4, "new-confirm")
            step(1)
            step(4)
            assert step(7) == first
            assert step(4) == confirm
            step(2)
            created = step(4, "created")
            assert created != home and created == frame(
                seq, 5 if standalone else 4
            ) == step(5)
            assert step(3, "created-home") != home
            assert step(4) == created
            print("Workspace tabs, draft cancellation, edit and single launch passed")
    finally:
        if standalone:
            Path(build,"test-session.bin").unlink(missing_ok=True)
        for child in [proxy, renderer]:
            child.terminate()
            child.wait()
