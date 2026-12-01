#!/usr/bin/env python3
"""Mock OpenAI-compatible provider: scripted tool calls so CI can test the in-app agent."""
import json, re, sys
from http.server import BaseHTTPRequestHandler, HTTPServer
LOG = open(sys.argv[1] if len(sys.argv) > 1 else "mock.log", "a", buffering=1)
state = {"n": 0, "doc": "1"}
def call(i, name, args):
    return {"role": "assistant", "content": "", "tool_calls": [{"id": "c%d" % i, "type": "function",
            "function": {"name": name, "arguments": json.dumps(args)}}]}
class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
        state["n"] += 1
        n = state["n"]
        msgs = body.get("messages", [])
        tools = [t["function"]["name"] for t in body.get("tools", [])]
        last_tool = next((m.get("content", "") for m in reversed(msgs) if m.get("role") == "tool"), "")
        LOG.write(json.dumps({"n": n, "auth": self.headers.get("Authorization"), "tools": tools, "last_tool": last_tool[:800]}) + "\n")
        if n == 1:
            msg = call(n, "execute_script", {"code": "var d = app.newDocument(400, 300, {name: 'agent'}); d.layers[0].fillRect(50, 50, 200, 100, '#ff0000'); patchy.setResult({w: d.width});"})
        elif n == 2:
            msg = call(n, "get_state", {})
        elif n == 3:
            m = re.search(r'"(?:documentId|id)"\s*:\s*"?(\d+)', last_tool)
            if m: state["doc"] = m.group(1)
            msg = call(n, "undo", {"documentId": state["doc"]})
        elif n == 4:
            msg = call(n, "redo", {"documentId": state["doc"]})
        else:
            msg = {"role": "assistant", "content": "Drew a red rectangle, undid and redid it."}
        out = json.dumps({"id": "x", "object": "chat.completion", "choices": [{"index": 0, "message": msg, "finish_reason": "stop"}]}).encode()
        self.send_response(200); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(out))); self.end_headers(); self.wfile.write(out)
HTTPServer(("0.0.0.0", 8099), H).serve_forever()
