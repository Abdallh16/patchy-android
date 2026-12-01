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
        if body.get("model") == "mock-vision":
            LOG.write(json.dumps({"vision_request": True, "has_image": "image_url" in json.dumps(body.get("messages", []))}) + "\n")
            out = json.dumps({"id": "v", "object": "chat.completion", "choices": [{"index": 0, "message": {"role": "assistant", "content": "MOCK-VISION: a red rectangle on a white canvas."}, "finish_reason": "stop"}]}).encode()
            self.send_response(200); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(out))); self.end_headers(); self.wfile.write(out)
            return
        state["n"] += 1
        n = state["n"]
        msgs = body.get("messages", [])
        tools = [t["function"]["name"] for t in body.get("tools", [])]
        last_tool = next((m.get("content", "") for m in reversed(msgs) if m.get("role") == "tool"), "")
        LOG.write(json.dumps({"n": n, "auth": self.headers.get("Authorization"), "tools": tools, "last_tool": last_tool[:1500]}) + "\n")
        tok = re.search(r'"stateToken"\s*:\s*"([^"]+)"', last_tool)
        if tok: state["tok"] = tok.group(1)
        d = re.search(r'"documents"\s*:\s*\[\s*\{.*?"(?:id|documentId)"\s*:\s*"?(\d+)', last_tool, re.S)
        if d: state["doc"] = d.group(1)
        t = state.get("tok", "")
        if n == 1: msg = call(n, "get_state", {})
        elif n == 2: msg = call(n, "execute_script", {"expectedState": t, "code": "var d = app.newDocument(400, 300, {name: 'agent'}); d.layers[0].fillRect(50, 50, 200, 100, '#ff0000'); patchy.setResult({w: d.width});"})
        elif n in (3, 5, 7): msg = call(n, "get_state", {})
        elif n == 4: msg = call(n, "undo", {"documentId": state["doc"], "expectedState": t})
        elif n == 6: msg = call(n, "redo", {"documentId": state["doc"], "expectedState": t})
        elif n == 8: msg = call(n, "get_help", {"topic": "api", "query": "runCommand"})
        elif n == 9: msg = call(n, "look", {"question": "What is on the canvas?", "source": "canvas"})
        else: msg = {"role": "assistant", "content": "Drew a red rectangle, undid and redid it, read the API help and looked at the canvas."}
        out = json.dumps({"id": "x", "object": "chat.completion", "choices": [{"index": 0, "message": msg, "finish_reason": "stop"}]}).encode()
        self.send_response(200); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(out))); self.end_headers(); self.wfile.write(out)
HTTPServer(("0.0.0.0", 8099), H).serve_forever()
