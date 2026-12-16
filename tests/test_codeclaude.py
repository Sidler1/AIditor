"""Unit tests for plugins/codeclaude/main.py, run by ctest as tst_codeclaude."""

import contextlib
import importlib.util
import io
import json
import sys
import unittest
from pathlib import Path

MAIN_PY = Path(__file__).resolve().parent.parent / "plugins" / "codeclaude" / "main.py"

sys.dont_write_bytecode = True  # keep __pycache__ out of the plugin folder


def load_plugin():
    """A fresh module per test, because the plugin keeps state in globals."""
    spec = importlib.util.spec_from_file_location("codeclaude_main", MAIN_PY)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class BuildPromptTest(unittest.TestCase):
    def setUp(self):
        self.build_prompt = load_plugin().build_prompt

    def test_without_file_text_the_prompt_is_unchanged(self):
        for context in (None, {}, {"path": "a.py"}, {"path": "a.py", "text": ""}):
            with self.subTest(context=context):
                self.assertEqual(self.build_prompt("Explain", context), "Explain")

    def test_file_comes_before_the_prompt(self):
        self.assertEqual(
            self.build_prompt("Explain", {"path": "src/a.py", "text": "x = 1"}),
            "Context: the user has this file open in their editor:\n"
            '<active_file path="src/a.py">\n'
            "x = 1\n"
            "</active_file>\n"
            "\n"
            "Explain")

    def test_selection_comes_between_file_and_prompt(self):
        self.assertEqual(
            self.build_prompt("Explain", {"path": "a.py", "text": "x = 1\ny = 2",
                                          "selection": "y = 2"}),
            "Context: the user has this file open in their editor:\n"
            '<active_file path="a.py">\n'
            "x = 1\ny = 2\n"
            "</active_file>\n"
            "The user has selected this part:\n"
            "<selection>\n"
            "y = 2\n"
            "</selection>\n"
            "\n"
            "Explain")

    def test_empty_selection_is_left_out(self):
        prompt = self.build_prompt("Explain", {"path": "a.py", "text": "x", "selection": ""})
        self.assertNotIn("<selection>", prompt)

    def test_unsaved_file_is_called_untitled(self):
        for context in ({"text": "x"}, {"path": "", "text": "x"}, {"path": None, "text": "x"}):
            with self.subTest(context=context):
                self.assertIn('<active_file path="untitled">',
                              self.build_prompt("Explain", context))


class AliasForTest(unittest.TestCase):
    def setUp(self):
        self.alias_for = load_plugin().alias_for

    def test_known_models(self):
        for name, alias in (("claude-opus-4-8", "opus"),
                            ("claude-sonnet-4-6", "sonnet"),
                            ("claude-haiku-4-5-20251001", "haiku"),
                            ("opus", "opus"),
                            ("Claude-Sonnet-4-6", "sonnet")):
            with self.subTest(name=name):
                self.assertEqual(self.alias_for(name), alias)

    def test_unknown_or_missing_model_has_no_alias(self):
        for name in ("default", "gpt-x", "", None):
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

    def test_missing_or_malformed_fields_are_left_out(self):
        for event in ({}, {"total_cost_usd": "0.25", "usage": [1, 2]},
                      {"total_cost_usd": None, "usage": None}):
            with self.subTest(event=event):
                self.assertEqual(self.status_after(event, "opus"), {"state": "idle"})

    def test_non_numeric_token_counts_are_skipped(self):
        status = self.status_after({"usage": {"input_tokens": 5, "output_tokens": "7"}}, "opus")
        self.assertEqual(status["contextUsed"], 5)

    def test_context_window_is_zero_for_an_unknown_model(self):
        for model in (None, "default", "gpt-x"):
            with self.subTest(model=model):
                status = self.status_after({"usage": {"input_tokens": 5}}, model)
                self.assertEqual(status["contextWindow"], 0)


if __name__ == "__main__":
    unittest.main()
