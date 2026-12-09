"""Run the belly's calendar voice answers (main/narsil/calendar_voice.cc) on the host.

Anduril answers "¿qué tengo hoy?" or "¿el lunes es festivo?" with a belly tool. The model
passes the day as the owner said it and the belly works out the date on its own clock, as the
alarms do, so a model that does not know today's date cannot pick the wrong day.
"""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NARSIL = ROOT / "main" / "narsil"

DRIVER = r'''
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "narsil/calendar_voice.h"

using calendar_view::Date;

int main() {
    std::vector<calendar_view::Item> items;
    std::vector<std::string> names;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        std::string command;
        in >> command;
        if (command == "P") {
            Date today;
            in >> today.year >> today.month >> today.day;
            std::string text;
            std::getline(in, text);
            if (!text.empty()) {
                text.erase(0, 1);
            }
            Date date;
            if (calendar_voice::ParseDay(text, today, &date)) {
                std::cout << date.year << "-" << date.month << "-" << date.day << "\n";
            } else {
                std::cout << "invalid\n";
            }
        } else if (command == "N") {
            std::string name;
            std::getline(in, name);
            names.push_back(name.substr(1));
        } else if (command == "I") {
            calendar_view::Item item;
            int all_day = 0;
            in >> item.event.start >> item.event.end >> all_day >> item.calendar;
            item.event.all_day = all_day != 0;
            std::getline(in, item.event.summary);
            item.event.summary.erase(0, 1);
            items.push_back(item);
        } else if (command == "A" || command == "U") {
            Date date;
            in >> date.year >> date.month >> date.day;
            std::cout << calendar_voice::DayAnswer(date, items, names, command == "A") << "\n";
        }
    }
    return 0;
}
'''

EPOCH = datetime(1970, 1, 1)


def at(year, month, day, hour=0, minute=0):
    return int((datetime(year, month, day, hour, minute) - EPOCH).total_seconds())


class CalendarVoiceTest(unittest.TestCase):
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
                str(NARSIL / "calendar_voice.cc"),
                str(NARSIL / "calendar_view.cc"),
                str(NARSIL / "holidays.cc"),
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

    def parse(self, cases, today="2026 12 7"):
        output = self.run_lines([f"P {today} {text}" for text, _ in cases])
        for (text, expected), got in zip(cases, output):
            self.assertEqual(got, expected, f"{text!r} from {today}")

    def test_reads_relative_days(self):
        # Monday, December 7, 2026.
        self.parse([
            ("", "2026-12-7"),
            ("hoy", "2026-12-7"),
            ("Hoy", "2026-12-7"),
            ("mañana", "2026-12-8"),
            ("manana", "2026-12-8"),
            ("MAÑANA", "2026-12-8"),
            ("¿mañana?", "2026-12-8"),
            ("pasado mañana", "2026-12-9"),
            ("ayer", "2026-12-6"),
            ("anteayer", "2026-12-5"),
            ("antier", "2026-12-5"),
        ])

    def test_reads_weekdays(self):
        self.parse([
            ("lunes", "2026-12-7"),
            ("el lunes", "2026-12-7"),
            ("el próximo lunes", "2026-12-14"),
            ("proximo lunes", "2026-12-14"),
            ("el lunes que viene", "2026-12-14"),
            ("el martes", "2026-12-8"),
            ("miércoles", "2026-12-9"),
            ("miercoles", "2026-12-9"),
            ("el sábado", "2026-12-12"),
            ("este domingo", "2026-12-13"),
            ("el viernes que viene", "2026-12-11"),
            ("el próximo viernes", "2026-12-11"),
        ])

    def test_reads_days_of_the_month(self):
        self.parse([
            ("el 8", "2026-12-8"),
            ("el 7", "2026-12-7"),
            ("el 3", "2027-1-3"),
            ("31", "2026-12-31"),
            ("el lunes 14", "2026-12-14"),
        ])
        self.parse([("el 31", "2027-3-31"), ("el 30", "2027-3-30"), ("el 28", "2027-2-28")],
                   today="2027 2 5")

    def test_reads_dates(self):
        self.parse([
            ("8 de diciembre", "2026-12-8"),
            ("el 7 de diciembre", "2026-12-7"),
            ("6 de diciembre", "2027-12-6"),
            ("1 de enero", "2027-1-1"),
            ("1º de enero", "2027-1-1"),
            ("el lunes 14 de diciembre", "2026-12-14"),
            ("25 de diciembre de 2027", "2027-12-25"),
            ("29 de febrero", "2028-2-29"),
            ("2026-12-25", "2026-12-25"),
            ("12 de octubre del 2026", "2026-10-12"),
        ])

    def test_ignores_the_time_of_day(self):
        self.parse([
            ("el día 8", "2026-12-8"),
            ("mañana en la tarde", "2026-12-8"),
            ("el lunes por la mañana", "2026-12-7"),
            ("pasado mañana a las 3", "2026-12-9"),
            ("hoy en la noche", "2026-12-7"),
            ("el viernes 11 de diciembre por la noche", "2026-12-11"),
            ("en la tarde", "2026-12-7"),
        ])

    def test_refuses_what_it_cannot_read(self):
        self.parse([
            ("la próxima semana", "invalid"),
            ("foo", "invalid"),
            ("32 de diciembre", "invalid"),
            ("0", "invalid"),
            ("8 de diciembr", "invalid"),
            ("2026-02-30", "invalid"),
            ("30 de febrero", "invalid"),
            ("lunes martes", "invalid"),
            ("mañana lunes", "invalid"),
        ])

    def test_refuses_a_weekday_that_does_not_match_the_date(self):
        # The 14th of December 2026 is a Monday: a different weekday is asked again, not guessed.
        self.parse([
            ("el martes 14", "invalid"),
            ("el martes 14 de diciembre", "invalid"),
            ("domingo 25 de diciembre de 2027", "invalid"),
            ("el lunes 14", "2026-12-14"),
            ("sábado 25 de diciembre de 2027", "2027-12-25"),
        ])

    def answers(self, lines):
        base = [
            "N Trabajo",
            "N Personal",
            f"I {at(2026, 12, 8, 9)} {at(2026, 12, 8, 10)} 0 0 Reunión",
            f"I {at(2026, 12, 8)} {at(2026, 12, 9)} 1 1 Cumpleaños de Ana",
            f"I {at(2026, 12, 9, 15)} {at(2026, 12, 9, 16)} 0 0 Dentista",
            f"I {at(2026, 12, 11, 20)} {at(2026, 12, 11, 21)} 0 5 ",
        ]
        return self.run_lines(base + lines)

    def test_answers_a_holiday_with_events(self):
        self.assertEqual(
            self.answers(["A 2026 12 8"]),
            [
                "martes 8 de diciembre de 2026. Es festivo: Inmaculada Concepción. Tienes 2 "
                "eventos: todo el día, Cumpleaños de Ana (Personal); 09:00 - 10:00, Reunión "
                "(Trabajo)."
            ],
        )

    def test_answers_ordinary_days(self):
        self.assertEqual(
            self.answers(["A 2026 12 9", "A 2026 12 10", "A 2026 12 11"]),
            [
                "miércoles 9 de diciembre de 2026. No es festivo. Tienes 1 evento: "
                "15:00 - 16:00, Dentista (Trabajo).",
                "jueves 10 de diciembre de 2026. No es festivo. No tienes eventos.",
                "viernes 11 de diciembre de 2026. No es festivo. Tienes 1 evento: "
                "20:00 - 21:00, (sin título).",
            ],
        )

    def test_says_when_the_events_are_not_loaded(self):
        self.assertEqual(
            self.answers(["U 2026 12 8", "U 2025 6 30"]),
            [
                "martes 8 de diciembre de 2026. Es festivo: Inmaculada Concepción. No tengo "
                "descargados tus eventos de ese día.",
                "lunes 30 de junio de 2025. Es festivo: Sagrado Corazón de Jesús, San Pedro y San "
                "Pablo. No tengo descargados tus eventos de ese día.",
            ],
        )

    def test_says_when_no_calendar_is_connected(self):
        # Without calendars the belly checked nothing, so it never says the day is free.
        self.assertEqual(
            self.run_lines(["A 2026 12 10", "N ", "A 2026 12 8"]),
            [
                "jueves 10 de diciembre de 2026. No es festivo. No hay calendarios conectados "
                "a la barriga.",
                "martes 8 de diciembre de 2026. Es festivo: Inmaculada Concepción. No hay "
                "calendarios conectados a la barriga.",
            ],
        )

    def test_says_at_most_ten_events(self):
        lines = ["N Trabajo"]
        for hour in range(7, 20):
            lines.append(f"I {at(2026, 12, 10, hour)} {at(2026, 12, 10, hour, 30)} 0 0 E{hour}")
        answer = self.run_lines(lines + ["A 2026 12 10"])[0]
        self.assertIn("Tienes 13 eventos: 07:00 - 07:30, E7 (Trabajo);", answer)
        self.assertIn("16:00 - 16:30, E16 (Trabajo); y 3 más.", answer)
        self.assertNotIn("E17", answer)


if __name__ == "__main__":
    unittest.main()
