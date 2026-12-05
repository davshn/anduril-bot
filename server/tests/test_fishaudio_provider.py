import asyncio
import importlib.util
import sys
import tempfile
import types
import unittest
from pathlib import Path

PROVIDER = Path(__file__).resolve().parents[1] / "providers" / "fishaudio" / "fishaudio.py"


class FakeTTSProviderBase:
    def __init__(self, config, delete_audio_file):
        self.delete_audio_file = delete_audio_file
        self.audio_file_type = "wav"
        self.tts_timeout = float(config.get("tts_timeout", 15))


class FakeResponse:
    def __init__(self, status_code, content=b"", text=""):
        self.status_code = status_code
        self.content = content
        self.text = text


class FakeRequests:
    def __init__(self):
        self.calls = []
        self.response = FakeResponse(200, b"RIFF-audio")

    def post(self, url, **kwargs):
        self.calls.append((url, kwargs))
        return self.response


def fake_packb(body):
    return ("packed", body)


requests = FakeRequests()


def load_provider():
    base = types.ModuleType("core.providers.tts.base")
    base.TTSProviderBase = FakeTTSProviderBase
    for name in ("core", "core.providers", "core.providers.tts"):
        sys.modules.setdefault(name, types.ModuleType(name))
    sys.modules["core.providers.tts.base"] = base
    sys.modules["requests"] = requests
    sys.modules["ormsgpack"] = types.SimpleNamespace(packb=fake_packb)
    spec = importlib.util.spec_from_file_location("fishaudio_provider", PROVIDER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


fishaudio = load_provider()

CONFIG = {"api_key": "fish-EXAMPLE-not-a-real-key", "reference_id": "voice123"}


class TextToSpeakTest(unittest.TestCase):
    def setUp(self):
        requests.calls.clear()
        requests.response = FakeResponse(200, b"RIFF-audio")

    def speak(self, config, output_file=None):
        provider = fishaudio.TTSProvider(config, delete_audio_file=True)
        return asyncio.run(provider.text_to_speak("Hola", output_file))

    def test_defaults_ask_the_free_model_for_the_configured_voice(self):
        self.assertEqual(self.speak(CONFIG), b"RIFF-audio")
        url, kwargs = requests.calls[0]
        self.assertEqual(url, "https://api.fish.audio/v1/tts")
        self.assertEqual(
            kwargs["headers"],
            {
                "Authorization": "Bearer fish-EXAMPLE-not-a-real-key",
                "Content-Type": "application/msgpack",
                "model": "s3-pro-free",
            },
        )
        self.assertEqual(
            kwargs["data"],
            ("packed", {"text": "Hola", "reference_id": "voice123", "format": "wav", "normalize": True}),
        )
        self.assertEqual(kwargs["timeout"], 15.0)

    def test_model_language_and_url_come_from_the_config(self):
        self.speak(
            dict(CONFIG, model="s3-pro", language="es-MX", api_url="http://fish.test/v1/tts")
        )
        url, kwargs = requests.calls[0]
        self.assertEqual(url, "http://fish.test/v1/tts")
        self.assertEqual(kwargs["headers"]["model"], "s3-pro")
        self.assertEqual(kwargs["data"][1]["language"], "es-MX")

    def test_writes_the_audio_to_the_output_file_when_given_one(self):
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / "out.wav"
            self.assertIsNone(self.speak(CONFIG, str(output)))
            self.assertEqual(output.read_bytes(), b"RIFF-audio")

    def test_an_http_error_raises_so_the_server_retries(self):
        requests.response = FakeResponse(402, text='{"message":"no credit"}')
        with self.assertRaisesRegex(RuntimeError, "HTTP 402"):
            self.speak(CONFIG)

    def test_a_missing_key_or_voice_fails_at_startup(self):
        for missing in ("api_key", "reference_id"):
            with self.subTest(missing=missing):
                with self.assertRaisesRegex(ValueError, missing):
                    fishaudio.TTSProvider(dict(CONFIG, **{missing: ""}), delete_audio_file=True)


if __name__ == "__main__":
    unittest.main()
