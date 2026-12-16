#!/usr/bin/env python3
"""Scriptable JSON-RPC plugin for tst_pluginprocess. Python stdlib only.

The test drives every step with a message, so nothing here sleeps.

Requests:
  echo    answered at once with its params
  fail    answered at once with a JSON-RPC error
  defer   kept open until a later notification

Notifications:
  flush          answer the deferred requests, newest first
  strayResponse  send a response whose id no request has
  announce       send the params back as an "announced" notification
  askHost        send a "host.question" request; the reply comes back as an
                 "answered" notification
  splitStart     send a "marker" notification and the first part of the
                 deferred request's response in a single write
  splitEnd       send the rest of that response
  exit           exit normally with the deferred requests unanswered
  crash          die from SIGKILL with the deferred requests unanswered
"""

import json
import os
import signal
import sys

deferred = []  # (id, params)
split_rest = b""


def encode(message):
    # ensure_ascii=False keeps multi-byte characters raw, so a split can fall
    # inside one.
    text = json.dumps({"jsonrpc": "2.0", **message}, ensure_ascii=False)
    return text.encode("utf-8") + b"\n"


def write(data):
    os.write(sys.stdout.fileno(), data)


def split_start():
    global split_rest
    request_id, params = deferred.pop()
    line = encode({"id": request_id, "result": params})
    cut = line.index("ü".encode("utf-8")) + 1  # between the two bytes of "ü"
    split_rest = line[cut:]
    # One write: once the host has seen the marker it also holds the fragment.
    write(encode({"method": "marker", "params": {}}) + line[:cut])


def handle(message):
    method = message.get("method")
    params = message.get("params")
    request_id = message.get("id")

    if method is None:
        write(encode({"method": "answered", "params": {
            "id": request_id,
            "result": message.get("result"),
            "error": message.get("error"),
        }}))
    elif method == "echo":
        write(encode({"id": request_id, "result": params}))
    elif method == "fail":
        write(encode({"id": request_id, "error": {"code": -32001, "message": "refused"}}))
    elif method == "defer":
        deferred.append((request_id, params))
    elif method == "flush":
        while deferred:
            deferred_id, deferred_params = deferred.pop()
            write(encode({"id": deferred_id, "result": deferred_params}))
    elif method == "strayResponse":
        write(encode({"id": 9999, "result": "stray"}))
    elif method == "announce":
        write(encode({"method": "announced", "params": params}))
    elif method == "askHost":
        write(encode({"id": "q-1", "method": "host.question", "params": params}))
    elif method == "splitStart":
        split_start()
    elif method == "splitEnd":
        write(split_rest)
    elif method == "exit":
        sys.exit(0)
    elif method == "crash":
        os.kill(os.getpid(), signal.SIGKILL)


for raw_line in sys.stdin.buffer:
    handle(json.loads(raw_line))
