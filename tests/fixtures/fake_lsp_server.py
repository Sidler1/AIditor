#!/usr/bin/env python3
"""Small language server for tst_lspclient. Python stdlib only.

It serves the text of open documents, so the answers show what the client sent:
  hover        the line under the cursor
  definition   the first occurrence of the word under the cursor
  references   all occurrences of that word
  diagnostics  one for each line with the word "error", on open and change
  completion   nothing, except on these lines:
                 !items    a list of items with every kind of text and range
                 !many     a CompletionList of 250 items, sortText in reverse
                 !partial  a CompletionList with isIncomplete
                 !defer    answer with the next !flush hover
                 !words…   every word of the document but "words", sorted
                 !edit…    one item whose edit replaces the line up to the
                           caret with "done"

A hover over one of these lines does something else. Nothing here sleeps.
  !defer     answer later
  !flush     answer this, then the deferred requests, newest first
  !fail      answer with a JSON-RPC error
  !null      answer with null
  !strings   answer with the deprecated MarkedString list
  !split     send diagnostics and the first half of the answer in one write, the
             rest with the next message
  !ask       send a request; answer with the error code the client replies
  !stale     publish diagnostics for an older version, then answer
  !garbage   send something that is no LSP message
  !exit      exit with code 3 and a message on stderr
  !crash     die from SIGKILL
  !freeze    stop reading and answering

Options:
  --log FILE       append every received message to FILE, one JSON object a line
  --mute           never answer "initialize"
  --ignore-exit    stay alive after "shutdown" and "exit"
  --sync JSON      the textDocumentSync capability, default 1 (full text)
  --completion JSON
                   the completionProvider capability, null for none
"""

import argparse
import json
import os
import re
import signal
import sys

parser = argparse.ArgumentParser()
parser.add_argument("--log")
parser.add_argument("--mute", action="store_true")
parser.add_argument("--ignore-exit", action="store_true")
parser.add_argument("--sync", type=json.loads, default=1)
parser.add_argument("--completion", type=json.loads,
                    default={"triggerCharacters": [".", "->", "", 5]})
options = parser.parse_args()

documents = {}  # uri -> text
deferred = []  # (id, result)
asking = []  # ids of the hovers that wait for the client's reply
rest = b""


def encode(message):
    body = json.dumps({"jsonrpc": "2.0", **message}, ensure_ascii=False).encode("utf-8")
    return b"Content-Length: %d\r\n\r\n%s" % (len(body), body)


def write(data):
    while data:
        data = data[os.write(sys.stdout.fileno(), data):]


def answer(request_id, result):
    write(encode({"id": request_id, "result": result}))


def span(line, start, end):
    return {"start": {"line": line, "character": start}, "end": {"line": line, "character": end}}


def occurrences(word):
    return [{"uri": uri, "range": span(number, found.start(), found.end())}
            for uri, text in documents.items()
            for number, line in enumerate(text.split("\n"))
            for found in re.finditer(r"\b%s\b" % re.escape(word), line)]


def diagnostics(uri, version, text):
    items = [{"range": span(number, line.index("error"), line.index("error") + 5),
              "severity": 2, "source": "fake", "code": 7, "message": line.strip()}
             for number, line in enumerate(text.split("\n")) if "error" in line]
    return encode({"method": "textDocument/publishDiagnostics",
                   "params": {"uri": uri, "version": version, "diagnostics": items}})


def hover(request_id, uri, line):
    global rest
    result = {"contents": {"kind": "plaintext", "value": line}}
    if line == "!defer":
        deferred.append((request_id, result))
        return
    if line == "!fail":
        write(encode({"id": request_id, "error": {"code": -32001, "message": "refused"}}))
        return
    if line == "!split":
        data = encode({"id": request_id, "result": result})
        half = len(data) // 2
        rest = data[half:]
        write(diagnostics(uri, None, "error") + data[:half])
        return
    if line == "!ask":
        asking.append(request_id)
        write(encode({"id": "q-1", "method": "workspace/configuration", "params": {}}))
        return
    if line == "!garbage":
        write(b"hello\r\n\r\n")
        return
    if line == "!exit":
        sys.stderr.write("first\nout of order\n")
        sys.exit(3)
    if line == "!crash":
        os.kill(os.getpid(), signal.SIGKILL)
    if line == "!freeze":
        while True:
            signal.pause()
    if line == "!null":
        result = None
    elif line == "!strings":
        result = {"contents": ["*one*", {"language": "cpp", "value": "int x;"}]}
    elif line == "!stale":
        write(diagnostics(uri, 1, "error"))
    answer(request_id, result)
    if line == "!flush":
        while deferred:
            answer(*deferred.pop())


def complete(request_id, uri, line, position):
    if line.startswith("!words"):
        words = set(re.findall(r"\w+", documents[uri])) - {"words"}
        result = [{"label": word} for word in sorted(words)]
    elif line.startswith("!edit"):
        result = [{"label": "<b>edited</b>", "filterText": "edited",
                   "textEdit": {"range": span(position["line"], 0, position["character"]),
                                "newText": "done"}}]
    elif line == "!items":
        result = [
            {"label": "grün", "kind": 6, "filterText": "gr", "sortText": "b",
             "textEdit": {"range": span(0, 1, 6), "newText": "grün()"}},
            {"label": "plain"},
            {"label": "ins", "insertText": "inserted", "kind": 99},
            {"label": "snip", "insertText": "f(${1:x})", "insertTextFormat": 2},
            {"label": "both", "kind": 3,
             "textEdit": {"newText": "replaced", "insert": span(0, 1, 3),
                          "replace": span(0, 1, 6)},
             "additionalTextEdits": [{"range": span(0, 0, 0), "newText": "#include <x>\n"}],
             "command": {"title": "run", "command": "fake.run"}},
            {"kind": 1, "insertText": "no label"},
        ]
    elif line == "!many":
        result = {"isIncomplete": False,
                  "items": [{"label": "item%03d" % i, "sortText": "%03d" % (249 - i)}
                            for i in range(250)]}
    elif line == "!partial":
        result = {"isIncomplete": True, "items": [{"label": "a"}]}
    elif line == "!defer":
        deferred.append((request_id, [{"label": "late"}]))
        return
    else:
        result = None
    answer(request_id, result)


def handle(message):
    global rest
    write(rest)
    rest = b""
    method = message.get("method")
    request_id = message.get("id")
    params = message.get("params")

    if method is None:
        answer(asking.pop(), {"contents": {"kind": "markdown",
                                           "value": str(message["error"]["code"])}})
    elif method == "initialize":
        if not options.mute:
            capabilities = {"textDocumentSync": options.sync}
            if options.completion is not None:
                capabilities["completionProvider"] = options.completion
            answer(request_id, {"capabilities": capabilities})
    elif method == "shutdown":
        answer(request_id, None)
    elif method == "exit":
        if not options.ignore_exit:
            sys.exit(0)
    elif method in ("textDocument/didOpen", "textDocument/didChange"):
        document = params["textDocument"]
        text = document["text"] if "text" in document else params["contentChanges"][0]["text"]
        documents[document["uri"]] = text
        write(diagnostics(document["uri"], document["version"], text))
    elif method == "textDocument/didClose":
        del documents[params["textDocument"]["uri"]]
    elif request_id is not None:
        uri = params["textDocument"]["uri"]
        position = params["position"]
        line = documents.get(uri, "").split("\n")[position["line"]]
        if method == "textDocument/hover":
            hover(request_id, uri, line)
            return
        if method == "textDocument/completion":
            complete(request_id, uri, line, position)
            return
        at = position["character"]
        word = next(found.group() for found in re.finditer(r"\w+", line)
                    if found.start() <= at < found.end())
        found = occurrences(word)
        answer(request_id, found[0] if method == "textDocument/definition" else found)


def main():
    stream = sys.stdin.buffer
    while header := stream.readline():
        length = int(header.split(b":")[1])
        stream.readline()
        message = json.loads(stream.read(length))
        if options.log:
            with open(options.log, "a", encoding="utf-8") as log:
                log.write(json.dumps(message) + "\n")
        handle(message)
    while options.ignore_exit:
        signal.pause()


main()
