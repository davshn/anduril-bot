"""Run the Magic Home room-light protocol code of the Anduril belly on the host."""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

DRIVER = r'''
#include <cstdio>
#include <string>
#include "narsil/magic_home_protocol.h"

using namespace magic_home;

static std::string Hex(const Frame& frame)
{
    std::string out;
    char byte[3];
    for (uint8_t value : frame) {
        std::snprintf(byte, sizeof(byte), "%02x", value);
        out += byte;
    }
    return out;
}

static void Show(const char* name, const Frame& frame)
{
    std::printf("%s=%s\n", name, Hex(frame).c_str());
}

static void ShowPlan(const char* name, const State& state, Wire wire, const char* power,
                     const char* color, int brightness)
{
    Request request;
    request.power = power;
    request.color = color;
    request.brightness = brightness;
    Plan plan = PlanRequest(state, wire, request);
    std::string frames;
    for (const auto& frame : plan.frames) {
        if (!frames.empty()) frames += " ";
        frames += Hex(frame);
    }
    std::printf("%s=%s|%s\n", name, frames.c_str(), plan.error.empty() ? "" : "error");
}

static void ShowDevice(const char* name, const char* reply)
{
    auto device = ParseDiscoveryReply(reply);
    if (!device) {
        std::printf("%s=none\n", name);
        return;
    }
    std::printf("%s=%s,%s,%s\n", name, device->ip.c_str(), device->mac.c_str(),
                device->model.c_str());
}

static void ShowColor(const char* name, const char* text)
{
    auto color = ParseColor(text);
    if (!color) {
        std::printf("%s=none\n", name);
        return;
    }
    std::printf("%s=%d,%d,%d,%d,%d\n", name, color->red, color->green, color->blue,
                color->warm_white, color->cool_white);
}

static void ShowState(const char* name, const uint8_t* bytes, size_t length)
{
    auto state = ParseState(bytes, length);
    if (!state) {
        std::printf("%s=none\n", name);
        return;
    }
    std::printf("%s=%02x,%d,%d,%d,%d,%d,%d,%d,%d\n", name, state->model, state->version,
                state->on, state->red, state->green, state->blue, state->warm_white,
                state->cool_white, BrightnessPercent(*state));
}

static const char* WireName(Wire wire)
{
    switch (wire) {
        case Wire::k8Byte: return "8";
        case Wire::k9Byte: return "9";
        default: return "unsupported";
    }
}

int main(void)
{
    Show("query", StateQuery());
    Show("power_on", PowerCommand(true));
    Show("power_off", PowerCommand(false));
    Show("color8", ColorCommand(Wire::k8Byte, 0x90, 0xfa, 0x77));
    Show("color9", ColorCommand(Wire::k9Byte, 0, 0, 255));
    Show("white8", WhiteCommand(Wire::k8Byte, 200, 0));
    Show("white9", WhiteCommand(Wire::k9Byte, 200, 50));

    std::printf("wire_33=%s\n", WireName(WireFor(0x33, 9)));
    std::printf("wire_06=%s\n", WireName(WireFor(0x06, 1)));
    std::printf("wire_25=%s\n", WireName(WireFor(0x25, 1)));
    std::printf("wire_35_v9=%s\n", WireName(WireFor(0x35, 9)));
    std::printf("wire_35_v10=%s\n", WireName(WireFor(0x35, 10)));
    std::printf("wire_a3=%s\n", WireName(WireFor(0xa3, 1)));
    std::printf("wire_97=%s\n", WireName(WireFor(0x97, 1)));
    std::printf("wire_unknown=%s\n", WireName(WireFor(0x77, 1)));

    ShowDevice("device", "192.168.1.20,b4e842e10588,AK001-ZJ2145\r\n");
    ShowDevice("device_extra", "10.0.0.7,B4E842E10588,AK001-ZJ200,extra");
    ShowDevice("device_echo", "HF-A11ASSISTHREAD");
    ShowDevice("device_bad_mac", "192.168.1.20,B4E842,AK001");
    ShowDevice("device_bad_ip", "192.168.1,B4E842E10588,AK001");

    ShowColor("color_azul", "azul");
    ShowColor("color_accents", "  Blanco   Cálido ");
    ShowColor("color_upper", "ROJO");
    ShowColor("color_hex", "#FF8000");
    ShowColor("color_black", "#000000");
    ShowColor("color_unknown", "beige");

    const uint8_t on_red[] = {0x81, 0x33, 0x23, 0x61, 0x00, 0x01, 0xff, 0x00, 0x00, 0x00, 0x09, 0x00, 0xf0, 0x00};
    uint8_t red_state[14];
    unsigned sum = 0;
    for (int i = 0; i < 13; i++) { red_state[i] = on_red[i]; sum += on_red[i]; }
    red_state[13] = (uint8_t)(sum & 0xff);
    ShowState("state_red", red_state, sizeof(red_state));
    uint8_t bad_sum[14];
    for (int i = 0; i < 14; i++) bad_sum[i] = red_state[i];
    bad_sum[13] ^= 0xff;
    ShowState("state_bad_sum", bad_sum, sizeof(bad_sum));
    ShowState("state_short", red_state, 13);

    State off_red{0x33, 9, false, 255, 0, 0, 0, 0};
    State on_dim_red{0x33, 9, true, 128, 0, 0, 0, 0};
    State on_warm{0x25, 1, true, 0, 0, 0, 102, 0};
    ShowPlan("plan_off", on_dim_red, Wire::k8Byte, "off", "", -1);
    ShowPlan("plan_on", off_red, Wire::k8Byte, "on", "", -1);
    ShowPlan("plan_blue_keeps_brightness", on_dim_red, Wire::k8Byte, "", "azul", -1);
    ShowPlan("plan_blue_when_off", off_red, Wire::k8Byte, "", "azul", -1);
    ShowPlan("plan_dim_red", on_dim_red, Wire::k8Byte, "", "", 20);
    ShowPlan("plan_dim_warm", on_warm, Wire::k9Byte, "", "", 100);
    ShowPlan("plan_warm9", on_dim_red, Wire::k9Byte, "", "cálido", 100);
    ShowPlan("plan_zero_turns_off", on_dim_red, Wire::k8Byte, "", "", 0);
    ShowPlan("plan_bad_power", on_dim_red, Wire::k8Byte, "maybe", "", -1);
    ShowPlan("plan_bad_color", on_dim_red, Wire::k8Byte, "", "beige", -1);
    ShowPlan("plan_bad_brightness", on_dim_red, Wire::k8Byte, "", "", 101);
    ShowPlan("plan_nothing", on_dim_red, Wire::k8Byte, "", "", -1);
    ShowPlan("plan_unsupported", on_dim_red, Wire::kUnsupported, "on", "", -1);
    return 0;
}
'''


def frame(*values):
    data = bytes(values)
    return (data + bytes([sum(data) & 0xFF])).hex()


EXPECTED = {
    "query": frame(0x81, 0x8A, 0x8B),
    "power_on": frame(0x71, 0x23, 0x0F),
    "power_off": frame(0x71, 0x24, 0x0F),
    "color8": frame(0x31, 0x90, 0xFA, 0x77, 0x00, 0xF0, 0x0F),
    "color9": frame(0x31, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xF0, 0x0F),
    "white8": frame(0x31, 0x00, 0x00, 0x00, 200, 0x0F, 0x0F),
    "white9": frame(0x31, 0x00, 0x00, 0x00, 200, 50, 0x0F, 0x0F),
    "wire_33": "8",
    "wire_06": "8",
    "wire_25": "9",
    "wire_35_v9": "9",
    "wire_35_v10": "unsupported",
    "wire_a3": "unsupported",
    "wire_97": "unsupported",
    "wire_unknown": "8",
    "device": "192.168.1.20,B4E842E10588,AK001-ZJ2145",
    "device_extra": "10.0.0.7,B4E842E10588,AK001-ZJ200",
    "device_echo": "none",
    "device_bad_mac": "none",
    "device_bad_ip": "none",
    "color_azul": "0,0,255,0,0",
    "color_accents": "0,0,0,255,0",
    "color_upper": "255,0,0,0,0",
    "color_hex": "255,128,0,0,0",
    "color_black": "none",
    "color_unknown": "none",
    "state_red": "33,9,1,255,0,0,0,0,100",
    "state_bad_sum": "none",
    "state_short": "none",
    "plan_off": frame(0x71, 0x24, 0x0F) + "|",
    "plan_on": frame(0x71, 0x23, 0x0F) + "|",
    "plan_blue_keeps_brightness": frame(0x31, 0, 0, 128, 0, 0xF0, 0x0F) + "|",
    "plan_blue_when_off": frame(0x71, 0x23, 0x0F) + " " + frame(0x31, 0, 0, 255, 0, 0xF0, 0x0F) + "|",
    "plan_dim_red": frame(0x31, 51, 0, 0, 0, 0xF0, 0x0F) + "|",
    "plan_dim_warm": frame(0x31, 0, 0, 0, 255, 0, 0x0F, 0x0F) + "|",
    "plan_warm9": frame(0x31, 0, 0, 0, 255, 0, 0x0F, 0x0F) + "|",
    "plan_zero_turns_off": frame(0x71, 0x24, 0x0F) + "|",
    "plan_bad_power": "|error",
    "plan_bad_color": "|error",
    "plan_bad_brightness": "|error",
    "plan_nothing": "|error",
    "plan_unsupported": "|error",
}


def run_driver():
    compiler = shlex.split(os.environ.get("CXX", "c++"))
    if not compiler or shutil.which(compiler[0]) is None:
        raise unittest.SkipTest("requires a host C++ compiler")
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
                str(driver),
                str(ROOT / "main" / "narsil" / "magic_home_protocol.cc"),
                "-o",
                str(binary),
            ],
            check=True,
        )
        output = subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout
    return dict(line.split("=", 1) for line in output.splitlines())


class MagicHomeProtocolTest(unittest.TestCase):
    def test_frames_parsing_and_plans_match_the_flux_led_protocol(self):
        self.assertEqual(run_driver(), EXPECTED)


if __name__ == "__main__":
    unittest.main()
