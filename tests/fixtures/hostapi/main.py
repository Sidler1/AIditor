"""Relay plugin for tst_pluginhost.

The test sends "fixture.call" with {"method", "params"}. The plugin sends that
as its own request to the host and returns the host's complete answer, so the
test sees the same JSON-RPC messages a real plugin would.
"""
import json
import sys


def send(message):
    print(json.dumps({"jsonrpc": "2.0", **message}), flush=True)


waiting = {}  # id of our request to the host -> id of the test's request

for line in sys.stdin:
    message = json.loads(line)
    if message.get("method") == "fixture.call":
        own_id = f"relay-{message['id']}"
        waiting[own_id] = message["id"]
        send({"id": own_id, **message["params"]})
    elif message.get("id") in waiting:
        send({"id": waiting.pop(message["id"]), "result": message})
