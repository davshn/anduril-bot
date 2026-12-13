import asyncio
import importlib.util
import json
import os
import re
import shutil
import sys
import tempfile
import types
import unittest
from pathlib import Path

PLUGIN = Path(__file__).resolve().parents[1] / "providers" / "notes" / "notes.py"
DATED_LINE = re.compile(r"^- \d{4}-\d{2}-\d{2}: ")


class FakeLogger:
    def __init__(self):
        self.records = []

    def bind(self, **_):
        return self

    def __getattr__(self, level):
        return lambda message: self.records.append((level, message))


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
    sys.modules["config.logger"] = logger_module
    sys.modules["plugins_func.register"] = register
    spec = importlib.util.spec_from_file_location("notes_plugin", PLUGIN)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


plugin = load_plugin()


class NotesTest(unittest.TestCase):
    def setUp(self):
        LOGGER.records.clear()
        self.base = Path(tempfile.mkdtemp())
        self.vault = self.base / "vault"
        (self.vault / ".git").mkdir(parents=True)
        self.folder = self.vault / "Anduril"
        self.conn = types.SimpleNamespace(
            config={"plugins": {"notes": {"path": str(self.vault), "folder": "Anduril"}}}
        )

    def tearDown(self):
        shutil.rmtree(self.base)

    def call(self, name, **kwargs):
        response = asyncio.run(getattr(plugin, name)(self.conn, **kwargs))
        self.assertEqual(response.action, "REQLLM")
        return response.result

    def write_note(self, relative, text):
        path = self.folder / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def all_files(self):
        files = (p.relative_to(self.vault).as_posix() for p in self.vault.rglob("*") if p.is_file())
        return sorted(name for name in files if not name.startswith(".git/"))


class RegistrationTest(unittest.TestCase):
    def test_three_server_functions_are_registered(self):
        for name, required in (
            ("notes_search", []),
            ("notes_read", ["note"]),
            ("notes_append", ["note", "text"]),
        ):
            with self.subTest(name=name):
                desc, kind, _ = REGISTERED[name]
                self.assertEqual(kind, "SYSTEM_CTL")
                self.assertEqual(desc["function"]["name"], name)
                self.assertEqual(desc["function"]["parameters"]["required"], required)


class NotSetUpTest(NotesTest):
    def test_without_the_synced_repository_nothing_is_read_or_written(self):
        shutil.rmtree(self.vault / ".git")
        for name, kwargs in (
            ("notes_search", {"query": "robot"}),
            ("notes_read", {"note": "Robot"}),
            ("notes_append", {"note": "Robot", "text": "Va bien."}),
        ):
            with self.subTest(name=name):
                self.assertIn("not set up", self.call(name, **kwargs))
        self.assertEqual(self.all_files(), [])


class AppendTest(NotesTest):
    def test_a_new_note_gets_a_title_and_dated_lines_on_one_line_each(self):
        result = json.loads(self.call("notes_append", note="Robot de escritorio", text="Usa un ESP32-P4.\n  Tiene  barriga."))
        self.call("notes_append", note="Robot de escritorio", text="Ya habla con Fish Audio.")

        self.assertEqual(result, {"saved": True, "note": "Robot de escritorio"})
        lines = (self.folder / "Robot de escritorio.md").read_text(encoding="utf-8").splitlines()
        self.assertEqual(lines[0], "# Robot de escritorio")
        self.assertRegex(lines[2], DATED_LINE)
        self.assertTrue(lines[2].endswith(": Usa un ESP32-P4. Tiene barriga."))
        self.assertTrue(lines[3].endswith(": Ya habla con Fish Audio."))

    def test_an_existing_note_is_found_without_case_or_accents_and_kept_as_written(self):
        path = self.write_note("Proyectos/Andúril Bot.md", "Notas mías sin salto final")

        result = json.loads(self.call("notes_append", note="anduril bot", text="Tiene memoria."))

        self.assertEqual(result["note"], "Proyectos/Andúril Bot")
        lines = path.read_text(encoding="utf-8").splitlines()
        self.assertEqual(lines[0], "Notas mías sin salto final")
        self.assertRegex(lines[1], DATED_LINE)
        self.assertEqual(len(lines), 2)

    def test_a_new_note_named_with_its_extension_gets_it_once(self):
        result = json.loads(self.call("notes_append", note="Viajes.md", text="Ir a Cartagena."))

        self.assertEqual(result["note"], "Viajes")
        self.assertEqual(self.all_files(), ["Anduril/Viajes.md"])

    def test_a_new_note_name_is_written_in_its_plain_form(self):
        result = json.loads(self.call("notes_append", note="Ｎota ２", text="Algo."))

        self.assertEqual(result["note"], "Nota 2")
        self.assertEqual(self.all_files(), ["Anduril/Nota 2.md"])

    def test_names_that_only_start_like_a_reserved_one_are_fine(self):
        self.assertIn('"saved": true', self.call("notes_append", note="Consola", text="Algo."))
        self.assertIn('"saved": true', self.call("notes_append", note="Con calma", text="Algo."))

    def test_unsafe_names_and_bad_text_write_nothing(self):
        for note, text in (
            ("../fuera", "x"),
            ("a/b", "x"),
            ("..", "x"),
            (".oculta", "x"),
            ("", "x"),
            ("n" * 81, "x"),
            ("CON", "x"),
            ("nul", "x"),
            ("Com1", "x"),
            ("LPT9.md", "x"),
            ("aux.txt", "x"),
            ("Robot", ""),
            ("Robot", "   "),
            ("Robot", "y" * 501),
        ):
            with self.subTest(note=note[:10], text=text[:10]):
                self.assertNotIn('"saved": true', self.call("notes_append", note=note, text=text))
        self.assertEqual(self.all_files(), [])

    def test_a_full_note_takes_no_more_lines(self):
        path = self.write_note("Robot.md", "x" * plugin.MAX_FILE_BYTES)

        result = self.call("notes_append", note="Robot", text="Más.")

        self.assertNotIn('"saved": true', result)
        self.assertEqual(path.stat().st_size, plugin.MAX_FILE_BYTES)

    def test_the_log_never_holds_the_note_text(self):
        self.call("notes_append", note="Salud", text="Cita con el médico el martes.")

        logged = " ".join(message for _, message in LOGGER.records)
        self.assertNotIn("médico", logged)
        self.assertNotIn("Salud", logged)


class SharedWithSyncTest(NotesTest):
    def test_a_note_is_not_written_while_the_sync_holds_the_notes(self):
        import fcntl

        path = self.write_note("Robot.md", "# Robot\n")
        with open(self.vault / ".git" / "anduril-notes.lock", "w") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            waited = plugin.LOCK_WAIT_SECONDS
            plugin.LOCK_WAIT_SECONDS = 0.2
            try:
                result = self.call("notes_append", note="Robot", text="Nueva.")
            finally:
                plugin.LOCK_WAIT_SECONDS = waited

        self.assertNotIn('"saved": true', result)
        self.assertIn("busy", result)
        self.assertEqual(path.read_text(encoding="utf-8"), "# Robot\n")

    def test_a_note_that_vanishes_during_a_sync_gives_a_clear_answer(self):
        self.write_note("Robot.md", "# Robot\n")
        original = plugin.read_note

        def vanished(path):
            raise FileNotFoundError(path)

        plugin.read_note = vanished
        try:
            for name, kwargs in (("notes_read", {"note": "Robot"}), ("notes_search", {"query": "robot"})):
                with self.subTest(name=name):
                    self.assertIn("could not be read", self.call(name, **kwargs))
        finally:
            plugin.read_note = original


class LinkTest(NotesTest):
    def test_a_link_out_of_the_folder_is_never_followed(self):
        secret = self.base / "secret.md"
        secret.write_text("clave robot 1234", encoding="utf-8")
        self.folder.mkdir()
        (self.folder / "Robot.md").symlink_to(secret)
        (self.folder / "Todo").symlink_to(self.base, target_is_directory=True)

        self.assertNotIn("1234", self.call("notes_search", query="robot"))
        self.assertNotIn("1234", self.call("notes_read", note="Robot"))
        self.assertNotIn("1234", self.call("notes_read", note="Todo/secret"))
        self.assertNotIn('"saved": true', self.call("notes_append", note="Robot", text="x"))
        self.assertEqual(secret.read_text(encoding="utf-8"), "clave robot 1234")


class SearchTest(NotesTest):
    def test_words_match_titles_and_lines_without_accents(self):
        self.write_note("Robot.md", "# Robot\n\n- La barriga usa el ESP32.\n- Otra cosa.\n")
        self.write_note("Cocina.md", "Receta de arepas con queso.\n")
        self.write_note("Ideas/Música.md", "- Probar la cámara.\n")
        (self.folder / ".obsidian").mkdir()
        (self.folder / ".obsidian" / "barriga.md").write_text("barriga oculta", encoding="utf-8")
        (self.folder / "barriga.txt").write_text("barriga en txt", encoding="utf-8")

        result = json.loads(self.call("notes_search", query="Barríga"))

        self.assertEqual([hit["note"] for hit in result["results"]], ["Robot"])
        self.assertEqual(result["results"][0]["lines"], ["- La barriga usa el ESP32."])
        titles = json.loads(self.call("notes_search", query="musica"))
        self.assertEqual([hit["note"] for hit in titles["results"]], ["Ideas/Música"])

    def test_an_empty_query_lists_the_notes(self):
        self.write_note("Robot.md", "x")
        self.write_note("Ideas/Música.md", "y")

        result = json.loads(self.call("notes_search", query=""))

        self.assertEqual(result["notes"], ["Ideas/Música", "Robot"])

    def test_no_folder_yet_means_no_notes(self):
        result = json.loads(self.call("notes_search", query="robot"))

        self.assertEqual(result["results"], [])


class ReadTest(NotesTest):
    def test_a_note_is_read_by_name(self):
        self.write_note("Ideas/Música.md", "# Música\n\n- Probar la cámara.\n")

        result = json.loads(self.call("notes_read", note="ideas/musica"))

        self.assertEqual(result["note"], "Ideas/Música")
        self.assertEqual(result["text"], "# Música\n\n- Probar la cámara.\n")

    def test_a_long_note_keeps_its_start_and_its_newest_lines(self):
        body = "INICIO\n" + "relleno\n" * 2000 + "ULTIMA LINEA\n"
        self.write_note("Robot.md", body)

        text = json.loads(self.call("notes_read", note="Robot"))["text"]

        self.assertLessEqual(len(text), plugin.MAX_READ_CHARS + 40)
        self.assertTrue(text.startswith("INICIO"))
        self.assertTrue(text.endswith("ULTIMA LINEA\n"))

    def test_a_missing_note_lists_the_ones_there_are(self):
        self.write_note("Robot.md", "x")

        result = json.loads(self.call("notes_read", note="Cocina"))

        self.assertEqual(result, {"found": False, "notes": ["Robot"]})


if __name__ == "__main__":
    unittest.main()
