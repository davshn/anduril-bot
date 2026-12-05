import ormsgpack
import requests

from core.providers.tts.base import TTSProviderBase

API_URL = "https://api.fish.audio/v1/tts"
DEFAULT_MODEL = "s3-pro-free"


class TTSProvider(TTSProviderBase):
    """Fish Audio's cloud TTS. Fish picks the model from the `model` header."""

    def __init__(self, config, delete_audio_file):
        super().__init__(config, delete_audio_file)
        self.api_key = config.get("api_key")
        self.reference_id = config.get("reference_id")
        for name in ("api_key", "reference_id"):
            if not config.get(name):
                raise ValueError(f"FishAudio TTS needs {name} in its config")
        self.model = config.get("model") or DEFAULT_MODEL
        self.language = config.get("language")
        self.api_url = config.get("api_url") or API_URL
        self.audio_file_type = "wav"

    async def text_to_speak(self, text, output_file):
        body = {"text": text, "reference_id": self.reference_id, "format": "wav", "normalize": True}
        if self.language:
            body["language"] = self.language
        response = requests.post(
            self.api_url,
            data=ormsgpack.packb(body),
            headers={
                "Authorization": f"Bearer {self.api_key}",
                "Content-Type": "application/msgpack",
                "model": self.model,
            },
            timeout=self.tts_timeout,
        )
        if response.status_code != 200:
            raise RuntimeError(
                f"Fish Audio TTS failed: HTTP {response.status_code} {response.text[:200]}"
            )
        if not output_file:
            return response.content
        with open(output_file, "wb") as audio_file:
            audio_file.write(response.content)
        return None
