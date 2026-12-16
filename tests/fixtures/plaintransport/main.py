"""A second assistant plugin for the tests, like one for a plain API.

It shares no code and no vendor with codeclaude. It exists to prove that the
core needs no change for another transport.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import scripted_model


def send(message):
    print(json.dumps({"jsonrpc": "2.0", **message}), flush=True)


def call_tool(run, name, arguments):
    call_tool.count += 1
    own_id = f"tool-{call_tool.count}"
    send({"id": own_id, "method": "assistant.toolCall",
          "params": {"run": run, "call": own_id, "name": name, "arguments": arguments}})
    for line in sys.stdin:
        reply = json.loads(line)
        if reply.get("id") == own_id:
            return reply["result"]["text"] if "result" in reply else reply["error"]["message"]


call_tool.count = 0
waiting = None  # id of the request to answer when it is cancelled

for line in sys.stdin:
    message = json.loads(line)
    if message.get("method") == "assistant.run":
        package = message["params"]
        parts = [package["memory"]["text"]] if package["memory"]["included"] else []
        parts += [item["text"] for item in package["context"]]
        prompt = "\n\n".join(parts + [package["instruction"]["task"]])
        text = scripted_model.answer(package["instruction"]["system"], prompt, package["tools"],
                                     lambda name, args: call_tool(package["run"], name, args))
        steps = scripted_model.script_of(prompt)
        if steps.get("wait"):
            waiting = message["id"]
            send({"method": "assistant.delta", "params": {"for": waiting, "text": "waiting"}})
            continue
        if "error" in steps:
            send({"id": message["id"], "error": {"code": -32000, "message": steps["error"]}})
            continue
        if steps.get("exit"):
            sys.exit(1)
        send({"method": "assistant.delta", "params": {"for": message["id"], "text": text}})
        send({"id": message["id"], "result": {"text": text}})
    elif message.get("method") == "assistant.cancel":
        send({"id": waiting, "error": {"code": -32000, "message": "cancelled"}})
