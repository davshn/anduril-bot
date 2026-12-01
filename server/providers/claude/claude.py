import json
import re
from types import SimpleNamespace

import anthropic

from core.providers.llm.base import LLMProviderBase, logger

TAG = __name__
CONTEXT_MARK = "<context>"
FALLBACK_BETA = "server-side-fallback-2026-07-01"
REFUSAL_REPLY = "Prefiero no responder a eso."
DISABLED = (None, "", "none", "off", False)
TOOL_NAME = re.compile(r"^[a-zA-Z0-9_-]{1,64}$")
EMPTY_SCHEMA = {"type": "object", "properties": {}}


def split_system(dialogue):
    system_text = "\n".join(
        str(m.get("content") or "") for m in dialogue if m["role"] == "system"
    )
    stable, mark, context = system_text.partition(CONTEXT_MARK)
    system = [{"type": "text", "text": stable, "cache_control": {"type": "ephemeral"}}]
    if mark:
        system.append({"type": "text", "text": mark + context})
    return system


def to_messages_api(dialogue):
    messages = []
    for m in dialogue:
        content = str(m.get("content") or "")
        if m["role"] not in ("user", "assistant") or not content:
            continue
        if not messages and m["role"] != "user":
            continue
        messages.append({"role": m["role"], "content": content})
    return split_system(dialogue), messages


def to_anthropic_tools(functions):
    tools = []
    for item in functions or []:
        function = item.get("function", item)
        name = function.get("name", "")
        if not TOOL_NAME.match(name):
            continue
        tools.append(
            {
                "name": name,
                "description": function.get("description") or "",
                "input_schema": function.get("parameters") or EMPTY_SCHEMA,
                "eager_input_streaming": True,
            }
        )
    if tools:
        tools[-1]["cache_control"] = {"type": "ephemeral"}
    return tools


def parse_arguments(arguments):
    if isinstance(arguments, dict):
        return arguments
    try:
        value = json.loads(arguments or "{}")
    except (TypeError, ValueError):
        return {}
    return value if isinstance(value, dict) else {}


def tool_use_block(call):
    function = call.get("function") or {}
    return {
        "type": "tool_use",
        "id": str(call.get("id") or ""),
        "name": function.get("name", ""),
        "input": parse_arguments(function.get("arguments")),
    }


def to_tool_messages(dialogue):
    messages = []
    pending = set()

    def append(role, blocks):
        if messages and messages[-1]["role"] == role:
            messages[-1]["content"].extend(blocks)
        else:
            messages.append({"role": role, "content": list(blocks)})

    for m in dialogue:
        role = m["role"]
        if role == "tool":
            call_id = str(m.get("tool_call_id") or "")
            if call_id not in pending:
                continue
            pending.discard(call_id)
            append(
                "user",
                [
                    {
                        "type": "tool_result",
                        "tool_use_id": call_id,
                        "content": str(m.get("content") or ""),
                    }
                ],
            )
            continue
        if role not in ("user", "assistant"):
            continue
        if not messages and role != "user":
            continue
        if role == "assistant" and m.get("tool_calls"):
            blocks = [tool_use_block(call) for call in m["tool_calls"]]
            blocks = [b for b in blocks if b["id"] and b["name"]]
            if not blocks:
                continue
            pending.update(b["id"] for b in blocks)
            append("assistant", blocks)
            continue
        content = str(m.get("content") or "")
        if content:
            append(role, [{"type": "text", "text": content}])

    answered = {
        block["tool_use_id"]
        for message in messages
        if message["role"] == "user"
        for block in message["content"]
        if block["type"] == "tool_result"
    }
    merged = []
    for message in messages:
        content = [
            block
            for block in message["content"]
            if block["type"] != "tool_use" or block["id"] in answered
        ]
        if not content:
            continue
        if merged and merged[-1]["role"] == message["role"]:
            merged[-1]["content"].extend(content)
        else:
            merged.append({"role": message["role"], "content": content})
    return split_system(dialogue), merged


def tool_call_delta(index, call_id=None, name=None, arguments=None):
    return SimpleNamespace(
        index=index,
        id=call_id,
        function=SimpleNamespace(name=name, arguments=arguments),
    )


class LLMProvider(LLMProviderBase):
    def __init__(self, config):
        self.model_name = config.get("model_name", "claude-opus-5-5")
        self.max_tokens = int(config.get("max_tokens", 8192))
        self.effort = config.get("effort", "low")
        self.fallbacks = config.get("fallbacks", "default")
        self.thinking = config.get("thinking")
        self.client = anthropic.Anthropic(api_key=config.get("api_key") or None)

    def _stream(self, system, messages, tools=None):
        params = dict(
            model=self.model_name,
            max_tokens=self.max_tokens,
            system=system,
            messages=messages,
            output_config={"effort": self.effort},
        )
        if self.thinking not in DISABLED:
            params["thinking"] = {"type": self.thinking}
        if tools:
            params["tools"] = tools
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

    def response_with_functions(self, session_id, dialogue, functions=None, **kwargs):
        system, messages = to_tool_messages(dialogue)
        if not messages:
            return
        tools = to_anthropic_tools(functions)
        logger.bind(tag=TAG).info(
            f"Claude tools ({len(tools)}): {', '.join(t['name'] for t in tools) or 'none'}"
        )
        tool_index = {}
        with self._stream(system, messages, tools) as stream:
            for event in stream:
                if event.type == "content_block_start":
                    block = event.content_block
                    if block.type == "tool_use":
                        logger.bind(tag=TAG).info(f"Claude calls {block.name}")
                        tool_index[event.index] = len(tool_index)
                        yield None, [
                            tool_call_delta(tool_index[event.index], block.id, block.name)
                        ]
                elif event.type == "content_block_delta":
                    delta = event.delta
                    if delta.type == "text_delta" and delta.text:
                        yield delta.text, None
                    elif delta.type == "input_json_delta" and event.index in tool_index:
                        if delta.partial_json:
                            yield None, [
                                tool_call_delta(
                                    tool_index[event.index], arguments=delta.partial_json
                                )
                            ]
            if stream.get_final_message().stop_reason == "refusal":
                yield REFUSAL_REPLY, None
