import asyncio
import time

import requests

from config.logger import setup_logging
from core.providers.asr.openai import ASRProvider as OpenAIASRProvider

TAG = __name__
logger = setup_logging()

DEFAULT_TIMEOUT_SECONDS = 15


class ASRProvider(OpenAIASRProvider):
    def __init__(self, config: dict, delete_audio_file: bool):
        super().__init__(config, delete_audio_file)
        self.language = config.get("language") or None
        self.timeout = float(config.get("timeout") or DEFAULT_TIMEOUT_SECONDS)
        logger.bind(tag=TAG).info(f"ASR language: {self.language or 'auto'}")

    def _transcribe(self, file_path, data):
        with open(file_path, "rb") as audio_file:
            return requests.post(
                self.api_url,
                files={"file": audio_file},
                data=data,
                headers={"Authorization": f"Bearer {self.api_key}"},
                timeout=self.timeout,
            )

    async def speech_to_text(self, opus_data, session_id, artifacts=None):
        if artifacts is None:
            return "", None
        data = {"model": self.model}
        if self.language:
            data["language"] = self.language
        try:
            start_time = time.time()
            response = await asyncio.to_thread(
                self._transcribe, artifacts.file_path, data
            )
            logger.bind(tag=TAG).debug(
                f"Speech recognition took {time.time() - start_time:.3f}s"
            )
            if response.status_code != 200:
                raise RuntimeError(f"{response.status_code} - {response.text}")
            return response.json().get("text", ""), artifacts.file_path
        except Exception as e:
            logger.bind(tag=TAG).error(f"Speech recognition failed: {e}")
            return "", None
