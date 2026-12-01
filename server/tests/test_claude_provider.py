import importlib.util
import sys
import types
import unittest
from pathlib import Path

PROVIDER = Path(__file__).resolve().parents[1] / "providers" / "claude" / "claude.py"


class FakeStream:
    def __init__(self, chunks, stop_reason, events=()):
        self.text_stream = iter(chunks)
        self._stop_reason = stop_reason
        self._events = list(events)

    def __iter__(self):
        return iter(self._events)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False

    def get_final_message(self):
        return types.SimpleNamespace(stop_reason=self._stop_reason)


class FakeMessages:
    def __init__(self, owner, endpoint):
        self.owner = owner
        self.endpoint = endpoint

    def stream(self, **params):
        self.owner.calls.append((self.endpoint, params))
        return FakeStream(self.owner.chunks, self.owner.stop_reason, self.owner.events)


class FakeAnthropic:
    instances = []

    def __init__(self, api_key=None):
        self.api_key = api_key
        self.calls = []
        self.chunks = ["Hola", ", ¿qué tal?"]
        self.stop_reason = "end_turn"
        self.events = []
        self.messages = FakeMessages(self, "messages")
        self.beta = types.SimpleNamespace(messages=FakeMessages(self, "beta"))
        FakeAnthropic.instances.append(self)


class FakeLogger:
    lines = []

    def bind(self, **fields):
        return self

    def info(self, message):
        FakeLogger.lines.append(message)


def load_provider():
    base = types.ModuleType("core.providers.llm.base")
    base.LLMProviderBase = object
    base.logger = FakeLogger()
    for name in ("core", "core.providers", "core.providers.llm"):
        sys.modules.setdefault(name, types.ModuleType(name))
    sys.modules["core.providers.llm.base"] = base
    sys.modules["anthropic"] = types.SimpleNamespace(Anthropic=FakeAnthropic)
    spec = importlib.util.spec_from_file_location("claude_provider", PROVIDER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


claude = load_provider()

DIALOGUE = [
    {"role": "system", "content": "Rules and identity.\n<context>\nTime: 10:42"},
    {"role": "assistant", "content": "Greeting before the user speaks"},
    {"role": "user", "content": "¿Quién eres?"},
    {"role": "tool", "content": "ignored"},
    {"role": "assistant", "content": ""},
    {"role": "assistant", "content": "Una serpiente marina."},
    {"role": "user", "content": "¿Y qué haces?"},
]


class ToMessagesApiTest(unittest.TestCase):
    def test_caches_the_stable_part_and_leaves_the_context_uncached(self):
        system, _ = claude.to_messages_api(DIALOGUE)
        self.assertEqual(
            system,
            [
                {
                    "type": "text",
                    "text": "Rules and identity.\n",
                    "cache_control": {"type": "ephemeral"},
                },
                {"type": "text", "text": "<context>\nTime: 10:42"},
            ],
        )

    def test_without_context_mark_the_whole_prompt_is_one_cached_block(self):
        system, _ = claude.to_messages_api([{"role": "system", "content": "Only rules."}])
        self.assertEqual(
            system,
            [{"type": "text", "text": "Only rules.", "cache_control": {"type": "ephemeral"}}],
        )

    def test_messages_start_with_the_user_and_skip_other_roles_and_empty_turns(self):
        _, messages = claude.to_messages_api(DIALOGUE)
        self.assertEqual(
            messages,
            [
                {"role": "user", "content": "¿Quién eres?"},
                {"role": "assistant", "content": "Una serpiente marina."},
                {"role": "user", "content": "¿Y qué haces?"},
            ],
        )


class ResponseTest(unittest.TestCase):
    def make(self, **config):
        provider = claude.LLMProvider(config)
        return provider, FakeAnthropic.instances[-1]

    def test_defaults_stream_on_the_beta_endpoint_with_default_fallbacks(self):
        provider, client = self.make(api_key="sk-ant-EXAMPLE-not-a-real-key")
        self.assertEqual(list(provider.response("s", DIALOGUE)), ["Hola", ", ¿qué tal?"])
        self.assertEqual(client.api_key, "sk-ant-EXAMPLE-not-a-real-key")
        endpoint, params = client.calls[0]
        self.assertEqual(endpoint, "beta")
        self.assertEqual(params["betas"], ["server-side-fallback-2026-07-01"])
        self.assertEqual(params["fallbacks"], "default")
        self.assertEqual(params["model"], "claude-opus-5-5")
        self.assertEqual(params["max_tokens"], 8192)
        self.assertEqual(params["output_config"], {"effort": "low"})

    def test_fallbacks_none_uses_the_plain_endpoint_without_beta_parameters(self):
        provider, client = self.make(model_name="claude-haiku-5-5", fallbacks="none")
        list(provider.response("s", DIALOGUE))
        endpoint, params = client.calls[0]
        self.assertEqual(endpoint, "messages")
        self.assertNotIn("betas", params)
        self.assertNotIn("fallbacks", params)
        self.assertEqual(params["model"], "claude-haiku-5-5")

    def test_empty_api_key_lets_the_sdk_read_the_environment(self):
        _, client = self.make(api_key="")
        self.assertIsNone(client.api_key)

    def test_refusal_appends_the_spanish_reply(self):
        provider, client = self.make()
        client.stop_reason = "refusal"
        client.chunks = []
        self.assertEqual(list(provider.response("s", DIALOGUE)), [claude.REFUSAL_REPLY])

    def test_dialogue_without_user_turn_makes_no_request(self):
        provider, client = self.make()
        self.assertEqual(list(provider.response("s", DIALOGUE[:2])), [])
        self.assertEqual(client.calls, [])

    def test_thinking_is_sent_only_when_configured(self):
        provider, client = self.make()
        list(provider.response("s", DIALOGUE))
        self.assertNotIn("thinking", client.calls[0][1])
        provider, client = self.make(thinking="disabled")
        list(provider.response("s", DIALOGUE))
        self.assertEqual(client.calls[0][1]["thinking"], {"type": "disabled"})


LIGHT_TOOL = {
    "type": "function",
    "function": {
        "name": "self_light_set",
        "description": "Change the room light.",
        "parameters": {
            "type": "object",
            "properties": {"power": {"type": "string"}},
            "required": [],
        },
    },
}
STATUS_TOOL = {
    "type": "function",
    "function": {"name": "self_light_get_status", "description": "Read the light."},
}


class ToAnthropicToolsTest(unittest.TestCase):
    def test_converts_function_definitions_and_caches_the_last_tool(self):
        tools = claude.to_anthropic_tools([LIGHT_TOOL, STATUS_TOOL])
        self.assertEqual(
            tools,
            [
                {
                    "name": "self_light_set",
                    "description": "Change the room light.",
                    "input_schema": LIGHT_TOOL["function"]["parameters"],
                    "eager_input_streaming": True,
                },
                {
                    "name": "self_light_get_status",
                    "description": "Read the light.",
                    "input_schema": {"type": "object", "properties": {}},
                    "eager_input_streaming": True,
                    "cache_control": {"type": "ephemeral"},
                },
            ],
        )

    def test_skips_names_the_api_rejects(self):
        bad = {"type": "function", "function": {"name": "播放音乐"}}
        tools = claude.to_anthropic_tools([bad, LIGHT_TOOL])
        self.assertEqual([t["name"] for t in tools], ["self_light_set"])

    def test_no_functions_gives_no_tools(self):
        self.assertEqual(claude.to_anthropic_tools(None), [])


def call(call_id, name, arguments):
    return {
        "id": call_id,
        "function": {"name": name, "arguments": arguments},
        "type": "function",
        "index": 0,
    }


TOOL_DIALOGUE = [
    {"role": "system", "content": "Rules.\n<context>\nTime: 10:42"},
    {"role": "assistant", "content": "Greeting before the user speaks"},
    {"role": "user", "content": "Pon la luz en azul"},
    {"role": "assistant", "content": "Ya voy."},
    {"role": "assistant", "tool_calls": [call("toolu_1", "self_light_set", '{"color": "azul"}')]},
    {"role": "tool", "tool_call_id": "toolu_1", "content": "sent"},
    {"role": "assistant", "content": "Lista, la luz está azul."},
    {"role": "user", "content": "Gracias"},
]


class ToToolMessagesTest(unittest.TestCase):
    def test_tool_calls_and_results_become_tool_use_and_tool_result_blocks(self):
        system, messages = claude.to_tool_messages(TOOL_DIALOGUE)
        self.assertEqual(system[1], {"type": "text", "text": "<context>\nTime: 10:42"})
        self.assertEqual(
            messages,
            [
                {"role": "user", "content": [{"type": "text", "text": "Pon la luz en azul"}]},
                {
                    "role": "assistant",
                    "content": [
                        {"type": "text", "text": "Ya voy."},
                        {
                            "type": "tool_use",
                            "id": "toolu_1",
                            "name": "self_light_set",
                            "input": {"color": "azul"},
                        },
                    ],
                },
                {
                    "role": "user",
                    "content": [{"type": "tool_result", "tool_use_id": "toolu_1", "content": "sent"}],
                },
                {"role": "assistant", "content": [{"type": "text", "text": "Lista, la luz está azul."}]},
                {"role": "user", "content": [{"type": "text", "text": "Gracias"}]},
            ],
        )

    def test_unanswered_calls_and_orphan_results_are_dropped(self):
        dialogue = [
            {"role": "user", "content": "Apaga la luz"},
            {"role": "tool", "tool_call_id": "toolu_0", "content": "orphan"},
            {"role": "assistant", "tool_calls": [call("toolu_9", "self_light_set", "{}")]},
            {"role": "user", "content": "¿Sigues ahí?"},
        ]
        _, messages = claude.to_tool_messages(dialogue)
        self.assertEqual(
            messages,
            [
                {
                    "role": "user",
                    "content": [
                        {"type": "text", "text": "Apaga la luz"},
                        {"type": "text", "text": "¿Sigues ahí?"},
                    ],
                }
            ],
        )

    def test_malformed_arguments_become_an_empty_input(self):
        dialogue = [
            {"role": "user", "content": "Luz"},
            {"role": "assistant", "tool_calls": [call("toolu_2", "self_light_set", "{oops")]},
            {"role": "tool", "tool_call_id": "toolu_2", "content": "ok"},
        ]
        _, messages = claude.to_tool_messages(dialogue)
        self.assertEqual(messages[1]["content"][0]["input"], {})


def event(kind, index, **fields):
    return types.SimpleNamespace(type=kind, index=index, **fields)


def text_delta(index, text):
    return event("content_block_delta", index, delta=types.SimpleNamespace(type="text_delta", text=text))


def json_delta(index, partial):
    return event(
        "content_block_delta",
        index,
        delta=types.SimpleNamespace(type="input_json_delta", partial_json=partial),
    )


def tool_start(index, call_id, name):
    block = types.SimpleNamespace(type="tool_use", id=call_id, name=name)
    return event("content_block_start", index, content_block=block)


def merge_like_the_server(chunks):
    calls = []
    for _, tools_call in chunks:
        for tool_call in tools_call or []:
            index = tool_call.index
            if index >= len(calls):
                calls.append({"id": "", "name": "", "arguments": ""})
            if tool_call.id:
                calls[index]["id"] = tool_call.id
            if tool_call.function.name:
                calls[index]["name"] = tool_call.function.name
            if tool_call.function.arguments:
                calls[index]["arguments"] += tool_call.function.arguments
    return calls


class ResponseWithFunctionsTest(unittest.TestCase):
    def make(self, **config):
        provider = claude.LLMProvider({"fallbacks": "none", **config})
        return provider, FakeAnthropic.instances[-1]

    def test_streams_text_and_tool_calls_in_the_servers_shape(self):
        provider, client = self.make()
        client.events = [
            event("content_block_start", 0, content_block=types.SimpleNamespace(type="text")),
            text_delta(0, "Ya "),
            text_delta(0, "voy."),
            tool_start(1, "toolu_1", "self_light_set"),
            json_delta(1, '{"power": '),
            json_delta(1, '"off"}'),
            tool_start(2, "toolu_2", "self_light_get_status"),
        ]
        chunks = list(provider.response_with_functions("s", TOOL_DIALOGUE, functions=[LIGHT_TOOL]))
        self.assertEqual("".join(c for c, _ in chunks if c), "Ya voy.")
        self.assertEqual(
            merge_like_the_server(chunks),
            [
                {"id": "toolu_1", "name": "self_light_set", "arguments": '{"power": "off"}'},
                {"id": "toolu_2", "name": "self_light_get_status", "arguments": ""},
            ],
        )
        _, params = client.calls[0]
        self.assertEqual([t["name"] for t in params["tools"]], ["self_light_set"])
        self.assertEqual(params["messages"][0]["role"], "user")

    def test_logs_the_tools_sent_and_the_tools_claude_calls(self):
        provider, client = self.make()
        client.events = [tool_start(0, "toolu_1", "self_light_setup")]
        FakeLogger.lines.clear()
        list(provider.response_with_functions("s", TOOL_DIALOGUE, functions=[LIGHT_TOOL, STATUS_TOOL]))
        self.assertEqual(
            FakeLogger.lines,
            ["Claude tools (2): self_light_set, self_light_get_status", "Claude calls self_light_setup"],
        )

    def test_without_functions_no_tools_are_sent(self):
        provider, client = self.make()
        list(provider.response_with_functions("s", TOOL_DIALOGUE))
        self.assertNotIn("tools", client.calls[0][1])

    def test_refusal_appends_the_spanish_reply(self):
        provider, client = self.make()
        client.stop_reason = "refusal"
        chunks = list(provider.response_with_functions("s", TOOL_DIALOGUE, functions=[LIGHT_TOOL]))
        self.assertEqual(chunks[-1], (claude.REFUSAL_REPLY, None))

    def test_dialogue_without_user_turn_makes_no_request(self):
        provider, client = self.make()
        self.assertEqual(list(provider.response_with_functions("s", TOOL_DIALOGUE[:2])), [])
        self.assertEqual(client.calls, [])


if __name__ == "__main__":
    unittest.main()
