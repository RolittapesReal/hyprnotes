#!/usr/bin/env python3
"""Qualify installed Hyprnotes MCP launcher through Python and Codex app-server."""

import argparse
import asyncio
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile

REPO = Path(__file__).resolve().parents[2]
DEFAULT_HARNESS = REPO / "build-stress/src/app/app_read_bridge_harness"
CLOSED = b"# Closed bridge note\n\nSaved marker: disk-only.\n"
DRAFT = b"# Draft on disk\n\nOriginal disk body.\n"
UNSAVED = "# Open draft\n\nUnsaved marker: buffer-only.\n"
EXPECTED_TOOLS = {"get_status", "read_note", "search_notes"}
MCP_VERSION = "2025-06-18"


class ProbeFailure(Exception):
    def __init__(self, stage, code="failed"):
        super().__init__(f"{stage}:{code}")
        self.stage = stage
        self.code = code


async def stop(process):
    if process is None or process.returncode is not None:
        return
    process.terminate()
    try:
        await asyncio.wait_for(process.wait(), 2)
    except asyncio.TimeoutError:
        process.kill()
        await process.wait()


async def receive_json(reader, deadline=15):
    try:
        raw = await asyncio.wait_for(reader.readline(), deadline)
    except asyncio.TimeoutError as exc:
        raise ProbeFailure("rpc", "timeout") from exc
    if not raw:
        raise ProbeFailure("rpc", "closed")
    if len(raw) > 2 * 1024 * 1024:
        raise ProbeFailure("rpc", "oversized")
    try:
        result = json.loads(raw.decode("utf-8", errors="strict"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise ProbeFailure("rpc", "invalid_json") from exc
    if not isinstance(result, dict):
        raise ProbeFailure("rpc", "invalid_envelope")
    return result


class JsonRpcPeer:
    """Independent newline-framed JSON-RPC peer; server requests are denied."""

    def __init__(self, process):
        self.process = process
        self.sequence = 0
        self.pending = {}
        self.methods = []
        self.reader_task = asyncio.create_task(self._pump())

    async def _pump(self):
        try:
            while line := await self.process.stdout.readline():
                message = json.loads(line.decode("utf-8", errors="strict"))
                if message.get("id") in self.pending:
                    future = self.pending[message["id"]]
                    if not future.done():
                        future.set_result(message)
                elif "id" in message and "method" in message:
                    # This test client accepts no elicitation, approval, or model sampling.
                    self.process.stdin.write(json.dumps({"jsonrpc": "2.0", "id": message["id"],
                        "error": {"code": -32601, "message": "Unsupported by qualification client"}},
                        separators=(",", ":")).encode() + b"\n")
                    await self.process.stdin.drain()
        except Exception:
            for future in self.pending.values():
                if not future.done():
                    future.set_exception(ProbeFailure("rpc", "stream_failed"))

    async def call(self, method, params):
        self.sequence += 1
        request_id = self.sequence
        self.methods.append(method)
        future = asyncio.get_running_loop().create_future()
        self.pending[request_id] = future
        self.process.stdin.write(json.dumps({"jsonrpc": "2.0", "id": request_id,
            "method": method, "params": params}, separators=(",", ":")).encode() + b"\n")
        await self.process.stdin.drain()
        try:
            reply = await asyncio.wait_for(future, 15)
        except asyncio.TimeoutError as exc:
            raise ProbeFailure(method, "timeout") from exc
        finally:
            self.pending.pop(request_id, None)
        if "error" in reply:
            # Record only the numeric RPC code, never server text or note content.
            raise ProbeFailure(method, str(reply["error"].get("code", "unknown")))
        if not isinstance(reply.get("result"), dict):
            raise ProbeFailure(method, "missing_result")
        return reply["result"]

    async def notify(self, method):
        self.process.stdin.write(json.dumps({"jsonrpc": "2.0", "method": method},
            separators=(",", ":")).encode() + b"\n")
        await self.process.stdin.drain()

    async def close(self):
        self.reader_task.cancel()
        await asyncio.gather(self.reader_task, return_exceptions=True)


def tool_payload(value):
    if isinstance(value, dict) and value.get("isError"):
        parts = value.get("content", [])
        text = next((part.get("text", "") for part in parts if part.get("type") == "text"), "")
        try:
            code = json.loads(text).get("code", "tool_error")
        except (json.JSONDecodeError, AttributeError):
            code = "tool_error"
        raise ProbeFailure("tool_call", code)
    if isinstance(value, dict) and isinstance(value.get("content"), list):
        for part in value["content"]:
            if part.get("type") == "text" and isinstance(part.get("text"), str):
                try:
                    payload = json.loads(part["text"])
                except json.JSONDecodeError:
                    continue
                if isinstance(payload, dict):
                    return payload
    if isinstance(value, dict) and "result" in value:
        return tool_payload(value["result"])
    raise ProbeFailure("tool_call", "invalid_content")


async def verify_tools(call):
    status = tool_payload(await call("get_status", {}))
    if status.get("realAppConnected") is not True or status.get("accessMode") != "read_only":
        raise ProbeFailure("get_status", "not_app_owned_readonly")
    closed = tool_payload(await call("read_note", {"path": "closed.md"}))
    if (closed.get("path"), closed.get("source"), closed.get("markdown")) != ("closed.md", "disk", CLOSED.decode()):
        raise ProbeFailure("read_closed", "fixture_mismatch")
    draft = tool_payload(await call("read_note", {"path": "draft.md"}))
    if (draft.get("path"), draft.get("source"), draft.get("markdown")) != ("draft.md", "open_session", UNSAVED):
        raise ProbeFailure("read_draft", "fixture_mismatch")
    search = tool_payload(await call("search_notes", {"text": "buffer-only", "limit": 10}))
    if "buffer-only" not in json.dumps(search, ensure_ascii=False).lower():
        raise ProbeFailure("search_draft", "unsaved_match_missing")
    return {"statusCall": True, "closedReadExact": True, "unsavedReadExact": True,
            "unsavedSearchMatch": True}


async def run_independent_python(launcher, env):
    process = await asyncio.create_subprocess_exec(
        str(launcher), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.DEVNULL, env=env, limit=2 * 1024 * 1024)
    peer = JsonRpcPeer(process)
    try:
        result = await peer.call("initialize", {"protocolVersion": MCP_VERSION,
            "capabilities": {}, "clientInfo": {"name": "hyprnotes-stdlib-matrix", "version": "1"}})
        if result.get("protocolVersion") != MCP_VERSION:
            raise ProbeFailure("python_initialize", "legacy_version_mismatch")
        await peer.notify("notifications/initialized")
        listing = await peer.call("tools/list", {})
        tools = listing.get("tools", [])
        names = {tool.get("name") for tool in tools}
        if names != EXPECTED_TOOLS or any(tool.get("annotations", {}).get("readOnlyHint") is not True for tool in tools):
            raise ProbeFailure("python_discovery", "unexpected_tools_or_annotations")

        async def call(name, arguments):
            return await peer.call("tools/call", {"name": name, "arguments": arguments})

        outcome = await verify_tools(call)
        outcome.update({"client": "python-stdlib", "protocolVersion": result["protocolVersion"]})
        return outcome
    finally:
        await peer.close()
        await stop(process)


async def run_codex(launcher, codex, scratch, env):
    version_process = await asyncio.create_subprocess_exec(codex, "--version",
        stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL, env=env)
    version_bytes, _ = await asyncio.wait_for(version_process.communicate(), 10)
    if version_process.returncode != 0:
        raise ProbeFailure("codex_version", "failed")

    config = {
        "analytics.enabled": False,
        "mcp_servers.hyprnotes_product.command": str(launcher),
        "mcp_servers.hyprnotes_product.args": [],
        "mcp_servers.hyprnotes_product.env_vars": ["XDG_RUNTIME_DIR", "WAYLAND_DISPLAY"],
        "mcp_servers.hyprnotes_product.startup_timeout_sec": 10,
        "mcp_servers.hyprnotes_product.tool_timeout_sec": 7,
    }
    command = ["app-server", "--stdio"]
    for key, value in config.items():
        command.extend(["-c", key + "=" + json.dumps(value)])
    process = await asyncio.create_subprocess_exec(codex, *command,
        stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.DEVNULL, env=env, limit=2 * 1024 * 1024)
    peer = JsonRpcPeer(process)
    try:
        await peer.call("initialize", {"clientInfo": {"name": "hyprnotes-private-matrix", "version": "1"},
            "capabilities": {"experimentalApi": True, "explicitGatewayOauth": True}})
        await peer.notify("initialized")
        # Ephemeral server context only. No turn/start, prompt, or model sampling occurs.
        thread = await peer.call("thread/start", {"ephemeral": True, "cwd": str(scratch),
            "approvalPolicy": "never", "sandbox": "read-only"})
        thread_id = thread["thread"]["id"]
        listing = await peer.call("mcpServerStatus/list", {"threadId": thread_id,
            "serverName": "hyprnotes_product", "detail": "toolsAndAuthOnly"})
        names = set()
        for server in listing.get("data", []):
            tools = server.get("tools", {})
            if isinstance(tools, dict):
                names.update(tool.get("name", key).split("__")[-1] for key, tool in tools.items())
            elif isinstance(tools, list):
                names.update(tool["name"].split("__")[-1] for tool in tools)
        if names != EXPECTED_TOOLS:
            raise ProbeFailure("codex_discovery", "unexpected_tools")

        async def call(name, arguments):
            return await peer.call("mcpServer/tool/call", {"threadId": thread_id,
                "server": "hyprnotes_product", "tool": name, "arguments": arguments})

        outcome = await verify_tools(call)
        if any(method.startswith("turn/") for method in peer.methods):
            raise ProbeFailure("codex_execution", "model_turn_started")
        outcome.update({"client": "codex-app-server", "version": version_bytes.decode(errors="replace").strip(),
            "ephemeralSession": True, "modelTurns": 0, "mcpProtocol": "unreported-by-app-server"})
        return outcome
    finally:
        await peer.close()
        await stop(process)


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, help="new directory for sanitized result.json")
    args = parser.parse_args()
    output = Path(args.output).resolve()
    launcher_value = os.environ.get("HN_MCP_EXECUTABLE", "")
    if not launcher_value:
        parser.error("HN_MCP_EXECUTABLE must name the installed absolute hyprnotes-mcp launcher")
    launcher = Path(launcher_value)
    if not launcher.is_absolute() or not launcher.is_file() or not os.access(launcher, os.X_OK):
        parser.error("HN_MCP_EXECUTABLE must be an absolute executable file")
    harness = Path(os.environ.get("HN_READ_HARNESS", DEFAULT_HARNESS)).resolve()
    if not harness.is_file() or not os.access(harness, os.X_OK):
        parser.error("HN_READ_HARNESS must name the built executable app_read_bridge_harness")
    codex = shutil.which("codex")
    if not codex:
        parser.error("installed Codex CLI is required for this client matrix")
    output.mkdir(parents=True, exist_ok=False)

    result = {"python": None, "codex": None, "modelTurns": 0,
              "persistentClientRegistration": False, "persistentSessionsCreated": False,
              "notesUnchanged": False}
    with tempfile.TemporaryDirectory(prefix="hyprnotes-mcp-matrix-") as temporary:
        scratch = Path(temporary)
        scratch.chmod(0o700)
        notes = scratch / "notes"
        notes.mkdir(mode=0o700)
        (scratch / ".hyprnotes-read-probe").write_text("private-read-probe-v1\n", encoding="ascii")
        (scratch / "notes/closed.md").write_bytes(CLOSED)
        (scratch / "notes/draft.md").write_bytes(DRAFT)
        env = {"PATH": os.environ.get("PATH", "/usr/bin"), "LANG": "C.UTF-8",
               "QT_QPA_PLATFORM": "offscreen", "WAYLAND_DISPLAY": "wayland-0"}
        private_dirs = {}
        for i, key in enumerate(("HOME", "TMPDIR", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME",
                "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME", "HN_CONFIG_DIR",
                "HN_DATA_DIR", "HN_STATE_DIR", "HN_CACHE_DIR", "HN_NOTES_DIR")):
            directory = scratch / f"private-{i}"
            directory.mkdir(mode=0o700)
            private_dirs[key] = str(directory)
        env.update(private_dirs)
        # Never inherit access secrets or real user configuration from this process.
        env.pop("HN_READ_DESCRIPTOR", None)
        env.pop("HN_READ_ENDPOINT", None)
        env.pop("HN_READ_CAPABILITY", None)

        app = await asyncio.create_subprocess_exec(str(harness), "--profile", str(scratch),
            stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.DEVNULL, env=env)
        try:
            ready = json.loads(await asyncio.wait_for(app.stdout.readline(), 8))
            if ready.get("event") != "ready":
                raise ProbeFailure("harness", "not_ready")
            # The event may contain the capability for legacy harness compatibility; never
            # inspect, forward, or persist its endpoint/capability fields.
            result["python"] = await run_independent_python(launcher, env)
            result["codex"] = await run_codex(launcher, codex, scratch, env)
        except ProbeFailure as error:
            result["failure"] = {"stage": error.stage, "code": error.code}
        except Exception as error:
            result["failure"] = {"stage": "unexpected", "type": type(error).__name__}
        finally:
            if app.returncode is None:
                app.stdin.write(b'{"id":1,"command":"quit"}\n')
                await app.stdin.drain()
                try:
                    await asyncio.wait_for(app.wait(), 2)
                except asyncio.TimeoutError:
                    await stop(app)
            result["notesUnchanged"] = ((notes / "closed.md").read_bytes() == CLOSED
                                        and (notes / "draft.md").read_bytes() == DRAFT)
            result["persistentSessionsCreated"] = bool(list(scratch.rglob("*.jsonl")))

    (output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))
    return 0 if (result["python"] and result["codex"] and result["notesUnchanged"]
                 and not result["persistentSessionsCreated"] and result["modelTurns"] == 0
                 and not result["persistentClientRegistration"]) else 1


if __name__ == "__main__":
    raise SystemExit(asyncio.run(main()))
