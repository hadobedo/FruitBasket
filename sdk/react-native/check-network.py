"""Run a separate JSX app against local HTTP and TLS fixtures."""

import json
import ssl
import subprocess
import tempfile
import threading
from contextlib import ExitStack
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from PIL import Image

sdk = Path(__file__).resolve().parent
example = sdk.parents[1] / "examples/rnnotes"
seen = []


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        seen.append(self.path)
        self.send_response(404 if self.path == "/missing" else 200)
        data = (
            (example / "mark.png").read_bytes()
            if self.path == "/mark"
            else b'{"answer":42}'
        )
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        assert self.headers["X-Test"] == "phone"
        assert self.rfile.read(int(self.headers["Content-Length"])) == b"hello"
        self.do_GET()


with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
    root = Path(folder)
    (root / "Makefile").write_text(
        "APP := probe\ninclude " + str(sdk / "app.mk") + "\n"
    )
    (root / "layout.py").write_text(
        (example / "layout.py")
        .read_text()
        .replace("../../sdk/layout", str(sdk.parent / "layout"))
        .replace("rnnotes", "probe")
    )
    urls = []
    for name in ("plain", "trusted", "unknown"):
        server = stack.enter_context(ThreadingHTTPServer(("127.0.0.1", 0), Handler))
        stack.callback(server.shutdown)
        if name != "plain":
            cert = root / (name + ".pem")
            key = root / (name + ".key")
            subprocess.run(
                [
                    "openssl",
                    "req",
                    "-x509",
                    "-newkey",
                    "ec",
                    "-pkeyopt",
                    "ec_paramgen_curve:prime256v1",
                    "-nodes",
                    "-days",
                    "1",
                    "-subj",
                    "/CN=notes.test",
                    "-addext",
                    "subjectAltName=DNS:notes.test",
                    "-keyout",
                    key,
                    "-out",
                    cert,
                ],
                check=True,
            )
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(cert, key)
            server.socket = ctx.wrap_socket(server.socket, server_side=True)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        urls.append(
            ("http://127.0.0.1" if name == "plain" else "https://notes.test")
            + ":"
            + str(server.server_port)
        )
    (root / "ca.der").write_bytes(
        ssl.PEM_cert_to_DER_cert((root / "trusted.pem").read_text())
    )
    source = (
        (sdk / "network-test.jsx").read_text().replace("TEST_URLS", json.dumps(urls))
    )
    (root / "App.jsx").write_text(source)
    subprocess.run(
        [
            "make",
            "-j3",
            "RN_HOST=notes.test",
            "RN_IP=127.0.0.1",
            "RN_CERT=ca.der",
            "test",
            "release",
        ],
        cwd=root,
        check=True,
    )
    assert (root / "build/install-probe.elf").stat().st_size > 0
    assert sorted(seen) == ["/json", "/mark", "/missing", "/post"], seen
    image = Image.open(root / "build/left.png")
    assert image.getpixel((200, 400))[1] > 200
    assert image.getpixel((10, 40))[2] > 160
    assert image.getpixel((24, 24))[1] < 100
    print(
        "HTTP, TLS trust and rejection, JSON, POST, 404, remote PNG and installer passed"
    )
