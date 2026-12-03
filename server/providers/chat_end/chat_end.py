import json

from config.logger import setup_logging

TAG = __name__
logger = setup_logging()

STATE_ATTRIBUTE = "_chat_end_state"
SUCCESS = "REQLLM"
FAILURES = ("ERROR", "NOTFOUND")
COMMANDS = frozenset(
    {
        "self_light_set",
        "self_tv_control",
        "self_audio_speaker_set_volume",
        "self_screen_set_brightness",
        "self_screen_set_theme",
        "self_alarm_set",
        "self_alarm_cancel",
    }
)
COMMAND_ACTIONS = {
    "self_tv_lyrics": frozenset({"off", "follow"}),
    "self_tv_setup": frozenset({"forget"}),
}
REFUSED = "false"


def _name(tool):
    return str(tool or "").replace(".", "_")


def _action(arguments):
    if isinstance(arguments, str):
        try:
            arguments = json.loads(arguments or "{}")
        except ValueError:
            return ""
    if not isinstance(arguments, dict):
        return ""
    return str(arguments.get("action") or "").strip().lower()


def _kind(response):
    action = getattr(response, "action", None)
    return getattr(action, "name", str(action))


def ends_chat(tool, arguments, response):
    """True when a device tool carried out a command, so the chat ends after Anduril's answer.

    Reads (status, GitHub, photo, web search) and steps that need an answer (listing or pairing
    the TV) keep listening; a tool that answers "false" refused the command."""
    if _kind(response) != SUCCESS:
        return False
    name = _name(tool)
    if name in COMMANDS:
        return str(getattr(response, "result", "") or "").strip().lower() != REFUSED
    return _action(arguments) in COMMAND_ACTIONS.get(name, ())


def _apply(conn, tool, arguments, response):
    turn = getattr(conn, "sentence_id", None)
    state = getattr(conn, STATE_ATTRIBUTE, None)
    if state is None or state["turn"] != turn:
        state = {"turn": turn, "failed": False, "ours": False}
        setattr(conn, STATE_ATTRIBUTE, state)
    if _kind(response) in FAILURES:
        state["failed"] = True
        if state["ours"]:
            conn.close_after_chat = False
            state["ours"] = False
        return
    if state["failed"] or conn.close_after_chat or not ends_chat(tool, arguments, response):
        return
    conn.close_after_chat = True
    state["ours"] = True
    logger.bind(tag=TAG).info(f"{_name(tool)} done: the chat ends after the answer")


def after_device_tool(conn, tool, arguments, response):
    """Ends the chat after a device command that succeeded, as a goodbye does.

    A failure in the same turn keeps listening, so the owner can retry. A goodbye requested
    before the command is never cancelled; one requested after it, in a turn where a later
    command fails, is."""
    try:
        _apply(conn, tool, arguments, response)
    except Exception as error:
        logger.bind(tag=TAG).error(f"Ending the chat failed: {type(error).__name__}")
