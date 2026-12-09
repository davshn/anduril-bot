"""Run the belly's calendar settings (main/narsil/calendar_feeds.cc) on the host.

The owner stores up to three Google calendars on the belly over its USB console, each
with a slot, a color, its secret iCal address and a name. The address is a secret, so
the parser must refuse anything that is not an https address before it reaches NVS.
"""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from datetime import date
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NARSIL = ROOT / "main" / "narsil"

DRIVER = r'''
#include <cstdio>
#include <iostream>
#include <string>

#include "narsil/calendar_feeds.h"

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.rfind("P ", 0) == 0) {
            auto command = calendar_feeds::ParseCommand(line.substr(2));
            char color[8];
            std::snprintf(color, sizeof(color), "%06X",
                          static_cast<unsigned>(command.calendar.color));
            std::cout << static_cast<int>(command.kind) << "\t" << command.slot << "\t"
                      << color << "\t" << command.calendar.url << "\t"
                      << command.calendar.name << "\t" << command.error << "\n";
        } else if (line.rfind("W ", 0) == 0) {
            int year = 0, month = 0;
            std::sscanf(line.c_str() + 2, "%d %d", &year, &month);
            int64_t from = 0, to = 0;
            calendar_feeds::MonthWindow(year, month, &from, &to);
            std::cout << from << "\t" << to << "\n";
        }
    }
    return 0;
}
'''

NONE, QUERY, ERASE, SET, INVALID = range(5)
URL = ("https://calendar.google.com/calendar/ical/owner%40gmail.com/"
       "private-0123456789abcdef0123456789abcdef/basic.ics")


class CalendarFeedsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        if not compiler or shutil.which(compiler[0]) is None:
            raise unittest.SkipTest("requires a host compiler (c++)")
        cls.directory = tempfile.TemporaryDirectory()
        driver = Path(cls.directory.name) / "driver.cc"
        driver.write_text(DRIVER, encoding="utf-8")
        cls.binary = Path(cls.directory.name) / "driver"
        subprocess.run(
            [
                *compiler,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{ROOT / 'main'}",
                str(NARSIL / "calendar_feeds.cc"),
                str(driver),
                "-o",
                str(cls.binary),
            ],
            check=True,
        )

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_lines(self, lines):
        return subprocess.run(
            [str(self.binary)],
            input="".join(line + "\n" for line in lines),
            check=True,
            capture_output=True,
            encoding="utf-8",
        ).stdout.splitlines()

    def parse(self, line):
        kind, slot, color, url, name, error = self.run_lines(["P " + line])[0].split("\t")
        return int(kind), int(slot), color, url, name, error

    def test_stores_a_calendar_in_a_slot(self):
        self.assertEqual(self.parse(f"CALENDAR 1 #3f7fbf {URL} Trabajo"),
                         (SET, 1, "3F7FBF", URL, "Trabajo", ""))
        self.assertEqual(self.parse(f"CALENDAR 3 #E91E63 {URL}   Cumpleaños de la familia  "),
                         (SET, 3, "E91E63", URL, "Cumpleaños de la familia", ""))

    def test_erases_and_lists(self):
        self.assertEqual(self.parse("CALENDAR 2 -")[:2], (ERASE, 2))
        self.assertEqual(self.parse("CALENDAR ?")[0], QUERY)

    def test_ignores_other_console_lines(self):
        for line in ["GHTOKEN ?", "", "calendar 1 -", "CALENDARIO 1 -"]:
            self.assertEqual(self.parse(line)[0], NONE, line)

    def test_refuses_bad_slots_colors_and_names(self):
        for line in [
            "CALENDAR",
            "CALENDAR 0 -",
            "CALENDAR 4 -",
            "CALENDAR x -",
            f"CALENDAR 4 #3F7FBF {URL} Trabajo",
            f"CALENDAR 1 3F7FBF {URL} Trabajo",
            f"CALENDAR 1 #3F7FB {URL} Trabajo",
            f"CALENDAR 1 #3F7FBG {URL} Trabajo",
            f"CALENDAR 1 #3F7FBF {URL}",
            f"CALENDAR 1 #3F7FBF {URL}    ",
            f"CALENDAR 1 #3F7FBF {URL} " + "n" * 33,
            f"CALENDAR 1 #3F7FBF {URL} Tra\x01bajo",
        ]:
            kind, slot, color, url, name, error = self.parse(line)
            self.assertEqual(kind, INVALID, line)
            self.assertNotEqual(error, "", line)
            self.assertEqual((url, name), ("", ""), line)
        self.assertEqual(self.parse(f"CALENDAR 1 #3F7FBF {URL} " + "n" * 32)[0], SET)

    def test_accepts_only_https_addresses(self):
        for url in [
            URL.replace("https://", "http://"),
            "https://",
            "https:///calendar.ics",
            "webcal://calendar.google.com/calendar/ical/x/basic.ics",
            "https://a/" + "a" * 503,
            "ftp://calendar.google.com/basic.ics",
            "https://calendar.google.com",
            "https://user:pass@calendar.google.com/basic.ics",
            "https://?x",
            "https://:443/basic.ics",
            "https://calendar.google.com?x/basic.ics",
        ]:
            kind, _, _, stored, _, error = self.parse(f"CALENDAR 1 #3F7FBF {url} Trabajo")
            self.assertEqual(kind, INVALID, url)
            self.assertNotEqual(error, "", url)
            self.assertNotIn(url, error, "the address is a secret and must not be echoed")
        for url in ["https://a/" + "a" * 502, "https://calendar.google.com/"]:
            self.assertEqual(self.parse(f"CALENDAR 1 #3F7FBF {url} Trabajo")[0], SET, url)

    def test_month_window_is_six_weeks_from_monday(self):
        def seconds(day):
            return (day - date(1970, 1, 1)).days * 86400

        cases = {
            (2026, 12): (date(2026, 11, 30), date(2027, 1, 11)),
            (2027, 2): (date(2027, 2, 1), date(2027, 3, 15)),
            (2026, 3): (date(2026, 2, 23), date(2026, 4, 6)),
            (2027, 1): (date(2026, 12, 28), date(2027, 2, 8)),
        }
        output = self.run_lines([f"W {year} {month}" for year, month in cases])
        for (key, (first, last)), line in zip(cases.items(), output):
            self.assertEqual(line, f"{seconds(first)}\t{seconds(last)}", key)


if __name__ == "__main__":
    unittest.main()
