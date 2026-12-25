"""Exercise isolated MCP connections through the actual executable and SDK."""
import json
import os
import subprocess
import sys

class Client:
    def __init__(self, executable):
        self.proc = subprocess.Popen([executable, "mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.next_id = 0
        self.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}})
        self.notify("notifications/initialized", {})
    def notify(self, method, params):
        self.proc.stdin.write(json.dumps({"jsonrpc": "2.0", "method": method, "params": params}) + "\n")
        self.proc.stdin.flush()
    def request(self, method, params):
        self.next_id += 1
        self.proc.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params}) + "\n")
        self.proc.stdin.flush()
        response = json.loads(self.proc.stdout.readline())
        assert response["id"] == self.next_id and "error" not in response, response
        return response["result"]
    def call(self, name, args):
        return self.request("tools/call", {"name": name, "arguments": args})
    def close(self):
        self.proc.stdin.close()
        assert self.proc.wait(timeout=10) == 0
        self.proc.stdout.close()

def value(result):
    assert not result.get("isError"), result
    return json.loads(result["content"][0]["text"])

a, b = Client(sys.argv[1]), Client(sys.argv[1])
try:
    av = value(a.call("new_board", {}))
    bv = value(b.call("new_board", {}))
    assert av["revision"] != bv["revision"]
    denied = b.call("patch_board", {"revision": av["revision"], "changes": []})
    assert denied.get("isError") and "STALE" in denied["content"][0]["text"]
    assert value(b.call("query_draft", {})) == bv
    with open(sys.argv[2], encoding="utf-8") as fixture:
        scene = json.load(fixture)
    patch = value(a.call("patch_board", {"revision": av["revision"], "changes": [{"action": "add", "after": obj} for obj in scene["objects"]]}))
    av = value(a.call("query_draft", {}))
    assert av["revision"] == patch["revision"] and av["scene"] == scene
    image = value(a.call("render_draft", {"bounds": [0, 0, 8, 8]}))
    assert image["revision"] == av["revision"] and isinstance(image["runtimeGeneration"], str)
    for _ in range(int(os.environ.get("AXIOM_MCP_RENDER_ITERATIONS", "30"))):
        current = value(a.call("render_draft", {"bounds": [0, 0, 8, 8]}))
        assert current["revision"] == image["revision"] and current["runtimeGeneration"] == image["runtimeGeneration"]
    a.notify("notifications/cancelled", {"requestId": 999})
    assert value(a.call("query_draft", {})) == av
    assert value(b.call("query_draft", {})) == bv
finally:
    a.close()
    b.close()
