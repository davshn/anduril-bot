import os
import re
import subprocess
import sys
import time
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path

SERVER = Path(__file__).resolve().parents[1]
COMPOSE = SERVER / "docker-compose.yml"
CONFIG = SERVER / "config.example.yaml"

UPSTREAM_PROMPT_TIME = (
    "from datetime import datetime; print(datetime.now().strftime('%Y-%m-%d %H:%M'))"
)


def service_block(text, name):
    match = re.search(rf"^  {re.escape(name)}:\n((?:    .*\n|\n)+)", text, re.MULTILINE)
    return match.group(1) if match else ""


def compose_tz():
    block = service_block(COMPOSE.read_text(encoding="utf-8"), "xiaozhi-esp32-server")
    match = re.search(r"^      TZ: \"(.*)\"$", block, re.MULTILINE)
    return match.group(1) if match else None


def config_offset_hours():
    match = re.search(r"^  timezone_offset: (-?\d+)$", CONFIG.read_text(encoding="utf-8"), re.MULTILINE)
    return int(match.group(1))


def posix_offset_hours(tz):
    match = re.fullmatch(r"<([+-]\d{2})>(-?\d+)", tz)
    if not match:
        return None
    name, west = int(match.group(1)), int(match.group(2))
    return name if name == -west else None


class ServerTimeZoneTest(unittest.TestCase):
    def test_server_container_sets_a_posix_time_zone(self):
        tz = compose_tz()
        self.assertIsNotNone(tz, "docker-compose.yml must set TZ for xiaozhi-esp32-server")
        self.assertIsNotNone(posix_offset_hours(tz), f"TZ {tz!r} is not a fixed POSIX offset")

    def test_time_zone_matches_the_belly_offset(self):
        self.assertEqual(posix_offset_hours(compose_tz() or ""), config_offset_hours())
        self.assertEqual(config_offset_hours(), -5)

    @unittest.skipUnless(hasattr(time, "tzset"), "POSIX TZ strings need a POSIX libc")
    def test_prompt_time_is_utc_minus_five(self):
        env = dict(os.environ, TZ=compose_tz() or "")
        before = datetime.now(timezone.utc)
        output = subprocess.run(
            [sys.executable, "-c", UPSTREAM_PROMPT_TIME],
            env=env,
            capture_output=True,
            text=True,
            check=True,
        ).stdout.strip()
        after = datetime.now(timezone.utc)
        expected = {
            (moment + timedelta(hours=-5)).strftime("%Y-%m-%d %H:%M") for moment in (before, after)
        }
        self.assertIn(output, expected)


if __name__ == "__main__":
    unittest.main()
