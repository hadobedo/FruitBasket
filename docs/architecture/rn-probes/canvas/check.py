"""Exercise the real desktop renderer through the same loopback protocol."""
import socket
import struct
import subprocess
import sys
import time
from pathlib import Path

from PIL import Image
sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'sdk/layout'))
from phonekit.picture import decode_bc7_mode6

def frame(seq, action):
    missing = 65535
    data = bytearray(65536)
    for _ in range(10):
        sock.sendto(struct.pack('=IHH', seq, missing, action), ('127.0.0.1', 49173))
        while missing:
            try:
                part = sock.recv(8192)
            except socket.timeout:
                break
            tag, i = struct.unpack_from('=II', part)
            if tag == seq:
                assert i < 16 and len(part) == 4104
                data[i*4096:(i+1)*4096] = part[8:]
                missing &= ~(1 << i)
        if not missing:
            return bytes(data)
    raise TimeoutError(renderer.poll())

def save(name, data):
    image = Image.fromarray(decode_bc7_mode6(data, 64, 64))
    image.save('build/' + name + '.png')
    return image

with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
    sock.settimeout(.1)
    renderer = subprocess.Popen(['build/renderer'])
    try:
        time.sleep(.08)
        assert renderer.poll() is None
        top = frame(1, 0)
        start = save('top', top)
        second = frame(2, 2)
        assert second != top and frame(2, 2) == second
        assert frame(3, 1) == top == frame(4, 1)
        for i in range(5, 24):
            bottom = frame(i, 2)
        assert bottom == frame(24, 2) and bottom != second
        end = save('bottom', bottom)
        # The thread header or grid footer stays still while the cards move.
        fixed = [(0, 0, 256, 40), (0, 228, 256, 256)]
        assert any(start.crop(box).tobytes() == end.crop(box).tobytes() for box in fixed)
        assert start.crop((0, 48, 256, 200)).tobytes() != end.crop((0, 48, 256, 200)).tobytes()
        active = frame(25, 4)
        save('active', active)
        assert active not in (top, bottom) and frame(26, 3) == top
        assert renderer.poll() is None
        print('Canvas frames passed')
    finally:
        renderer.terminate()
        renderer.wait()
