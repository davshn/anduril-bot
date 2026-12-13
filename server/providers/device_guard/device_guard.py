import asyncio
import hmac
import json
import re

from config.logger import setup_logging

TAG = __name__
logger = setup_logging()

ALARM_PREFIX = "Alarma:"
ALARM_SOURCE = "alarm"
ALARM_REFUSED_TOOLS = frozenset({"nod_ask", "notes_append", "self_alarm_set"})
ALARM_REFUSAL = "Not available while an alarm fires: carry out the alarm with the other tools and do not call this one."
SPOKEN_ALARM_PREFIX = re.compile(r"(?:[\s¡¿\"'«“‘\-–—]*alarma\s*[:：]\s*)+", re.IGNORECASE)
MAX_CONNECTIONS_PER_DEVICE = 2
SECRET_HEADERS = ("authorization", "client-id", "cookie")
DEVICE_TOOL_NAME = re.compile(r"self\.[A-Za-z0-9_.]{1,60}")
MAX_TOOL_DESCRIPTION_CHARS = 2000
_connections = {}
_closing = set()


def _device_key(device_id):
    return device_id.strip().lower() if isinstance(device_id, str) else ""


def listed_devices(config):
    auth = ((config or {}).get("server") or {}).get("auth") or {}
    devices = auth.get("devices")
    if not isinstance(devices, dict):
        return {}
    return {
        _device_key(str(device)): str(client).strip()
        for device, client in devices.items()
        if device and client
    }


def is_listed(config, device_id, client_id):
    expected = listed_devices(config).get(_device_key(device_id))
    if not expected or not isinstance(client_id, str):
        return False
    return hmac.compare_digest(expected.encode("utf-8"), client_id.strip().encode("utf-8"))


def _shown(value):
    return repr(value[:64]) if isinstance(value, str) else "none"


def request_is_listed(config, headers, where):
    device_id = headers.get("device-id")
    client_id = headers.get("client-id")
    if is_listed(config, device_id, client_id):
        return True
    logger.bind(tag=TAG).warning(
        f"{where} refused, device not listed: device-id {_shown(device_id)} client-id {_shown(client_id)}. "
        "To let it in, add the pair under server.auth.devices"
    )
    return False


def redact_headers(headers):
    return {
        name: "***" if name.lower() in SECRET_HEADERS else value
        for name, value in dict(headers or {}).items()
    }


def _is_open(websocket):
    state = getattr(websocket, "state", None)
    return getattr(state, "name", "") not in ("CLOSED", "CLOSING")


def admit_connection(device_id, websocket):
    key = _device_key(device_id)
    live = [ws for ws in _connections.get(key, []) if _is_open(ws)]
    while len(live) >= MAX_CONNECTIONS_PER_DEVICE:
        oldest = live.pop(0)
        logger.bind(tag=TAG).warning("Oldest connection of the device closed: too many at once")
        task = asyncio.ensure_future(oldest.close())
        _closing.add(task)
        task.add_done_callback(_closing.discard)
    live.append(websocket)
    _connections[key] = live


def alarm_text(msg_json, wakeup_words, normalize):
    """The sentence of an alarm the belly fired, or None. Any other text without audio that is not a wake word is dropped."""
    text = msg_json.get("text")
    if text is None:
        return None
    length = 0
    if isinstance(text, str):
        length = len(text)
        marked = msg_json.get("source") == ALARM_SOURCE
        request = text[len(ALARM_PREFIX):] if text.startswith(ALARM_PREFIX) else text if marked else ""
        request = request.strip()
        if request:
            msg_json["text"] = f"{ALARM_PREFIX} {request}"
            return msg_json["text"]
        if not marked and normalize(text)[1] in (wakeup_words or ()):
            return None
    msg_json.pop("text", None)
    logger.bind(tag=TAG).warning(f"Text without audio dropped: {length} characters")
    return None


def _without_alarm_prefix(text):
    match = SPOKEN_ALARM_PREFIX.match(text)
    if not match:
        return text
    return text[match.end():] or "Alarma"


def turn_text(text, fired_alarm):
    """A sentence about to reach the model, and whether it is the alarm the belly just fired.

    Only the belly's own message starts an alarm turn, so a spoken sentence loses a leading "Alarma:"."""
    if not isinstance(text, str):
        return text, False
    if fired_alarm is not None and text == fired_alarm:
        return text, True
    stripped = text.strip()
    if stripped.startswith("{") and stripped.endswith("}"):
        try:
            data = json.loads(stripped)
        except ValueError:
            data = None
        if isinstance(data, dict) and isinstance(data.get("content"), str):
            content = _without_alarm_prefix(data["content"])
            if content == data["content"]:
                return text, False
            return json.dumps({**data, "content": content}, ensure_ascii=False), False
    return _without_alarm_prefix(text), False


def _tool_name(function):
    inner = function.get("function") if isinstance(function, dict) else None
    return inner.get("name") if isinstance(inner, dict) else None


def alarm_tools(functions, alarm_turn):
    if not alarm_turn or functions is None:
        return functions
    return [function for function in functions if _tool_name(function) not in ALARM_REFUSED_TOOLS]


def alarm_refusal(name, alarm_turn):
    return ALARM_REFUSAL if alarm_turn and name in ALARM_REFUSED_TOOLS else None


def device_tool(tool_data):
    name = tool_data.get("name") if isinstance(tool_data, dict) else None
    if not isinstance(name, str) or not DEVICE_TOOL_NAME.fullmatch(name):
        logger.bind(tag=TAG).warning(f"Device tool refused: its name is not self.*: {_shown(name)}")
        return None
    description = tool_data.get("description")
    description = description if isinstance(description, str) else ""
    return {**tool_data, "description": description[:MAX_TOOL_DESCRIPTION_CHARS]}
