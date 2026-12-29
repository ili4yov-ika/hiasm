import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


class Client:
    def __init__(self, app, workspace, allow_build=False):
        command = [app, "--mcp", "--workspace", str(workspace)]
        if allow_build:
            command.append("--allow-build")
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.sequence = 0

    def close(self):
        self.process.stdin.close()
        assert self.process.wait(timeout=10) == 0

    def request(self, method, params=None, notify=False):
        self.sequence += 1
        message = {"jsonrpc": "2.0", "method": method, "params": params or {}}
        if not notify:
            message["id"] = self.sequence
        self.process.stdin.write(json.dumps(message).encode() + b"\n")
        self.process.stdin.flush()
        if notify:
            return
        line = self.process.stdout.readline()
        assert line, f"server stopped with code {self.process.poll()}"
        response = json.loads(line)
        assert response["id"] == self.sequence and "result" in response, response
        return response["result"]

    def tool(self, name, args=None, error=False):
        result = self.request("tools/call", {"name": name, "arguments": args or {}})
        assert result["isError"] == error, result
        assert json.loads(result["content"][0]["text"]) == result["structuredContent"]
        return result["structuredContent"]


def exercise(app, workspace):
    client = Client(app, workspace, allow_build=True)
    try:
        version = client.request("initialize", {"protocolVersion": "2025-11-25"})
        assert version["protocolVersion"] == "2025-11-25" and "tools" in version["capabilities"]
        client.request("notifications/initialized", notify=True)
        assert client.request("ping") == {}
        assert {tool["name"] for tool in client.request("tools/list")["tools"]} >= {
            "packages", "scheme_create", "scheme_edit", "ide_edit", "ide_trace"
        }
        assert client.tool("hiasm_info")["mcpVersion"]
        packs = client.tool("packages")["packages"]
        assert {"cpp", "_base", "web", "modules"}.issubset({pack["id"] for pack in packs})
        assert client.tool("elements", {"package": "cpp", "query": "Calendar"})["elements"]
        info = client.tool("element_info", {"package": "cpp", "element": "Button"})
        assert info["description"] and info["version"] and {point["name"] for point in info["points"]} >= {"onClick"}
        assert "Caption" in {prop["name"] for prop in info["properties"]}
        path = "Пример.sha"
        client.tool("scheme_create", {"package": "cpp", "template": "Entry", "path": path})
        client.tool("scheme_create", {"package": "cpp", "template": "Entry", "path": path}, error=True)
        scheme = client.tool("scheme_read", {"path": path})
        entry = scheme["layers"][0]["elements"][0]["id"]
        ops = [
            {"op": "add", "id": 10, "element": "Print"},
            {"op": "set", "id": 10, "property": "Text", "value": '"MCP works"'},
            {"op": "connect", "id": entry, "fromPoint": "onStart", "to": 10, "toPoint": "doPrint"},
            {"op": "layout"},
        ]
        client.tool("scheme_edit", {"path": path, "revision": scheme["revision"], "operations": ops})
        client.tool("scheme_edit", {"path": path, "revision": scheme["revision"], "operations": ops}, error=True)
        result = client.tool("scheme_read", {"path": path, "includeSource": True})
        objects = result["layers"][0]["elements"]
        assert objects[0]["x"] < objects[1]["x"] and objects[0]["y"] == objects[1]["y"]
        assert result["layers"][0]["links"][0]["bends"] == []
        assert client.tool("build_info", {"path": path})["backend"] == "RTCG"
        output = "test.exe" if os.name == "nt" else "test-program"
        assert client.tool("scheme_build", {"path": path, "output": output})["ok"]
        run = subprocess.run([workspace / output], capture_output=True, timeout=15, check=True)
        assert run.stdout.strip() == b"MCP works", run.stdout
        client.tool("scheme_edit", {"path": path, "revision": result["revision"], "operations": [
            {"op": "remove", "id": 10}, {"op": "add", "id": 20, "element": "MultiElement"},
            {"op": "add", "id": 30, "element": "Print", "layer": 1},
        ]})
        nested = client.tool("scheme_read", {"path": path})["layers"]
        assert len(nested) == 2 and nested[1]["elements"][-1]["id"] == 30 and nested[0]["links"] == []
        client.tool("scheme_create", {"package": "cpp", "template": "Entry", "path": "../outside.sha"}, error=True)
        client.tool("scheme_read", {"path": str(Path(__file__).resolve())}, error=True)
    finally:
        client.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="hiasm-mcp-") as directory:
        exercise(str(Path(sys.argv[1]).resolve()), Path(directory))
