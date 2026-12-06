"""Run the belly's Colombian holidays (main/narsil/holidays.cc) on the host.

Colombia's holidays follow Ley 51 de 1983 (Ley Emiliani), in force since 1984: some
keep their date, some move to the next Monday, and some hang from Easter. The belly
computes them itself, so the calendar tab and the voice need no holiday API.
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
#include <iostream>
#include <sstream>
#include <string>

#include "narsil/holidays.h"

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        std::string command;
        int year = 0, month = 0, day = 0;
        in >> command >> year >> month >> day;
        if (command == "Y") {
            for (const auto& holiday : holidays::ForYear(year)) {
                std::cout << year << "-" << holiday.month << "-" << holiday.day << "\t"
                          << holiday.name << "\n";
            }
            std::cout << "end\n";
        } else if (command == "E") {
            int easter_month = 0, easter_day = 0;
            holidays::Easter(year, &easter_month, &easter_day);
            std::cout << year << "-" << easter_month << "-" << easter_day << "\n";
        } else if (command == "O") {
            std::string names;
            for (const char* name : holidays::On(year, month, day)) {
                names += names.empty() ? name : std::string("|") + name;
            }
            std::cout << names << "\n";
        }
    }
    return 0;
}
'''


def run_driver(lines):
    compiler = shlex.split(os.environ.get("CXX", "c++"))
    if not compiler or shutil.which(compiler[0]) is None:
        raise unittest.SkipTest("requires a host compiler (c++)")
    with tempfile.TemporaryDirectory() as directory:
        driver = Path(directory) / "driver.cc"
        driver.write_text(DRIVER, encoding="utf-8")
        binary = Path(directory) / "driver"
        subprocess.run(
            [
                *compiler,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{ROOT / 'main'}",
                str(NARSIL / "holidays.cc"),
                str(driver),
                "-o",
                str(binary),
            ],
            check=True,
        )
        return subprocess.run(
            [str(binary)],
            input="".join(" ".join(str(field) for field in line) + "\n" for line in lines),
            check=True,
            capture_output=True,
            encoding="utf-8",
        ).stdout.splitlines()


def years(*wanted):
    output = run_driver([("Y", year) for year in wanted])
    result, current = [], []
    for line in output:
        if line == "end":
            result.append(current)
            current = []
        else:
            day, name = line.split("\t")
            current.append((date(*map(int, day.split("-"))), name))
    return result


def year(wanted):
    return years(wanted)[0]


def on(year_, month, day):
    line = run_driver([("O", year_, month, day)])[0]
    return line.split("|") if line else []


HOLIDAYS_2026 = [
    (date(2026, 1, 1), "Año Nuevo"),
    (date(2026, 1, 12), "Día de los Reyes Magos"),
    (date(2026, 3, 23), "Día de San José"),
    (date(2026, 4, 2), "Jueves Santo"),
    (date(2026, 4, 3), "Viernes Santo"),
    (date(2026, 5, 1), "Día del Trabajo"),
    (date(2026, 5, 18), "Ascensión del Señor"),
    (date(2026, 6, 8), "Corpus Christi"),
    (date(2026, 6, 15), "Sagrado Corazón de Jesús"),
    (date(2026, 6, 29), "San Pedro y San Pablo"),
    (date(2026, 7, 20), "Día de la Independencia"),
    (date(2026, 8, 7), "Batalla de Boyacá"),
    (date(2026, 8, 17), "Asunción de la Virgen"),
    (date(2026, 10, 12), "Día de la Raza"),
    (date(2026, 11, 2), "Todos los Santos"),
    (date(2026, 11, 16), "Independencia de Cartagena"),
    (date(2026, 12, 8), "Inmaculada Concepción"),
    (date(2026, 12, 25), "Navidad"),
]

HOLIDAYS_2025 = [
    (date(2025, 1, 1), "Año Nuevo"),
    (date(2025, 1, 6), "Día de los Reyes Magos"),
    (date(2025, 3, 24), "Día de San José"),
    (date(2025, 4, 17), "Jueves Santo"),
    (date(2025, 4, 18), "Viernes Santo"),
    (date(2025, 5, 1), "Día del Trabajo"),
    (date(2025, 6, 2), "Ascensión del Señor"),
    (date(2025, 6, 23), "Corpus Christi"),
    (date(2025, 6, 30), "Sagrado Corazón de Jesús"),
    (date(2025, 6, 30), "San Pedro y San Pablo"),
    (date(2025, 7, 20), "Día de la Independencia"),
    (date(2025, 8, 7), "Batalla de Boyacá"),
    (date(2025, 8, 18), "Asunción de la Virgen"),
    (date(2025, 10, 13), "Día de la Raza"),
    (date(2025, 11, 3), "Todos los Santos"),
    (date(2025, 11, 17), "Independencia de Cartagena"),
    (date(2025, 12, 8), "Inmaculada Concepción"),
    (date(2025, 12, 25), "Navidad"),
]

MOVED_TO_MONDAY = {
    "Día de los Reyes Magos",
    "Día de San José",
    "Ascensión del Señor",
    "Corpus Christi",
    "Sagrado Corazón de Jesús",
    "San Pedro y San Pablo",
    "Asunción de la Virgen",
    "Día de la Raza",
    "Todos los Santos",
    "Independencia de Cartagena",
}


class HolidaysTest(unittest.TestCase):
    def test_2026_has_the_official_eighteen_holidays(self):
        self.assertEqual(year(2026), HOLIDAYS_2026)

    def test_2025_moves_dates_to_monday_and_keeps_the_fixed_ones(self):
        # 29 June 2025 was a Sunday: San Pedro moved to Monday 30, the same day as the
        # Sagrado Corazón. 20 July was a Sunday too, and stays there.
        self.assertEqual(year(2025), HOLIDAYS_2025)

    def test_easter_sunday_matches_known_dates(self):
        output = run_driver([("E", y) for y in (2024, 2025, 2026, 2027, 2038, 2285)])
        self.assertEqual(
            output,
            ["2024-3-31", "2025-4-20", "2026-4-5", "2027-3-28", "2038-4-25", "2285-3-22"],
        )

    def test_a_day_gives_its_holiday_names(self):
        self.assertEqual(on(2026, 12, 8), ["Inmaculada Concepción"])
        self.assertEqual(on(2026, 12, 9), [])
        self.assertEqual(on(2025, 6, 30), ["Sagrado Corazón de Jesús", "San Pedro y San Pablo"])

    def test_before_the_ley_emiliani_there_are_none(self):
        self.assertEqual(year(1983), [])
        self.assertEqual(on(1983, 1, 1), [])
        self.assertEqual(len(year(1984)), 18)

    def test_every_year_has_eighteen_in_order_and_moved_ones_on_monday(self):
        for wanted, holidays in zip(range(1984, 2101), years(*range(1984, 2101))):
            with self.subTest(year=wanted):
                self.assertEqual(len(holidays), 18)
                self.assertEqual(holidays, sorted(holidays, key=lambda item: item[0]))
                for day, name in holidays:
                    self.assertEqual(day.year, wanted)
                    if name in MOVED_TO_MONDAY:
                        self.assertEqual(day.weekday(), 0, name)


if __name__ == "__main__":
    unittest.main()
