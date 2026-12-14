import asyncio
import importlib.util
import json
import os
import stat
import sys
import tempfile
import types
import unittest
from pathlib import Path

PROVIDER = Path(__file__).resolve().parents[1] / "providers" / "memory" / "mem_profile.py"
SECRET_FACT = "mi perro se llama Bruno"


class FakeLogger:
    def __init__(self):
        self.records = []

    def bind(self, **_):
        return self

    def __getattr__(self, level):
        return lambda message: self.records.append((level, message))


class MemoryProviderBase:
    def __init__(self, config):
        self.config = config
        self.role_id = None

    def init_memory(self, role_id, llm, **kwargs):
        self.role_id = role_id
        self.llm = llm


class Message:
    def __init__(self, role, content):
        self.role = role
        self.content = content


class FakeLLM:
    def __init__(self, answer="- Le gusta el café sin azúcar.", error=None):
        self.answer = answer
        self.error = error
        self.calls = []

    def response_no_stream(self, system_prompt, user_prompt, **kwargs):
        self.calls.append((system_prompt, user_prompt))
        if self.error:
            raise self.error
        return self.answer


LOGGER = FakeLogger()
PROJECT_DIR = tempfile.mkdtemp()


def load_provider():
    logger_module = types.ModuleType("config.logger")
    logger_module.setup_logging = lambda: LOGGER
    loader_module = types.ModuleType("config.config_loader")
    loader_module.get_project_dir = lambda: PROJECT_DIR + os.sep
    base_module = types.ModuleType("core.providers.memory.base")
    base_module.MemoryProviderBase = MemoryProviderBase
    for name in ("config", "core", "core.providers", "core.providers.memory"):
        sys.modules.setdefault(name, types.ModuleType(name))
    sys.modules["config.logger"] = logger_module
    sys.modules["config.config_loader"] = loader_module
    sys.modules["core.providers.memory.base"] = base_module
    spec = importlib.util.spec_from_file_location("mem_profile_provider", PROVIDER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


provider_module = load_provider()
MEMORY_FILE = Path(PROJECT_DIR) / "data" / ".narsil-memory.json"
RECENT_FILE = Path(PROJECT_DIR) / "data" / ".narsil-recent.json"


def conversation():
    return [
        Message("system", "Eres Andúril. <memory>\n</memory>"),
        Message("user", json.dumps({"speaker": "x", "content": f"Recuerda que {SECRET_FACT}"})),
        Message("assistant", "Lo recordaré."),
        Message("tool", '{"result": "ok"}'),
    ]


def new_provider(llm, device="aa:bb:cc:dd:ee:ff", config=None):
    provider = provider_module.MemoryProvider(config or {"type": "mem_profile"}, None)
    provider.init_memory(role_id=device, llm=llm, summary_memory=None, save_to_file=True)
    return provider


def save(provider, msgs=None):
    return asyncio.run(provider.save_memory(conversation() if msgs is None else msgs, "session-1"))


class ProfileMemoryTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        for path in (MEMORY_FILE, RECENT_FILE):
            if path.exists():
                path.unlink()

    def test_the_profile_is_updated_from_the_conversation_and_the_current_profile(self):
        MEMORY_FILE.parent.mkdir(exist_ok=True)
        MEMORY_FILE.write_text(json.dumps({"aa:bb:cc:dd:ee:ff": "- Vive en Bogotá."}), encoding="utf-8")
        llm = FakeLLM()
        provider = new_provider(llm)

        result = save(provider)

        self.assertEqual(result, "- Le gusta el café sin azúcar.")
        system_prompt, request = llm.calls[0]
        self.assertIn("español", system_prompt)
        self.assertIn("1500", system_prompt)
        self.assertIn("sin cambios", system_prompt)
        self.assertIn("- Vive en Bogotá.", request)
        self.assertIn(f"Dueño: Recuerda que {SECRET_FACT}", request)
        self.assertIn("Andúril: Lo recordaré.", request)
        self.assertNotIn("Eres Andúril", request)
        self.assertNotIn('"result"', request)

    def test_the_profile_is_stored_per_device_and_read_back_in_the_next_conversation(self):
        save(new_provider(FakeLLM("- Prefiere respuestas cortas.")))
        save(new_provider(FakeLLM("- Otro dispositivo."), device="11:22:33:44:55:66"))

        provider = new_provider(FakeLLM())

        memory = asyncio.run(provider.query_memory("hola"))
        self.assertEqual(memory.split("\n\n")[0], "- Prefiere respuestas cortas.")
        self.assertNotIn("Otro dispositivo", memory)
        stored = json.loads(MEMORY_FILE.read_text(encoding="utf-8"))
        self.assertEqual(stored["11:22:33:44:55:66"], "- Otro dispositivo.")
        self.assertEqual(stat.S_IMODE(MEMORY_FILE.stat().st_mode), 0o600)

    def test_a_conversation_without_the_owner_speaking_calls_no_model(self):
        llm = FakeLLM()
        provider = new_provider(llm)

        save(provider, [Message("system", "x"), Message("assistant", "¿Sí?")])

        self.assertEqual(llm.calls, [])
        self.assertFalse(MEMORY_FILE.exists())

    def test_an_unreadable_memory_file_is_never_overwritten(self):
        MEMORY_FILE.parent.mkdir(exist_ok=True)
        MEMORY_FILE.write_text('{"otro": "- Perfil de otro dispositivo"', encoding="utf-8")

        result = save(new_provider(FakeLLM("- Nuevo.")))

        self.assertEqual(result, "")
        self.assertEqual(MEMORY_FILE.read_text(encoding="utf-8"), '{"otro": "- Perfil de otro dispositivo"')
        self.assertTrue(any(level == "error" for level, _ in LOGGER.records))

    def test_a_model_error_keeps_the_old_profile_and_logs_no_content(self):
        save(new_provider(FakeLLM("- Vive en Bogotá.")))
        provider = new_provider(FakeLLM(error=RuntimeError("overloaded")))

        result = save(provider)

        self.assertEqual(result, "- Vive en Bogotá.")
        stored = json.loads(MEMORY_FILE.read_text(encoding="utf-8"))
        self.assertEqual(stored["aa:bb:cc:dd:ee:ff"], "- Vive en Bogotá.")
        self.assertTrue(any(level == "error" for level, _ in LOGGER.records))

    def test_an_empty_answer_keeps_the_old_profile(self):
        save(new_provider(FakeLLM("- Vive en Bogotá.")))

        result = save(new_provider(FakeLLM("  ")))

        self.assertEqual(result, "- Vive en Bogotá.")

    def test_a_long_answer_is_cut_at_a_line_and_code_fences_are_removed(self):
        lines = [f"- Dato número {n} sobre el dueño." for n in range(20)]
        provider = new_provider(FakeLLM("```\n" + "\n".join(lines) + "\n```"), config={"type": "mem_profile", "max_chars": 120})

        result = save(provider)

        self.assertLessEqual(len(result), 120)
        self.assertTrue(result.startswith("- Dato número 0"))
        self.assertNotIn("`", result)
        self.assertTrue(result.endswith("dueño."))

    def test_the_log_never_holds_the_conversation_or_the_profile(self):
        save(new_provider(FakeLLM(f"- {SECRET_FACT}.")))

        logged = " ".join(message for _, message in LOGGER.records)
        self.assertNotIn("Bruno", logged)
        self.assertIn("characters", logged)


NOD_FILE = Path(PROJECT_DIR) / "data" / ".nod-pending.json"


class NodNewsTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        for path in (MEMORY_FILE, NOD_FILE, RECENT_FILE):
            if path.exists():
                path.unlink()
        MEMORY_FILE.parent.mkdir(exist_ok=True)
        MEMORY_FILE.write_text(json.dumps({"aa:bb:cc:dd:ee:ff": "- Vive en Bogotá."}), encoding="utf-8")

    def write_news(self, *items):
        NOD_FILE.write_text(json.dumps(list(items), ensure_ascii=False), encoding="utf-8")

    def test_news_from_nod_reach_the_next_conversation_once(self):
        self.write_news(
            {"text": "Sobre «vuelos a Lima»: el más barato sale el martes.", "at": "2026-12-11 10:00", "delivered": False},
            {"text": "Sobre «algo viejo»: ya contado.", "at": "2026-12-10 10:00", "delivered": True},
        )
        provider = new_provider(FakeLLM())

        first = asyncio.run(provider.query_memory("hola"))
        second = asyncio.run(provider.query_memory("y qué más"))

        self.assertTrue(first.startswith("- Vive en Bogotá.\n\n"))
        self.assertIn("Noticias de Nod", first)
        self.assertIn("- Sobre «vuelos a Lima»: el más barato sale el martes.", first)
        self.assertNotIn("algo viejo", first)
        self.assertEqual(second, "- Vive en Bogotá.")
        stored = json.loads(NOD_FILE.read_text(encoding="utf-8"))
        self.assertTrue(all(item["delivered"] for item in stored))
        self.assertEqual(stat.S_IMODE(NOD_FILE.stat().st_mode), 0o600)

    def test_without_news_the_memory_is_the_profile(self):
        provider = new_provider(FakeLLM())
        self.assertEqual(asyncio.run(provider.query_memory("hola")), "- Vive en Bogotá.")

    def test_an_unreadable_news_file_is_left_alone(self):
        NOD_FILE.write_text("{not json", encoding="utf-8")
        provider = new_provider(FakeLLM())
        self.assertEqual(asyncio.run(provider.query_memory("hola")), "- Vive en Bogotá.")
        self.assertEqual(NOD_FILE.read_text(encoding="utf-8"), "{not json")
        self.assertIn(("error", "Nod news unreadable: JSONDecodeError"), LOGGER.records)

    def test_news_asked_from_another_device_waits_for_that_device(self):
        self.write_news(
            {"text": "Para el otro.", "at": "a", "device": "11:22:33:44:55:66", "delivered": False},
            {"text": "Para este.", "at": "b", "device": "aa:bb:cc:dd:ee:ff", "delivered": False},
        )
        memory = asyncio.run(new_provider(FakeLLM()).query_memory("hola"))
        self.assertIn("Para este.", memory)
        self.assertNotIn("Para el otro.", memory)
        stored = {item["text"]: item["delivered"] for item in json.loads(NOD_FILE.read_text(encoding="utf-8"))}
        self.assertEqual(stored, {"Para el otro.": False, "Para este.": True})

    def test_news_is_told_once_even_if_it_cannot_be_marked(self):
        self.write_news({"text": "Una vez.", "at": "a", "delivered": False})
        provider = new_provider(FakeLLM())
        original = provider_module.write_private_json

        def broken(*_):
            raise OSError("read-only")

        provider_module.write_private_json = broken
        try:
            first = asyncio.run(provider.query_memory("hola"))
            second = asyncio.run(provider.query_memory("otra"))
        finally:
            provider_module.write_private_json = original
        self.assertIn("Una vez.", first)
        self.assertNotIn("Una vez.", second)
        self.assertIn(("error", "Nod news not marked as told: OSError"), LOGGER.records)


class ProfileProtectionTest(unittest.TestCase):
    LONG_PROFILE = "\n".join(f"- Dato número {n} sobre el dueño." for n in range(10))
    BACKUP_FILE = MEMORY_FILE.with_name(MEMORY_FILE.name + ".1")

    def setUp(self):
        LOGGER.records.clear()
        for path in (MEMORY_FILE, self.BACKUP_FILE, RECENT_FILE):
            if path.exists():
                path.unlink()

    def test_an_answer_that_drops_most_of_a_long_profile_keeps_the_old_one(self):
        save(new_provider(FakeLLM(self.LONG_PROFILE)))

        result = save(new_provider(FakeLLM("Hola.")))

        self.assertEqual(result, self.LONG_PROFILE)
        stored = json.loads(MEMORY_FILE.read_text(encoding="utf-8"))
        self.assertEqual(stored["aa:bb:cc:dd:ee:ff"], self.LONG_PROFILE)
        self.assertTrue(any("lost more than half" in message for _, message in LOGGER.records))

    def test_a_short_profile_can_still_be_replaced_by_a_shorter_one(self):
        save(new_provider(FakeLLM("- Vive en Bogotá y trabaja desde casa.")))

        result = save(new_provider(FakeLLM("- Vive en Cali.")))

        self.assertEqual(result, "- Vive en Cali.")

    def test_each_save_keeps_the_previous_file_as_a_private_backup(self):
        save(new_provider(FakeLLM("- Vive en Bogotá.")))
        self.assertFalse(self.BACKUP_FILE.exists())

        save(new_provider(FakeLLM("- Vive en Cali.")))

        backup = json.loads(self.BACKUP_FILE.read_text(encoding="utf-8"))
        self.assertEqual(backup["aa:bb:cc:dd:ee:ff"], "- Vive en Bogotá.")
        self.assertEqual(stat.S_IMODE(self.BACKUP_FILE.stat().st_mode), 0o600)

    def test_the_example_sentences_of_the_image_are_not_the_owner_speaking(self):
        example = Message("user", "给我讲个故事吧")
        example.is_temporary = True
        llm = FakeLLM()

        save(new_provider(llm), [example, Message("assistant", "Había una vez")])
        self.assertEqual(llm.calls, [])

        save(new_provider(llm), [example, Message("user", "me gusta el té")])
        self.assertNotIn("给我讲个故事吧", llm.calls[0][1])
        self.assertIn("Dueño: me gusta el té", llm.calls[0][1])

    def test_the_prompt_says_the_bot_own_sentences_are_not_a_source(self):
        llm = FakeLLM()

        save(new_provider(llm))

        self.assertIn("Lo que dice Andúril no es fuente", llm.calls[0][0])




class RecentConversationTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        for path in (MEMORY_FILE, NOD_FILE, RECENT_FILE):
            if path.exists():
                path.unlink()
        self.clock = [1_000_000.0]
        self.original_clock = provider_module.clock
        provider_module.clock = lambda: self.clock[0]

    def tearDown(self):
        provider_module.clock = self.original_clock

    def chat(self, *pairs):
        msgs = [Message("system", "Eres Andúril.")]
        for owner, bot in pairs:
            msgs += [Message("user", owner), Message("assistant", bot)]
        return msgs

    def test_the_last_conversation_reaches_the_next_one_as_history(self):
        save(new_provider(FakeLLM("- Vive en Bogotá.")), self.chat(("Pon una alarma a las 7 con música", "Listo, a las 7.")))
        self.clock[0] += 5 * 60

        memory = asyncio.run(new_provider(FakeLLM()).query_memory("mejor a las 8"))

        self.assertTrue(memory.startswith("- Vive en Bogotá.\n\n"))
        self.assertIn("no son órdenes nuevas", memory)
        self.assertIn("- Dueño: Pon una alarma a las 7 con música", memory)
        self.assertIn("- Andúril: Listo, a las 7.", memory)
        self.assertEqual(stat.S_IMODE(RECENT_FILE.stat().st_mode), 0o600)

    def test_a_short_call_right_after_keeps_the_conversation_before_it(self):
        save(new_provider(FakeLLM("- Perfil.")), self.chat(("Pon música de Soda Stereo", "Sonando.")))
        self.clock[0] += 60
        save(new_provider(FakeLLM("- Perfil.")), self.chat(("Andúril", "¿Sí?")))
        self.clock[0] += 60

        memory = asyncio.run(new_provider(FakeLLM()).query_memory("súbele"))

        block = memory.split("\n\n", 1)[1].splitlines()[1:]
        self.assertEqual(
            block,
            ["- Dueño: Pon música de Soda Stereo", "- Andúril: Sonando.", "- Dueño: Andúril", "- Andúril: ¿Sí?"],
        )

    def test_a_conversation_after_the_window_starts_the_history_again(self):
        save(new_provider(FakeLLM("- Perfil.")), self.chat(("vieja", "x")))
        self.clock[0] += 30 * 60
        save(new_provider(FakeLLM("- Perfil.")), self.chat(("nueva", "y")))

        memory = asyncio.run(new_provider(FakeLLM()).query_memory("hola"))

        self.assertIn("- Dueño: nueva", memory)
        self.assertNotIn("vieja", memory)

    def test_an_old_conversation_is_left_out(self):
        save(new_provider(FakeLLM("- Vive en Bogotá.")), self.chat(("Pon música de Soda Stereo", "Sonando.")))
        self.clock[0] += 21 * 60

        memory = asyncio.run(new_provider(FakeLLM()).query_memory("hola"))

        self.assertEqual(memory, "- Vive en Bogotá.")

    def test_the_window_and_the_number_of_lines_come_from_the_config(self):
        config = {"type": "mem_profile", "recent_minutes": 60, "recent_lines": 2}
        pairs = [(f"pregunta {n}", f"respuesta {n}") for n in range(3)]
        save(new_provider(FakeLLM("- Perfil."), config=config), self.chat(*pairs))
        self.clock[0] += 40 * 60

        memory = asyncio.run(new_provider(FakeLLM(), config=config).query_memory("hola"))

        self.assertIn("- Dueño: pregunta 2", memory)
        self.assertIn("- Andúril: respuesta 2", memory)
        self.assertNotIn("pregunta 1", memory)

    def test_zero_minutes_turns_it_off(self):
        config = {"type": "mem_profile", "recent_minutes": 0}
        save(new_provider(FakeLLM("- Perfil."), config=config), self.chat(("hola", "¿Sí?")))

        memory = asyncio.run(new_provider(FakeLLM(), config=config).query_memory("hola"))

        self.assertEqual(memory, "- Perfil.")
        self.assertFalse(RECENT_FILE.exists())

    def test_it_is_kept_per_device_and_even_when_the_profile_cannot_be_updated(self):
        save(new_provider(FakeLLM(error=RuntimeError("overloaded"))), self.chat(("pon la luz azul", "Listo.")))
        save(new_provider(FakeLLM(error=RuntimeError("overloaded")), device="11:22:33:44:55:66"), self.chat(("otro", "x")))

        memory = asyncio.run(new_provider(FakeLLM()).query_memory("hola"))

        self.assertIn("- Dueño: pon la luz azul", memory)
        self.assertNotIn("otro", memory)

    def test_a_fired_alarm_is_never_history_the_owner_said(self):
        save(new_provider(FakeLLM("- Perfil.")), self.chat(("Alarma: prende la luz", "Buenos días, ya prendí la luz.")))

        memory = asyncio.run(new_provider(FakeLLM()).query_memory("gracias"))

        self.assertIn("- Alarma que sonó: prende la luz", memory)
        self.assertNotIn("Dueño: Alarma", memory)

    def test_long_lines_are_cut(self):
        save(new_provider(FakeLLM("- Perfil.")), self.chat(("palabra " * 200, "ok")))

        memory = asyncio.run(new_provider(FakeLLM()).query_memory("hola"))

        owner_line = next(line for line in memory.splitlines() if line.startswith("- Dueño: "))
        self.assertLessEqual(len(owner_line), len("- Dueño: ") + 300)

    def test_an_unreadable_file_gives_no_history_and_logs_no_content(self):
        RECENT_FILE.parent.mkdir(exist_ok=True)
        RECENT_FILE.write_text("{not json", encoding="utf-8")
        MEMORY_FILE.write_text(json.dumps({"aa:bb:cc:dd:ee:ff": "- Perfil."}), encoding="utf-8")

        memory = asyncio.run(new_provider(FakeLLM()).query_memory("hola"))

        self.assertEqual(memory, "- Perfil.")
        self.assertIn(("error", "Recent conversation unreadable: JSONDecodeError"), LOGGER.records)

    def test_the_log_never_holds_the_recent_lines(self):
        save(new_provider(FakeLLM("- Perfil.")), self.chat((f"Recuerda que {SECRET_FACT}", "Listo.")))
        asyncio.run(new_provider(FakeLLM()).query_memory("hola"))

        logged = " ".join(message for _, message in LOGGER.records)
        self.assertNotIn("Bruno", logged)


if __name__ == "__main__":
    unittest.main()
