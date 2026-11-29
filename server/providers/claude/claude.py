import anthropic

from core.providers.llm.base import LLMProviderBase

CONTEXT_MARK = "<context>"
FALLBACK_BETA = "server-side-fallback-2026-07-01"
REFUSAL_REPLY = "Prefiero no responder a eso."
DISABLED = (None, "", "none", "off", False)


def to_messages_api(dialogue):
    system_text = "\n".join(
        str(m.get("content") or "") for m in dialogue if m["role"] == "system"
    )
    stable, mark, context = system_text.partition(CONTEXT_MARK)
    system = [{"type": "text", "text": stable, "cache_control": {"type": "ephemeral"}}]
    if mark:
        system.append({"type": "text", "text": mark + context})

    messages = []
    for m in dialogue:
        content = str(m.get("content") or "")
        if m["role"] not in ("user", "assistant") or not content:
            continue
        if not messages and m["role"] != "user":
            continue
        messages.append({"role": m["role"], "content": content})
    return system, messages


class LLMProvider(LLMProviderBase):
    def __init__(self, config):
        self.model_name = config.get("model_name", "claude-opus-5-5")
        self.max_tokens = int(config.get("max_tokens", 8192))
        self.effort = config.get("effort", "low")
        self.fallbacks = config.get("fallbacks", "default")
        self.client = anthropic.Anthropic(api_key=config.get("api_key") or None)

    def _stream(self, system, messages):
        params = dict(
            model=self.model_name,
            max_tokens=self.max_tokens,
            system=system,
            messages=messages,
            output_config={"effort": self.effort},
        )
        if self.fallbacks in DISABLED:
            return self.client.messages.stream(**params)
        return self.client.beta.messages.stream(
            betas=[FALLBACK_BETA], fallbacks=self.fallbacks, **params
        )

    def response(self, session_id, dialogue, **kwargs):
        system, messages = to_messages_api(dialogue)
        if not messages:
            return
        with self._stream(system, messages) as stream:
            yield from stream.text_stream
            if stream.get_final_message().stop_reason == "refusal":
                yield REFUSAL_REPLY
