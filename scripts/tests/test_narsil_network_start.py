"""Guard the Anduril belly's network tasks against touching lwIP before the network exists.

The TV, GitHub and calendar modules start from app_main, before Application::Initialize
brings the network stack up. A socket opened then asserts in lwIP ("Invalid mbox")
and the belly boot-loops, so every task they create that reaches the network must
first wait for it, and their Start functions must not use the network themselves.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MODULES = {
    "main/narsil/webos_tv.cc": "StartWebOsTv",
    "main/narsil/github_client.cc": "StartGitHub",
    "main/narsil/calendar_client.cc": "StartCalendar",
}
# Tasks that never touch the network, so they need not wait for it.
NETWORK_FREE_TASKS = {
    "main/narsil/webos_tv.cc": {"MusicLyricsTask"},
}
NETWORK_CALLS = re.compile(
    r"\b(socket|connect|sendto|recv|send|esp_tls_conn_new_sync|Discover|RunDiscover|"
    r"RunOnDevice|RunRefresh|RunPair|RunCommand|SendWake|Connect|PortOpen)\s*\("
)


def strip_comments(source):
    source = re.sub(r"//[^\n]*", "", source)
    return re.sub(r"/\*.*?\*/", "", source, flags=re.DOTALL)


def function_body(source, signature):
    match = re.search(re.escape(signature).replace(r"\(void\*\)", r"\(void\*(?:\s+\w+)?\)"), source)
    if match is None:
        raise AssertionError(f"{signature!r} not found")
    open_brace = match.end() - 1
    depth = 0
    for index in range(open_brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[open_brace + 1 : index]
    raise AssertionError(f"unbalanced braces after {signature!r}")


class NetworkStartOrderTest(unittest.TestCase):
    def test_start_hooks_run_before_the_network_exists(self):
        main = strip_comments((ROOT / "main" / "main.cc").read_text(encoding="utf-8"))
        initialize = main.index("app.Initialize()")
        for start in MODULES.values():
            with self.subTest(start=start):
                self.assertLess(main.index(f"{start}();"), initialize)

    def test_tasks_wait_for_the_network_before_anything_else(self):
        for path, start in MODULES.items():
            source = strip_comments((ROOT / path).read_text(encoding="utf-8"))
            tasks = re.findall(r"xTaskCreate\(\s*(\w+)\s*,", source)
            self.assertTrue(tasks, path)
            for task in tasks:
                if task in NETWORK_FREE_TASKS.get(path, set()):
                    continue
                with self.subTest(path=path, task=task):
                    body = function_body(source, f"void {task}(void*) {{").lstrip()
                    self.assertTrue(body.startswith("NarsilWaitForNetwork();"), body[:80])

    def test_start_functions_do_not_use_the_network(self):
        for path, start in MODULES.items():
            source = strip_comments((ROOT / path).read_text(encoding="utf-8"))
            body = function_body(source, f"void {start}() {{")
            with self.subTest(path=path):
                self.assertIsNone(NETWORK_CALLS.search(body))


if __name__ == "__main__":
    unittest.main()
