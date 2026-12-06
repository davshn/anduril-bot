"""Run the belly's iCal reader (main/narsil/ical.cc) on the host.

The calendar tab reads each Google Calendar through its secret iCal address. These
tests feed the reader calendars shaped like Google's and check the events it keeps
for one window, in the belly's clock: local wall time counted as if it were UTC,
built here with `calendar.timegm`. The belly's offset is UTC-5 (Colombia).
"""

import calendar
import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from datetime import date, timedelta
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NARSIL = ROOT / "main" / "narsil"

DRIVER = r'''
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <string>

#include "narsil/ical.h"

int main(int argc, char** argv) {
    if (argc != 5) return 2;
    long long from = std::atoll(argv[1]);
    long long to = std::atoll(argv[2]);
    int offset = std::atoi(argv[3]);
    size_t chunk = std::strtoul(argv[4], nullptr, 10);
    std::string text((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
    if (chunk == 0) chunk = std::max<size_t>(1, text.size());
    ical::Reader reader(from, to, offset);
    for (size_t at = 0; at < text.size(); at += chunk) {
        reader.Feed(text.data() + at, std::min(chunk, text.size() - at));
    }
    ical::Result result = reader.Finish();
    std::cout << "ok=" << result.ok << "\n";
    for (const ical::Event& event : result.events) {
        std::cout << event.start << "\t" << event.end << "\t" << event.all_day << "\t"
                  << event.summary << "\n";
    }
    return 0;
}
'''

ZONES = """BEGIN:VTIMEZONE
TZID:America/Bogota
X-LIC-LOCATION:America/Bogota
BEGIN:STANDARD
TZOFFSETFROM:-0500
TZOFFSETTO:-0500
TZNAME:-05
DTSTART:19700101T000000
END:STANDARD
END:VTIMEZONE
BEGIN:VTIMEZONE
TZID:America/New_York
BEGIN:DAYLIGHT
TZOFFSETFROM:-0500
TZOFFSETTO:-0400
TZNAME:EDT
DTSTART:19700308T020000
RRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=2SU
END:DAYLIGHT
BEGIN:STANDARD
TZOFFSETFROM:-0400
TZOFFSETTO:-0500
TZNAME:EST
DTSTART:19701101T020000
RRULE:FREQ=YEARLY;BYMONTH=11;BYDAY=1SU
END:STANDARD
END:VTIMEZONE
"""


def wall(year, month, day, hour=0, minute=0):
    return calendar.timegm((year, month, day, hour, minute, 0))


DECEMBER = (wall(2026, 12, 1), wall(2027, 1, 1))


def ics(events, zones=ZONES, newline="\r\n"):
    text = ("BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Google Inc//Google Calendar 70.9054//EN\n"
            + zones + events.strip("\n") + "\nEND:VCALENDAR\n")
    return text.replace("\n", newline)


def event(uid, *lines):
    return "BEGIN:VEVENT\nUID:" + uid + "\n" + "\n".join(lines) + "\nEND:VEVENT\n"


class ReaderTest(unittest.TestCase):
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
            [*compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'main'}",
             str(NARSIL / "ical.cc"), str(driver), "-o", str(cls.binary)],
            check=True,
        )

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def read(self, text, window=DECEMBER, offset=-300, chunk=0):
        output = subprocess.run(
            [str(self.binary), str(window[0]), str(window[1]), str(offset), str(chunk)],
            input=text.encode("utf-8"),
            check=True,
            capture_output=True,
        ).stdout.decode("utf-8").splitlines()
        ok = output[0] == "ok=1"
        events = []
        for line in output[1:]:
            start, end, all_day, summary = line.split("\t")
            events.append((int(start), int(end), all_day == "1", summary))
        return ok, events

    def events(self, text, **kwargs):
        ok, events = self.read(text, **kwargs)
        self.assertTrue(ok)
        return events

    def test_utc_zone_and_floating_times_become_the_belly_clock(self):
        text = ics(
            event("a", "SUMMARY:Reunión", "DTSTART:20261208T150000Z", "DTEND:20261208T160000Z")
            + event("b", "SUMMARY:Médico", "DTSTART;TZID=America/Bogota:20261209T080000",
                    "DTEND;TZID=America/Bogota:20261209T090000")
            + event("c", "SUMMARY:Despertar", "DTSTART:20261210T070000")
            + event("d", "SUMMARY:Llamada NY", "DTSTART;TZID=America/New_York:20261211T100000",
                    "DTEND;TZID=America/New_York:20261211T103000")
        )
        self.assertEqual(self.events(text), [
            (wall(2026, 12, 8, 10), wall(2026, 12, 8, 11), False, "Reunión"),
            (wall(2026, 12, 9, 8), wall(2026, 12, 9, 9), False, "Médico"),
            (wall(2026, 12, 10, 7), wall(2026, 12, 10, 7), False, "Despertar"),
            (wall(2026, 12, 11, 10), wall(2026, 12, 11, 10, 30), False, "Llamada NY"),
        ])

    def test_a_zone_with_summer_time_uses_the_offset_of_that_date(self):
        # 10:00 in New York is 14:00 UTC in July (EDT, -4) and 09:00 in Bogotá.
        text = ics(event("ny", "SUMMARY:Llamada NY",
                         "DTSTART;TZID=America/New_York:20260715T100000"))
        july = (wall(2026, 7, 1), wall(2026, 8, 1))
        self.assertEqual(self.events(text, window=july),
                         [(wall(2026, 7, 15, 9), wall(2026, 7, 15, 9), False, "Llamada NY")])

    def test_all_day_events_and_durations(self):
        text = ics(
            event("x", "SUMMARY:Vacaciones", "DTSTART;VALUE=DATE:20261224",
                  "DTEND;VALUE=DATE:20261226")
            + event("y", "SUMMARY:Pagar\\narriendo", "DTSTART;VALUE=DATE:20261205")
            + event("z", "SUMMARY:Clase", "DTSTART:20261207T130000Z", "DURATION:PT1H30M")
        )
        self.assertEqual(self.events(text), [
            (wall(2026, 12, 5), wall(2026, 12, 6), True, "Pagar arriendo"),
            (wall(2026, 12, 7, 8), wall(2026, 12, 7, 9, 30), False, "Clase"),
            (wall(2026, 12, 24), wall(2026, 12, 26), True, "Vacaciones"),
        ])

    def test_folded_lines_escapes_and_alarms_read_the_same_in_any_chunk_size(self):
        text = ics(event(
            "f", "SUMMARY:Cumpleaños de la abuela \\;", "  en Medellín\\, con todos",
            "DESCRIPTION:Llevar\\ntorta", "DTSTART;VALUE=DATE:20261219",
            "BEGIN:VALARM", "ACTION:DISPLAY", "SUMMARY:Alarma", "DESCRIPTION:Recordatorio",
            "TRIGGER:-P1D", "END:VALARM",
        ))
        expected = [(wall(2026, 12, 19), wall(2026, 12, 20), True,
                     "Cumpleaños de la abuela ; en Medellín, con todos")]
        for chunk in (0, 1, 5, 64):
            with self.subTest(chunk=chunk):
                self.assertEqual(self.events(text, chunk=chunk), expected)
        self.assertEqual(self.events(ics(event(
            "f", "SUMMARY:Cumpleaños de la abuela \\;", "  en Medellín\\, con todos",
            "DTSTART;VALUE=DATE:20261219"), newline="\n")), expected)

    def test_only_events_that_overlap_the_window_are_kept(self):
        text = ics(
            event("1", "SUMMARY:Antes", "DTSTART:20261130T150000Z", "DTEND:20261130T160000Z")
            + event("2", "SUMMARY:Viaje", "DTSTART;VALUE=DATE:20261129",
                    "DTEND;VALUE=DATE:20261203")
            + event("3", "SUMMARY:Año nuevo", "DTSTART;TZID=America/Bogota:20270101T000000")
            + event("4", "SUMMARY:Cancelada", "STATUS:CANCELLED", "DTSTART:20261215T150000Z")
        )
        self.assertEqual(self.events(text),
                         [(wall(2026, 11, 29), wall(2026, 12, 3), True, "Viaje")])

    def test_weekly_rules_with_until_count_and_exdate(self):
        text = ics(
            event("w", "SUMMARY:Gimnasio", "DTSTART;TZID=America/Bogota:20261102T183000",
                  "DTEND;TZID=America/Bogota:20261102T193000",
                  "RRULE:FREQ=WEEKLY;BYDAY=MO,WE;UNTIL=20261216T235959Z",
                  "EXDATE;TZID=America/Bogota:20261209T183000")
            + event("c", "SUMMARY:Curso", "DTSTART;TZID=America/Bogota:20261102T070000",
                    "RRULE:FREQ=WEEKLY;BYDAY=MO,WE;COUNT=10")
        )
        gym = [(wall(2026, 12, d, 18, 30), wall(2026, 12, d, 19, 30), False, "Gimnasio")
               for d in (2, 7, 14, 16)]
        course = [(wall(2026, 12, 2, 7), wall(2026, 12, 2, 7), False, "Curso")]
        self.assertEqual(self.events(text), sorted(course + gym))

    def test_monthly_rules(self):
        text = ics(
            event("m1", "SUMMARY:Cierre", "DTSTART:20260130T170000Z", "RRULE:FREQ=MONTHLY;BYDAY=-1FR")
            + event("m2", "SUMMARY:Fin de mes", "DTSTART;VALUE=DATE:20260131",
                    "RRULE:FREQ=MONTHLY;BYMONTHDAY=31")
            + event("m3", "SUMMARY:Cada dos meses", "DTSTART;VALUE=DATE:20261015",
                    "RRULE:FREQ=MONTHLY;INTERVAL=2")
            + event("m4", "SUMMARY:Impar", "DTSTART;VALUE=DATE:20261115",
                    "RRULE:FREQ=MONTHLY;INTERVAL=2")
        )
        self.assertEqual(self.events(text), [
            (wall(2026, 12, 15), wall(2026, 12, 16), True, "Cada dos meses"),
            (wall(2026, 12, 25, 12), wall(2026, 12, 25, 12), False, "Cierre"),
            (wall(2026, 12, 31), wall(2027, 1, 1), True, "Fin de mes"),
        ])

    def test_long_running_rules_reach_the_window(self):
        text = ics(
            event("bd", "SUMMARY:Cumpleaños de Ana", "DTSTART;VALUE=DATE:19851203",
                  "RRULE:FREQ=YEARLY")
            + event("d3", "SUMMARY:Pastilla", "DTSTART:20150101T060000Z",
                    "RRULE:FREQ=DAILY;INTERVAL=3")
        )
        pills = [(wall(2026, 12, d.day, 1), wall(2026, 12, d.day, 1), False, "Pastilla")
                 for d in (date(2026, 12, 1) + timedelta(days=n) for n in range(31))
                 if (d - date(2015, 1, 1)).days % 3 == 0]
        birthday = [(wall(2026, 12, 3), wall(2026, 12, 4), True, "Cumpleaños de Ana")]
        self.assertEqual(self.events(text), sorted(birthday + pills))

    def test_a_changed_instance_replaces_it_and_a_cancelled_one_removes_it(self):
        moved = event("w1", "SUMMARY:Daily movida",
                      "RECURRENCE-ID;TZID=America/Bogota:20261210T100000",
                      "DTSTART;TZID=America/Bogota:20261211T150000")
        master = event("w1", "SUMMARY:Daily", "DTSTART;TZID=America/Bogota:20261203T100000",
                       "RRULE:FREQ=WEEKLY")
        cancelled = event("w1", "SUMMARY:Daily", "STATUS:CANCELLED",
                          "RECURRENCE-ID;TZID=America/Bogota:20261217T100000",
                          "DTSTART;TZID=America/Bogota:20261217T100000")
        self.assertEqual(self.events(ics(moved + master + cancelled)), [
            (wall(2026, 12, 3, 10), wall(2026, 12, 3, 10), False, "Daily"),
            (wall(2026, 12, 11, 15), wall(2026, 12, 11, 15), False, "Daily movida"),
            (wall(2026, 12, 24, 10), wall(2026, 12, 24, 10), False, "Daily"),
            (wall(2026, 12, 31, 10), wall(2026, 12, 31, 10), False, "Daily"),
        ])

    def test_a_page_that_is_not_a_calendar_is_refused(self):
        ok, events = self.read("<!DOCTYPE html><html><body>Not Found</body></html>\n")
        self.assertFalse(ok)
        self.assertEqual(events, [])

    def test_a_crowded_window_keeps_the_earliest_events(self):
        text = ics(event("e", "SUMMARY:Diario", "DTSTART;VALUE=DATE:20260101",
                         "RRULE:FREQ=DAILY"))
        events = self.events(text, window=(wall(2026, 1, 1), wall(2027, 1, 1)))
        self.assertEqual(len(events), 200)
        self.assertEqual(events[0][0], wall(2026, 1, 1))
        self.assertEqual(events[-1][0], wall(2026, 7, 19))


if __name__ == "__main__":
    unittest.main()
