#!/usr/bin/env python3
"""Scriptable JSON-RPC plugin for tst_pluginprocess. Python stdlib only.

The test drives every step with a message. Only "chunked" pauses, to spread
its pieces over several reads; no test result depends on the length of it.

Requests:
  echo    answered at once with its params
  fail    answered at once with a JSON-RPC error
  defer   kept open until a later notification
  notify  sends the notification named by params.method with params.params,
          then answers with "ok"
  chunked answered with {"text": params.text}, written in params.chunks pieces
          cut at arbitrary bytes
  ignoreTerm     ignores SIGTERM from now on, then answers with "ok"
  cleanUpOnTerm  on SIGTERM, creates the file params.path and exits; answers
                 with "ok" once that is set up
  other   answered with the JSON-RPC error "unknown method"

Notifications:
  flush          answer the deferred requests, newest first
  strayResponse  send a response whose id no request has
  announce       send the params back as an "announced" notification
  askHost        send a "host.question" request; the reply comes back as an
                 "answered" notification
  splitStart     send a "marker" notification and the first part of the
                 deferred request's response in a single write
  splitEnd       send the rest of that response
  longLines      send params.count "long" notifications, each a line of exactly
                 params.bytes bytes, and a "marker" in a single write
  numbers        send params.count "number" notifications, whose params.value
                 counts up from 0, in a single write
  exit           exit normally with the deferred requests unanswered; sent as
                 a request, it stays unanswered too
  crash          die from SIGKILL with the deferred requests unanswered
"""

import json
import os
import signal
import sys
import time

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


def long_line(size):
    empty = encode({"method": "long", "params": {"text": ""}})
    return encode({"method": "long", "params": {"text": "x" * (size - len(empty))}})


def write_in_pieces(line, count):
    size = -(-len(line) // count)  # rounded up
    for start in range(0, len(line), size):
        if start:
            time.sleep(0.05)
        write(line[start:start + size])


def clean_up_on_term(path):
    def clean_up(_signal, _frame):
        with open(path, "w", encoding="utf-8"):
            pass
        sys.exit(0)

    signal.signal(signal.SIGTERM, clean_up)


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
    elif method == "notify":
        write(encode({"method": params["method"], "params": params["params"]}))
        write(encode({"id": request_id, "result": "ok"}))
    elif method == "chunked":
        write_in_pieces(encode({"id": request_id, "result": {"text": params["text"]}}),
                        params["chunks"])
    elif method == "ignoreTerm":
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        write(encode({"id": request_id, "result": "ok"}))
    elif method == "cleanUpOnTerm":
        clean_up_on_term(params["path"])
        write(encode({"id": request_id, "result": "ok"}))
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
    elif method == "longLines":
        write(long_line(params["bytes"]) * params["count"]
              + encode({"method": "marker", "params": {}}))
    elif method == "numbers":
        write(b"".join(encode({"method": "number", "params": {"value": value}})
                       for value in range(params["count"])))
    elif method == "exit":
        sys.exit(0)
    elif method == "crash":
        os.kill(os.getpid(), signal.SIGKILL)
    elif request_id is not None:
        write(encode({"id": request_id, "error": {"code": -32601, "message": "unknown method"}}))


for raw_line in sys.stdin.buffer:
    handle(json.loads(raw_line))
