"""Unit tests for plugins/codeclaude/main.py (cancel, session guard, locking).

The real `claude` CLI is never started: subprocess.Popen is replaced by a
FakeProc whose stdout is fed by the test, and the module's send() is captured.
Synchronisation is event based (no sleeps).
"""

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


def load_plugin():
    """Fresh module instance per test, so global state never leaks."""
    spec = importlib.util.spec_from_file_location("codeclaude_main_under_test", MAIN_PY)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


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

        def fake_send(message):
            self.sent.append(message)
            if message.get("params", {}).get("state") == "running":
                self.running.set()
            if "id" in message and "method" not in message:
                self.replied.set()

        patches = [
            mock.patch.object(self.p, "send", fake_send),
            mock.patch.object(self.p.shutil, "which", lambda name: "/fake/claude"),
            mock.patch.object(self.p.subprocess, "Popen", lambda *a, **k: self.proc),
        ]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def start_run(self, request_id=7, epoch=None):
        thread = threading.Thread(
            target=self.p.run_claude, args=(request_id, "hi", None, epoch), daemon=True)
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
            self.p.cancel_active()  # arrives while editor.activeFile is pending
            self.p.run_claude(3, "hi", None, epoch)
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
        self.p.call_host("editor.activeFile", {}, lambda r, e: None)
        message = self.sent[0]
        self.assertEqual(message["method"], "editor.activeFile")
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
