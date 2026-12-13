"""Run the belly's alarm schedule (main/narsil/alarm_schedule.cc) on the host.

The belly's clock holds local wall time: at boot `main/ota.cc` adds the server's
`timezone_offset` (UTC-5 for Colombia) to the UTC timestamp and leaves `TZ` unset, so
`time()` counts seconds as if that wall time were UTC. The schedule reads it that way,
with no time zone database. These tests build every "now" with `calendar.timegm`
from the wall time the owner sees on the belly's status bar.
"""

import calendar
import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NARSIL = ROOT / "main" / "narsil"

DRIVER = r'''
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "narsil/alarm_schedule.h"

static std::vector<std::string> Fields(const std::string& line) {
    std::vector<std::string> fields;
    std::stringstream stream(line);
    std::string field;
    while (std::getline(stream, field, '\t')) {
        fields.push_back(field);
    }
    return fields;
}

static alarms::Alarm Make(const std::vector<std::string>& f, size_t at) {
    alarms::Alarm alarm;
    alarm.id = std::stoi(f[at]);
    alarm.hour = std::stoi(f[at + 1]);
    alarm.minute = std::stoi(f[at + 2]);
    alarms::ParseRepeat(f[at + 3], &alarm.repeat);
    alarm.next = std::stoll(f[at + 4]);
    alarm.tv = f[at + 5] == "1";
    alarm.request = f[at + 6];
    return alarm;
}

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        auto f = Fields(line);
        const std::string& op = f[0];
        if (op == "R") {
            alarms::SetRequest request;
            int64_t now = std::stoll(f[1]);
            request.hour = std::stoi(f[2]);
            request.minute = std::stoi(f[3]);
            request.in_minutes = std::stoi(f[4]);
            request.period = f[5];
            request.day = f[6];
            request.repeat = f[7];
            request.tv = f[8] == "1";
            request.request = f[9];
            std::vector<alarms::Alarm> list;
            for (int i = 0; i < std::stoi(f[10]); i++) {
                alarms::Alarm other;
                other.id = i + 1;
                other.next = now + 3600;
                other.request = "x";
                list.push_back(other);
            }
            auto result = alarms::Add(list, request, now);
            if (!result.error.empty()) {
                std::cout << "error\t" << result.error << "\n";
            } else {
                const auto& alarm = list.back();
                std::cout << alarm.id << "\t" << alarm.next << "\t" << alarm.hour << "\t"
                          << alarm.minute << "\t" << alarms::RepeatName(alarm.repeat) << "\t"
                          << (alarm.tv ? 1 : 0) << "\t" << result.text << "\n";
            }
        } else if (op == "D") {
            auto alarm = Make(f, 2);
            auto due = alarms::CheckDue(alarm, std::stoll(f[1]));
            const char* action = due.action == alarms::DueAction::kFire   ? "fire"
                                 : due.action == alarms::DueAction::kSkip ? "skip"
                                                                          : "wait";
            std::cout << action << "\t" << due.next << "\n";
        } else if (op == "S") {
            std::vector<alarms::Alarm> list = {Make(f, 1), Make(f, 8)};
            auto text = alarms::Serialize(list);
            auto back = alarms::Parse(text);
            std::cout << back.size();
            for (const auto& alarm : back) {
                std::cout << "\t" << alarm.id << "|" << alarm.hour << "|" << alarm.minute << "|"
                          << alarms::RepeatName(alarm.repeat) << "|" << alarm.next << "|"
                          << (alarm.tv ? 1 : 0) << "|" << alarm.request;
            }
            std::cout << "\n";
        } else if (op == "P") {
            auto back = alarms::Parse(f.size() > 1 ? f[1] : "");
            std::cout << back.size() << "\n";
        } else if (op == "L") {
            int64_t now = std::stoll(f[1]);
            std::vector<alarms::Alarm> list;
            for (size_t at = 2; at + 6 < f.size(); at += 7) {
                list.push_back(Make(f, at));
            }
            std::cout << alarms::ListText(list, now) << "\t";
            const auto* next = alarms::Next(list);
            std::cout << (next ? alarms::ShortLabel(*next, now) : std::string("-")) << "\n";
        } else if (op == "C") {
            std::vector<alarms::Alarm> list;
            for (int i = 1; i <= 3; i++) {
                alarms::Alarm alarm;
                alarm.id = i;
                alarm.request = "x";
                list.push_back(alarm);
            }
            auto text = alarms::Cancel(list, std::stoi(f[1]));
            std::cout << list.size() << "\t" << text << "\n";
        } else if (op == "F") {
            std::cout << alarms::kFireSource << "\n";
        } else if (op == "K") {
            std::cout << (alarms::ClockKnown(std::stoll(f[1])) ? 1 : 0) << "\n";
        }
    }
    return 0;
}
'''


def wall(year, month, day, hour=0, minute=0, second=0):
    return calendar.timegm((year, month, day, hour, minute, second))


# Thursday 3 December 2026; the 4th is a Friday, the 5th a Saturday, the 7th a Monday.
THU = (2026, 12, 3)


def thu(hour, minute=0, second=0):
    return wall(*THU, hour, minute, second)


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
                str(NARSIL / "alarm_schedule.cc"),
                str(driver),
                "-o",
                str(binary),
            ],
            check=True,
        )
        output = subprocess.run(
            [str(binary)],
            input="".join("\t".join(str(field) for field in line) + "\n" for line in lines),
            check=True,
            capture_output=True,
            encoding="utf-8",
        ).stdout
    return [line.split("\t") for line in output.splitlines()]


def resolve(now, hour=-1, minute=0, in_minutes=0, period="", day="", repeat="", tv=0,
            request="prende la luz", existing=0):
    return run_driver([("R", now, hour, minute, in_minutes, period, day, repeat, tv, request,
                        existing)])[0]


class BellyClockTest(unittest.TestCase):
    def test_wall_time_is_the_utc_timestamp_plus_the_server_offset(self):
        # What main/ota.cc does with the OTA answer, with timezone_offset -5 (in hours,
        # sent to the belly as -300 minutes): 21:00 UTC is 16:00 on the belly.
        utc = datetime(2026, 12, 3, 21, 0, tzinfo=timezone.utc)
        timestamp_ms = int(utc.timestamp() * 1000)
        belly_seconds = (timestamp_ms + (-5 * 60) * 60 * 1000) // 1000
        self.assertEqual(belly_seconds, thu(16))
        self.assertEqual(resolve(belly_seconds, hour=17)[1], str(thu(17)))

    def test_unknown_clock_is_refused(self):
        results = run_driver([("K", 1000), ("K", wall(2025, 1, 1)), ("K", thu(6))])
        self.assertEqual([r[0] for r in results], ["0", "1", "1"])
        self.assertEqual(
            resolve(1000, hour=7),
            ["error", "Todavía no sé la hora; inténtalo en un momento."],
        )


class ResolveTest(unittest.TestCase):
    def test_hour_without_period_takes_the_next_of_morning_and_evening(self):
        self.assertEqual(resolve(thu(6), hour=7)[1], str(thu(7)))
        self.assertEqual(resolve(thu(8), hour=7)[1], str(thu(19)))
        self.assertEqual(resolve(thu(20), hour=7)[1], str(wall(2026, 12, 4, 7)))

    def test_period_fixes_the_half_of_the_day(self):
        self.assertEqual(resolve(thu(6), hour=7, period="pm")[1], str(thu(19)))
        self.assertEqual(resolve(thu(8), hour=7, period="am")[1], str(wall(2026, 12, 4, 7)))
        self.assertEqual(resolve(thu(8), hour=12, period="am")[1], str(wall(2026, 12, 4, 0)))
        self.assertEqual(resolve(thu(8), hour=12, period="pm")[1], str(thu(12)))
        self.assertEqual(resolve(thu(8), hour=19, period="pm")[1], str(thu(19)))

    def test_twenty_four_hour_values_are_taken_as_said(self):
        self.assertEqual(resolve(thu(6), hour=0, minute=30)[1], str(wall(2026, 12, 4, 0, 30)))
        self.assertEqual(resolve(thu(6), hour=18, minute=45)[1], str(thu(18, 45)))

    def test_minutes_from_now_cross_midnight(self):
        self.assertEqual(
            resolve(thu(23, 50), in_minutes=20)[1:4],
            [str(wall(2026, 12, 4, 0, 10)), "0", "10"],
        )

    def test_tomorrow_and_today(self):
        self.assertEqual(resolve(thu(6), hour=7, day="mañana")[1], str(wall(2026, 12, 4, 7)))
        self.assertEqual(resolve(thu(6), hour=7, day="tomorrow")[1], str(wall(2026, 12, 4, 7)))
        self.assertEqual(resolve(thu(8), hour=7, period="pm", day="hoy")[1], str(thu(19)))
        self.assertEqual(
            resolve(thu(20), hour=7, period="am", day="hoy"),
            ["error", "Esa hora ya pasó hoy."],
        )

    def test_weekday_is_the_next_one_after_today(self):
        self.assertEqual(resolve(thu(6), hour=9, day="sábado")[1], str(wall(2026, 12, 5, 9)))
        self.assertEqual(resolve(thu(6), hour=9, day="sabado")[1], str(wall(2026, 12, 5, 9)))
        self.assertEqual(resolve(thu(6), hour=9, day="jueves")[1], str(wall(2026, 12, 10, 9)))
        self.assertEqual(resolve(thu(6), hour=9, day="monday")[1], str(wall(2026, 12, 7, 9)))

    def test_repeating_alarms_start_on_an_allowed_day(self):
        self.assertEqual(resolve(thu(8), hour=7, period="am", repeat="daily")[1:5],
                         [str(wall(2026, 12, 4, 7)), "7", "0", "daily"])
        friday_night = wall(2026, 12, 4, 22)
        self.assertEqual(resolve(friday_night, hour=7, period="am", repeat="weekdays")[1],
                         str(wall(2026, 12, 7, 7)))
        self.assertEqual(resolve(thu(6), hour=9, repeat="weekends")[1], str(wall(2026, 12, 5, 9)))

    def test_answer_says_when_in_spanish_from_the_belly_clock(self):
        self.assertEqual(
            resolve(thu(22, 48), hour=7, period="am", tv=1, request="prende la tele y pon Despacito"),
            ["1", str(wall(2026, 12, 4, 7)), "7", "0", "once", "1",
             'Alarma 1: mañana a las 07:00 (en 8 h 12 min), "prende la tele y pon Despacito". '
             "Son las 22:48."],
        )
        self.assertEqual(
            resolve(thu(6, 55), hour=7)[6],
            'Alarma 1: hoy a las 07:00 (en 5 min), "prende la luz". Son las 06:55.',
        )
        self.assertEqual(
            resolve(thu(6), hour=9, repeat="weekdays")[6],
            'Alarma 1: de lunes a viernes a las 09:00, la próxima hoy (en 3 h), "prende la luz". '
            "Son las 06:00.",
        )
        self.assertEqual(
            resolve(thu(6), hour=9, day="sábado")[6],
            'Alarma 1: el sábado a las 09:00 (en 2 días 3 h), "prende la luz". Son las 06:00.',
        )

    def test_invalid_requests_are_explained(self):
        cases = [
            (dict(hour=25), "La hora debe ir de 0 a 23."),
            (dict(hour=7, minute=60), "Los minutos deben ir de 0 a 59."),
            (dict(hour=15, period="am"), "Las 15 no pueden ser de la mañana."),
            (dict(), "Dime a qué hora o en cuántos minutos."),
            (dict(hour=7, in_minutes=5), "Dime una hora o unos minutos, no ambos."),
            (dict(in_minutes=1441), "Los minutos deben ir de 1 a 1440."),
            (dict(in_minutes=5, repeat="daily"), "Para repetirla dime la hora."),
            (dict(hour=7, repeat="hourly"), "Repetición desconocida: hourly."),
            (dict(hour=7, day="pronto"), "Día desconocido: pronto."),
            (dict(hour=7, request="  "), "Falta qué hacer cuando suene."),
            (dict(hour=7, request="x" * 161), "La acción es muy larga; dímela más corta."),
            (dict(hour=7, existing=8), "Ya hay 8 alarmas; cancela una primero."),
        ]
        for arguments, message in cases:
            with self.subTest(arguments=arguments):
                self.assertEqual(resolve(thu(6), **arguments), ["error", message])

    def test_a_request_that_says_nothing_to_do_is_refused(self):
        # A sentence split in two by voice detection set an alarm whose request was "Alarma".
        for request in (
            "Alarma",
            "alarma.",
            "una alarma",
            "Pon una alarma en 5 minutos",
            "alarma a las 7",
            "¡Alarma!",
        ):
            with self.subTest(request=request):
                self.assertEqual(
                    resolve(thu(6), hour=7, request=request),
                    ["error", "Falta qué hacer cuando suene."],
                )

    def test_a_request_with_something_to_do_is_kept(self):
        for request in ("prende la luz", "despiértame", "pon música de rock", "la alarma de la luz"):
            with self.subTest(request=request):
                self.assertEqual(resolve(thu(6), hour=7, request=request)[0], "1")

    def test_ids_reuse_the_smallest_free_number(self):
        self.assertEqual(resolve(thu(6), hour=7, existing=3)[0], "4")


def alarm_fields(id, hour, minute, repeat, next, tv=0, request="prende la luz"):
    return (id, hour, minute, repeat, next, tv, request)


class DueTest(unittest.TestCase):
    def due(self, now, **alarm):
        return run_driver([("D", now, *alarm_fields(**alarm))])[0]

    def test_waits_until_the_moment(self):
        self.assertEqual(self.due(thu(6, 59, 59), id=1, hour=7, minute=0, repeat="once",
                                  next=thu(7)), ["wait", str(thu(7))])

    def test_one_shot_fires_once(self):
        self.assertEqual(self.due(thu(7), id=1, hour=7, minute=0, repeat="once", next=thu(7)),
                         ["fire", "0"])

    def test_daily_rolls_to_tomorrow(self):
        self.assertEqual(self.due(thu(7, 0, 1), id=1, hour=7, minute=0, repeat="daily",
                                  next=thu(7)), ["fire", str(wall(2026, 12, 4, 7))])

    def test_weekdays_roll_from_friday_to_monday(self):
        friday = wall(2026, 12, 4, 7)
        self.assertEqual(self.due(friday, id=1, hour=7, minute=0, repeat="weekdays", next=friday),
                         ["fire", str(wall(2026, 12, 7, 7))])

    def test_weekends_roll_from_sunday_to_saturday(self):
        sunday = wall(2026, 12, 6, 9)
        self.assertEqual(self.due(sunday, id=1, hour=9, minute=0, repeat="weekends", next=sunday),
                         ["fire", str(wall(2026, 12, 12, 9))])

    def test_up_to_ten_minutes_late_still_fires(self):
        self.assertEqual(self.due(thu(7, 10), id=1, hour=7, minute=0, repeat="once", next=thu(7)),
                         ["fire", "0"])

    def test_later_is_skipped(self):
        self.assertEqual(self.due(thu(7, 10, 1), id=1, hour=7, minute=0, repeat="once",
                                  next=thu(7)), ["skip", "0"])
        self.assertEqual(self.due(thu(9), id=1, hour=7, minute=0, repeat="daily", next=thu(7)),
                         ["skip", str(wall(2026, 12, 4, 7))])


class StorageTest(unittest.TestCase):
    def test_round_trip_keeps_every_field(self):
        first = alarm_fields(2, 7, 5, "weekdays", thu(7, 5), 1,
                             'pon "Mañana" de Café | y sube el volumen')
        second = alarm_fields(5, 19, 0, "once", thu(19), 0, "apaga la luz")
        result = run_driver([("S", *first, *second)])[0]
        self.assertEqual(result, [
            "2",
            '2|7|5|weekdays|%d|1|pon "Mañana" de Café | y sube el volumen' % thu(7, 5),
            "5|19|0|once|%d|0|apaga la luz" % thu(19),
        ])

    def test_damaged_text_loads_nothing_broken(self):
        results = run_driver([("P", ""), ("P", "garbage"), ("P", "1|7|0|weird|5|0|x"),
                              ("P", "1|25|0|once|5|0|x")])
        self.assertEqual([r[0] for r in results], ["0", "0", "0", "0"])


class ListAndCancelTest(unittest.TestCase):
    def test_list_starts_with_the_belly_time(self):
        later = alarm_fields(3, 7, 0, "daily", wall(2026, 12, 4, 7), 1, "prende la tele")
        sooner = alarm_fields(1, 19, 30, "once", thu(19, 30), 0, "apaga la luz")
        result = run_driver([("L", thu(16, 5), *later, *sooner)])[0]
        self.assertEqual(result, [
            "Son las 16:05 del jueves 3 de diciembre. "
            'Alarma 1: hoy a las 19:30 (en 3 h 25 min), "apaga la luz". '
            'Alarma 3: todos los días a las 07:00, la próxima mañana (en 14 h 55 min), '
            '"prende la tele".',
            "Hoy 19:30 · apaga la luz",
        ])

    def test_empty_list(self):
        self.assertEqual(run_driver([("L", thu(16, 5))])[0],
                         ["Son las 16:05 del jueves 3 de diciembre. No hay alarmas.", "-"])

    def test_cancel_one_or_all(self):
        results = run_driver([("C", 2), ("C", 0), ("C", 7)])
        self.assertEqual(results, [
            ["2", "Alarma 2 cancelada."],
            ["0", "Alarmas canceladas: 3."],
            ["3", "No hay alarma 7."],
        ])

    def test_fired_request_names_the_alarm_as_its_source(self):
        self.assertEqual(run_driver([("F",)])[0], ["alarm"])
        fire = (ROOT / "main" / "narsil" / "alarms.cc").read_text(encoding="utf-8")
        self.assertIn("app.InvokeText(alarm.request, alarms::kFireSource);", fire)

    def test_the_request_is_sent_without_a_text_prefix(self):
        for name in ("alarms.cc", "alarm_schedule.cc"):
            source = (ROOT / "main" / "narsil" / name).read_text(encoding="utf-8")
            self.assertNotIn('"Alarma: " +', source)

    def test_the_source_travels_as_its_own_field_only_when_given(self):
        protocol = (ROOT / "main" / "protocols" / "protocol.cc").read_text(encoding="utf-8")
        body = protocol[protocol.index("void Protocol::SendWakeWordDetected("):]
        body = body[: body.index("\n}\n")]
        self.assertIn('cJSON_AddStringToObject(root, "text", wake_word.c_str());', body)
        self.assertRegex(
            body, r'if \(!source\.empty\(\)\) \{\s+cJSON_AddStringToObject\(root, "source", source\.c_str\(\)\);'
        )
        application = (ROOT / "main" / "application.cc").read_text(encoding="utf-8")
        self.assertIn("protocol_->SendWakeWordDetected(text, pending_text_source_);", application)


if __name__ == "__main__":
    unittest.main()
