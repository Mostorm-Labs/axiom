"""Test the actual authorized CLI connection and preview replacement."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

exe, fixture = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="axiom-c1-\u753b\u677f-") as directory:
    source = Path(directory) / "source.axiom.json"
    output = Path(directory) / "output.axiom.json"
    scene = json.loads(Path(fixture).read_text())
    scene["objects"] = [scene["objects"][0]]
    source.write_text(json.dumps(scene))
    p = subprocess.Popen([exe, "mcp", "--directory", directory, "--target", source.name,
                          "--output", output.name], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    counter = 0
    def send(method, params, notification=False):
        global counter
        message = {"jsonrpc": "2.0", "method": method, "params": params}
        if not notification:
            counter += 1
            message["id"] = counter
        p.stdin.write(json.dumps(message) + "\n")
        p.stdin.flush()
        if not notification:
            reply = json.loads(p.stdout.readline())
            assert reply.get("id") == counter and "result" in reply, reply
            return reply["result"]
    def call(name, args=None):
        return send("tools/call", {"name": name, "arguments": args or {}})
    def val(result):
        assert not result.get("isError"), result
        return json.loads(result["content"][0]["text"])
    try:
        send("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}})
        send("notifications/initialized", {}, True)
        a = val(call("open_board"))
        bounds = {"bounds": [0, 0, 160, 120]}
        image_a = call("render_draft", bounds)
        val(image_a)
        scene["objects"][0]["style"]["fill"] = [1, 0, 0, 1]
        source.write_text(json.dumps(scene))
        assert not val(call("check_source", {"sourceVersion": a["sourceVersion"]}))["matches"]
        b = val(call("open_board"))
        assert b["revision"] != a["revision"] and b["scene"] == scene
        image_b = call("render_draft", bounds)
        val(image_b)
        assert image_a["content"][1]["data"] != image_b["content"][1]["data"]
        source.write_text("bad json")
        assert call("open_board").get("isError")
        assert val(call("query_draft"))["revision"] == b["revision"]
        assert call("render_draft", bounds)["content"][1]["data"] == image_b["content"][1]["data"]
        assert call("save_as", {"revision": a["revision"]}).get("isError")
        assert val(call("save_as", {"revision": b["revision"]}))["status"] == "saved"
        assert json.loads(output.read_text()) == scene
        assert call("save_as", {"revision": b["revision"]}).get("isError")
        new = val(call("new_board"))
        assert new["revision"] != b["revision"] and new["scene"]["objects"] == []
        empty = call("render_draft", bounds)
        val(empty)
        assert empty["content"][1]["data"] != image_b["content"][1]["data"]
        if os.name == "nt":
            assert not list(Path(directory).glob(".axiom-mcp-*"))
            source.unlink()
            protected = Path(directory) / "protected"
            protected.mkdir()
            subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", str(source), str(protected)],
                           check=True, capture_output=True)
            assert call("open_board").get("isError")
            assert call("create_board").get("isError")
            assert not list(protected.iterdir())
    finally:
        p.stdin.close()
        assert p.wait(timeout=10) == 0
        p.stdout.close()
    reopened = subprocess.run([exe, "scene", "query", str(output)], check=True, capture_output=True)
    assert json.loads(reopened.stdout)["objects"] == scene["objects"]
    bad = subprocess.run([exe, "mcp", "--target", source.name], capture_output=True, text=True)
    assert bad.returncode != 0 and "USAGE" in bad.stderr
