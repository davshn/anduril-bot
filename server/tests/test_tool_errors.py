import enum
import importlib.util
import re
import unittest
from pathlib import Path

SERVER = Path(__file__).resolve().parents[1]
MODULE = SERVER / "providers" / "tool_errors" / "tool_errors.py"
DOCKERFILE = SERVER / "Dockerfile"
CJK = re.compile(r"[　-鿿]")


class Action(enum.Enum):
    NOTFOUND = 0
    NONE = 1
    RESPONSE = 2
    REQLLM = 3
    ERROR = -1


class ActionResponse:
    def __init__(self, action, result=None, response=None):
        self.action = action
        self.result = result
        self.response = response


def load_module():
    spec = importlib.util.spec_from_file_location("tool_errors", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class ContentErrorTest(unittest.TestCase):
    def setUp(self):
        self.errors = load_module()

    def test_reads_the_text_the_belly_sends_with_is_error(self):
        raw = {"isError": True, "content": [{"type": "text", "text": "Esa hora ya pasó hoy."}]}
        self.assertEqual(self.errors.content_error(raw), "Esa hora ya pasó hoy.")

    def test_without_text_it_says_so_in_english(self):
        for raw in ({"isError": True}, {"isError": True, "content": []}, None, "x"):
            with self.subTest(raw=raw):
                text = self.errors.content_error(raw)
                self.assertTrue(text)
                self.assertIsNone(CJK.search(text))


class ForClaudeTest(unittest.TestCase):
    def setUp(self):
        self.errors = load_module()

    def test_a_tool_not_listed_yet_goes_to_claude_without_chinese(self):
        response = ActionResponse(Action.NOTFOUND, response="工具 self_tv_control 不存在")
        result = self.errors.for_claude("self_tv_control", response)
        self.assertIs(result.action, Action.REQLLM)
        self.assertIn("self_tv_control", result.result)
        self.assertIn("not available", result.result)
        self.assertIsNone(CJK.search(result.result))
        self.assertIsNone(result.response)

    def test_the_belly_error_reaches_claude_as_it_is(self):
        response = ActionResponse(Action.ERROR, response="Esa hora ya pasó hoy.")
        result = self.errors.for_claude("self_alarm_set", response)
        self.assertIs(result.action, Action.REQLLM)
        self.assertIn("Esa hora ya pasó hoy.", result.result)
        self.assertIn("self_alarm_set", result.result)

    def test_known_upstream_errors_are_explained_in_english(self):
        for text, expected in (
            ("工具调用请求超时", "did not answer in time"),
            ("设备端MCP客户端未准备就绪", "not ready"),
            ("设备端MCP客户端未初始化", "not ready"),
        ):
            with self.subTest(text=text):
                result = self.errors.for_claude("self_light_set", ActionResponse(Action.ERROR, response=text))
                self.assertIn(expected, result.result)
                self.assertIsNone(CJK.search(result.result))

    def test_other_chinese_text_is_never_passed_on(self):
        response = ActionResponse(Action.ERROR, response="哎呀，网络遇到点问题")
        result = self.errors.for_claude("play_song", response)
        self.assertIs(result.action, Action.REQLLM)
        self.assertIsNone(CJK.search(result.result))

    def test_an_error_with_the_text_in_result_is_read_too(self):
        response = ActionResponse(Action.ERROR, result="La TV no respondió")
        result = self.errors.for_claude("self_tv_control", response)
        self.assertIn("La TV no respondió", result.result)

    def test_answers_that_are_not_failures_pass_unchanged(self):
        for response in (
            ActionResponse(Action.REQLLM, result="Listo."),
            ActionResponse(Action.RESPONSE, response="Hola"),
            ActionResponse(Action.NONE),
            None,
        ):
            with self.subTest(response=response):
                self.assertIs(self.errors.for_claude("self_light_set", response), response)


class InstallTest(unittest.TestCase):
    def test_the_image_installs_the_module_and_the_build_checks_it(self):
        text = DOCKERFILE.read_text(encoding="utf-8")
        for fragment in (
            "COPY providers/tool_errors/tool_errors.py core/providers/tools/tool_errors.py",
            "s/^    async def handle_llm_function_call($/    async def _run_llm_function_call(/",
            "response = await self._run_llm_function_call(conn, function_call_data)",
            "return for_claude(function_call_data.get(\"name\", \"\"), response)",
            "grep -q '^from .tool_errors import for_claude$' unified_tool_handler.py",
            "python -m py_compile unified_tool_handler.py",
            "content_error(raw_result)",
            "raise RuntimeError(error_msg)",
            "grep -q '^from ..tool_errors import content_error$' mcp_handler.py",
            "python -m py_compile mcp_handler.py",
        ):
            with self.subTest(fragment=fragment):
                self.assertIn(fragment, text)


if __name__ == "__main__":
    unittest.main()
