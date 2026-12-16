#!/usr/bin/env python3
"""CodeClaude: AIditor assistant plugin wrapping the `claude` CLI.

Speaks newline-delimited JSON-RPC 2.0 with the AIditor plugin host on
stdin/stdout. Python stdlib only.

Beyond prompt/delta streaming it keeps a conversation going (`--resume`),
honors the host's model picker (`assistant.setModel`/`assistant.newSession`)
and reports cost/usage back via `assistant.status` notifications.
"""

import json
import os
import re
import shutil
import subprocess
import sys
import threading

_write_lock = threading.Lock()
# _next_id and _pending are touched by the stdin thread (replies) and by the
# threads that issue host requests; only access them under _pending_lock.
_pending_lock = threading.Lock()
_next_id = 1
_pending = {}  # id -> callback(result, error) for requests we sent to the host

# Seconds to wait after SIGTERM before a cancelled claude gets SIGKILL.
KILL_TIMEOUT = 3.0

# Static model catalog (aliases the claude CLI accepts; current as of 2026-06).
# "default" means: pass no --model flag and let the CLI decide.
MODELS = [
    {"id": "default", "name": "Default"},
    {"id": "opus", "name": "Opus", "context": 1000000},      # claude-opus-4-8
    {"id": "sonnet", "name": "Sonnet", "context": 1000000},  # claude-sonnet-4-6
    {"id": "haiku", "name": "Haiku", "context": 200000},     # claude-haiku-4-5-20251001
]

CANCELLED_ERROR = {"code": -32000, "message": "cancelled"}

# Conversation state. The host serializes prompts (one at a time), but the
# notification handlers run on the stdin thread while a prompt thread is
# live — guard everything shared.
_state_lock = threading.Lock()
project_root = ""      # from host.initialize / host.projectChanged
current_model = None   # alias from assistant.setModel; None/"default" = no flag
session_id = None      # from the CLI's init event; enables --resume
total_cost_usd = 0.0   # accumulated across the conversation
active_run = None      # {"proc", "cancelled"} of the running claude, if any
session_generation = 0  # bumped by assistant.newSession; stale runs are ignored
cancel_epoch = 0       # bumped by assistant.cancel; catches a cancel that
                       # arrives before the prompt's claude process exists


def send(message):
    message["jsonrpc"] = "2.0"
    with _write_lock:
        sys.stdout.write(json.dumps(message) + "\n")
        sys.stdout.flush()


def register_pending(callback):
    """Allocates a request id and stores its callback, atomically."""
    global _next_id
    with _pending_lock:
        request_id = _next_id
        _next_id += 1
        _pending[request_id] = callback
    return request_id


def pop_pending(request_id):
    """Removes and returns the callback for a host reply (None if unknown)."""
    with _pending_lock:
        return _pending.pop(request_id, None)


def call_host(method, params, callback):
    request_id = register_pending(callback)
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


def send_status(**fields):
    """assistant.status with just the given fields (host keeps the rest)."""
    notify("assistant.status", fields)


def model_context(alias):
    for model in MODELS:
        if model["id"] == alias:
            return model.get("context", 0)
    return 0


def alias_for(model_name):
    """Maps the CLI's full model id ("claude-opus-4-8…") to our alias."""
    name = (model_name or "").lower()
    for alias in ("opus", "sonnet", "haiku"):
        if alias in name:
            return alias
    return None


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


def handle_result_event(event, used_model, generation=None):
    """Folds a `result` event into the accumulators and reports status.

    With `generation`, a run that started before the latest newSession does
    not add its cost to the fresh conversation.
    """
    global total_cost_usd
    status = {"state": "idle"}
    turn_cost = event.get("total_cost_usd")
    if isinstance(turn_cost, (int, float)):
        with _state_lock:
            if generation is None or generation == session_generation:
                total_cost_usd += float(turn_cost)
                status["costUsd"] = total_cost_usd
        status["turnCostUsd"] = float(turn_cost)
    usage = event.get("usage")
    if isinstance(usage, dict):
        used = 0
        for key in ("input_tokens", "cache_read_input_tokens",
                    "cache_creation_input_tokens", "output_tokens"):
            value = usage.get(key, 0)
            if isinstance(value, (int, float)):
                used += int(value)
        status["contextUsed"] = used
        status["contextWindow"] = model_context(used_model) if used_model else 0
    send_status(**status)


def terminate_process(proc, timeout=None):
    """SIGTERM, then SIGKILL if the process is still alive after `timeout`."""
    if timeout is None:
        timeout = KILL_TIMEOUT
    try:
        proc.terminate()
    except OSError:
        return
    try:
        proc.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        try:
            proc.kill()
        except OSError:
            pass


def cancel_active(timeout=None):
    """Handles assistant.cancel. Returns True if a process was terminated.

    The prompt thread owns the reply: it notices `cancelled` once claude's
    stdout closes and answers the request with error "cancelled".
    """
    global cancel_epoch
    with _state_lock:
        cancel_epoch += 1
        run = active_run
        if run is not None:
            run["cancelled"] = True
    if run is None:
        return False
    # Escalating to SIGKILL can block; keep the stdin thread free.
    threading.Thread(target=terminate_process, args=(run["proc"], timeout),
                     daemon=True).start()
    return True


def run_claude(request_id, prompt, context, epoch=None):
    global session_id, active_run
    exe = shutil.which("claude")
    if not exe:
        send_status(state="idle")
        respond(request_id, error={
            "code": -32000,
            "message": "claude CLI not found in PATH. Install Claude Code first.",
        })
        return

    with _state_lock:
        model = current_model if current_model not in (None, "default") else None
        resume = session_id
        generation = session_generation
        root = project_root
        cancelled_early = epoch is not None and epoch != cancel_epoch
    if cancelled_early:  # assistant.cancel arrived before claude was started
        send_status(state="idle")
        respond(request_id, error=CANCELLED_ERROR)
        return
    cmd = [
        exe, "-p",
        "--output-format", "stream-json",
        "--include-partial-messages",
        "--verbose",
    ]
    if model:
        cmd += ["--model", model]
    if resume:
        cmd += ["--resume", resume]
    # Run claude inside the open project so it can act on project files (the
    # sandbox restricts filesystem access to exactly that). The notifications
    # (host.initialize / host.projectChanged) are authoritative; the env var
    # only covers plugins started before either arrived.
    cwd = root or os.environ.get("AIDITOR_PROJECT_ROOT") or None
    try:
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, text=True, cwd=cwd)
    except OSError as exc:
        send_status(state="idle")
        respond(request_id, error={"code": -32000, "message": f"Failed to start claude: {exc}"})
        return

    run = {"proc": proc, "cancelled": False}
    with _state_lock:
        active_run = run
        # A cancel between the epoch check above and now saw no active run.
        if epoch is not None and epoch != cancel_epoch:
            run["cancelled"] = True
    if run["cancelled"]:
        terminate_process(proc)
    else:
        send_status(state="running")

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
        result_event = None
        used_model = alias_for(model) or model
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
            elif kind == "system" and event.get("subtype") == "init":
                new_session = event.get("session_id")
                # Belt and suspenders before the id reaches `--resume` argv:
                # accept only the UUID alphabet.
                if not (isinstance(new_session, str)
                        and re.fullmatch(r"[0-9a-fA-F-]{1,64}", new_session)):
                    new_session = None
                with _state_lock:
                    # assistant.newSession during the run: this id belongs to
                    # the abandoned conversation, don't resume it later.
                    stale = generation != session_generation
                    if new_session and not stale:
                        session_id = new_session
                used_model = alias_for(event.get("model")) or used_model
                status = {}
                if not stale:
                    status["sessionId"] = new_session or ""
                if used_model:
                    status["model"] = used_model
                send_status(**status)
            elif kind == "assistant" and not streamed:
                # Fallback for CLI versions without partial message streaming.
                for block in event.get("message", {}).get("content", []):
                    if block.get("type") == "text" and block.get("text"):
                        notify("assistant.delta", {"for": request_id, "text": block["text"]})
                        streamed = True
            elif kind == "result":
                result_text = event.get("result")
                result_event = event

        proc.wait()
        stderr_thread.join(timeout=5)
        if result_event is not None and not run["cancelled"]:
            handle_result_event(result_event, used_model, generation)
        else:
            send_status(state="idle")
        if run["cancelled"]:
            respond(request_id, error=CANCELLED_ERROR)
        elif proc.returncode != 0 and result_text is None:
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
        send_status(state="idle")
        respond(request_id, error={"code": -32000, "message": f"plugin error: {exc}"})
    finally:
        with _state_lock:
            if active_run is run:
                active_run = None


def handle_prompt(request_id, params):
    prompt = params.get("text", "")
    with _state_lock:
        epoch = cancel_epoch

    def with_context(result, error):
        context = result if (not error and isinstance(result, dict)) else None
        thread = threading.Thread(target=run_claude, args=(request_id, prompt, context, epoch),
                                  daemon=True)
        thread.start()

    call_host("editor.activeFile", {}, with_context)


def handle_notification(method, params):
    global project_root, current_model, session_id, total_cost_usd, session_generation
    if method in ("host.initialize", "host.projectChanged"):
        root = params.get("projectRoot")
        if isinstance(root, str):
            with _state_lock:
                project_root = root
    elif method == "assistant.setModel":
        model = params.get("model")
        if isinstance(model, str) and any(m["id"] == model for m in MODELS):
            with _state_lock:
                current_model = model
            send_status(model=model)
    elif method == "assistant.cancel":
        cancel_active()
    elif method == "assistant.newSession":
        with _state_lock:
            session_id = None
            total_cost_usd = 0.0
            session_generation += 1
        send_status(sessionId="", costUsd=0.0, turnCostUsd=0.0, contextUsed=0,
                    state="idle")


def main():
    # Tell the host what we can do before the first prompt: the model list
    # populates the picker, "idle" arms the status strip.
    send_status(models=MODELS, model=current_model or "default", state="idle")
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
            else:
                handle_notification(method, message.get("params") or {})
        elif "id" in message:
            callback = pop_pending(message["id"])
            if callback:
                callback(message.get("result"), message.get("error"))


if __name__ == "__main__":
    main()
