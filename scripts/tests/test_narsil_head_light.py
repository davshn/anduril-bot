"""Run the room-light code of the Anduril belly and head on the host.

The belly turns a light request into head link lines ("$N1,L,...*XX"); the head
parses them and encodes FastCon (BRMesh) frames for the bulbs. The encoder is
checked against reference frames made with a test key that is not the owner's.

The owner's mesh key is never in this repository. With it in a local file,
`test_owner_key_reproduces_captured_frames` also checks the encoder against frames
captured from the owner's phone app:

    FASTCON_KEY_FILE       8 hex digits (default ~/.anduril-secrets/fastcon-key.txt)
    FASTCON_CAPTURES_FILE  lines "<seq hex> <inner hex> <frame hex>"
                           (default ~/.anduril-secrets/fastcon-captures.txt)

That test is skipped when either file is missing.
"""

import os
import re
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HEAD = ROOT / "head" / "main"
SECRETS = Path.home() / ".anduril-secrets"

FASTCON_DRIVER = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fastcon.h"

static int unhex(const char *text, uint8_t *out, size_t max)
{
    size_t n = strlen(text) / 2;
    if (n > max) {
        n = max;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned value;
        sscanf(text + 2 * i, "%2x", &value);
        out[i] = (uint8_t)value;
    }
    return (int)n;
}

static void print_hex(const char *name, const uint8_t *bytes, size_t len)
{
    printf("%s=", name);
    for (size_t i = 0; i < len; i++) {
        printf("%02x", bytes[i]);
    }
    printf("\n");
}

static void command(const char *name, const uint8_t key[4], uint8_t seq, light_cmd_t cmd, uint8_t level)
{
    uint8_t light[6], inner[FASTCON_INNER_LEN], frame[FASTCON_FRAME_LEN];
    size_t light_len = fastcon_light_data(&cmd, &level, light);
    size_t inner_len = fastcon_group_inner(0, light, light_len, inner);
    fastcon_frame(key, seq, inner, inner_len, frame);
    char label[64];
    snprintf(label, sizeof(label), "%s_inner", name);
    print_hex(label, inner, inner_len);
    print_hex(name, frame, sizeof(frame));
    printf("%s_level=%d\n", name, level);
}

int main(int argc, char **argv)
{
    if (argc > 2) {
        /* Key in FASTCON_TEST_KEY. "seq inner" encodes one raw inner payload;
         * "seq kind percent red green blue warm cool level" encodes one command. */
        const char *key_hex = getenv("FASTCON_TEST_KEY");
        if (key_hex == NULL || strlen(key_hex) != 8) {
            return 2;
        }
        uint8_t key[4], inner[FASTCON_INNER_LEN], frame[FASTCON_FRAME_LEN];
        unhex(key_hex, key, sizeof(key));
        int seq = (int)strtol(argv[1], NULL, 16);
        int inner_len;
        if (argc == 10) {
            light_cmd_t cmd = {
                .kind = (light_kind_t)atoi(argv[2]),
                .percent = (uint8_t)atoi(argv[3]),
                .red = (uint8_t)atoi(argv[4]),
                .green = (uint8_t)atoi(argv[5]),
                .blue = (uint8_t)atoi(argv[6]),
                .warm = (uint8_t)atoi(argv[7]),
                .cool = (uint8_t)atoi(argv[8]),
            };
            uint8_t level = (uint8_t)atoi(argv[9]);
            uint8_t light[6];
            size_t light_len = fastcon_light_data(&cmd, &level, light);
            inner_len = (int)fastcon_group_inner(0, light, light_len, inner);
        } else {
            inner_len = unhex(argv[2], inner, sizeof(inner));
        }
        fastcon_frame(key, (uint8_t)seq, inner, (size_t)inner_len, frame);
        print_hex("frame", frame, sizeof(frame));
        return 0;
    }
    const uint8_t test_key[4] = {0x00, 0x11, 0x22, 0x33};
    const uint8_t other_key[4] = {0xa1, 0xb2, 0xc3, 0xd4};
    command("off", test_key, 0x00, (light_cmd_t){.kind = LIGHT_OFF}, 127);
    command("on", test_key, 0x01, (light_cmd_t){.kind = LIGHT_ON}, 127);
    command("bri_50", test_key, 0x7f, (light_cmd_t){.kind = LIGHT_BRIGHTNESS, .percent = 50}, 127);
    command("red", test_key, 0xfe, (light_cmd_t){.kind = LIGHT_RGB, .red = 0xff}, 127);
    command("white", test_key, 0x80, (light_cmd_t){.kind = LIGHT_WHITE, .warm = 126, .cool = 129}, 127);
    command("second_mesh_on", other_key, 0x42, (light_cmd_t){.kind = LIGHT_ON}, 127);
    command("bri_1", test_key, 0x00, (light_cmd_t){.kind = LIGHT_BRIGHTNESS, .percent = 1}, 127);
    command("bri_23", test_key, 0x00, (light_cmd_t){.kind = LIGHT_BRIGHTNESS, .percent = 23}, 127);
    command("bri_100", test_key, 0x00, (light_cmd_t){.kind = LIGHT_BRIGHTNESS, .percent = 100}, 20);
    command("bri_0", test_key, 0x00, (light_cmd_t){.kind = LIGHT_BRIGHTNESS, .percent = 0}, 64);
    command("on_dimmed", test_key, 0x00, (light_cmd_t){.kind = LIGHT_ON}, 64);
    command("blue_dimmed", test_key, 0x00, (light_cmd_t){.kind = LIGHT_RGB, .blue = 0xff}, 64);

    uint8_t frame[FASTCON_FRAME_LEN], adv[FASTCON_ADV_LEN];
    uint8_t inner[] = {0x43, 0x2a, 0xa8, 0x00, 0x00};
    fastcon_frame(test_key, 0x00, inner, sizeof(inner), frame);
    size_t adv_len = fastcon_adv_data(frame, adv);
    printf("adv_len=%d\n", (int)adv_len);
    print_hex("adv", adv, adv_len);
    return 0;
}
'''

HEAD_PARSE_DRIVER = r'''
#include <stdio.h>
#include <string.h>
#include "link_proto.h"

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        head_state_t state = {.pose = "parada", .stage = 1, .voice = "idle", .emotion = "neutral", .light = {LIGHT_NONE}};
        link_reader_t reader;
        link_reader_reset(&reader);
        int valid = 0;
        for (const char *c = argv[i]; *c; c++) {
            if (link_reader_feed(&reader, (uint8_t)*c, &state)) {
                valid++;
            }
        }
        if (link_reader_feed(&reader, '\n', &state)) {
            valid++;
        }
        const light_cmd_t *l = &state.light;
        printf("%d=%d,%d,%d,%02x%02x%02x,%d,%d\n", i, valid, (int)l->kind, l->percent, l->red, l->green, l->blue,
               l->warm, l->cool);
    }
    return 0;
}
'''

BELLY_DRIVER = r'''
#include <cstdio>
#include <string>
#include "narsil/head_protocol.h"
#include "narsil/light_protocol.h"

using namespace head_light;

static void Show(const char* name, const char* power, const char* color, int brightness)
{
    Request request;
    request.power = power;
    request.color = color;
    request.brightness = brightness;
    Plan plan = PlanRequest(request);
    std::string lines;
    for (const auto& body : plan.lines) {
        std::string line = HeadLine(body);
        line.pop_back();
        if (!lines.empty()) lines += " ";
        lines += line;
    }
    std::printf("%s=%s|%s\n", name, lines.c_str(), plan.error.empty() ? "" : "error");
}

static void ShowStatus(const char* name, const Status& status)
{
    std::printf("%s=%d,%d,%d,%s\n", name, status.known, status.on, status.brightness, status.color.c_str());
}

static void ShowError(const char* name, const char* power, const char* color, int brightness)
{
    Request request;
    request.power = power;
    request.color = color;
    request.brightness = brightness;
    std::printf("%s=%s\n", name, PlanRequest(request).error.c_str());
}

static void ShowResolved(const char* name, int brightness, int change, int last)
{
    Request request;
    request.brightness = brightness;
    request.brightness_change = change;
    Status status;
    status.known = true;
    status.on = true;
    status.brightness = last;
    Request resolved = ResolveBrightness(request, status);
    std::printf("%s=%d,%d\n", name, resolved.brightness, resolved.brightness_change);
}

static Request Make(const char* power, const char* color, int brightness)
{
    Request request;
    request.power = power;
    request.color = color;
    request.brightness = brightness;
    return request;
}

int main()
{
    Show("off", "off", "", -1);
    Show("on", "on", "", -1);
    Show("red", "", "rojo", -1);
    Show("red_with_on", "on", "rojo", -1);
    Show("accents_and_case", "", "  Blanco   CÁLIDO ", -1);
    Show("white", "", "blanco", -1);
    Show("cool", "", "blanco frío", -1);
    Show("english", "", "blue", -1);
    Show("hex", "", "#00FF80", -1);
    Show("hex_black", "", "#000000", -1);
    Show("hex_short", "", "#0f0", -1);
    Show("unknown_color", "", "plateado", -1);
    Show("brightness", "", "", 40);
    Show("brightness_0", "", "", 0);
    Show("brightness_and_color", "", "azul", 40);
    Show("on_and_brightness", "on", "", 70);
    Show("off_wins_over_color", "off", "rojo", 80);
    Show("bad_power", "dim", "", -1);
    Show("brightness_101", "", "", 101);
    Show("brightness_minus_2", "", "", -2);
    Show("nothing", "", "", -1);
    Show("mint", "", "verde menta", -1);
    Show("navy_case", "", "Azul Marino", -1);
    Show("gold", "", "dorado", -1);
    Show("crimson_accent", "", "carmesí", -1);
    Show("natural_white", "", "blanco natural", -1);
    ShowError("error_unknown_color", "", "  plateado ", -1);
    ShowError("error_bad_power", "dim", "", -1);
    ShowError("error_brightness", "", "", 101);
    ShowError("error_nothing", "", "", -1);
    ShowResolved("lower_from_full", -1, -25, 100);
    ShowResolved("lower_at_minimum", -1, -25, 1);
    ShowResolved("lower_past_minimum", -1, -25, 10);
    ShowResolved("raise_past_maximum", -1, 25, 90);
    ShowResolved("absolute_wins", 40, -25, 100);
    ShowResolved("no_change", -1, 0, 60);
    {
        Request request;
        request.brightness_change = -25;
        ShowResolved("unknown_status_default", -1, -25, Status().brightness);
        Status low;
        low.brightness = 1;
        Plan plan = PlanRequest(ResolveBrightness(request, low));
        std::printf("plan_lower_at_minimum=%s|%s\n", plan.lines.empty() ? "" : plan.lines[0].c_str(),
                    plan.error.c_str());
    }

    Status status;
    ShowStatus("status_start", status);
    status = Apply(status, Make("on", "", -1));
    ShowStatus("status_on", status);
    status = Apply(status, Make("", " rojo ", -1));
    ShowStatus("status_red", status);
    status = Apply(status, Make("", "", 30));
    ShowStatus("status_dim", status);
    status = Apply(status, Make("off", "", -1));
    ShowStatus("status_off", status);
    status = Apply(status, Make("", "", 0));
    ShowStatus("status_brightness_0", status);
    status = Apply(status, Make("", "azul", -1));
    ShowStatus("status_blue", status);
    return 0;
}
'''

FASTCON_EXPECTED = {
    "off_inner": "432aa80000",
    "off": "6db64368931ddd059066db33aef83bed5390f4444afc16f0",
    "off_level": "127",
    "on_inner": "432aa800ff",
    "on": "6db64368931ddd049066db33aef8c4ed5390f4444afc154a",
    "on_level": "127",
    "bri_50_inner": "432aa80040",
    "bri_50": "6db64368931ddd7a90a9db33aef87bed5390f4444afc05d0",
    "bri_50_level": "64",
    "red_inner": "932aa800ff00ff000000",
    "red": "6db64368931dddfb901a0b33aef8c4edac90f4444afcf506",
    "red_level": "127",
    "white_inner": "932aa800ff0000007e81",
    "white": "6db64368931ddd8590980b33aef8c4ed53908ac54afc0009",
    "white_level": "127",
    "second_mesh_on_inner": "432aa800ff",
    "second_mesh_on": "6db64368931ddd4777847a904f1f654eb27755e7ab1bb4d2",
    "second_mesh_on_level": "127",
    "bri_1_inner": "432aa80001",
    "bri_1_level": "1",
    "bri_23_inner": "432aa8001d",
    "bri_23_level": "29",
    "bri_100_inner": "432aa8007f",
    "bri_100_level": "127",
    "bri_0_inner": "432aa80000",
    "bri_0_level": "64",
    "on_dimmed_inner": "432aa800c0",
    "on_dimmed_level": "64",
    "blue_dimmed_inner": "932aa800c0ff00000000",
    "blue_dimmed_level": "64",
    "adv_len": "31",
    "adv": "020106 1bfff0ff 6db64368931ddd059066db33aef83bed5390f4444afc16f0".replace(" ", ""),
}

BELLY_EXPECTED = {
    "off": "$N1,L,off*5C|",
    "on": "$N1,L,on*32|",
    "red": "$N1,L,rgb,ff0000*68|",
    "red_with_on": "$N1,L,rgb,ff0000*68|",
    "accents_and_case": "$N1,L,white,255,0*56|",
    "white": "$N1,L,white,126,129*5B|",
    "cool": "$N1,L,white,0,255*56|",
    "english": "$N1,L,rgb,0000ff*68|",
    "hex": "$N1,L,rgb,00ff80*60|",
    "hex_black": "|error",
    "hex_short": "|error",
    "unknown_color": "|error",
    "brightness": "$N1,L,bri,40*62|",
    "brightness_0": "$N1,L,off*5C|",
    "brightness_and_color": "$N1,L,bri,40*62 $N1,L,rgb,0000ff*68|",
    "on_and_brightness": "$N1,L,bri,70*61|",
    "off_wins_over_color": "$N1,L,off*5C|",
    "bad_power": "|error",
    "brightness_101": "|error",
    "brightness_minus_2": "|error",
    "nothing": "|error",
    "mint": "$N1,L,rgb,3cff96*37|",
    "navy_case": "$N1,L,rgb,000078*67|",
    "gold": "$N1,L,rgb,ffaa00*68|",
    "crimson_accent": "$N1,L,rgb,dc0032*6E|",
    "natural_white": "$N1,L,white,126,129*5B|",
    "error_unknown_color": "No conozco el color plateado. Prueba con otro parecido de la lista o con su código #RRGGBB.",
    "error_bad_power": "No entendí si encender o apagar la luz.",
    "error_brightness": "El brillo va de 0 a 100 por ciento.",
    "lower_from_full": "75,0",
    "lower_at_minimum": "1,0",
    "lower_past_minimum": "1,0",
    "raise_past_maximum": "100,0",
    "absolute_wins": "40,0",
    "no_change": "-1,0",
    "unknown_status_default": "75,0",
    "plan_lower_at_minimum": "N1,L,bri,1|",
    "error_nothing":"No dijiste qué cambiar de la luz: encenderla, apagarla, el color o el brillo.",
    "status_start": "0,0,100,",
    "status_on": "1,1,100,",
    "status_red": "1,1,100,rojo",
    "status_dim": "1,1,30,rojo",
    "status_off": "1,0,30,rojo",
    "status_brightness_0": "1,0,30,rojo",
    "status_blue": "1,1,30,azul",
}


def compile_and_run(compiler_env, default, source, suffix, flags, run_args=(), env=None):
    compiler = shlex.split(os.environ.get(compiler_env, default))
    if not compiler or shutil.which(compiler[0]) is None:
        raise unittest.SkipTest(f"requires a host compiler ({default})")
    with tempfile.TemporaryDirectory() as directory:
        driver = Path(directory) / f"driver{suffix}"
        driver.write_text(source, encoding="utf-8")
        binary = Path(directory) / "driver"
        subprocess.run(
            [*compiler, "-Wall", "-Wextra", "-Werror", *flags, str(driver), "-o", str(binary)],
            check=True,
        )
        output = subprocess.run(
            [str(binary), *run_args],
            check=True,
            capture_output=True,
            encoding="utf-8",
            env=env,
        ).stdout
    return dict(line.split("=", 1) for line in output.splitlines())


def fastcon_flags():
    return ["-std=c11", f"-I{HEAD}", str(HEAD / "fastcon.c")]


LIGHT_OFF, LIGHT_ON, LIGHT_BRIGHTNESS, LIGHT_RGB, LIGHT_WHITE = range(1, 6)


def command_for_group_inner(inner):
    """The head command (kind, percent, red, green, blue, warm, cool, level) that a
    captured all-bulbs app command means, or None when it is something else."""
    if len(inner) < 5 or inner[1:4] != bytes([0x2A, 0xA8, 0x00]):
        return None
    first = inner[4]
    if inner[0] == 0x43:
        if first == 0:
            return (LIGHT_OFF, 0, 0, 0, 0, 0, 0, 127)
        if first & 0x80:
            return (LIGHT_ON, 0, 0, 0, 0, 0, 0, first & 0x7F)
        for percent in range(1, 101):
            if (percent * 127 + 50) // 100 == first:
                return (LIGHT_BRIGHTNESS, percent, 0, 0, 0, 0, 0, 127)
        return None
    if inner[0] == 0x93 and first & 0x80 and len(inner) >= 10:
        blue, red, green, warm, cool = inner[5:10]
        kind = LIGHT_WHITE if warm or cool else LIGHT_RGB
        return (kind, 0, red, green, blue, warm, cool, first & 0x7F)
    return None


def checksum_ok(line):
    match = re.fullmatch(r"\$([^*]*)\*([0-9A-F]{2})", line)
    if not match:
        return False
    total = 0
    for byte in match.group(1).encode():
        total ^= byte
    return total == int(match.group(2), 16)


class FastconEncoderTest(unittest.TestCase):
    def test_encoder_matches_reference_frames_and_maps_commands(self):
        results = compile_and_run("CC", "cc", FASTCON_DRIVER, ".c", fastcon_flags())
        expected = dict(FASTCON_EXPECTED)
        for name in ("bri_1", "bri_23", "bri_100", "bri_0", "on_dimmed", "blue_dimmed"):
            results.pop(name)
        self.assertEqual(results, expected)

    def owner_captures(self):
        key_file = Path(os.environ.get("FASTCON_KEY_FILE", SECRETS / "fastcon-key.txt"))
        captures_file = Path(os.environ.get("FASTCON_CAPTURES_FILE", SECRETS / "fastcon-captures.txt"))
        if not key_file.is_file() or not captures_file.is_file():
            self.skipTest("the owner's key and captured frames are not on this machine")
        key = key_file.read_text().strip()
        captures = [line.split() for line in captures_file.read_text().splitlines() if line.strip()]
        self.assertTrue(captures, "the captures file is empty")
        return dict(os.environ, FASTCON_TEST_KEY=key), captures

    def test_owner_key_commands_reproduce_captured_app_commands(self):
        env, captures = self.owner_captures()
        kinds = set()
        for seq, inner, frame in captures:
            command = command_for_group_inner(bytes.fromhex(inner))
            if command is None:
                continue
            kinds.add(command[0])
            with self.subTest(seq=seq):
                args = (seq, *(str(value) for value in command))
                result = compile_and_run("CC", "cc", FASTCON_DRIVER, ".c", fastcon_flags(), args, env)
                # Never print the frames: anyone who has them can recover the key.
                self.assertTrue(result["frame"] == frame.lower(), f"frame mismatch at seq {seq}")
        self.assertIn(LIGHT_BRIGHTNESS, kinds, "no captured brightness command")

    def test_owner_key_reproduces_captured_frames(self):
        env, captures = self.owner_captures()
        for seq, inner, frame in captures:
            with self.subTest(seq=seq):
                result = compile_and_run(
                    "CC", "cc", FASTCON_DRIVER, ".c", fastcon_flags(), (seq, inner), env
                )
                # Never print the frames: anyone who has them can recover the key.
                self.assertTrue(result["frame"] == frame.lower(), f"frame mismatch at seq {seq}")


class BellyLightPlanTest(unittest.TestCase):
    def test_requests_become_head_link_lines(self):
        results = compile_and_run(
            "CXX",
            "c++",
            BELLY_DRIVER,
            ".cc",
            [
                "-std=c++17",
                f"-I{ROOT / 'main'}",
                str(ROOT / "main" / "narsil" / "light_protocol.cc"),
                str(ROOT / "main" / "narsil" / "head_protocol.cc"),
            ],
        )
        self.assertEqual(results, BELLY_EXPECTED)

    def test_head_accepts_every_line_the_belly_sends(self):
        lines = []
        for value in BELLY_EXPECTED.values():
            lines += [line for line in value.split("|")[0].split() if line.startswith("$")]
        for line in lines:
            self.assertTrue(checksum_ok(line), line)
        results = compile_and_run(
            "CC",
            "cc",
            HEAD_PARSE_DRIVER,
            ".c",
            ["-std=c11", f"-I{HEAD}", str(HEAD / "link_proto.c")],
            lines,
        )
        self.assertEqual(len(results), len(lines))
        for index, line in enumerate(lines, start=1):
            with self.subTest(line=line):
                valid, kind = results[str(index)].split(",")[:2]
                self.assertEqual(valid, "1")
                self.assertNotEqual(kind, "0")


if __name__ == "__main__":
    unittest.main()
