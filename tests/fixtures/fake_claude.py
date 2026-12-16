#!/usr/bin/env python3
"""Stand-in for the `claude` CLI in the tests, with a scripted model.

Takes the options codeclaude passes, starts the MCP server from --mcp-config and
prints stream-json.
"""
import argparse
import json
import signal
import subprocess
import sys

import scripted_model


def emit(event):
    print(json.dumps(event), flush=True)


class McpClient:
    def __init__(self, server):
        self._count = 0
        self._process = subprocess.Popen([server["command"], *server["args"]], text=True,
                                         stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                    "clientInfo": {"name": "fake", "version": "1"}})
        self._send({"method": "notifications/initialized"})

    def _send(self, message):
        self._process.stdin.write(json.dumps({"jsonrpc": "2.0", **message}) + "\n")
        self._process.stdin.flush()

    def request(self, method, params):
        self._count += 1
        self._send({"id": self._count, "method": method, "params": params})
        reply = json.loads(self._process.stdout.readline())
        assert reply["id"] == self._count, reply
        return reply["result"]

    def close(self):
        self._process.stdin.close()
        self._process.wait()


parser = argparse.ArgumentParser(allow_abbrev=False)
parser.add_argument("-p", action="store_true")
parser.add_argument("--verbose", action="store_true")
parser.add_argument("--include-partial-messages", action="store_true")
parser.add_argument("--strict-mcp-config", action="store_true", required=True)
for option in ("--output-format", "--append-system-prompt", "--mcp-config", "--tools"):
    parser.add_argument(option, required=True)
parser.add_argument("--allowedTools", default="")
options = parser.parse_args()

prompt = sys.stdin.read()
steps = scripted_model.script_of(prompt)
servers = json.loads(options.mcp_config)["mcpServers"]
client = McpClient(servers["aiditor"]) if servers else None
tools = client.request("tools/list", {})["tools"] if client else []


assert options.allowedTools == ",".join("mcp__aiditor__" + tool["name"] for tool in tools)


def call(name, arguments):
    # Not limited to the offered tools, so that the test sees what the host does.
    result = client.request("tools/call", {"name": name, "arguments": arguments})
    return result["content"][0]["text"]


text = scripted_model.answer(options.append_system_prompt, prompt, tools, call)
if client:
    client.close()
if steps.get("wait"):
    emit({"type": "stream_event", "event": {"delta": {"type": "text_delta", "text": "waiting"}}})
    signal.pause()  # until a cancel ends the process
if "error" in steps:
    sys.exit(steps["error"])
emit({"type": "stream_event", "event": {"delta": {"type": "text_delta", "text": text}}})
emit({"type": "result", "result": text})
