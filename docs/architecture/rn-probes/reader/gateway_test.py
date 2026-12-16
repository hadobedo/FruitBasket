import json
import unittest
from io import BytesIO
from types import SimpleNamespace
from unittest.mock import patch

import gateway as g


class GatewayTests(unittest.TestCase):
    def test_code(self):
        for text in (
            "ABCD EFGH JKLM",
            "https://example.invalid/pair#token=ABCDEFGHJKLM",
        ):
            self.assertEqual(g.pairing_code(text), "ABCDEFGHJKLM")
        with self.assertRaises(ValueError):
            g.pairing_code("not a pairing link")

    @patch("gateway.upstream")
    def test_read_routes(self, upstream):
        server = SimpleNamespace(device=None, token=None, sample=False)
        req = SimpleNamespace(
            server=server, headers={"X-Reader": "a" * 64}, path=g.SHELL
        )
        self.assertEqual(g.Read.read_route(req)[0], 428)
        server.token = "fixture"
        req.headers["X-Reader"] = "b" * 64
        self.assertEqual(g.Read.read_route(req)[0], 403)
        req.headers["X-Reader"] = "a" * 64
        for req.path in [
            "/oauth/token",
            "/api/projects/mutate",
            "/api/orchestration/threads/test/transcript",
            "/api/orchestration/threads/test/history?cursor=a&x=b",
        ]:
            self.assertEqual(g.Read.read_route(req)[0], 404)
        upstream.assert_not_called()
        upstream.return_value = (200, b"{}")
        req.path = g.SHELL
        self.assertEqual(g.Read.read_route(req), (200, b"{}"))
        entries = [
            {
                "item": {
                    "type": "assistant_message",
                    "messageId": "a",
                    "streaming": True,
                }
            },
            {"item": {"type": "reasoning", "text": "private"}},
        ]
        for route, data in [
            (
                "bounded",
                {
                    "projection": {
                        "visibleTurnItems": entries,
                        "messages": [{"id": "a", "text": "reply"}],
                    },
                    "historyCursor": "abc",
                },
            ),
            (
                "history?cursor=abc",
                {
                    "items": entries,
                    "messages": [{"id": "a", "text": "reply"}],
                    "nextCursor": "abc",
                },
            ),
        ]:
            req.path = "/api/orchestration/threads/test/" + route
            upstream.return_value = (200, json.dumps(data))
            status, body = g.Read.read_route(req)
            self.assertEqual(status, 200)
            result = json.loads(body)
            self.assertEqual(result["cursor"], "abc")
            self.assertEqual([r["text"] for r in result["rows"]], ["reply"])
            self.assertTrue(result["rows"][0]["streaming"])

    @patch("gateway.upstream")
    def test_reject_extra_grants(self, upstream):
        server = SimpleNamespace(device=True, sample=False, token=None)
        channel = SimpleNamespace(makefile=lambda _: BytesIO(b"ABCDEFGHJKLM\n"))
        for scopes in [
            "orchestration:read orchestration:operate",
            "orchestration:read",
        ]:
            upstream.return_value = (
                200,
                json.dumps(
                    {"scope": scopes, "token_type": "Bearer", "access_token": "fixture"}
                ),
            )
            g.pair(server, channel)
            self.assertEqual(bool(server.token), scopes == "orchestration:read")


class ActionTests(unittest.TestCase):
    def setUp(self):
        self.server = SimpleNamespace(
            device=None, token="fixture", sample=False, operate=True, results={}
        )
        self.req = SimpleNamespace(
            server=self.server,
            headers={"X-Reader": "a" * 64, "Content-Type": "application/json"},
            path=g.SHELL,
        )
        self.assertTrue(g.authorized(self.req))
        self.req.path = "/api/orchestration/threads/thread%3Aone%253A/action"
        self.send = {"type": "send", "text": "message", "requestId": "0" * 32}
        self.request = {
            "id": "a",
            "kind": "command",
            "status": "pending",
            "responseCapability": {"type": "live"},
        }
        self.item = {
            "type": "approval_request",
            "requestId": "a",
            "prompt": "List project files",
            "reason": "Check new files",
            "requestKind": "command",
        }
        self.projection = {
            "turnItems": [self.item],
            "runtimeRequests": [self.request],
            "visibleTurnItems": [],
        }
        self.snapshot = {"projection": self.projection}
        self.approve = {
            "type": "approval",
            "approvalId": g.conversation(self.snapshot)["approvals"][0]["approvalId"],
            "decision": "allow",
            "requestId": "1" * 32,
        }

    def post(self, data):
        body = json.dumps(data).encode()
        self.req.headers["Content-Length"] = str(len(body))
        self.req.rfile = BytesIO(body)
        return g.Read.action_route(self.req)[0]

    @patch("gateway.upstream")
    def test_operate_grant(self, upstream):
        self.server.token = None
        for scope in (g.SCOPE, g.OPERATE + " review:write", g.OPERATE):
            upstream.return_value = (
                200,
                json.dumps(
                    {"access_token": "fixture", "scope": scope, "token_type": "Bearer"}
                ),
            )
            g.pair(
                self.server,
                SimpleNamespace(makefile=lambda _: BytesIO(b"ABCDEFGHJKLM\n")),
            )
            self.assertEqual(upstream.call_args.kwargs["scope"], g.OPERATE)
            self.assertEqual(bool(self.server.token), scope == g.OPERATE)

    @patch("gateway.operate")
    def test_denied(self, operate):
        self.server.operate = False
        self.assertEqual(self.post(self.send), 403)
        self.server.operate = True
        for data in [
            {**self.send, "type": "runtime-request.respond"},
            {**self.send, "text": " "},
            {**self.send, "requestId": "bad"},
            {**self.send, "attachments": []},
            {**self.approve, "decision": "acceptAlways"},
            {**self.approve, "decision": "acceptForSession"},
        ]:
            self.assertEqual(self.post(data), 400)
        self.assertEqual(self.post({**self.send, "text": "a" * 8192}), 413)
        self.req.headers["X-Reader"] = "f" * 64
        self.assertEqual(self.post(self.send), 403)
        self.req.path = g.SHELL
        self.assertEqual(self.post(self.send), 404)
        operate.assert_not_called()

    @patch("gateway.dispatch", return_value=200)
    def test_send(self, dispatch):
        self.assertEqual(self.post(self.send), 200)
        self.assertEqual(self.post(self.send), 200)
        self.assertEqual(self.post({**self.send, "text": "changed"}), 409)
        dispatch.assert_called_once_with(
            "fixture",
            {
                "type": "message.dispatch",
                "commandId": "fruitbasket:" + "0" * 32,
                "threadId": "thread:one%3A",
                "createdBy": "user",
                "creationSource": "mobile",
                "text": "message",
                "messageId": "message:" + "0" * 32,
                "attachments": [],
                "deliveryIntent": "auto",
                "dispatchMode": {"type": "start_immediately"},
            },
        )

    @patch("gateway.upstream")
    @patch("gateway.dispatch", return_value=200)
    def test_answer(self, dispatch, upstream):
        upstream.return_value = 200, json.dumps(self.snapshot)
        for i, (decision, expected) in enumerate(
            [("allow", "accept"), ("deny", "decline")]
        ):
            self.assertEqual(
                self.post(
                    {**self.approve, "requestId": str(i) * 32, "decision": decision}
                ),
                200,
            )
            command = dispatch.call_args.args[1]
            self.assertEqual(command["type"], "runtime-request.respond")
            self.assertEqual(command["decision"], expected)
            self.assertEqual(command["requestId"], "a")

    @patch("gateway.upstream")
    @patch("gateway.dispatch")
    def test_stale(self, dispatch, upstream):
        for target, change in [
            (self.request, {"status": "resolved"}),
            (self.item, {"prompt": "other"}),
            (self.item, {"options": [{"decision": "acceptAlways"}]}),
            (self.item, {"prompt": "非ASCII"}),
            (self.item, {"prompt": "x" * 4001}),
            (self.request, {"kind": "permission"}),
            (self.request, {"responseCapability": {"type": "not_resumable"}}),
        ]:
            with patch.dict(target, change):
                upstream.return_value = 200, json.dumps(self.snapshot)
                self.assertEqual(self.post(self.approve), 409)
        dispatch.assert_not_called()

    def test_tool_summary(self):
        items = [
            {
                "type": "file_change",
                "fileName": "app.c",
                "additions": 2,
                "deletions": 1,
                "diffStr": "private",
            },
            {"type": "command_execution", "input": "private", "exitCode": 1},
        ]
        rows = g.conversation({"items": [{"item": i} for i in items]})["rows"]
        self.assertEqual(
            [r["text"] for r in rows], ["Edited file +2 -1 - app.c", "Command (exit 1)"]
        )

    def test_tool_preview(self):
        item = {
            "type": "dynamic_tool",
            "toolName": "Read",
            "status": "completed",
            "input": "private",
            "output": "private",
        }
        rows = g.conversation({"items": [{"item": item}]})["rows"]
        self.assertEqual(
            rows,
            [
                {
                    "author": "Tool",
                    "text": "Tool - Read",
                    "status": "completed",
                    "time": "",
                }
            ],
        )

    @patch("gateway.upstream")
    def test_demo(self, upstream):
        self.server.sample = True
        self.server.samples = 0
        self.server.demo_rows = {}
        self.server.answered = False
        self.assertEqual(self.post(self.send), 200)
        self.assertEqual(self.post({**self.approve, "approvalId": "sample:one"}), 200)
        latest = g.sample(self.req.path.replace("/action", "/bounded"), self.server)
        self.assertEqual(latest["approvals"], [])
        self.assertEqual(
            [row["text"] for row in latest["rows"][-2:]], ["message", "Approved"]
        )
        upstream.assert_not_called()

    @patch("gateway.upstream", return_value=(200, b'{"ticket":"fixture"}'))
    @patch("websockets.sync.client.connect")
    def test_rpc(self, connect, upstream):
        sock = connect.return_value.__enter__.return_value
        for outcome, expected in [
            ({"_tag": "Failure"}, 409),
            ({"_tag": "Success", "value": {"sequence": 22}}, 200),
        ]:
            sock.recv.return_value = json.dumps(
                {"_tag": "Exit", "requestId": "1", "exit": outcome}
            )
            self.assertEqual(self.post(self.send), expected)
        self.assertEqual(
            connect.call_args.args[0],
            "ws://127.0.0.1:3773/ws?orchestrationProtocol=2&wsTicket=fixture",
        )
        upstream.assert_called_with(g.TICKET, token="fixture")
        envelope = json.loads(sock.send.call_args.args[0])
        self.assertEqual(envelope["tag"], "orchestration.dispatchCommand")
        self.assertEqual(envelope["payload"]["type"], "message.dispatch")


if __name__ == "__main__":
    unittest.main()
