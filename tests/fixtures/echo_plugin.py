#!/usr/bin/env python3
"""Echo plugin fixture for tst_pluginprocess.

Speaks line-delimited JSON-RPC 2.0 on stdin/stdout, like a real plugin.
Behaviour is selected by the request method:

  echo      -> result {"echo": params}
  notify    -> emits a notification {method: params.method, params: params.params}
               *before* answering the request with result "ok"
  collect   -> holds the request until params.count "collect" requests are
               pending, then answers all of them in reverse arrival order with
               result {"tag": params.tag}  (proves responses are matched by id)
  hang      -> never answers
  die       -> exits immediately without answering (pending requests stay open)
  chunked   -> answers with result {"text": params.text}, but writes the line
               in params.chunks pieces (split at arbitrary bytes, newline only
               in the last piece), pausing between pieces
"""
import json
import os
import sys
import time

out = sys.stdout.buffer


def send_raw(data):
    out.write(data)
    out.flush()


def send(msg):
    msg["jsonrpc"] = "2.0"
    send_raw(json.dumps(msg, separators=(",", ":")).encode("utf-8") + b"\n")


def main():
    held = []  # (id, tag) of pending "collect" requests
    send({"method": "ready", "params": {}})
    for raw in sys.stdin.buffer:
        raw = raw.strip()
        if not raw:
            continue
        msg = json.loads(raw)
        method = msg.get("method")
        mid = msg.get("id")
        params = msg.get("params") or {}
        if method is None or mid is None:
            continue  # notification from the host, or a response: ignore
        if method == "echo":
            send({"id": mid, "result": {"echo": params}})
        elif method == "notify":
            send({"method": params["method"], "params": params.get("params", {})})
            send({"id": mid, "result": "ok"})
        elif method == "collect":
            held.append((mid, params.get("tag")))
            if len(held) >= params["count"]:
                for hid, tag in reversed(held):
                    send({"id": hid, "result": {"tag": tag}})
                held = []
        elif method == "hang":
            pass
        elif method == "die":
            os._exit(0)
        elif method == "chunked":
            line = json.dumps(
                {"jsonrpc": "2.0", "id": mid, "result": {"text": params["text"]}},
                separators=(",", ":"),
                ensure_ascii=False,
            ).encode("utf-8") + b"\n"
            n = max(1, params.get("chunks", 2))
            size = -(-len(line) // n)
            pieces = [line[i:i + size] for i in range(0, len(line), size)]
            for i, piece in enumerate(pieces):
                send_raw(piece)
                if i != len(pieces) - 1:
                    time.sleep(0.05)
        else:
            send({"id": mid, "error": {"code": -32601, "message": "unknown method"}})


if __name__ == "__main__":
    main()
