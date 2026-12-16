"""Short-lived PS5-only HTTPS front end for T3's project and conversation APIs. Never log bodies."""

import argparse
import hashlib
import hmac
import http.client
import json
import os
import re
import signal
import socket
import ssl
import sys
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from select import select

SHELL = "/api/orchestration/shell?omitIdleSubagents=1&omitOlderSettled=1"
THREAD_PREFIX = r"/api/orchestration/threads/((?:[A-Za-z0-9_.~-]|%[0-9A-F]{2}){1,512})/"
THREAD = re.compile(THREAD_PREFIX + r"(bounded|history\?cursor=[A-Za-z0-9_-]{1,4096})")
LIMIT = 4 * 1024 * 1024
SCOPE = "orchestration:read"
OPERATE = SCOPE + " orchestration:operate"
TICKET = "/api/auth/websocket-ticket/rpc"
ACTION = re.compile(THREAD_PREFIX + "action")
BOUNDED_QUERY = "?deferWork=1&pruneOffWindowMessages=1"


def upstream(path, token=None, code=None, scope=SCOPE):
    conn = http.client.HTTPConnection("127.0.0.1", 3773, timeout=8)
    try:
        if code:
            form = urllib.parse.urlencode(
                {
                    "grant_type": "urn:ietf:params:oauth:grant-type:token-exchange",
                    "subject_token": code,
                    "subject_token_type": "urn:t3:params:oauth:token-type:environment-bootstrap",
                    "requested_token_type": "urn:ietf:params:oauth:token-type:access_token",
                    "scope": scope,
                    "client_label": "FruitBasket PS5 reader"
                    if scope == SCOPE
                    else "FruitBasket PS5",
                }
            )
            conn.request(
                "POST",
                "/oauth/token",
                form,
                {"Content-Type": "application/x-www-form-urlencoded"},
            )
        else:
            conn.request(
                "POST" if path == TICKET else "GET",
                path,
                headers={
                    "Authorization": "Bearer " + token,
                    "x-t3-orchestration-protocol": "2",
                    "Accept": "application/json",
                },
            )
        response = conn.getresponse()
        # The phone only receives the conversation, never tool payloads or raw projections.
        cap = LIMIT if code or path == SHELL else 24 * 1024 * 1024
        body = response.read(cap + 1)
        if len(body) > cap:
            return 413, b""
        return response.status, body if response.status == 200 else b""
    finally:
        conn.close()


TOOLS = {
    "command_execution": "Command",
    "file_change": "Edited file",
    "file_search": "File search",
    "web_search": "Web search",
    "dynamic_tool": "Tool",
    "subagent": "Subagent",
    "approval_request": "Approval",
}


def approvals(projection, visible, ids=None):
    items = {
        item["requestId"]: item
        for item in (
            *[entry["item"] for entry in visible],
            *projection.get("turnItems", []),
        )
        if item.get("type") == "approval_request"
    }
    result = []
    for request in projection.get("runtimeRequests", []):
        item = items.get(request["id"])
        kind = request.get("kind")
        if (
            not item
            or kind not in ("command", "file-read", "file-change")
            or item.get("requestKind") != kind
            or request.get("status") != "pending"
            or request.get("responseCapability", {}).get("type") != "live"
            or not item.get("prompt", "").strip()
            or item.get("pushHooks")
        ):
            continue
        options = item.get("options")
        if options is not None and not {"accept", "decline"} <= {
            o["decision"] for o in options
        }:
            continue
        fields = [
            item.get(k)
            for k in ("appName", "title", "prompt", "reason", "fullAccessOverride")
        ]
        for option in options or []:
            if option["decision"] in ("accept", "decline"):
                fields.extend([option["label"], option.get("warning")])
        detail = "\n".join(dict.fromkeys(x for x in fields if x))
        # The phone font would silently drop unsupported characters.
        if len(detail) > 4000 or not re.fullmatch(r"[ -~\n]+", detail):
            continue
        key = hashlib.sha256(
            json.dumps([request["id"], request.get("createdAt"), kind, detail]).encode()
        ).hexdigest()
        if ids is not None:
            ids[key] = request["id"]
        result.append(
            {"approvalId": key, "title": "Approve " + kind + "?", "detail": detail}
        )
    return result


def conversation(snapshot):
    projection = snapshot.get("projection", snapshot)
    visible = projection.get("visibleTurnItems", projection.get("items"))
    if not isinstance(visible, list):
        raise TypeError("Missing conversation")
    messages = {m["id"]: m for m in projection.get("messages", [])}
    rows = []
    for entry in visible:
        item = entry.get("item", {})
        if item.get("type") in TOOLS:
            label = TOOLS[item["type"]]
            description = (
                item.get("toolName") or item.get("fileName") or item.get("title")
            )
            if (
                item["type"] == "file_change"
                and "additions" in item
                and "deletions" in item
            ):
                label = f"Edited file +{item['additions']} -{item['deletions']}"
            elif item["type"] == "command_execution" and "exitCode" in item:
                label = f"Command (exit {item['exitCode']})"
            if item.get("deferredWork"):
                label = f"{item['deferredWork']['itemCount']} work items"
            rows.append(
                {
                    "author": "Tool",
                    "text": label
                    + (
                        " - " + description
                        if description and description != label
                        else ""
                    ),
                    "time": item.get("startedAt") or item.get("updatedAt") or "",
                    "status": item.get("status"),
                }
            )
            continue
        if item.get("type") not in ("assistant_message", "user_message"):
            continue
        original = messages.get(item.get("messageId"), {})
        if item.get("workflowScript") or original.get("workflowScript"):
            continue
        body = item.get("text") or original.get("text", "")
        if body or item.get("streaming"):
            rows.append(
                {
                    "author": "You" if item["type"] == "user_message" else "Assistant",
                    "text": body,
                    "streaming": bool(item.get("streaming")),
                    "time": item.get("startedAt") or item.get("updatedAt") or "",
                }
            )
    runs = projection.get("runs") or []
    return {
        "rows": rows,
        "approvals": approvals(projection, visible),
        "cursor": snapshot.get("historyCursor") or snapshot.get("nextCursor"),
        "status": runs[-1].get("status") if runs else None,
    }


def sample(path, server):
    if path == SHELL:
        return {
            "projects": [{"id": "p1", "title": "Sample project"}],
            "threads": [
                {
                    "id": "thread:one%3A",
                    "projectId": "p1",
                    "title": "Phone layout",
                    "modelSelection": {"model": "Sample model"},
                    "updatedAt": "2026-12-01",
                    "status": "running",
                },
                {"id": "t2", "projectId": "p1", "title": "Another thread"},
            ],
        }
    if path.endswith("/history?cursor=earlier"):
        return {
            "rows": [{"author": "You", "text": "An earlier question."}],
            "cursor": None,
        }
    server.samples += 1
    first = path.endswith("/thread%3Aone%253A/bounded")
    demo = server.operate and first
    return {
        "rows": [
            {"author": "You", "text": "Can I read this on the phone?"},
            {
                "author": "Assistant",
                "text": "## Phone preview\n**Yes.** The screen uses sample data.\n- Scroll up for history\n- Use `Right` for live messages",
            },
            {
                "author": "Tool",
                "text": "File search - README.md",
                "status": "completed",
            },
            {"author": "Tool", "text": "Command (exit 0)", "status": "completed"},
            {"author": "You", "text": "Does it update?"},
            {
                "author": "Assistant",
                "text": "Checking..."
                if server.samples == 1
                else "Yes, this reply just updated.",
                "streaming": server.samples == 1,
            },
        ]
        + server.demo_rows.get(path, []),
        "canWrite": server.operate,
        "approvals": [
            {
                "approvalId": "sample:one",
                "title": "Approve file-read?",
                "detail": "Read README.md in the example project.",
            }
        ]
        if demo and not server.answered
        else [],
        "status": "running" if server.samples == 1 else "completed",
        "cursor": "earlier",
    }


class Gateway(HTTPServer):
    samples = 0
    token = None
    device = None
    operate = False
    answered = False

    def verify_request(self, request, address):
        return address[0] == self.allowed

    def get_request(self):
        sock, addr = super().get_request()
        sock.settimeout(8)
        if addr[0] != self.allowed:
            sock.close()
            raise OSError("Not the test device")
        return self.context.wrap_socket(sock, server_side=True), addr

    def handle_error(self, request, client_address):
        print("Request interrupted", flush=True)


class Read(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.respond(*self.read_route())

    def do_POST(self):
        self.respond(*self.action_route())

    def respond(self, status, body):
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
        print(
            "action"
            if self.command == "POST"
            else "shell"
            if self.path == SHELL
            else "history"
            if "?" in self.path
            else "bounded",
            status,
            len(body),
            flush=True,
        )

    def read_route(self):
        match = THREAD.fullmatch(self.path)
        if self.path != SHELL and (
            not match or urllib.parse.unquote(match[1]) in (".", "..")
        ):
            return 404, b""
        if not authorized(self):
            return 403, b""
        if self.server.sample:
            return 200, json.dumps(sample(self.path, self.server)).encode()
        if not self.server.token:
            return 428, b""
        try:
            if not match:
                return upstream(SHELL, token=self.server.token)
            path = self.path + (
                BOUNDED_QUERY if match[2] == "bounded" else "&view=conversation"
            )
            status, body = upstream(path, token=self.server.token)
            if status != 200:
                return status, b""
            result = conversation(json.loads(body))
            result["canWrite"] = (
                getattr(self.server, "operate", False) and match[2] == "bounded"
            )
            data = json.dumps(result, ensure_ascii=False).encode()
            if len(data) > LIMIT:
                return 413, b""
            print("conversation", len(result["rows"]), "messages", flush=True)
            return 200, data
        except (ValueError, KeyError, TypeError, AttributeError):
            return 502, b""
        except (OSError, http.client.HTTPException):
            return 502, b""

    def action_route(self):
        match = ACTION.fullmatch(self.path)
        if not match:
            return 404, b""
        server = self.server
        if not authorized(self) or not getattr(server, "operate", False):
            return 403, b""
        if not server.sample and not server.token:
            return 428, b""
        raw = match[1]
        thread = urllib.parse.unquote(raw)
        if thread in (".", "..") or not re.fullmatch("[!-~]+", thread):
            return 400, b""
        length = self.headers.get("Content-Length", "")
        if (
            self.headers.get("Content-Type", "").split(";")[0] != "application/json"
            or "Transfer-Encoding" in self.headers
            or not re.fullmatch("[0-9]{1,5}", length)
        ):
            return 400, b""
        if int(length) > 8192:
            return 413, b""
        body = self.rfile.read(int(length))
        try:
            data = json.loads(body.decode())
            if (
                len(body) != int(length)
                or not isinstance(data, dict)
                or not re.fullmatch("[a-f0-9]{32}", data.get("requestId", ""))
            ):
                return 400, b""
            kind = data.get("type")
            if kind == "send":
                if (
                    set(data) != {"type", "requestId", "text"}
                    or not isinstance(data["text"], str)
                    or not data["text"].strip()
                    or "\0" in data["text"]
                ):
                    return 400, b""
            elif kind == "approval":
                if (
                    set(data) != {"type", "requestId", "approvalId", "decision"}
                    or data["decision"] not in ("allow", "deny")
                    or not isinstance(data["approvalId"], str)
                ):
                    return 400, b""
            else:
                return 400, b""
            digest = hashlib.sha256(
                json.dumps([thread, data], sort_keys=True, ensure_ascii=False).encode()
            ).digest()
        except (ValueError, TypeError, RecursionError):
            return 400, b""
        request = data["requestId"]
        if request in server.results:
            return (
                (200, b'{"ok":true}')
                if digest == server.results[request]
                else (409, b"")
            )
        path = self.path.removesuffix("action") + "bounded"
        try:
            if server.sample:
                if kind == "approval":
                    if not any(
                        a["approvalId"] == data["approvalId"]
                        for a in sample(path, server)["approvals"]
                    ):
                        return 409, b""
                    server.answered = True
                    row = {
                        "author": "Tool",
                        "text": "Approved" if data["decision"] == "allow" else "Denied",
                        "status": "completed",
                    }
                else:
                    row = {"author": "You", "text": data["text"]}
                server.demo_rows.setdefault(path, []).append(row)
            else:
                status = operate(server.token, path, thread, data)
                if status != 200:
                    return status, b""
        except (
            OSError,
            ValueError,
            TypeError,
            KeyError,
            AttributeError,
            http.client.HTTPException,
        ):
            return 502, b""
        server.results[request] = digest
        return 200, b'{"ok":true}'


def operate(token, path, thread, data):
    request = data["requestId"]
    command = {
        "threadId": thread,
        "commandId": "fruitbasket:" + request,
        "createdBy": "user",
        "creationSource": "mobile",
    }
    if data["type"] == "send":
        command.update(
            type="message.dispatch",
            messageId="message:" + request,
            text=data["text"],
            attachments=[],
            deliveryIntent="auto",
            dispatchMode={"type": "start_immediately"},
        )
    else:
        status, body = upstream(path + BOUNDED_QUERY, token=token)
        if status != 200:
            return status
        projection = json.loads(body)["projection"]
        ids = {}
        approvals(projection, projection["visibleTurnItems"], ids)
        if data["approvalId"] not in ids:
            return 409
        command.update(
            type="runtime-request.respond",
            requestId=ids[data["approvalId"]],
            decision="accept" if data["decision"] == "allow" else "decline",
        )
    return dispatch(token, command)


def dispatch(token, command):
    # Same single-command Effect RPC as T3 mobile. No raw RPCs from the phone.
    from websockets.exceptions import WebSocketException
    from websockets.sync.client import connect

    status, body = upstream(TICKET, token=token)
    if status != 200:
        return status
    params = urllib.parse.urlencode(
        {"orchestrationProtocol": "2", "wsTicket": json.loads(body)["ticket"]}
    )
    try:
        with connect(
            "ws://127.0.0.1:3773/ws?" + params,
            proxy=None,
            open_timeout=3,
            close_timeout=1,
        ) as ws:
            ws.send(
                json.dumps(
                    {
                        "_tag": "Request",
                        "id": "1",
                        "tag": "orchestration.dispatchCommand",
                        "headers": [],
                        "payload": command,
                    }
                )
            )
            result = json.loads(ws.recv(timeout=5))
    except WebSocketException:
        return 502
    if result.get("_tag") != "Exit" or result.get("requestId") != "1":
        return 502
    outcome = result["exit"]
    if outcome["_tag"] != "Success":
        return 409
    sequence = outcome["value"]["sequence"]
    return 200 if type(sequence) is int and sequence >= 0 else 502


def authorized(req):
    device = req.headers.get("X-Reader", "")
    if not re.fullmatch("[0-9a-f]{64}", device):
        return False
    digest = hashlib.sha256(device.encode()).digest()
    if req.server.device is None and req.path == SHELL:
        req.server.device = digest
    return hmac.compare_digest(digest, req.server.device or b"")


def pair(server, channel):
    if not server.device or server.sample or server.token:
        return b"Pairing unavailable"
    code = channel.makefile("rb").readline(128).decode("ascii").strip().upper()
    if not re.fullmatch("[A-Z2-9]{12}", code):
        return b"Expected a fresh 12-character device code"
    scope = OPERATE if getattr(server, "operate", False) else SCOPE
    status, data = upstream("/oauth/token", code=code, scope=scope)
    if status != 200:
        return f"T3 pairing returned HTTP {status}".encode()
    grant = json.loads(data)
    if (
        set(grant.get("scope", "").split()) != set(scope.split())
        or grant.get("token_type") != "Bearer"
    ):
        return b"Refused unexpected grant"
    server.token = grant["access_token"]
    return ("Paired with " + scope + " only").encode()


def pairing_code(value):
    for _ in range(2):
        if "://" not in value:
            break
        url = urllib.parse.urlsplit(value)
        args = urllib.parse.parse_qs(url.query)
        args.update(urllib.parse.parse_qs(url.fragment))
        value = (args.get("token") or args.get("pairingUrl") or [""])[0]
    code = re.sub(r"[\s-]", "", value).upper()
    if not re.fullmatch("[A-Z2-9]{12}", code):
        raise ValueError("Expected a 12-character device code")
    return code


def main():
    p = argparse.ArgumentParser()
    p.add_argument("directory", type=Path)
    p.add_argument("--pair", action="store_true")
    p.add_argument("--sample", action="store_true")
    p.add_argument(
        "--operate",
        action="store_true",
        help="Request read and operate permissions for sending and responding to approvals",
    )
    p.add_argument("--desktop", action="store_true")
    args = p.parse_args()
    path = str(args.directory / "control.sock")
    if args.operate and (args.sample or args.pair):
        p.error("--operate applies only to the live server process")
    if args.operate:
        try:
            from websockets import __version__
        except ImportError:
            p.error("--operate needs the Python websockets package (15 or newer)")
        if int(__version__.split(".")[0]) < 15:
            p.error("--operate needs websockets 15 or newer")
    if args.pair:
        try:
            code = pairing_code(sys.stdin.readline(4096).strip())
        except ValueError:
            sys.exit("Expected a device code or pairing link")
        with socket.socket(socket.AF_UNIX) as channel:
            channel.connect(path)
            channel.sendall(code.encode() + b"\n")
            print(channel.recv(256).decode())
        return
    if args.desktop and not args.sample:
        p.error("desktop tests use sample data")
    os.umask(0o077)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.directory / "cert.pem", args.directory / "key.pem")
    addr = "127.0.0.1" if args.desktop else "192.168.1.111"
    with (
        Gateway((addr, 43773), Read) as server,
        socket.socket(socket.AF_UNIX) as control,
    ):
        server.allowed = "127.0.0.1" if args.desktop else "192.168.1.110"
        server.context = context
        server.sample = args.sample
        server.operate = args.operate or args.sample
        server.results = {}
        server.demo_rows = {}
        control.bind(path)
        control.listen(1)

        def expire(signum, frame):
            raise SystemExit(0)

        signal.signal(signal.SIGTERM, expire)
        deadline = time.monotonic() + 1800
        print("Ready for 30 minutes", flush=True)
        try:
            while time.monotonic() < deadline:
                for src in select([server, control], [], [], 1)[0]:
                    if src is server:
                        server.handle_request()
                    else:
                        conn, _ = control.accept()
                        with conn:
                            conn.settimeout(5)
                            try:
                                conn.sendall(pair(server, conn))
                            except (
                                OSError,
                                ValueError,
                                KeyError,
                                http.client.HTTPException,
                            ):
                                print("Pairing failed", flush=True)
        finally:
            Path(path).unlink(missing_ok=True)


if __name__ == "__main__":
    main()
