import importlib.util
import sys
import types
import unittest
from pathlib import Path

PROVIDER = Path(__file__).resolve().parents[1] / "providers" / "claude" / "claude.py"


class FakeStream:
    def __init__(self, chunks, stop_reason):
        self.text_stream = iter(chunks)
        self._stop_reason = stop_reason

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
        return FakeStream(self.owner.chunks, self.owner.stop_reason)


class FakeAnthropic:
    instances = []

    def __init__(self, api_key=None):
        self.api_key = api_key
        self.calls = []
        self.chunks = ["Hola", ", ¿qué tal?"]
        self.stop_reason = "end_turn"
        self.messages = FakeMessages(self, "messages")
        self.beta = types.SimpleNamespace(messages=FakeMessages(self, "beta"))
        FakeAnthropic.instances.append(self)


def load_provider():
    base = types.ModuleType("core.providers.llm.base")
    base.LLMProviderBase = object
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


if __name__ == "__main__":
    unittest.main()
