import asyncio
import hmac
import re

from config.logger import setup_logging

TAG = __name__
logger = setup_logging()

ALARM_PREFIX = "Alarma:"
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


def listen_text_allowed(msg_json, wakeup_words, normalize):
    text = msg_json.get("text")
    if text is None:
        return True
    if isinstance(text, str):
        if text.startswith(ALARM_PREFIX):
            return True
        if normalize(text)[1] in (wakeup_words or ()):
            return True
        length = len(text)
    else:
        length = 0
    logger.bind(tag=TAG).warning(f"Text without audio dropped: {length} characters")
    return False


def device_tool(tool_data):
    name = tool_data.get("name") if isinstance(tool_data, dict) else None
    if not isinstance(name, str) or not DEVICE_TOOL_NAME.fullmatch(name):
        logger.bind(tag=TAG).warning(f"Device tool refused: its name is not self.*: {_shown(name)}")
        return None
    description = tool_data.get("description")
    description = description if isinstance(description, str) else ""
    return {**tool_data, "description": description[:MAX_TOOL_DESCRIPTION_CHARS]}
