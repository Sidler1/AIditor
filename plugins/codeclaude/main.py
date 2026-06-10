#!/usr/bin/env python3
"""CodeClaude: AIditor assistant plugin wrapping the `claude` CLI.

Speaks newline-delimited JSON-RPC 2.0 with the AIditor plugin host on
stdin/stdout. Python stdlib only.
"""

import json
import os
import shutil
import subprocess
import sys
import threading

_write_lock = threading.Lock()
_next_id = 1
_pending = {}  # id -> callback(result, error) for requests we sent to the host


def send(message):
    message["jsonrpc"] = "2.0"
    with _write_lock:
        sys.stdout.write(json.dumps(message) + "\n")
        sys.stdout.flush()


def call_host(method, params, callback):
    global _next_id
    request_id = _next_id
    _next_id += 1
    _pending[request_id] = callback
    send({"id": request_id, "method": method, "params": params})


def notify(method, params):
    send({"method": method, "params": params})


def respond(request_id, result=None, error=None):
    message = {"id": request_id}
    if error is not None:
        message["error"] = error
    else:
        message["result"] = result
    send(message)


def build_prompt(prompt, context):
    if not context or not context.get("text"):
        return prompt
    parts = [
        "Context: the user has this file open in their editor:",
        '<active_file path="{}">'.format(context.get("path") or "untitled"),
        context["text"],
        "</active_file>",
    ]
    selection = context.get("selection")
    if selection:
        parts += ["The user has selected this part:", "<selection>", selection, "</selection>"]
    parts += ["", prompt]
    return "\n".join(parts)


def run_claude(request_id, prompt, context):
    exe = shutil.which("claude")
    if not exe:
        respond(request_id, error={
            "code": -32000,
            "message": "claude CLI not found in PATH. Install Claude Code first.",
        })
        return

    cmd = [
        exe, "-p",
        "--output-format", "stream-json",
        "--include-partial-messages",
        "--verbose",
    ]
    # Run claude inside the open project so it can act on project files
    # (the sandbox restricts filesystem access to exactly that).
    cwd = os.environ.get("AIDITOR_PROJECT_ROOT") or None
    try:
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, text=True, cwd=cwd)
    except OSError as exc:
        respond(request_id, error={"code": -32000, "message": f"Failed to start claude: {exc}"})
        return

    # Drain stderr concurrently: with --verbose claude can write more than
    # the pipe buffer, which would deadlock the stdout loop below.
    stderr_chunks = []
    stderr_thread = threading.Thread(
        target=lambda: stderr_chunks.append(proc.stderr.read()), daemon=True)
    stderr_thread.start()

    try:
        try:
            proc.stdin.write(build_prompt(prompt, context))
            proc.stdin.close()
        except OSError:
            pass  # claude exited early; its exit code / stderr tell the story

        streamed = False
        result_text = None
        for line in proc.stdout:
            line = line.strip()
            if not line:
                continue
            try:
                event = json.loads(line)
            except ValueError:
                continue
            kind = event.get("type")
            if kind == "stream_event":
                delta = event.get("event", {}).get("delta", {})
                if delta.get("type") == "text_delta" and delta.get("text"):
                    streamed = True
                    notify("assistant.delta", {"for": request_id, "text": delta["text"]})
            elif kind == "assistant" and not streamed:
                # Fallback for CLI versions without partial message streaming.
                for block in event.get("message", {}).get("content", []):
                    if block.get("type") == "text" and block.get("text"):
                        notify("assistant.delta", {"for": request_id, "text": block["text"]})
                        streamed = True
            elif kind == "result":
                result_text = event.get("result")

        proc.wait()
        stderr_thread.join(timeout=5)
        if proc.returncode != 0 and result_text is None:
            stderr = "".join(stderr_chunks).strip()
            respond(request_id, error={
                "code": -32000,
                "message": stderr or f"claude exited with code {proc.returncode}",
            })
        else:
            respond(request_id, result={"text": result_text or ""})
    except Exception as exc:  # the host must always get exactly one reply
        try:
            proc.kill()  # don't leave claude blocked on a full, unread pipe
        except OSError:
            pass
        respond(request_id, error={"code": -32000, "message": f"plugin error: {exc}"})


def handle_prompt(request_id, params):
    prompt = params.get("text", "")

    def with_context(result, error):
        context = result if (not error and isinstance(result, dict)) else None
        thread = threading.Thread(target=run_claude, args=(request_id, prompt, context),
                                  daemon=True)
        thread.start()

    call_host("editor.activeFile", {}, with_context)


def main():
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            message = json.loads(line)
        except ValueError:
            continue

        if "method" in message:
            method = message["method"]
            request_id = message.get("id")
            if method == "assistant.prompt" and request_id is not None:
                handle_prompt(request_id, message.get("params") or {})
            elif request_id is not None:
                respond(request_id, error={"code": -32601,
                                           "message": f"unknown method '{method}'"})
            # notifications (host.initialize, ...) need no reply
        elif "id" in message:
            callback = _pending.pop(message["id"], None)
            if callback:
                callback(message.get("result"), message.get("error"))


if __name__ == "__main__":
    main()
