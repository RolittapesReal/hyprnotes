#!/usr/bin/env python3
"""Independent legacy MCP stdio smoke client for a private build prefix."""
import json
import os
import subprocess
import sys


def read_reply(stream, expected_id):
    while True:
        line = stream.readline()
        if not line:
            raise RuntimeError("MCP server closed stdout before replying")
        message = json.loads(line)
        if message.get("id") == expected_id:
            return message


def send(stream, value):
    stream.write((json.dumps(value, separators=(",", ":")) + "\n").encode())
    stream.flush()


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: mcp_stdio_client.py ABSOLUTE_LAUNCHER")
    env = dict(os.environ)
    for key in ("HN_READ_ENDPOINT", "HN_READ_CAPABILITY", "HN_READ_DESCRIPTOR", "XDG_RUNTIME_DIR", "WAYLAND_DISPLAY"):
        env.pop(key, None)
    process = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, env=env, bufsize=0)
    try:
        send(process.stdin, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
            "protocolVersion": "2025-11-25", "capabilities": {},
            "clientInfo": {"name": "hyprnotes-independent-smoke", "version": "1"}}})
        initialized = read_reply(process.stdout, 1)
        assert "result" in initialized, "SDK did not initialize a legacy client"
        send(process.stdin, {"jsonrpc": "2.0", "method": "notifications/initialized"})
        send(process.stdin, {"jsonrpc": "2.0", "id": 2, "method": "tools/list", "params": {}})
        listing = read_reply(process.stdout, 2)["result"]["tools"]
        names = {tool["name"] for tool in listing}
        assert names == {"get_status", "read_note", "search_notes"}, names
        for tool in listing:
            assert tool.get("annotations", {}).get("readOnlyHint") is True
        send(process.stdin, {"jsonrpc": "2.0", "id": 3, "method": "tools/call",
                             "params": {"name": "get_status", "arguments": {}}})
        call = read_reply(process.stdout, 3)["result"]
        assert call.get("isError") is True, "missing app must be an explicit tool error"
        text = next(item["text"] for item in call["content"] if item.get("type") == "text")
        assert json.loads(text)["code"] == "app_unavailable"
        print("SDK stdio tools and explicit app_unavailable error verified")
    finally:
        process.terminate()
        try:
            process.wait(timeout=2)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


if __name__ == "__main__":
    main()
