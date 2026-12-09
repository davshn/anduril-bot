"""Run the belly's calendar view (main/narsil/calendar_view.cc) on the host.

The calendar tab shows a month as six weeks from Monday, with a colored dot for each of
the owner's calendars that has something on a day, and lists a day's events when it is
touched. The voice reads the same day list. Times are the belly's clock: local wall time
counted as seconds since 1970 as if it were UTC.
"""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from datetime import date, datetime, timedelta
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NARSIL = ROOT / "main" / "narsil"

DRIVER = r'''
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "narsil/calendar_view.h"

using calendar_view::Date;

int main() {
    std::vector<calendar_view::Item> items;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        std::string command;
        in >> command;
        if (command == "I") {
            calendar_view::Item item;
            int all_day = 0;
            in >> item.event.start >> item.event.end >> all_day >> item.calendar;
            item.event.all_day = all_day != 0;
            std::getline(in, item.event.summary);
            item.event.summary.erase(0, 1);
            items.push_back(item);
        } else if (command == "M") {
            long long from = 0;
            in >> from;
            for (uint8_t mark : calendar_view::GridMarks(from, items)) {
                std::cout << static_cast<int>(mark) << " ";
            }
            std::cout << "\n";
        } else if (command == "D") {
            Date date;
            in >> date.year >> date.month >> date.day;
            for (const auto& item : calendar_view::OnDay(date, items)) {
                std::cout << item.calendar << "|" << item.event.summary << "|"
                          << calendar_view::TimeOnDay(item, date) << "\n";
            }
            std::cout << "end\n";
        } else if (command == "T") {
            Date date;
            in >> date.year >> date.month >> date.day;
            std::cout << calendar_view::DayTitle(date) << "\n";
        } else if (command == "N") {
            int year = 0, month = 0;
            in >> year >> month;
            std::cout << calendar_view::MonthTitle(year, month) << "\n";
        } else if (command == "C") {
            long long seconds = 0;
            in >> seconds;
            Date date = calendar_view::DateOf(seconds);
            std::cout << date.year << "-" << date.month << "-" << date.day << " "
                      << calendar_view::Weekday(date) << "\n";
        } else if (command == "S") {
            Date date;
            in >> date.year >> date.month >> date.day;
            std::cout << calendar_view::StartOf(date) << "\n";
        } else if (command == "A") {
            Date date;
            int days = 0;
            in >> date.year >> date.month >> date.day >> days;
            Date moved = calendar_view::AddDays(date, days);
            std::cout << moved.year << "-" << moved.month << "-" << moved.day << "\n";
        }
    }
    return 0;
}
'''

EPOCH = datetime(1970, 1, 1)


def at(year, month, day, hour=0, minute=0):
    return int((datetime(year, month, day, hour, minute) - EPOCH).total_seconds())


class CalendarViewTest(unittest.TestCase):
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
                str(NARSIL / "calendar_view.cc"),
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

    def test_dates_round_trip_through_the_belly_clock(self):
        lines, expected = [], []
        day = date(2023, 12, 25)
        while day < date(2029, 1, 8):
            seconds = at(day.year, day.month, day.day, 13, 45)
            lines.append(f"C {seconds}")
            expected.append(f"{day.year}-{day.month}-{day.day} {day.weekday()}")
            lines.append(f"S {day.year} {day.month} {day.day}")
            expected.append(str(at(day.year, day.month, day.day)))
            day += timedelta(days=17)
        self.assertEqual(self.run_lines(lines), expected)

    def test_adds_days_across_months_and_leap_years(self):
        cases = [
            ((2026, 12, 31), 1, (2027, 1, 1)),
            ((2024, 2, 28), 1, (2024, 2, 29)),
            ((2027, 3, 1), -1, (2027, 2, 28)),
            ((2026, 11, 30), 41, (2027, 1, 10)),
            ((2028, 1, 1), -366, (2026, 12, 31)),
        ]
        output = self.run_lines([f"A {y} {m} {d} {n}" for (y, m, d), n, _ in cases])
        self.assertEqual(output, [f"{y}-{m}-{d}" for _, _, (y, m, d) in cases])

    def test_grid_marks_each_calendar_on_its_days(self):
        # December 2026's grid starts on Monday, November 30.
        start = date(2026, 11, 30)
        items = [
            f"I {at(2026, 12, 1, 9)} {at(2026, 12, 1, 10)} 0 0 Reunión",
            f"I {at(2026, 12, 24)} {at(2026, 12, 26)} 1 2 Navidad en familia",
            f"I {at(2026, 12, 31, 23)} {at(2027, 1, 1, 1)} 0 1 Fin de año",
            f"I {at(2026, 12, 2, 22)} {at(2026, 12, 3)} 0 1 Termina a medianoche",
            f"I {at(2026, 12, 5, 10)} {at(2026, 12, 5, 10)} 0 0 Recordatorio",
            f"I {at(2026, 11, 1, 9)} {at(2026, 11, 1, 10)} 0 0 Antes del mes",
            f"I {at(2027, 1, 11, 9)} {at(2027, 1, 11, 10)} 0 0 Después de la cuadrícula",
            f"I {at(2026, 12, 1, 12)} {at(2026, 12, 1, 13)} 0 2 Almuerzo",
        ]
        marks = list(map(int, self.run_lines(items + [f"M {at(2026, 11, 30)}"])[0].split()))
        expected = [0] * 42

        def mark(day, calendar):
            expected[(day - start).days] |= 1 << calendar

        mark(date(2026, 12, 1), 0)
        mark(date(2026, 12, 1), 2)
        mark(date(2026, 12, 24), 2)
        mark(date(2026, 12, 25), 2)
        mark(date(2026, 12, 31), 1)
        mark(date(2027, 1, 1), 1)
        mark(date(2026, 12, 2), 1)
        mark(date(2026, 12, 5), 0)
        self.assertEqual(marks, expected)

    def test_an_event_longer_than_the_grid_marks_every_day(self):
        lines = [
            f"I {at(2026, 10, 1)} {at(2027, 2, 1)} 1 1 Vacaciones",
            f"M {at(2026, 11, 30)}",
        ]
        self.assertEqual(self.run_lines(lines)[0].split(), ["2"] * 42)

    def test_lists_a_day_in_order_with_its_times(self):
        lines = [
            f"I {at(2026, 12, 24, 18)} {at(2026, 12, 24, 22)} 0 0 Cena",
            f"I {at(2026, 12, 24, 8)} {at(2026, 12, 24, 9)} 0 1 Gimnasio",
            f"I {at(2026, 12, 24)} {at(2026, 12, 26)} 1 2 Navidad en familia",
            f"I {at(2026, 12, 24, 8)} {at(2026, 12, 24, 8, 30)} 0 0 Desayuno",
            f"I {at(2026, 12, 23, 9)} {at(2026, 12, 23, 10)} 0 0 Ayer",
            f"I {at(2026, 12, 24, 23)} {at(2026, 12, 25, 1, 30)} 0 1 Misa de gallo",
            f"I {at(2026, 12, 23, 20)} {at(2026, 12, 24, 7, 5)} 0 2 Turno",
            f"I {at(2026, 12, 24, 10)} {at(2026, 12, 24, 10)} 0 0 Llamar a mamá",
            "D 2026 12 24",
            "D 2026 12 25",
        ]
        self.assertEqual(
            self.run_lines(lines),
            [
                "2|Navidad en familia|Todo el día",
                "2|Turno|hasta 07:05",
                "0|Desayuno|08:00 - 08:30",
                "1|Gimnasio|08:00 - 09:00",
                "0|Llamar a mamá|10:00",
                "0|Cena|18:00 - 22:00",
                "1|Misa de gallo|desde 23:00",
                "end",
                "2|Navidad en familia|Todo el día",
                "1|Misa de gallo|hasta 01:30",
                "end",
            ],
        )

    def test_a_timed_event_over_a_whole_day_is_all_day_there(self):
        lines = [
            f"I {at(2026, 12, 6, 15)} {at(2026, 12, 8, 9)} 0 0 Viaje",
            "D 2026 12 7",
        ]
        self.assertEqual(self.run_lines(lines), ["0|Viaje|Todo el día", "end"])

    def test_spanish_titles(self):
        lines = [
            "T 2026 12 8",
            "T 2026 12 9",
            "T 2026 12 12",
            "T 2027 1 3",
            "T 2027 3 1",
            "N 2026 12",
            "N 2027 3",
            "N 2027 9",
        ]
        self.assertEqual(
            self.run_lines(lines),
            [
                "martes 8 de diciembre",
                "miércoles 9 de diciembre",
                "sábado 12 de diciembre",
                "domingo 3 de enero",
                "lunes 1 de marzo",
                "Diciembre 2026",
                "Marzo 2027",
                "Septiembre 2027",
            ],
        )


if __name__ == "__main__":
    unittest.main()
