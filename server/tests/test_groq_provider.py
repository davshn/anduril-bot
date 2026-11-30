import asyncio
import importlib.util
import os
import sys
import tempfile
import threading
import types
import unittest
from pathlib import Path

PROVIDER = Path(__file__).resolve().parents[1] / "providers" / "groq" / "groq.py"
API_KEY = "gsk_EXAMPLE_not_a_real_key"
ENDPOINT = "https://api.groq.com/openai/v1/audio/transcriptions"


class FakeLogger:
    def __init__(self):
        self.records = []

    def bind(self, **_):
        return self

    def info(self, message):
        self.records.append(("info", message))

    def debug(self, message):
        self.records.append(("debug", message))

    def error(self, message):
        self.records.append(("error", message))


class FakeOpenAIASRProvider:
    def __init__(self, config, delete_audio_file):
        self.api_key = config.get("api_key")
        self.api_url = config.get("base_url")
        self.model = config.get("model_name")
        self.output_dir = config.get("output_dir")
        self.delete_audio_file = delete_audio_file


class FakeResponse:
    def __init__(self, status_code, payload):
        self.status_code = status_code
        self._payload = payload
        self.text = str(payload)

    def json(self):
        return self._payload


class FakeTimeout(Exception):
    pass


class FakeRequests:
    def __init__(self):
        self.calls = []
        self.response = FakeResponse(200, {"text": "¿Quién eres?"})
        self.hook = None

    def post(self, url, files=None, data=None, headers=None, timeout=None):
        self.calls.append(
            {
                "url": url,
                "file": files["file"].read(),
                "data": data,
                "headers": headers,
                "timeout": timeout,
            }
        )
        if self.hook:
            return self.hook()
        return self.response


LOGGER = FakeLogger()
REQUESTS = FakeRequests()


def load_provider():
    logger_module = types.ModuleType("config.logger")
    logger_module.setup_logging = lambda: LOGGER
    openai_module = types.ModuleType("core.providers.asr.openai")
    openai_module.ASRProvider = FakeOpenAIASRProvider
    for name in ("config", "core", "core.providers", "core.providers.asr"):
        sys.modules.setdefault(name, types.ModuleType(name))
    sys.modules["config.logger"] = logger_module
    sys.modules["core.providers.asr.openai"] = openai_module
    sys.modules["requests"] = REQUESTS
    spec = importlib.util.spec_from_file_location("groq_provider", PROVIDER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


groq = load_provider()


class GroqProviderTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        REQUESTS.calls.clear()
        REQUESTS.hook = None
        REQUESTS.response = FakeResponse(200, {"text": "¿Quién eres?"})
        handle, self.wav = tempfile.mkstemp(suffix=".wav")
        os.write(handle, b"RIFF-audio")
        os.close(handle)
        self.addCleanup(os.remove, self.wav)

    def make(self, **extra):
        config = {
            "type": "groq",
            "api_key": API_KEY,
            "base_url": ENDPOINT,
            "model_name": "whisper-large-v3-turbo",
            "output_dir": "tmp/",
        }
        config.update(extra)
        return groq.ASRProvider(config, True)

    def transcribe(self, provider, artifacts="default"):
        if artifacts == "default":
            artifacts = types.SimpleNamespace(file_path=self.wav)
        return asyncio.run(provider.speech_to_text([], "session", artifacts))

    def test_sends_spanish_with_the_model_and_the_key(self):
        provider = self.make(language="es")
        self.assertEqual(self.transcribe(provider), ("¿Quién eres?", self.wav))
        self.assertEqual(
            REQUESTS.calls,
            [
                {
                    "url": ENDPOINT,
                    "file": b"RIFF-audio",
                    "data": {"model": "whisper-large-v3-turbo", "language": "es"},
                    "headers": {"Authorization": f"Bearer {API_KEY}"},
                    "timeout": 15,
                }
            ],
        )

    def test_without_language_it_lets_whisper_detect_it(self):
        provider = self.make()
        self.transcribe(provider)
        self.assertEqual(REQUESTS.calls[0]["data"], {"model": "whisper-large-v3-turbo"})
        self.assertIn(("info", "ASR language: auto"), LOGGER.records)

    def test_logs_the_language_and_never_the_key(self):
        provider = self.make(language="es")
        self.transcribe(provider)
        self.assertIn(("info", "ASR language: es"), LOGGER.records)
        self.assertFalse(any(API_KEY in message for _, message in LOGGER.records))

    def test_error_response_returns_no_text_and_logs_it(self):
        REQUESTS.response = FakeResponse(401, {"error": "invalid_api_key"})
        provider = self.make(language="es")
        self.assertEqual(self.transcribe(provider), ("", None))
        self.assertTrue(any(level == "error" and "401" in m for level, m in LOGGER.records))

    def test_uses_the_configured_timeout(self):
        provider = self.make(language="es", timeout=30)
        self.transcribe(provider)
        self.assertEqual(REQUESTS.calls[0]["timeout"], 30)

    def test_a_quoted_timeout_is_a_number_and_a_bad_one_fails_at_startup(self):
        provider = self.make(language="es", timeout="30")
        self.transcribe(provider)
        self.assertEqual(REQUESTS.calls[0]["timeout"], 30.0)
        with self.assertRaises(ValueError):
            self.make(language="es", timeout="soon")

    def test_timeout_returns_no_text_and_logs_it_without_the_key(self):
        def time_out():
            raise FakeTimeout("Read timed out. (read timeout=15)")

        REQUESTS.hook = time_out
        provider = self.make(language="es")
        self.assertEqual(self.transcribe(provider), ("", None))
        self.assertTrue(
            any(level == "error" and "timed out" in m for level, m in LOGGER.records)
        )
        self.assertFalse(any(API_KEY in message for _, message in LOGGER.records))

    def test_the_request_does_not_block_the_event_loop(self):
        released = threading.Event()
        seen = {}

        def wait_for_the_loop():
            seen["thread"] = threading.get_ident()
            seen["released"] = released.wait(timeout=2)
            return FakeResponse(200, {"text": "hola"})

        REQUESTS.hook = wait_for_the_loop
        provider = self.make(language="es")
        artifacts = types.SimpleNamespace(file_path=self.wav)

        async def scenario():
            task = asyncio.create_task(
                provider.speech_to_text([], "session", artifacts)
            )
            await asyncio.sleep(0)
            released.set()
            return threading.get_ident(), await task

        loop_thread, result = asyncio.run(scenario())
        self.assertEqual(result, ("hola", self.wav))
        self.assertTrue(seen["released"])
        self.assertNotEqual(seen["thread"], loop_thread)

    def test_without_audio_it_sends_nothing(self):
        provider = self.make(language="es")
        self.assertEqual(self.transcribe(provider, artifacts=None), ("", None))
        self.assertEqual(REQUESTS.calls, [])


if __name__ == "__main__":
    unittest.main()
