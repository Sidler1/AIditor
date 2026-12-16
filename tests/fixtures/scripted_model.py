"""Stand-in for an AI model, shared by the transports of tst_aipackage.

The task, the last paragraph of the user message, is a script:
  {"calls": [[<tool>, <arguments>], ...]}  calls these tools
  {"wait": true}                           never answers; the run must be cancelled
The answer is a JSON text with everything the model got to see.
"""
import json


def script_of(message):
    return json.loads(message.rsplit("\n\n", 1)[-1])


def answer(system, message, tools, call):
    """call(name, arguments) returns the text the model gets for a tool call."""
    calls = script_of(message).get("calls", [])
    return json.dumps({"system": system, "message": message,
                       "tools": [tool["name"] for tool in tools],
                       "results": [call(name, arguments) for name, arguments in calls]})
