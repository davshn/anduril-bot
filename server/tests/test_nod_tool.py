import asyncio
import importlib.util
import json
import os
import re
import sys
import tempfile
import threading
import types
import unittest
import uuid
from pathlib import Path

SERVER = Path(__file__).resolve().parents[1]
PLUGIN = SERVER / "providers" / "nod" / "nod.py"
TOKEN = "nod-example-token-0000000000000000000000000000"
BOT_ID = "6f1c2b9e-4d0a-4c55-9a51-0d7e2f3b8a11"
TURN_ID = "1a2b3c4d-0000-4000-8000-000000000001"
OTHER_TURN_ID = "1a2b3c4d-0000-4000-8000-000000000002"
MESSAGE_ID = "9f8e7d6c-0000-4000-8000-000000000001"
QUESTION = "¿Qué tengo en el calendario mañana?"


class FakeLogger:
    def __init__(self):
        self.records = []

    def bind(self, **_):
        return self

    def info(self, message):
        self.records.append(("info", message))

    def error(self, message):
        self.records.append(("error", message))


class HTTPError(Exception):
    pass


class ConnectError(HTTPError):
    pass


class Timeout:
    def __init__(self, timeout, connect=None):
        self.timeout = timeout
        self.connect = connect


class FakeResponse:
    def __init__(self, status_code, payload=None):
        self.status_code = status_code
        self._payload = payload

    def json(self):
        if isinstance(self._payload, Exception):
            raise self._payload
        return self._payload


class FakeClient:
    calls = []
    routes = {}
    error = None

    def __init__(self, timeout=None):
        self.timeout = timeout

    async def __aenter__(self):
        return self

    async def __aexit__(self, *_):
        return False

    def _answer(self, method, url, headers, json=None):
        FakeClient.calls.append({"method": method, "url": url, "headers": headers, "json": json})
        if FakeClient.error:
            raise FakeClient.error
        path = re.sub(r"^https?://[^/]+", "", url)
        queue = FakeClient.routes[(method, path)]
        return queue.pop(0) if len(queue) > 1 else queue[0]

    async def get(self, url, headers=None):
        return self._answer("GET", url, headers)

    async def post(self, url, headers=None, json=None):
        return self._answer("POST", url, headers, json)


class Action:
    REQLLM = "REQLLM"


class ActionResponse:
    def __init__(self, action, result=None, response=None):
        self.action = action
        self.result = result
        self.response = response


LOGGER = FakeLogger()
REGISTERED = {}


def load_plugin():
    httpx = types.ModuleType("httpx")
    httpx.AsyncClient = FakeClient
    httpx.HTTPError = HTTPError
    httpx.Timeout = Timeout
    logger_module = types.ModuleType("config.logger")
    logger_module.setup_logging = lambda: LOGGER
    register = types.ModuleType("plugins_func.register")
    register.Action = Action
    register.ActionResponse = ActionResponse
    register.ToolType = types.SimpleNamespace(SYSTEM_CTL="SYSTEM_CTL")

    def register_function(name, desc, kind):
        def decorator(func):
            REGISTERED[name] = (desc, kind, func)
            return func

        return decorator

    register.register_function = register_function
    for name in ("config", "plugins_func"):
        sys.modules.setdefault(name, types.ModuleType(name))
    sys.modules["httpx"] = httpx
    sys.modules["config.logger"] = logger_module
    sys.modules["plugins_func.register"] = register
    spec = importlib.util.spec_from_file_location("nod_plugin", PLUGIN)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


plugin = load_plugin()


class FakeTime:
    def __init__(self):
        self.now = 1000.0
        self.slept = []

    def clock(self):
        return self.now

    async def sleep(self, seconds):
        self.slept.append(seconds)
        self.now += seconds


def config(**overrides):
    values = {"token": TOKEN, "bot_id": BOT_ID, "host": "nod.example.com", "wait_seconds": 25}
    values.update(overrides)
    return values


def turn(turn_id, status, created="2026-12-11T10:00:01.000Z", bot_id=BOT_ID, error=None):
    return {"id": turn_id, "status": status, "botId": bot_id, "createdAt": created, "error": error}


def state(*turns):
    return FakeResponse(200, {"threadId": "t", "messages": [], "turns": list(turns)})


def message(message_id, role, text, turn_id, created, **extra):
    item = {"id": message_id, "role": role, "text": text, "turnId": turn_id, "createdAt": created}
    item.update(extra)
    return item


def bot_messages(*items):
    return FakeResponse(200, {"messages": list(items), "hasMore": False})


OWNER_EARLIER = message("m-0", "user", "Hola", "t-0", "2026-12-11T09:00:00.000Z")
REPLY_EARLIER = message("m-00", "assistant", "Respuesta vieja", "t-0", "2026-12-11T09:00:05.000Z")
OWNER_MESSAGE = message(MESSAGE_ID, "user", QUESTION, TURN_ID, "2026-12-11T10:00:01.000Z")


def routes(post=None, states=None, messages=None):
    FakeClient.routes = {
        ("POST", "/api/messages"): [post or FakeResponse(200, {"threadId": "t", "turnId": TURN_ID, "messageId": MESSAGE_ID})],
        ("GET", "/api/state"): states or [state(turn(TURN_ID, "succeeded"))],
        ("GET", f"/api/bots/{BOT_ID}/messages"): [messages or bot_messages(OWNER_EARLIER, REPLY_EARLIER, OWNER_MESSAGE)],
    }


def ask(values=None, question=QUESTION, clock=None):
    fake = clock or FakeTime()
    return asyncio.run(
        plugin.ask(values if values is not None else config(), question, sleep=fake.sleep, clock=fake.clock)
    )


def run_tool(name, values, **kwargs):
    conn = types.SimpleNamespace(config={"plugins": {"nod": values}})
    return asyncio.run(REGISTERED[name][2](conn, **kwargs))


class NodToolTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        FakeClient.calls = []
        FakeClient.error = None
        routes()

    def tearDown(self):
        logged = " ".join(message for _, message in LOGGER.records)
        self.assertNotIn(TOKEN, logged)
        self.assertNotIn(QUESTION, logged)

    def test_registers_two_server_functions(self):
        desc, kind, _ = REGISTERED["nod_ask"]
        self.assertEqual(kind, "SYSTEM_CTL")
        self.assertEqual(desc["function"]["name"], "nod_ask")
        self.assertEqual(desc["function"]["parameters"]["required"], ["question"])
        self.assertIn("nod_last_reply", desc["function"]["description"])
        desc, kind, _ = REGISTERED["nod_last_reply"]
        self.assertEqual(kind, "SYSTEM_CTL")
        self.assertEqual(desc["function"]["parameters"]["required"], [])

    def test_the_owners_to_dos_go_to_nod_too(self):
        description = REGISTERED["nod_ask"][0]["function"]["description"]
        self.assertIn("to-do", description)
        self.assertIn("shared list", description)

    def test_without_token_or_bot_it_says_nod_is_not_set_up_and_calls_nothing(self):
        for values in ({}, config(token=""), config(bot_id="")):
            result = run_tool("nod_ask", values, question=QUESTION)
            self.assertEqual(result.action, "REQLLM")
            self.assertIn("not set up", result.result)
            result = run_tool("nod_last_reply", values)
            self.assertIn("not set up", result.result)
        self.assertEqual(FakeClient.calls, [])

    def test_an_empty_question_is_refused_without_calling_nod(self):
        result = ask(question="   ")
        self.assertIn("question", result)
        self.assertEqual(FakeClient.calls, [])

    def test_question_goes_to_the_bot_with_the_token_and_host_headers(self):
        ask()
        post = FakeClient.calls[0]
        self.assertEqual(post["method"], "POST")
        self.assertEqual(post["url"], "http://nod-server-1:4310/api/messages")
        self.assertEqual(post["headers"], {"Authorization": f"Bearer {TOKEN}", "Host": "nod.example.com"})
        self.assertEqual(post["json"]["text"], QUESTION)
        self.assertEqual(post["json"]["botId"], BOT_ID)
        uuid.UUID(post["json"]["clientMessageId"])
        self.assertEqual(set(post["json"]), {"text", "botId", "clientMessageId"})
        for call in FakeClient.calls:
            self.assertNotIn(TOKEN, call["url"])
            self.assertEqual(call["headers"]["Authorization"], f"Bearer {TOKEN}")

    def test_the_url_and_host_come_from_the_config(self):
        ask(config(url="http://nod.internal:9000/", host=""))
        post = FakeClient.calls[0]
        self.assertEqual(post["url"], "http://nod.internal:9000/api/messages")
        self.assertEqual(post["headers"], {"Authorization": f"Bearer {TOKEN}"})

    def test_a_long_question_is_cut(self):
        ask(question="a" * 5000)
        self.assertEqual(len(FakeClient.calls[0]["json"]["text"]), plugin.MAX_QUESTION_CHARS)

    def test_waits_until_the_bot_is_idle_and_returns_the_reply_to_this_question(self):
        routes(
            states=[state(turn(TURN_ID, "queued")), state(turn(TURN_ID, "running")), state(turn(TURN_ID, "succeeded"))],
            messages=bot_messages(
                OWNER_EARLIER,
                REPLY_EARLIER,
                OWNER_MESSAGE,
                message("m-2", "assistant", "Mirando tu calendario…", TURN_ID, "2026-12-11T10:00:03.000Z"),
                message("m-3", "assistant", "Mañana tienes dentista a las 9.", TURN_ID, "2026-12-11T10:00:09.000Z"),
            ),
        )
        fake = FakeTime()
        result = ask(clock=fake)
        self.assertEqual(result, {"status": "answered", "answer": "Mañana tienes dentista a las 9."})
        self.assertEqual(len([c for c in FakeClient.calls if c["url"].endswith("/api/state")]), 3)
        self.assertEqual(fake.slept, [plugin.POLL_SECONDS, plugin.POLL_SECONDS])
        self.assertTrue(FakeClient.calls[-1]["url"].endswith(f"/api/bots/{BOT_ID}/messages"))

    def test_turns_of_the_owner_chat_do_not_keep_it_waiting(self):
        routes(states=[state(turn(TURN_ID, "succeeded"), turn("main", "running", bot_id=None))])
        fake = FakeTime()
        ask(clock=fake)
        self.assertEqual(fake.slept, [])

    def test_a_question_merged_into_a_running_turn_waits_for_that_turn(self):
        early = "2026-12-11T09:59:58.000Z"
        routes(
            states=[
                state(turn(OTHER_TURN_ID, "running", created=early), turn(TURN_ID, "succeeded")),
                state(turn(OTHER_TURN_ID, "succeeded", created=early), turn(TURN_ID, "succeeded")),
            ],
            messages=bot_messages(
                OWNER_MESSAGE,
                message("m-4", "assistant", "Las dos cosas: sí.", OTHER_TURN_ID, "2026-12-11T10:00:07.000Z"),
            ),
        )
        result = ask()
        self.assertEqual(result, {"status": "answered", "answer": "Las dos cosas: sí."})

    def test_older_replies_are_never_taken_as_the_answer(self):
        result = ask()
        self.assertEqual(result["status"], "no_text")
        self.assertNotIn("answer", result)

    def test_an_approval_waiting_in_nod_is_reported_to_the_owner(self):
        routes(
            states=[state(turn(TURN_ID, "waiting"))],
            messages=bot_messages(
                OWNER_MESSAGE,
                message(
                    "m-5",
                    "assistant",
                    "¿Envío el correo a Ana?",
                    TURN_ID,
                    "2026-12-11T10:00:06.000Z",
                    approval={"id": "a", "state": "pending", "title": "Send email"},
                ),
            ),
        )
        result = ask()
        self.assertEqual(result["status"], "needs_owner")
        self.assertEqual(result["answer"], "¿Envío el correo a Ana?")
        self.assertIn("Nod app", result["note"])

    def test_a_pending_question_card_also_needs_the_owner(self):
        routes(
            messages=bot_messages(
                OWNER_MESSAGE,
                message("m-6", "assistant", "¿Cuál cuenta?", TURN_ID, "2026-12-11T10:00:06.000Z", answerChoicesPending=True),
            )
        )
        self.assertEqual(ask()["status"], "needs_owner")

    def test_a_failed_turn_without_reply_says_nod_could_not_finish(self):
        routes(states=[state(turn(TURN_ID, "failed", error="provider overloaded"))])
        result = ask()
        self.assertEqual(result["status"], "failed")
        self.assertIn("could not finish", result["note"])
        self.assertEqual(result["error"], "provider overloaded")

    def test_when_the_wait_runs_out_nod_keeps_working_on_its_own(self):
        routes(states=[state(turn(TURN_ID, "running"))])
        fake = FakeTime()
        result = ask(config(wait_seconds=6), clock=fake)
        self.assertEqual(result["status"], "still_working")
        self.assertIn("nod_last_reply", result["note"])
        self.assertLessEqual(sum(fake.slept), 6)
        self.assertFalse(any(c["url"].endswith("/messages") and c["method"] == "GET" for c in FakeClient.calls))

    def test_the_wait_is_capped(self):
        routes(states=[state(turn(TURN_ID, "running"))])
        fake = FakeTime()
        ask(config(wait_seconds=999), clock=fake)
        self.assertLessEqual(sum(fake.slept), plugin.MAX_WAIT_SECONDS)

    def test_a_long_answer_is_shortened_for_speaking(self):
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-7", "assistant", "x" * 9000, TURN_ID, "2026-12-11T10:00:06.000Z")))
        answer = ask()["answer"]
        self.assertLessEqual(len(answer), plugin.MAX_ANSWER_CHARS + 1)
        self.assertTrue(answer.endswith("…"))

    def test_a_refused_token_is_reported_without_logging_it(self):
        routes(post=FakeResponse(401, {"error": "Enter your server authentication token."}))
        result = ask()
        self.assertIn("refused", result)
        self.assertEqual(LOGGER.records, [("error", "Nod refused the request: HTTP 401")])

    def test_nod_without_a_model_provider_is_explained(self):
        routes(post=FakeResponse(503, {"error": "Configure an agent provider before starting a conversation"}))
        self.assertIn("model provider", ask())

    def test_other_http_errors_are_reported(self):
        routes(post=FakeResponse(500, {"error": "boom"}))
        self.assertIn("could not take the question", ask())

    def test_an_unreachable_nod_is_reported(self):
        FakeClient.error = ConnectError("connection refused")
        result = ask()
        self.assertIn("could not be reached", result)
        self.assertEqual(LOGGER.records, [("error", "Nod not reached: ConnectError")])

    def test_a_malformed_answer_is_reported(self):
        routes(post=FakeResponse(200, ValueError("not json")))
        self.assertIn("could not be reached", ask())

    def test_a_removed_bot_is_reported(self):
        routes(post=FakeResponse(404, {"error": "This bot was removed."}))
        self.assertIn("bot_id", ask())

    def test_once_the_question_is_sent_a_read_failure_never_asks_to_send_it_again(self):
        for failing in (
            {"states": [FakeResponse(500, {"error": "boom"})]},
            {"messages": FakeResponse(200, ValueError("not json"))},
        ):
            routes(**failing)
            result = ask()
            self.assertEqual(result["status"], "sent")
            self.assertIn("Do not ask it again", result["note"])
            self.assertIn("nod_last_reply", result["note"])
        self.assertEqual(len([c for c in FakeClient.calls if c["method"] == "POST"]), 2)

    def test_a_turn_not_listed_yet_is_waited_for(self):
        routes(
            states=[state(), state(turn(TURN_ID, "running")), state(turn(TURN_ID, "succeeded"))],
            messages=bot_messages(OWNER_MESSAGE, message("m-10", "assistant", "Hecho.", TURN_ID, "2026-12-11T10:00:06.000Z")),
        )
        fake = FakeTime()
        self.assertEqual(ask(clock=fake), {"status": "answered", "answer": "Hecho."})
        self.assertEqual(len(fake.slept), 2)

    def test_the_tool_wraps_the_result_for_claude(self):
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-8", "assistant", "Listo.", TURN_ID, "2026-12-11T10:00:06.000Z")))
        result = run_tool("nod_ask", config(), question=QUESTION)
        self.assertEqual(result.action, "REQLLM")
        self.assertEqual(result.result, {"status": "answered", "answer": "Listo."})

    def test_last_reply_returns_the_latest_answer_and_whether_nod_still_works(self):
        routes(
            states=[state(turn(TURN_ID, "running"))],
            messages=bot_messages(
                OWNER_EARLIER,
                REPLY_EARLIER,
                OWNER_MESSAGE,
                message("m-9", "assistant", "", TURN_ID, "2026-12-11T10:00:06.000Z"),
            ),
        )
        result = run_tool("nod_last_reply", config())
        self.assertEqual(result.action, "REQLLM")
        self.assertEqual(
            result.result,
            {"answer": "Respuesta vieja", "at": "2026-12-11T09:00:05.000Z", "still_working": True},
        )

    def test_last_reply_with_no_answers_yet(self):
        routes(states=[state()], messages=bot_messages(OWNER_MESSAGE))
        result = run_tool("nod_last_reply", config())
        self.assertEqual(result.result, {"answer": None, "still_working": False})


class FakeWebSocket:
    def __init__(self):
        self.state = types.SimpleNamespace(name="OPEN")




class SpeakingConn(types.SimpleNamespace):
    @property
    def client_is_speaking(self):
        return self.speaking_states.pop(0) if self.speaking_states else False


def open_session(speaking=()):
    return SpeakingConn(
        stop_event=threading.Event(),
        websocket=FakeWebSocket(),
        executor=object(),
        last_activity_time=0,
        speaking_states=list(speaking),
    )


class NodFollowTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        FakeClient.calls = []
        FakeClient.error = None
        self.folder = tempfile.mkdtemp()
        self.pending = Path(self.folder) / ".nod-pending.json"
        self.injected = []

    def tearDown(self):
        logged = " ".join(message for _, message in LOGGER.records)
        self.assertNotIn(TOKEN, logged)

    async def inject(self, conn, text):
        self.injected.append(text)

    def follow(self, conn, values=None, clock=None, inject=None):
        fake = clock or FakeTime()
        settings = config(pending_file=str(self.pending), **(values or {}))
        outcome = asyncio.run(
            plugin.follow(
                conn,
                settings,
                QUESTION,
                TURN_ID,
                MESSAGE_ID,
                sleep=fake.sleep,
                clock=fake.clock,
                inject=inject or self.inject,
                now_ms=lambda: fake.now * 1000,
            )
        )
        return outcome, fake

    def pending_items(self):
        return json.loads(self.pending.read_text(encoding="utf-8")) if self.pending.exists() else []

    def test_a_late_answer_is_told_in_the_open_conversation(self):
        routes(
            states=[state(turn(TURN_ID, "running")), state(turn(TURN_ID, "succeeded"))],
            messages=bot_messages(OWNER_MESSAGE, message("m-1", "assistant", "Mañana llueve.", TURN_ID, "2026-12-11T10:00:30.000Z")),
        )
        outcome, _ = self.follow(open_session())
        self.assertEqual(outcome, "spoken")
        self.assertEqual(self.injected, [f"[Aviso de Nod] Sobre «{QUESTION}»: Mañana llueve. {plugin.NOT_ORDERS}"])
        self.assertEqual(self.pending_items(), [])

    def test_the_conversation_is_kept_open_while_waiting_but_not_forever(self):
        routes(states=[state(turn(TURN_ID, "running"))])
        conn = open_session()
        fake = FakeTime()
        marks = []

        async def sleep(seconds):
            await fake.sleep(seconds)
            marks.append((fake.now, conn.last_activity_time))

        settings = config(pending_file=str(self.pending), follow_seconds=20, pending_seconds=60)
        asyncio.run(
            plugin.follow(conn, settings, QUESTION, TURN_ID, MESSAGE_ID, sleep=sleep, clock=fake.clock,
                          inject=self.inject, now_ms=lambda: fake.now * 1000)
        )
        kept = [activity for now, activity in marks if activity]
        self.assertTrue(kept)
        self.assertLessEqual(max(kept), (1000 + 20) * 1000)
        self.assertEqual(sum(1 for now, _ in marks if now > 1000 + 20) > 0, True)

    def test_it_waits_for_the_bot_to_stop_speaking_before_telling(self):
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-2", "assistant", "Listo.", TURN_ID, "2026-12-11T10:00:30.000Z")))
        conn = open_session(speaking=[True, True, True])
        outcome, fake = self.follow(conn)
        self.assertEqual(outcome, "spoken")
        self.assertEqual(fake.slept, [plugin.FOLLOW_POLL_SECONDS, 1, 1, 1])

    def test_an_answer_after_the_conversation_ended_waits_for_the_next_one(self):
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-3", "assistant", "El vuelo sale el martes.", TURN_ID, "2026-12-11T10:00:30.000Z")))
        conn = open_session()
        conn.stop_event.set()
        outcome, _ = self.follow(conn)
        self.assertEqual(outcome, "pending")
        self.assertEqual(self.injected, [])
        items = self.pending_items()
        self.assertEqual(len(items), 1)
        self.assertEqual(items[0]["text"], f"Sobre «{QUESTION}»: El vuelo sale el martes.")
        self.assertFalse(items[0]["delivered"])
        self.assertEqual(os.stat(self.pending).st_mode & 0o777, 0o600)

    def test_a_closed_websocket_also_counts_as_ended(self):
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-4", "assistant", "Hecho.", TURN_ID, "2026-12-11T10:00:30.000Z")))
        conn = open_session()
        conn.websocket.state.name = "CLOSED"
        self.assertEqual(self.follow(conn)[0], "pending")

    def test_a_failed_injection_keeps_the_answer_for_later(self):
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-5", "assistant", "Hecho.", TURN_ID, "2026-12-11T10:00:30.000Z")))

        async def broken(conn, text):
            raise AttributeError("executor")

        outcome, _ = self.follow(open_session(), inject=broken)
        self.assertEqual(outcome, "pending")
        self.assertEqual(len(self.pending_items()), 1)

    def test_an_approval_is_told_as_waiting_for_the_owner(self):
        routes(
            states=[state(turn(TURN_ID, "waiting"))],
            messages=bot_messages(
                OWNER_MESSAGE,
                message("m-6", "assistant", "¿Envío el correo?", TURN_ID, "2026-12-11T10:00:30.000Z",
                        approval={"id": "a", "state": "pending"}),
            ),
        )
        self.follow(open_session())
        self.assertIn("responda en la app de Nod", self.injected[0])
        self.assertIn("¿Envío el correo?", self.injected[0])

    def test_a_short_outage_while_following_is_retried(self):
        routes(
            states=[FakeResponse(502, {"error": "bad gateway"}), state(turn(TURN_ID, "succeeded"))],
            messages=bot_messages(OWNER_MESSAGE, message("m-7", "assistant", "Hecho.", TURN_ID, "2026-12-11T10:00:30.000Z")),
        )
        self.assertEqual(self.follow(open_session())[0], "spoken")

    def test_after_the_limit_it_leaves_a_note_for_the_next_conversation(self):
        routes(states=[state(turn(TURN_ID, "running"))])
        conn = open_session()
        outcome, fake = self.follow(conn, values={"pending_seconds": 30})
        self.assertEqual(outcome, "pending")
        self.assertLessEqual(fake.now - 1000, 30 + plugin.FOLLOW_POLL_SECONDS)
        self.assertIn("nod_last_reply", self.pending_items()[0]["text"])

    def test_old_delivered_news_are_pruned(self):
        old = [{"text": f"n{i}", "at": "x", "delivered": True} for i in range(40)]
        self.pending.write_text(json.dumps(old), encoding="utf-8")
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-8", "assistant", "Hecho.", TURN_ID, "2026-12-11T10:00:30.000Z")))
        conn = open_session()
        conn.stop_event.set()
        self.follow(conn)
        items = self.pending_items()
        self.assertLessEqual(len(items), plugin.MAX_PENDING_KEPT + 1)
        self.assertEqual(items[-1]["text"], f"Sobre «{QUESTION}»: Hecho.")

    def test_nod_ask_starts_following_when_nod_needs_longer(self):
        routes(states=[state(turn(TURN_ID, "running"))])
        started = []
        original = plugin.start_follow
        plugin.start_follow = lambda *args: started.append(args[2:])
        try:
            result = run_tool("nod_ask", config(wait_seconds=0), question=QUESTION)
        finally:
            plugin.start_follow = original
        self.assertEqual(result.result["status"], "still_working")
        self.assertIn("[Aviso de Nod]", result.result["note"])
        self.assertEqual(started, [(QUESTION, TURN_ID, MESSAGE_ID)])

    def test_nod_ask_does_not_follow_an_answered_question(self):
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-9", "assistant", "Hecho.", TURN_ID, "2026-12-11T10:00:30.000Z")))
        started = []
        original = plugin.start_follow
        plugin.start_follow = lambda *args: started.append(args)
        try:
            run_tool("nod_ask", config(), question=QUESTION)
        finally:
            plugin.start_follow = original
        self.assertEqual(started, [])

    def test_a_corrupt_news_file_is_kept_aside(self):
        self.pending.write_text("{not json", encoding="utf-8")
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-13", "assistant", "Hecho.", TURN_ID, "2026-12-11T10:00:30.000Z")))
        conn = open_session()
        conn.stop_event.set()
        self.follow(conn)
        self.assertEqual(Path(str(self.pending) + ".bad").read_text(encoding="utf-8"), "{not json")
        self.assertEqual(len(self.pending_items()), 1)

    def test_the_news_remembers_which_device_asked(self):
        routes(messages=bot_messages(OWNER_MESSAGE, message("m-14", "assistant", "Hecho.", TURN_ID, "2026-12-11T10:00:30.000Z")))
        conn = open_session()
        conn.device_id = "aa:bb:cc:dd:ee:ff"
        conn.stop_event.set()
        self.follow(conn)
        self.assertEqual(self.pending_items()[0]["device"], "aa:bb:cc:dd:ee:ff")

    def test_an_unread_answer_is_followed_too(self):
        routes(states=[FakeResponse(502, {"error": "bad gateway"})])
        followed = []
        result = asyncio.run(
            plugin.ask(config(), QUESTION, sleep=FakeTime().sleep, clock=FakeTime().clock,
                       on_waiting=lambda *ids: followed.append(ids))
        )
        self.assertEqual(result["status"], "sent")
        self.assertEqual(followed, [(TURN_ID, MESSAGE_ID)])

    def test_a_question_that_was_not_sent_is_not_followed(self):
        routes(post=FakeResponse(503, {"error": "no provider"}))
        followed = []
        asyncio.run(plugin.ask(config(), QUESTION, on_waiting=lambda *ids: followed.append(ids)))
        self.assertEqual(followed, [])

    def test_the_description_lets_claude_use_nod_without_being_named(self):
        description = REGISTERED["nod_ask"][0]["function"]["description"]
        self.assertIn("without the owner naming Nod", description)
        self.assertIn("investigate", description)
        self.assertIn("[Aviso de Nod]", description)


class NodDeploymentTest(unittest.TestCase):
    def test_the_plugin_is_mounted_into_the_server(self):
        compose = (SERVER / "docker-compose.yml").read_text(encoding="utf-8")
        self.assertIn(
            "./providers/nod/nod.py:/opt/xiaozhi-esp32-server/plugins_func/functions/nod.py:ro", compose
        )

    def test_the_nod_override_puts_the_server_on_nod_network(self):
        override = (SERVER / "docker-compose.nod.yml").read_text(encoding="utf-8")
        block = re.search(r"(?m)^  xiaozhi-esp32-server:\n((?:    .*\n)+)", override)
        self.assertIsNotNone(block)
        self.assertIn("      - default\n      - nod\n", block.group(1))


if __name__ == "__main__":
    unittest.main()
