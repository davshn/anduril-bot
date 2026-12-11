import asyncio
import time
import uuid

import httpx

from config.logger import setup_logging
from plugins_func.register import Action, ActionResponse, ToolType, register_function

TAG = __name__
logger = setup_logging()

DEFAULT_URL = "http://nod-server-1:4310"
DEFAULT_WAIT_SECONDS = 25
MAX_WAIT_SECONDS = 60
POLL_SECONDS = 1.5
REQUEST_TIMEOUT = 5.0
MAX_QUESTION_CHARS = 2000
MAX_ANSWER_CHARS = 1500
MAX_ERROR_CHARS = 200
BUSY = ("queued", "running")
NOT_SET_UP = "Nod is not set up yet: tell the owner, and do not retry."
STILL_WORKING = {
    "status": "still_working",
    "note": "Nod is still working on it on its own. Read its answer later with nod_last_reply.",
}
SENT_UNREAD = {
    "status": "sent",
    "note": (
        "Nod got the question, but its answer could not be read just now. Do not ask it again: "
        "read the answer later with nod_last_reply."
    ),
}

NOD_ASK_FUNCTION_DESC = {
    "type": "function",
    "function": {
        "name": "nod_ask",
        "description": (
            "Ask Nod, the owner's personal agent, which can use the owner's connected apps "
            "(mail, calendar, documents and more), browse the web and run longer tasks. Use it "
            "when the owner asks you to ask or tell Nod something, or for a task only Nod can do. "
            "Pass the owner's request as the question, in their words. Nod may need longer than "
            "the wait: then it keeps working on its own, and nod_last_reply reads its answer later. "
            "When Nod needs the owner's approval, tell the owner to answer it in the Nod app."
        ),
        "parameters": {
            "type": "object",
            "properties": {
                "question": {"type": "string", "description": "What to ask or tell Nod."},
            },
            "required": ["question"],
        },
    },
}

NOD_LAST_REPLY_FUNCTION_DESC = {
    "type": "function",
    "function": {
        "name": "nod_last_reply",
        "description": (
            "Read Nod's latest answer to you, and whether Nod is still working. Call it when the "
            "owner asks what Nod answered, or after nod_ask said Nod was still working."
        ),
        "parameters": {"type": "object", "properties": {}, "required": []},
    },
}


class NodError(Exception):
    def __init__(self, message):
        super().__init__(message)
        self.message = message


def settings(conn):
    return (conn.config.get("plugins", {}) or {}).get("nod", {}) or {}


def is_set_up(config):
    return bool(config.get("token")) and bool(config.get("bot_id"))


def shorten(text, limit):
    text = (text or "").strip()
    return text if len(text) <= limit else text[:limit].rstrip() + "…"


def wait_seconds(config):
    try:
        seconds = float(config.get("wait_seconds", DEFAULT_WAIT_SECONDS))
    except (TypeError, ValueError):
        seconds = DEFAULT_WAIT_SECONDS
    return max(0.0, min(seconds, MAX_WAIT_SECONDS))


class Nod:
    def __init__(self, config, client):
        self.base = (config.get("url") or DEFAULT_URL).rstrip("/")
        self.bot_id = config["bot_id"]
        self.headers = {"Authorization": f"Bearer {config['token']}"}
        if config.get("host"):
            self.headers["Host"] = config["host"]
        self.client = client

    def check(self, response):
        if response.status_code == 200:
            return response.json()
        logger.bind(tag=TAG).error(f"Nod refused the request: HTTP {response.status_code}")
        if response.status_code in (401, 403):
            raise NodError("Nod refused the request: its token or host is wrong. Tell the owner.")
        if response.status_code == 503:
            raise NodError("Nod has no model provider set up yet. Tell the owner to set one up in Nod.")
        if response.status_code == 404:
            raise NodError("Nod has no such bot: the bot_id in the settings is wrong. Tell the owner.")
        raise NodError(f"Nod could not take the question (HTTP {response.status_code}). Try once more later.")

    async def send(self, question):
        body = {"text": question, "botId": self.bot_id, "clientMessageId": str(uuid.uuid4())}
        response = await self.client.post(f"{self.base}/api/messages", headers=self.headers, json=body)
        return self.check(response)

    async def bot_turns(self):
        response = await self.client.get(f"{self.base}/api/state", headers=self.headers)
        return [t for t in self.check(response).get("turns") or [] if t.get("botId") == self.bot_id]

    async def messages(self):
        response = await self.client.get(f"{self.base}/api/bots/{self.bot_id}/messages", headers=self.headers)
        return self.check(response).get("messages") or []


def needs_owner(item):
    approval = item.get("approval") or {}
    return approval.get("state") == "pending" or bool(item.get("answerChoicesPending"))


def outcome(turns, messages, turn_id, message_id):
    ids = [item.get("id") for item in messages]
    later = messages[ids.index(message_id) + 1 :] if message_id in ids else []
    replies = [item for item in later if item.get("role") == "assistant"]
    answers = [item.get("text") for item in replies if (item.get("text") or "").strip()]
    answer = shorten(answers[-1], MAX_ANSWER_CHARS) if answers else None
    mine = next((t for t in turns if t.get("id") == turn_id), {})
    if any(needs_owner(item) for item in replies) or mine.get("status") == "waiting":
        result = {"status": "needs_owner", "note": "Nod is waiting for the owner: they answer it in the Nod app."}
    elif answer:
        return {"status": "answered", "answer": answer}
    elif mine.get("status") in ("failed", "cancelled"):
        result = {"status": "failed", "note": "Nod could not finish. Tell the owner."}
        if mine.get("error"):
            result["error"] = shorten(str(mine["error"]), MAX_ERROR_CHARS)
        return result
    else:
        return {"status": "no_text", "note": "Nod finished without a text answer: it is in the Nod app."}
    if answer:
        result["answer"] = answer
    return result


async def ask(config, question, client_factory=httpx.AsyncClient, sleep=asyncio.sleep, clock=time.monotonic):
    question = (question or "").strip()[:MAX_QUESTION_CHARS]
    if not question:
        return "No question for Nod: ask the owner what to ask."
    deadline = clock() + wait_seconds(config)
    try:
        async with client_factory(timeout=httpx.Timeout(REQUEST_TIMEOUT, connect=5.0)) as client:
            nod = Nod(config, client)
            sent = await nod.send(question)
    except NodError as error:
        return error.message
    except (httpx.HTTPError, ValueError, AttributeError) as error:
        logger.bind(tag=TAG).error(f"Nod not reached: {type(error).__name__}")
        return "Nod could not be reached just now. Try once more later, or tell the owner."
    try:
        async with client_factory(timeout=httpx.Timeout(REQUEST_TIMEOUT, connect=5.0)) as client:
            nod = Nod(config, client)
            turn_id, message_id = sent.get("turnId"), sent.get("messageId")
            while True:
                turns = await nod.bot_turns()
                listed = any(t.get("id") == turn_id for t in turns)
                if listed and not any(t.get("status") in BUSY for t in turns):
                    break
                if clock() + POLL_SECONDS > deadline:
                    return STILL_WORKING
                await sleep(POLL_SECONDS)
            return outcome(turns, await nod.messages(), turn_id, message_id)
    except (NodError, httpx.HTTPError, ValueError, AttributeError) as error:
        logger.bind(tag=TAG).error(f"Nod answer not read: {type(error).__name__}")
        return SENT_UNREAD


async def last_reply(config, client_factory=httpx.AsyncClient):
    try:
        async with client_factory(timeout=httpx.Timeout(REQUEST_TIMEOUT, connect=5.0)) as client:
            nod = Nod(config, client)
            working = any(t.get("status") in BUSY for t in await nod.bot_turns())
            answers = [
                item
                for item in await nod.messages()
                if item.get("role") == "assistant" and (item.get("text") or "").strip()
            ]
    except NodError as error:
        return error.message
    except (httpx.HTTPError, ValueError, AttributeError) as error:
        logger.bind(tag=TAG).error(f"Nod not reached: {type(error).__name__}")
        return "Nod could not be reached just now. Try once more later, or tell the owner."
    if not answers:
        return {"answer": None, "still_working": working}
    latest = answers[-1]
    return {
        "answer": shorten(latest["text"], MAX_ANSWER_CHARS),
        "at": latest.get("createdAt"),
        "still_working": working,
    }


def reply(result):
    return ActionResponse(Action.REQLLM, result, None)


@register_function("nod_ask", NOD_ASK_FUNCTION_DESC, ToolType.SYSTEM_CTL)
async def nod_ask(conn, question=None):
    config = settings(conn)
    if not is_set_up(config):
        return reply(NOT_SET_UP)
    return reply(await ask(config, question))


@register_function("nod_last_reply", NOD_LAST_REPLY_FUNCTION_DESC, ToolType.SYSTEM_CTL)
async def nod_last_reply(conn):
    config = settings(conn)
    if not is_set_up(config):
        return reply(NOT_SET_UP)
    return reply(await last_reply(config))
