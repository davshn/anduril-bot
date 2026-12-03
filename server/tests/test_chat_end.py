import enum
import importlib.util
import json
import sys
import types
import unittest
from pathlib import Path

SERVER = Path(__file__).resolve().parents[1]
MODULE = SERVER / "providers" / "chat_end" / "chat_end.py"
DOCKERFILE = SERVER / "Dockerfile"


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


class FakeLogger:
    def __init__(self):
        self.records = []

    def bind(self, **_):
        return self

    def info(self, message):
        self.records.append(("info", message))

    def error(self, message):
        self.records.append(("error", message))


class Connection:
    def __init__(self, sentence_id="turn-1"):
        self.sentence_id = sentence_id
        self.close_after_chat = False


def load_module():
    logger_module = types.ModuleType("config.logger")
    logger = FakeLogger()
    logger_module.setup_logging = lambda: logger
    sys.modules.setdefault("config", types.ModuleType("config"))
    sys.modules["config.logger"] = logger_module
    spec = importlib.util.spec_from_file_location("chat_end", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module, logger


def ok(text="Listo."):
    return ActionResponse(Action.REQLLM, result=text)


def failed(text="La cabeza está ocupada"):
    return ActionResponse(Action.ERROR, response=text)


CLOSING = [
    ("self_light_set", {"power": "off"}),
    ("self_light_set", {"color": "rojo"}),
    ("self_light_set", {"brightness": 30}),
    ("self_light_set", {"brightness_change": 25}),
    ("self_tv_control", {"action": "on"}),
    ("self_tv_control", {"action": "off"}),
    ("self_tv_control", {"action": "volume_up", "level": -1}),
    ("self_tv_control", {"action": "volume_down", "level": -1}),
    ("self_tv_control", {"action": "set_volume", "level": 20}),
    ("self_tv_control", {"action": "mute"}),
    ("self_tv_control", {"action": "unmute"}),
    ("self_tv_control", {"action": "open_app", "value": "Netflix"}),
    ("self_tv_control", {"action": "input", "value": "HDMI 1"}),
    ("self_tv_control", {"action": "play_youtube", "value": "dQw4w9WgXcQ"}),
    ("self_tv_control", {"action": "stop_youtube"}),
    ("self_tv_control", {"action": "next_video"}),
    ("self_tv_control", {"action": "previous_video"}),
    ("self_tv_lyrics", {"action": "off"}),
    ("self_tv_lyrics", {"action": "follow"}),
    ("self_tv_setup", {"action": "forget"}),
    ("self_audio_speaker_set_volume", {"volume": 60}),
    ("self_screen_set_brightness", {"brightness": 40}),
    ("self_screen_set_theme", {"theme": "dark"}),
    ("self_alarm_set", {"hour": 7, "request": "prende la luz"}),
    ("self_alarm_cancel", {"id": 1}),
]

KEEPS_LISTENING = [
    ("self_light_get_status", {}),
    ("self_tv_get_status", {}),
    ("self_tv_setup", {"action": "list"}),
    ("self_tv_setup", {"action": "pair", "index": 0}),
    ("self_tv_lyrics", {"action": "load", "video_id": "dQw4w9WgXcQ"}),
    ("self_get_device_status", {}),
    ("self_github_get_status", {}),
    ("self_camera_take_photo", {"question": "¿Qué ves?"}),
    ("self_tavily_web_search", {"query": "clima"}),
    ("self_alarm_list", {}),
]


class EndsChatTest(unittest.TestCase):
    def setUp(self):
        self.chat_end, _ = load_module()

    def test_a_command_that_succeeds_ends_the_chat(self):
        for tool, arguments in CLOSING:
            with self.subTest(tool=tool, arguments=arguments):
                self.assertTrue(self.chat_end.ends_chat(tool, arguments, ok()))

    def test_a_question_or_a_read_keeps_listening(self):
        for tool, arguments in KEEPS_LISTENING:
            with self.subTest(tool=tool, arguments=arguments):
                self.assertFalse(self.chat_end.ends_chat(tool, arguments, ok()))

    def test_a_command_that_fails_keeps_listening(self):
        for action in (Action.ERROR, Action.NOTFOUND):
            with self.subTest(action=action):
                response = ActionResponse(action, response="No se pudo")
                self.assertFalse(self.chat_end.ends_chat("self_light_set", {"power": "on"}, response))

    def test_an_unknown_theme_keeps_listening(self):
        self.assertFalse(self.chat_end.ends_chat("self_screen_set_theme", {"theme": "pink"}, ok("false")))

    def test_dotted_names_and_string_arguments_are_understood(self):
        self.assertTrue(self.chat_end.ends_chat("self.tv.lyrics", json.dumps({"action": "OFF"}), ok()))
        self.assertFalse(self.chat_end.ends_chat("self.tv.setup", "not json", ok()))


class AfterDeviceToolTest(unittest.TestCase):
    def setUp(self):
        self.chat_end, self.logger = load_module()
        self.conn = Connection()

    def run_tool(self, tool, arguments, response, conn=None):
        self.chat_end.after_device_tool(conn or self.conn, tool, arguments, response)

    def test_a_light_command_ends_the_chat(self):
        self.run_tool("self_light_set", {"power": "off"}, ok())
        self.assertIs(self.conn.close_after_chat, True)

    def test_a_failed_light_command_keeps_listening(self):
        self.run_tool("self_light_set", {"power": "off"}, failed())
        self.assertIs(self.conn.close_after_chat, False)

    def test_a_tool_that_is_not_found_keeps_listening(self):
        self.run_tool("self_tv_control", {"action": "off"}, ActionResponse(Action.NOTFOUND, response="x"))
        self.assertIs(self.conn.close_after_chat, False)

    def test_a_status_read_keeps_listening(self):
        self.run_tool("self_tv_get_status", {}, ok('{"power":"on"}'))
        self.assertIs(self.conn.close_after_chat, False)

    def test_a_failure_after_a_command_in_the_same_turn_keeps_listening(self):
        self.run_tool("self_light_set", {"power": "off"}, ok())
        self.run_tool("self_tv_control", {"action": "off"}, failed("The TV is busy"))
        self.assertIs(self.conn.close_after_chat, False)

    def test_a_command_after_a_failure_in_the_same_turn_keeps_listening(self):
        self.run_tool("self_tv_control", {"action": "off"}, failed("The TV is busy"))
        self.run_tool("self_light_set", {"power": "off"}, ok())
        self.assertIs(self.conn.close_after_chat, False)

    def test_a_failure_in_an_earlier_turn_does_not_stop_the_next_command(self):
        self.run_tool("self_tv_control", {"action": "off"}, failed("The TV is busy"))
        self.conn.sentence_id = "turn-2"
        self.run_tool("self_tv_control", {"action": "off"}, ok("Sent to the TV."))
        self.assertIs(self.conn.close_after_chat, True)

    def test_a_failure_never_cancels_a_goodbye(self):
        self.conn.close_after_chat = True
        self.run_tool("self_light_set", {"power": "off"}, failed())
        self.assertIs(self.conn.close_after_chat, True)

    def test_a_failure_never_cancels_a_goodbye_after_a_command(self):
        self.conn.close_after_chat = True
        self.run_tool("self_light_set", {"power": "off"}, ok())
        self.run_tool("self_tv_control", {"action": "off"}, failed())
        self.assertIs(self.conn.close_after_chat, True)

    def test_an_unexpected_error_is_logged_and_never_raised(self):
        class Broken:
            sentence_id = "turn-1"

            def __setattr__(self, name, value):
                raise RuntimeError("read only")

        self.run_tool("self_light_set", {"power": "off"}, ok(), conn=Broken())
        self.assertIn(("error", "Ending the chat failed: RuntimeError"), self.logger.records)


class DockerfileHookTest(unittest.TestCase):
    def test_the_module_is_copied_next_to_the_device_executor(self):
        text = DOCKERFILE.read_text(encoding="utf-8")
        self.assertIn(
            "COPY providers/chat_end/chat_end.py core/providers/tools/device_mcp/chat_end.py", text
        )

    def test_the_device_executor_calls_the_hook_and_the_build_checks_it(self):
        text = DOCKERFILE.read_text(encoding="utf-8")
        for fragment in (
            "s/^    async def execute($/    async def _run_device_tool(/",
            "/^from \\.mcp_handler import call_mcp_tool$/a from .chat_end import after_device_tool",
            "after_device_tool(conn, tool_name, arguments, response)",
            "grep -q '^    async def _run_device_tool($' mcp_executor.py",
            "grep -q '^from .chat_end import after_device_tool$' mcp_executor.py",
            "python -m py_compile mcp_executor.py",
        ):
            with self.subTest(fragment=fragment):
                self.assertIn(fragment, text)


if __name__ == "__main__":
    unittest.main()
