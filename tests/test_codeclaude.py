"""Unit tests for plugins/codeclaude/main.py, run by ctest as tst_codeclaude.

The real `claude` CLI is never started: subprocess.Popen is replaced by a
FakeProc whose stdout is fed by the test, and the module's send() is captured.
Synchronisation is event based (no sleeps).
"""

import contextlib
import importlib.util
import io
import json
import queue
import subprocess
import sys
import threading
import unittest
from pathlib import Path
from unittest import mock

MAIN_PY = Path(__file__).resolve().parent.parent / "plugins" / "codeclaude" / "main.py"
SESSION = "11111111-2222-3333-4444-555555555555"
JOIN_SAFETY = 30  # only a hang guard; tests synchronise on events

sys.dont_write_bytecode = True  # keep __pycache__ out of the plugin folder


def load_plugin():
    """A fresh module per test, because the plugin keeps state in globals."""
    spec = importlib.util.spec_from_file_location("codeclaude_main", MAIN_PY)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


PROPOSE_EDIT = {"name": "propose_edit", "description": "Suggest a change",
                "inputSchema": {"type": "object"}}
READ_FILE = {"name": "read_file", "description": "Read", "inputSchema": {"type": "object"}}


def package(**changes):
    """A package as the host sends it; changes replace whole fields."""
    return {"protocol": 1, "run": "r-1",
            "instruction": {"system": "You are the assistant.", "task": "Explain"},
            "memory": {"included": False, "omitted": 0, "text": ""},
            "context": [], "tools": [], **changes}


class BuildMessageTest(unittest.TestCase):
    def setUp(self):
        self.build_message = load_plugin().build_message

    def test_task_alone_is_unchanged(self):
        task = "Explain\n\n  <b>this</b> "
        self.assertEqual(self.build_message(package(instruction={"system": "s", "task": task})),
                         task)

    def test_notes_then_context_then_task(self):
        self.assertEqual(
            self.build_message(package(
                memory={"included": True, "omitted": 0, "text": "<notes>"},
                context=[{"text": "<file>", "path": "a.py"}, {"text": "<selection>"}])),
            "<notes>\n\n<file>\n\n<selection>\n\nExplain")

    def test_memory_that_is_not_included_is_left_out(self):
        self.assertEqual(
            self.build_message(package(memory={"included": False, "omitted": 3, "text": "x"})),
            "Explain")


class AliasForTest(unittest.TestCase):
    def setUp(self):
        self.alias_for = load_plugin().alias_for

    def test_known_models(self):
        for name, alias in (("claude-opus-4-8", "opus"),
                            ("claude-sonnet-4-6", "sonnet"),
                            ("claude-haiku-4-5-20251001", "haiku"),
                            ("opus", "opus"),
                            ("sonnet", "sonnet"),
                            ("haiku", "haiku"),
                            ("Claude-OPUS-4-8", "opus"),
                            ("Claude-Sonnet-4-6", "sonnet")):
            with self.subTest(name=name):
                self.assertEqual(self.alias_for(name), alias)

    def test_unknown_or_missing_model_has_no_alias(self):
        for name in ("default", "gpt-x", "gpt-4", "", None):
            with self.subTest(name=name):
                self.assertIsNone(self.alias_for(name))


class HandleResultEventTest(unittest.TestCase):
    def setUp(self):
        self.plugin = load_plugin()

    def status_after(self, event, used_model):
        """Params of the one assistant.status notification the event causes."""
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.plugin.handle_result_event(event, used_model)
        lines = out.getvalue().splitlines()
        self.assertEqual(len(lines), 1)
        message = json.loads(lines[0])
        self.assertEqual(message["jsonrpc"], "2.0")
        self.assertEqual(message["method"], "assistant.status")
        self.assertNotIn("id", message)
        return message["params"]

    def test_reports_cost_and_context_usage(self):
        status = self.status_after({
            "total_cost_usd": 0.25,
            "usage": {"input_tokens": 1, "cache_read_input_tokens": 20,
                      "cache_creation_input_tokens": 300, "output_tokens": 4000},
        }, "haiku")
        self.assertEqual(status, {"state": "idle", "costUsd": 0.25, "turnCostUsd": 0.25,
                                  "contextUsed": 4321, "contextWindow": 200000})

    def test_cost_adds_up_over_turns(self):
        self.status_after({"total_cost_usd": 0.25}, "opus")
        status = self.status_after({"total_cost_usd": 0.5}, "opus")
        self.assertEqual(status["turnCostUsd"], 0.5)
        self.assertEqual(status["costUsd"], 0.75)
        self.assertEqual(self.plugin.total_cost_usd, 0.75)

    def test_integer_cost_is_reported_as_float(self):
        status = self.status_after({"total_cost_usd": 1}, None)
        self.assertEqual(status["turnCostUsd"], 1.0)
        self.assertIsInstance(status["turnCostUsd"], float)

    def test_non_numeric_cost_is_not_added_up(self):
        for bad in (None, "0.5", [1], {"a": 1}):
            with self.subTest(cost=bad):
                self.assertEqual(self.status_after({"total_cost_usd": bad}, None),
                                 {"state": "idle"})
                self.assertEqual(self.plugin.total_cost_usd, 0.0)

    def test_missing_or_malformed_fields_are_left_out(self):
        for event in ({}, {"total_cost_usd": "0.25", "usage": [1, 2]},
                      {"total_cost_usd": None, "usage": None}, {"usage": "x"}):
            with self.subTest(event=event):
                self.assertEqual(self.status_after(event, "opus"), {"state": "idle"})

    def test_non_numeric_token_counts_are_skipped(self):
        status = self.status_after({"usage": {"input_tokens": 5, "output_tokens": "7"}}, "opus")
        self.assertEqual(status["contextUsed"], 5)

    def test_missing_token_counts_are_zero(self):
        for usage, used in (({"output_tokens": 7}, 7), ({}, 0)):
            with self.subTest(usage=usage):
                status = self.status_after({"usage": usage}, "opus")
                self.assertEqual(status, {"state": "idle", "contextUsed": used,
                                          "contextWindow": 1000000})

    def test_fractional_token_counts_are_truncated(self):
        usage = {"input_tokens": "lots", "output_tokens": 5.9, "cache_read_input_tokens": None}
        self.assertEqual(self.status_after({"usage": usage}, "sonnet")["contextUsed"], 5)

    def test_context_window_is_zero_for_an_unknown_model(self):
        for model in (None, "", "default", "gpt-x"):
            with self.subTest(model=model):
                status = self.status_after({"usage": {"input_tokens": 5}}, model)
                self.assertEqual(status["contextWindow"], 0)


class FakeProc:
    """Stands in for subprocess.Popen; stdout lines are pushed by the test."""

    def __init__(self, ends_on_terminate=True):
        self._lines = queue.Queue()
        self._ends_on_terminate = ends_on_terminate
        self._done = threading.Event()
        self.returncode = None
        self.terminated = False
        self.killed = False
        self.stdin = io.StringIO()
        self.stderr = io.StringIO("")
        self.stdout = self._iter_stdout()

    def _iter_stdout(self):
        while True:
            line = self._lines.get()
            if line is None:
                return
            yield line

    def feed(self, event):
        self._lines.put(json.dumps(event) + "\n")

    def finish(self, returncode=0):
        self.returncode = returncode
        self._lines.put(None)
        self._done.set()

    def terminate(self):
        self.terminated = True
        if self._ends_on_terminate:
            self.finish(-15)

    def kill(self):
        self.killed = True
        self.finish(-9)

    def wait(self, timeout=None):
        if not self._done.wait(timeout=0 if timeout is not None else JOIN_SAFETY):
            raise subprocess.TimeoutExpired("claude", timeout)
        return self.returncode


class PluginTestCase(unittest.TestCase):
    def setUp(self):
        self.p = load_plugin()
        self.sent = []
        self.running = threading.Event()
        self.replied = threading.Event()
        self.proc = FakeProc()
        self.popen = mock.Mock(side_effect=lambda *a, **k: self.proc)

        def fake_send(message):
            self.sent.append(message)
            if message.get("params", {}).get("state") == "running":
                self.running.set()
            if "id" in message and "method" not in message:
                self.replied.set()

        patches = [
            mock.patch.object(self.p, "send", fake_send),
            mock.patch.object(self.p.shutil, "which", lambda name: "/fake/claude"),
            mock.patch.object(self.p.subprocess, "Popen", self.popen),
        ]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def start_run(self, request_id=7, epoch=None):
        thread = threading.Thread(
            target=self.p.run_claude, args=(request_id, package(), epoch), daemon=True)
        thread.start()
        self.addCleanup(thread.join, JOIN_SAFETY)
        return thread

    def replies(self):
        return [m for m in self.sent if "id" in m and "method" not in m]

    def statuses(self):
        return [m["params"] for m in self.sent if m.get("method") == "assistant.status"]


class CancelTest(PluginTestCase):
    def test_cancel_terminates_process_and_replies_cancelled(self):
        thread = self.start_run()
        self.assertTrue(self.running.wait(JOIN_SAFETY))
        self.assertIsNotNone(self.p.active_run)

        self.assertTrue(self.p.cancel_active())
        thread.join(JOIN_SAFETY)

        self.assertTrue(self.proc.terminated)
        replies = self.replies()
        self.assertEqual(len(replies), 1)  # exactly one reply to the prompt
        self.assertEqual(replies[0]["id"], 7)
        self.assertEqual(replies[0]["error"]["message"], "cancelled")
        self.assertNotIn("result", replies[0])
        self.assertEqual(self.statuses()[-1]["state"], "idle")
        self.assertIsNone(self.p.active_run)

    def test_cancel_discards_late_result_cost(self):
        thread = self.start_run()
        self.assertTrue(self.running.wait(JOIN_SAFETY))
        self.proc.feed({"type": "result", "result": "done", "total_cost_usd": 0.5})
        self.p.cancel_active()
        thread.join(JOIN_SAFETY)
        # Whether or not the result line was read first, the reply is cancelled.
        self.assertEqual(self.replies()[0]["error"]["message"], "cancelled")

    def test_cancel_without_active_run_is_a_noop(self):
        self.assertFalse(self.p.cancel_active())
        self.assertEqual(self.sent, [])

    def test_cancel_before_process_started_skips_launch(self):
        popen = mock.Mock()
        with mock.patch.object(self.p.subprocess, "Popen", popen):
            epoch = self.p.cancel_epoch
            self.p.cancel_active()  # arrives while the run is being prepared
            self.p.run_claude(3, package(), epoch)
        popen.assert_not_called()
        self.assertEqual(self.replies()[0]["error"]["message"], "cancelled")

    def test_normal_run_replies_with_result(self):
        thread = self.start_run()
        self.assertTrue(self.running.wait(JOIN_SAFETY))
        self.proc.feed({"type": "result", "result": "hello", "total_cost_usd": 0.25})
        self.proc.finish(0)
        thread.join(JOIN_SAFETY)
        self.assertEqual(self.replies()[0]["result"], {"text": "hello"})
        self.assertEqual(self.p.total_cost_usd, 0.25)
        self.assertIsNone(self.p.active_run)

    def test_terminate_process_kills_after_timeout(self):
        stubborn = FakeProc(ends_on_terminate=False)
        self.p.terminate_process(stubborn, timeout=0)
        self.assertTrue(stubborn.terminated)
        self.assertTrue(stubborn.killed)

    def test_terminate_process_does_not_kill_when_it_exits(self):
        self.p.terminate_process(self.proc, timeout=0)
        self.assertTrue(self.proc.terminated)
        self.assertFalse(self.proc.killed)

    def test_cancel_notification_dispatched_by_main(self):
        stdin = io.StringIO(json.dumps({"jsonrpc": "2.0", "method": "assistant.cancel"}) + "\n")
        with mock.patch.object(self.p.sys, "stdin", stdin), \
                mock.patch.object(self.p, "cancel_active") as cancel:
            self.p.main()
        cancel.assert_called_once_with()

    def test_cancel_notification_ends_a_run_started_through_main(self):
        thread = self.start_run()
        self.assertTrue(self.running.wait(JOIN_SAFETY))
        stdin = io.StringIO(json.dumps({"jsonrpc": "2.0", "method": "assistant.cancel"}) + "\n")
        with mock.patch.object(self.p.sys, "stdin", stdin):
            self.p.main()
        thread.join(JOIN_SAFETY)
        self.assertEqual(self.replies()[0]["error"]["message"], "cancelled")


class RunTest(PluginTestCase):
    def command_of(self, **changes):
        """The command line of claude for this package."""
        self.popen.reset_mock()
        self.proc = FakeProc()
        self.proc.finish(0)
        self.p.run_claude(7, package(**changes))
        return self.popen.call_args.args[0]

    def option(self, command, name):
        return command[command.index(name) + 1]

    def test_package_reaches_claude_unchanged(self):
        stdin = self.proc.stdin
        stdin.close = lambda: None  # keep it readable
        self.proc.finish(0)
        self.p.run_claude(7, package(context=[{"text": "<file>"}]))
        self.assertEqual(stdin.getvalue(), "<file>\n\nExplain")
        command = self.popen.call_args.args[0]
        self.assertEqual(self.option(command, "--append-system-prompt"), "You are the assistant.")

    def test_only_tools_of_the_package_are_allowed(self):
        command = self.command_of(tools=[READ_FILE, PROPOSE_EDIT])
        self.assertEqual(self.option(command, "--allowedTools"),
                         "mcp__aiditor__read_file,mcp__aiditor__propose_edit")
        self.assertEqual(self.option(command, "--tools"), "Read,Grep,Glob")
        self.assertEqual(list(json.loads(self.option(command, "--mcp-config"))["mcpServers"]),
                         ["aiditor"])

    def test_claude_cannot_read_the_project_without_the_tool(self):
        self.assertEqual(self.option(self.command_of(tools=[PROPOSE_EDIT]), "--tools"), "")

    def test_package_without_tools_gives_claude_none(self):
        command = self.command_of()
        self.assertEqual(self.option(command, "--tools"), "")
        self.assertEqual(json.loads(self.option(command, "--mcp-config")), {"mcpServers": {}})
        self.assertIn("--strict-mcp-config", command)
        self.assertNotIn("--allowedTools", command)

    def test_own_memory_of_claude_is_off(self):
        self.command_of()
        env = self.popen.call_args.kwargs["env"]
        self.assertEqual(env["CLAUDE_CODE_DISABLE_AUTO_MEMORY"], "1")

    def test_only_known_models_reach_the_command_line(self):
        self.assertEqual(self.option(self.command_of(model="haiku"), "--model"), "haiku")
        for model in ("default", "--dangerously-skip-permissions", "", 5, None):
            with self.subTest(model=model):
                self.assertNotIn("--model", self.command_of(model=model))

    def test_model_from_the_picker_is_used_if_the_package_names_none(self):
        self.p.handle_notification("assistant.setModel", {"model": "sonnet"})
        self.assertEqual(self.option(self.command_of(), "--model"), "sonnet")

    def run_through_main(self, params):
        stdin = io.StringIO(json.dumps({"jsonrpc": "2.0", "id": 9, "method": "assistant.run",
                                        "params": params}) + "\n")
        with mock.patch.object(self.p.sys, "stdin", stdin):
            self.p.main()

    def test_run_request_is_answered(self):
        self.proc.feed({"type": "result", "result": "hello"})
        self.proc.finish(0)
        self.run_through_main(package())
        self.assertTrue(self.replied.wait(JOIN_SAFETY))
        self.assertEqual(self.replies(), [{"id": 9, "result": {"text": "hello"}}])

    def test_invalid_package_is_refused(self):
        for params in ({}, package(protocol=2), package(instruction={"system": "s"}),
                       package(instruction={"system": 1, "task": "t"}), package(context=None),
                       package(tools=[{"name": None}]), {"text": "Explain"}):
            with self.subTest(params=params):
                self.sent.clear()
                self.run_through_main(params)
                self.assertEqual([r["error"]["code"] for r in self.replies()], [-32602])
        self.popen.assert_not_called()


class ToolServerTest(PluginTestCase):
    def setUp(self):
        super().setUp()
        self.server = self.p.ToolServer(package(tools=[PROPOSE_EDIT]))
        self.addCleanup(self.server.close)

    def call_tool(self, **host_reply):
        """Calls a tool; the host gives this reply at once."""
        def host(message):
            self.sent.append(message)
            self.p.pop_pending(message["id"])(host_reply.get("result"), host_reply.get("error"))

        with mock.patch.object(self.p, "send", host):
            return self.server.answer({"id": 4, "method": "tools/call", "params": {
                "name": "propose_edit", "arguments": {"path": "a.py"}}})

    def test_lists_the_tools_of_the_package(self):
        reply = self.server.answer({"id": 2, "method": "tools/list"})
        self.assertEqual(reply, {"jsonrpc": "2.0", "id": 2, "result": {"tools": [PROPOSE_EDIT]}})

    def test_call_goes_to_the_host(self):
        reply = self.call_tool(result={"ok": True, "code": "suggested", "text": "Suggested."})
        self.assertEqual(self.sent[0]["method"], "assistant.toolCall")
        self.assertEqual(self.sent[0]["params"],
                         {"run": "r-1", "call": "call-1", "name": "propose_edit",
                          "arguments": {"path": "a.py"}})
        self.assertEqual(reply["result"], {
            "content": [{"type": "text", "text": "Suggested."}], "isError": False})

    def test_each_call_gets_its_own_id(self):
        for _ in range(2):
            self.call_tool(result={"ok": True, "code": "ok", "text": ""})
        self.assertEqual([m["params"]["call"] for m in self.sent], ["call-1", "call-2"])

    def test_refusals_are_errors_for_claude(self):
        for host_reply, text in (
                ({"result": {"ok": False, "code": "path_refused", "text": "outside"}}, "outside"),
                ({"error": {"code": -32010, "message": "the run has ended"}},
                 "the run has ended")):
            with self.subTest(reply=host_reply):
                self.assertEqual(self.call_tool(**host_reply)["result"], {
                    "content": [{"type": "text", "text": text}], "isError": True})

    def test_notifications_and_unknown_methods(self):
        self.assertIsNone(self.server.answer({"method": "notifications/initialized"}))
        self.assertEqual(self.server.answer({"id": 1, "method": "x"})["error"]["code"], -32601)

    def test_pipes_are_private_and_removed(self):
        config = self.server.arguments()[self.server.arguments().index("--mcp-config") + 1]
        folder = Path(json.loads(config)["mcpServers"]["aiditor"]["args"][-1])
        self.assertEqual(folder.stat().st_mode & 0o777, 0o700)
        self.server.close()
        self.assertFalse(folder.exists())


class SessionGuardTest(PluginTestCase):
    def init_event(self):
        return {"type": "system", "subtype": "init", "session_id": SESSION,
                "model": "claude-opus-4-8"}

    def test_init_session_id_is_stored_without_newsession(self):
        thread = self.start_run()
        self.assertTrue(self.running.wait(JOIN_SAFETY))
        self.proc.feed(self.init_event())
        self.proc.finish(0)
        thread.join(JOIN_SAFETY)
        self.assertEqual(self.p.session_id, SESSION)
        self.assertIn(SESSION, [s.get("sessionId") for s in self.statuses()])

    def test_stale_init_session_id_ignored_after_newsession(self):
        thread = self.start_run()
        self.assertTrue(self.running.wait(JOIN_SAFETY))

        self.p.handle_notification("assistant.newSession", {})
        self.proc.feed(self.init_event())
        self.proc.feed({"type": "result", "result": "old", "total_cost_usd": 1.5})
        self.proc.finish(0)
        thread.join(JOIN_SAFETY)

        self.assertIsNone(self.p.session_id)  # next prompt must not --resume it
        self.assertEqual(self.p.total_cost_usd, 0.0)  # old turn not billed to new chat
        announced = [s["sessionId"] for s in self.statuses() if "sessionId" in s]
        self.assertNotIn(SESSION, announced)
        self.assertEqual(self.replies()[0]["result"], {"text": "old"})

    def test_run_after_newsession_stores_its_own_session(self):
        self.p.handle_notification("assistant.newSession", {})
        thread = self.start_run()
        self.assertTrue(self.running.wait(JOIN_SAFETY))
        self.proc.feed(self.init_event())
        self.proc.finish(0)
        thread.join(JOIN_SAFETY)
        self.assertEqual(self.p.session_id, SESSION)

    def test_newsession_bumps_generation(self):
        before = self.p.session_generation
        self.p.handle_notification("assistant.newSession", {})
        self.assertEqual(self.p.session_generation, before + 1)

    def test_handle_result_event_skips_cost_for_stale_generation(self):
        stale = self.p.session_generation
        self.p.handle_notification("assistant.newSession", {})
        self.p.handle_result_event({"total_cost_usd": 2.0}, None, generation=stale)
        self.assertEqual(self.p.total_cost_usd, 0.0)
        self.p.handle_result_event({"total_cost_usd": 2.0}, None,
                                   generation=self.p.session_generation)
        self.assertEqual(self.p.total_cost_usd, 2.0)


class PendingLockTest(PluginTestCase):
    def test_register_pending_ids_are_unique_under_contention(self):
        ids = []
        ids_lock = threading.Lock()

        def worker():
            local = [self.p.register_pending(lambda r, e: None) for _ in range(200)]
            with ids_lock:
                ids.extend(local)

        threads = [threading.Thread(target=worker) for _ in range(8)]
        for t in threads:
            t.start()
        for t in threads:
            t.join(JOIN_SAFETY)
        self.assertEqual(len(ids), 1600)
        self.assertEqual(len(set(ids)), 1600)
        self.assertEqual(len(self.p._pending), 1600)

    def test_pop_pending_returns_callback_once(self):
        def callback(result, error):
            pass
        request_id = self.p.register_pending(callback)
        self.assertIs(self.p.pop_pending(request_id), callback)
        self.assertIsNone(self.p.pop_pending(request_id))
        self.assertIsNone(self.p.pop_pending(99999))

    def test_helpers_take_the_pending_lock(self):
        class SpyLock:
            def __init__(self):
                self.entered = 0

            def __enter__(self):
                self.entered += 1

            def __exit__(self, *exc):
                return False

        spy = SpyLock()
        with mock.patch.object(self.p, "_pending_lock", spy):
            request_id = self.p.register_pending(lambda r, e: None)
            self.p.pop_pending(request_id)
        self.assertEqual(spy.entered, 2)

    def test_call_host_sends_registered_id(self):
        self.p.call_host("assistant.toolCall", {}, lambda r, e: None)
        message = self.sent[0]
        self.assertEqual(message["method"], "assistant.toolCall")
        self.assertIn(message["id"], self.p._pending)

    def test_main_dispatches_host_reply_through_pending(self):
        got = []
        request_id = self.p.register_pending(lambda result, error: got.append((result, error)))
        stdin = io.StringIO(json.dumps({"jsonrpc": "2.0", "id": request_id,
                                        "result": {"text": "x"}}) + "\n")
        with mock.patch.object(self.p.sys, "stdin", stdin):
            self.p.main()
        self.assertEqual(got, [({"text": "x"}, None)])
        self.assertNotIn(request_id, self.p._pending)


if __name__ == "__main__":
    unittest.main()
