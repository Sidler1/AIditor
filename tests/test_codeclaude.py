"""Unit tests for plugins/codeclaude/main.py (build_prompt, alias_for,
handle_result_event). Run by ctest as `tst_codeclaude`.

main.py is loaded from its path with importlib under a private module name;
importing has no side effects (the plugin loop only starts under __main__).
"""
import importlib.util
import pathlib
import unittest

MAIN_PY = pathlib.Path(__file__).resolve().parent.parent / "plugins" / "codeclaude" / "main.py"


def load_plugin():
    spec = importlib.util.spec_from_file_location("codeclaude_main_under_test", MAIN_PY)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


cc = load_plugin()


class AliasForTest(unittest.TestCase):
    def test_full_model_ids_map_to_alias(self):
        self.assertEqual(cc.alias_for("claude-opus-4-8"), "opus")
        self.assertEqual(cc.alias_for("claude-sonnet-4-6"), "sonnet")
        self.assertEqual(cc.alias_for("claude-haiku-4-5-20251001"), "haiku")

    def test_bare_alias_maps_to_itself(self):
        for alias in ("opus", "sonnet", "haiku"):
            self.assertEqual(cc.alias_for(alias), alias)

    def test_case_insensitive(self):
        self.assertEqual(cc.alias_for("Claude-OPUS-4-8"), "opus")

    def test_missing_or_empty_name_gives_none(self):
        self.assertIsNone(cc.alias_for(None))
        self.assertIsNone(cc.alias_for(""))

    def test_unknown_model_gives_none(self):
        self.assertIsNone(cc.alias_for("gpt-4"))
        self.assertIsNone(cc.alias_for("default"))


class BuildPromptTest(unittest.TestCase):
    def test_no_context_returns_prompt_unchanged(self):
        self.assertEqual(cc.build_prompt("hi", None), "hi")
        self.assertEqual(cc.build_prompt("hi", {}), "hi")

    def test_context_without_text_returns_prompt_unchanged(self):
        self.assertEqual(cc.build_prompt("hi", {"path": "a.py"}), "hi")
        self.assertEqual(cc.build_prompt("hi", {"path": "a.py", "text": ""}), "hi")
        # a selection alone is useless without the file text
        self.assertEqual(cc.build_prompt("hi", {"selection": "x"}), "hi")

    def test_file_context_wraps_active_file_before_prompt(self):
        out = cc.build_prompt("explain", {"path": "/p/a.py", "text": "print(1)"})
        self.assertEqual(
            out,
            "Context: the user has this file open in their editor:\n"
            '<active_file path="/p/a.py">\n'
            "print(1)\n"
            "</active_file>\n"
            "\n"
            "explain",
        )

    def test_selection_is_included_after_file(self):
        out = cc.build_prompt("explain", {"path": "a.py", "text": "abc", "selection": "b"})
        self.assertEqual(
            out,
            "Context: the user has this file open in their editor:\n"
            '<active_file path="a.py">\n'
            "abc\n"
            "</active_file>\n"
            "The user has selected this part:\n"
            "<selection>\n"
            "b\n"
            "</selection>\n"
            "\n"
            "explain",
        )

    def test_empty_selection_is_omitted(self):
        out = cc.build_prompt("q", {"path": "a.py", "text": "abc", "selection": ""})
        self.assertNotIn("<selection>", out)

    def test_missing_or_empty_path_is_untitled(self):
        for context in ({"text": "abc"}, {"text": "abc", "path": ""}, {"text": "abc", "path": None}):
            out = cc.build_prompt("q", context)
            self.assertIn('<active_file path="untitled">', out)

    def test_prompt_is_last(self):
        out = cc.build_prompt("the question", {"path": "a", "text": "t"})
        self.assertTrue(out.endswith("\n\nthe question"))


class HandleResultEventTest(unittest.TestCase):
    def setUp(self):
        self.statuses = []
        self._orig_send_status = cc.send_status
        cc.send_status = lambda **fields: self.statuses.append(fields)
        cc.total_cost_usd = 0.0

    def tearDown(self):
        cc.send_status = self._orig_send_status
        cc.total_cost_usd = 0.0

    def test_empty_event_reports_idle_only(self):
        cc.handle_result_event({}, "opus")
        self.assertEqual(self.statuses, [{"state": "idle"}])

    def test_cost_is_reported_per_turn_and_accumulated(self):
        cc.handle_result_event({"total_cost_usd": 0.25}, None)
        cc.handle_result_event({"total_cost_usd": 0.5}, None)
        self.assertEqual(self.statuses[0]["turnCostUsd"], 0.25)
        self.assertEqual(self.statuses[0]["costUsd"], 0.25)
        self.assertEqual(self.statuses[1]["turnCostUsd"], 0.5)
        self.assertEqual(self.statuses[1]["costUsd"], 0.75)
        self.assertEqual(cc.total_cost_usd, 0.75)

    def test_integer_cost_is_accepted_as_float(self):
        cc.handle_result_event({"total_cost_usd": 1}, None)
        self.assertEqual(self.statuses[0]["turnCostUsd"], 1.0)
        self.assertIsInstance(self.statuses[0]["turnCostUsd"], float)

    def test_non_numeric_cost_is_ignored(self):
        for bad in (None, "0.5", [1], {"a": 1}):
            cc.handle_result_event({"total_cost_usd": bad}, None)
        self.assertEqual(cc.total_cost_usd, 0.0)
        for status in self.statuses:
            self.assertEqual(status, {"state": "idle"})

    def test_usage_sums_input_cache_and_output_tokens(self):
        usage = {
            "input_tokens": 10,
            "cache_read_input_tokens": 200,
            "cache_creation_input_tokens": 3000,
            "output_tokens": 4,
        }
        cc.handle_result_event({"usage": usage}, "opus")
        status = self.statuses[0]
        self.assertEqual(status["contextUsed"], 3214)
        self.assertEqual(status["contextWindow"], 1000000)
        self.assertEqual(status["state"], "idle")

    def test_usage_missing_keys_count_as_zero(self):
        cc.handle_result_event({"usage": {"output_tokens": 7}}, "haiku")
        self.assertEqual(self.statuses[0]["contextUsed"], 7)
        self.assertEqual(self.statuses[0]["contextWindow"], 200000)

    def test_usage_non_numeric_values_are_skipped_and_floats_truncated(self):
        usage = {"input_tokens": "lots", "output_tokens": 5.9, "cache_read_input_tokens": None}
        cc.handle_result_event({"usage": usage}, "sonnet")
        self.assertEqual(self.statuses[0]["contextUsed"], 5)

    def test_empty_usage_dict_reports_zero_used(self):
        cc.handle_result_event({"usage": {}}, "opus")
        self.assertEqual(self.statuses[0]["contextUsed"], 0)

    def test_non_dict_usage_is_ignored(self):
        for bad in (None, "x", [1, 2]):
            self.statuses.clear()
            cc.handle_result_event({"usage": bad}, "opus")
            self.assertEqual(self.statuses, [{"state": "idle"}])

    def test_window_is_zero_without_a_known_model(self):
        for model in (None, "", "default", "unknown-model"):
            self.statuses.clear()
            cc.handle_result_event({"usage": {"output_tokens": 1}}, model)
            self.assertEqual(self.statuses[0]["contextWindow"], 0, model)

    def test_cost_and_usage_together_in_one_status(self):
        cc.handle_result_event(
            {"total_cost_usd": 0.125, "usage": {"input_tokens": 1, "output_tokens": 2}}, "opus")
        self.assertEqual(len(self.statuses), 1)
        self.assertEqual(
            self.statuses[0],
            {"state": "idle", "costUsd": 0.125, "turnCostUsd": 0.125,
             "contextUsed": 3, "contextWindow": 1000000},
        )


if __name__ == "__main__":
    unittest.main()
