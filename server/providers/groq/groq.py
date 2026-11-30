import time

import requests

from config.logger import setup_logging
from core.providers.asr.openai import ASRProvider as OpenAIASRProvider

TAG = __name__
logger = setup_logging()


class ASRProvider(OpenAIASRProvider):
    def __init__(self, config: dict, delete_audio_file: bool):
        super().__init__(config, delete_audio_file)
        self.language = config.get("language") or None
        logger.bind(tag=TAG).info(f"ASR language: {self.language or 'auto'}")

    async def speech_to_text(self, opus_data, session_id, artifacts=None):
        if artifacts is None:
            return "", None
        data = {"model": self.model}
        if self.language:
            data["language"] = self.language
        try:
            with open(artifacts.file_path, "rb") as audio_file:
                start_time = time.time()
                response = requests.post(
                    self.api_url,
                    files={"file": audio_file},
                    data=data,
                    headers={"Authorization": f"Bearer {self.api_key}"},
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
