"""Run the Narsil belly-to-head UART protocol code (guide 10) on the host."""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

HEAD_DRIVER = r'''
#include <stdio.h>
#include <string.h>
#include "link_proto.h"

static head_state_t state;
static link_reader_t reader;

static int feed(const char *bytes)
{
    int valid = 0;
    for (const char *c = bytes; *c; c++) {
        if (link_reader_feed(&reader, (uint8_t)*c, &state)) valid++;
    }
    return valid;
}

static int feed_n(const char *bytes, size_t len)
{
    int valid = 0;
    for (size_t i = 0; i < len; i++) {
        if (link_reader_feed(&reader, (uint8_t)bytes[i], &state)) valid++;
    }
    return valid;
}

static const char *line(const char *body)
{
    static char out[160];
    unsigned sum = 0;
    for (const char *c = body; *c; c++) sum ^= (unsigned char)*c;
    snprintf(out, sizeof(out), "$%s*%02X\n", body, sum);
    return out;
}

static void show(const char *name, int valid)
{
    printf("%s=%d,%s,%d,%s\n", name, valid, state.pose, state.stage, state.voice);
}

static void show_emotion(const char *name, int valid)
{
    printf("%s=%d,%s\n", name, valid, state.emotion);
}

static void show_lyrics(const char *name, int valid)
{
    printf("%s=%d,%d,%s\n", name, valid, (int)state.lyrics, state.lyrics_text);
}

static void show_next(const char *name, int valid)
{
    printf("%s=%d,%d,%s,%s\n", name, valid, (int)state.lyrics, state.lyrics_text, state.lyrics_next);
}

static void show_screen(const char *name, int valid)
{
    printf("%s=%d,%s,%s\n", name, valid, state.screen_off ? "off" : "on", state.emotion);
}

static void show_light(const char *name, int valid)
{
    const light_cmd_t *l = &state.light;
    printf("%s=%d,%d,%d,%02x%02x%02x,%d,%d\n", name, valid, (int)l->kind, l->percent, l->red, l->green, l->blue,
           l->warm, l->cool);
    memset(&state.light, 0, sizeof(state.light));
}

int main(void)
{
    head_state_t initial = {.pose = "parada", .stage = 1, .voice = "idle", .emotion = "neutral", .light = {LIGHT_NONE}};
    state = initial;
    link_reader_reset(&reader);

    show("guide_pose", feed("$N1,P,necesita,2*33\n"));
    show("guide_voice", feed("$N1,V,listening*40\n"));
    show("wrong_checksum", feed("$N1,P,necesita,2*34\n"));
    show("lowercase_hex", feed("$N1,V,idle*2d\n"));
    show("crlf", feed("$N1,V,speaking*25\r\n"));
    show("garbage_before", feed("xx\x01$N1,P,parada,1*35\n"));
    show("restart_on_dollar", feed("$N1,P,ter$N1,V,listening*40\n"));
    show("version_2", feed(line("N2,V,idle")));
    show("unknown_pose", feed(line("N1,P,dormida,1")));
    show("stage_0", feed(line("N1,P,error,0")));
    show("stage_6", feed(line("N1,P,error,6")));
    show("stage_12", feed(line("N1,P,error,12")));
    show("missing_stage", feed(line("N1,P,error")));
    show("extra_field", feed(line("N1,V,idle,x")));
    show("unknown_voice", feed(line("N1,V,shouting")));
    show("unknown_type", feed(line("N1,B,50")));
    show("hello_ignored", feed("$N1,H*1B\n"));
    show("no_checksum", feed("$N1,V,idle\n"));
    show("empty_line", feed("\n"));
    show("too_long", feed(line("N1,V,idle,aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")));
    show("long_garbage", feed("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz\n"));
    show("after_overflow", feed(line("N1,P,terminado,5")));
    show("two_lines", feed("$N1,P,error,3*48\n$N1,V,idle*2D\n"));
    show("embedded_nul", feed_n("$N1,V,spea\0king*25\n", 19));
    show("empty_pose", feed(line("N1,P,,1")));
    show("empty_stage", feed(line("N1,P,parada,")));
    show("empty_voice", feed(line("N1,V,")));
    show("trailing_comma", feed(line("N1,P,parada,1,")));
    show("only_star", feed("$*\n"));
    show("only_dollar", feed("$\n"));
    show("empty_body", feed("$*00\n"));
    show_emotion("emotion_line", feed("$N1,E,happy*4A\n"));
    show("emotion_keeps_pose_and_voice", 0);
    show_emotion("emotion_server_name", feed(line("N1,E,robot_2")));
    show_emotion("emotion_uppercase", feed(line("N1,E,Happy")));
    show_emotion("emotion_space", feed(line("N1,E,so happy")));
    show_emotion("emotion_too_long", feed(line("N1,E,abcdefghijklmnop")));
    show_emotion("emotion_max_length", feed(line("N1,E,abcdefghijklmno")));
    show_emotion("emotion_empty", feed(line("N1,E,")));
    show_emotion("emotion_extra_field", feed(line("N1,E,sad,x")));
    show_light("light_off", feed(line("N1,L,off")));
    show_light("light_on", feed(line("N1,L,on")));
    show_light("light_bri", feed(line("N1,L,bri,50")));
    show_light("light_bri_0", feed(line("N1,L,bri,0")));
    show_light("light_bri_100", feed(line("N1,L,bri,100")));
    show_light("light_bri_101", feed(line("N1,L,bri,101")));
    show_light("light_bri_negative", feed(line("N1,L,bri,-5")));
    show_light("light_bri_text", feed(line("N1,L,bri,abc")));
    show_light("light_bri_four_digits", feed(line("N1,L,bri,0050")));
    show_light("light_bri_missing", feed(line("N1,L,bri")));
    show_light("light_rgb", feed(line("N1,L,rgb,ff0080")));
    show_light("light_rgb_uppercase", feed(line("N1,L,rgb,FF0080")));
    show_light("light_rgb_short", feed(line("N1,L,rgb,ff00")));
    show_light("light_rgb_not_hex", feed(line("N1,L,rgb,gg0000")));
    show_light("light_white", feed(line("N1,L,white,126,129")));
    show_light("light_white_256", feed(line("N1,L,white,256,0")));
    show_light("light_white_missing", feed(line("N1,L,white,1")));
    show_light("light_too_many_fields", feed(line("N1,L,white,1,2,3")));
    show_light("light_unknown", feed(line("N1,L,blink")));
    show_light("light_extra_field", feed(line("N1,L,off,1")));
    show_light("light_wrong_checksum", feed("$N1,L,off*00\n"));
    show("light_keeps_pose_and_voice", feed(line("N1,L,on")));
    show_emotion("light_keeps_emotion", 0);
    show_screen("screen_starts_on", 0);
    show_screen("screen_off", feed(line("N1,S,off")));
    show_screen("screen_off_again", feed(line("N1,S,off")));
    show_screen("screen_unknown_value", feed(line("N1,S,dim")));
    show_screen("screen_extra_field", feed(line("N1,S,on,1")));
    show_screen("screen_missing_value", feed(line("N1,S")));
    show_screen("screen_uppercase", feed(line("N1,S,ON")));
    show_screen("screen_wrong_checksum", feed("$N1,S,on*00\n"));
    show_screen("screen_on", feed(line("N1,S,on")));
    show("screen_keeps_pose_and_voice", feed(line("N1,S,off")) + feed(line("N1,S,on")));
    printf("wake_line=%.*s\\n\n", (int)strlen(LINK_WAKE) - 1, LINK_WAKE);
    printf("backlight_on=%d\n", link_backlight_percent(false, false));
    printf("backlight_off=%d\n", link_backlight_percent(true, false));
    printf("backlight_silent_belly=%d\n", link_backlight_percent(false, true));
    printf("backlight_silent_belly_after_off=%d\n", link_backlight_percent(true, true));
    show_lyrics("lyrics_initial", 0);
    show_lyrics("lyrics_line", feed(line("N1,Y,1,11,Hola")));
    show_lyrics("lyrics_note", feed(line("N1,Y,2,11,")));
    show_lyrics("lyrics_first_part", feed(line("N1,Y,3,12,Una l\xc3\xadnea")));
    show_lyrics("lyrics_second_part", feed(line("N1,Y,3,22, partida")));
    show_lyrics("lyrics_parts_out_of_order", feed(line("N1,Y,4,22,b")) + feed(line("N1,Y,4,12,a")));
    show_lyrics("lyrics_repeat", feed(line("N1,Y,4,12,a")) + feed(line("N1,Y,4,22,b")));
    show_lyrics("lyrics_new_view", feed(line("N1,Y,5,12,x")) + feed(line("N1,Y,6,12,y")));
    show_lyrics("lyrics_old_part_dropped", feed(line("N1,Y,5,22,w")));
    show_lyrics("lyrics_new_view_done", feed(line("N1,Y,6,12,y")) + feed(line("N1,Y,6,22,z")));
    show_lyrics("lyrics_commas", feed(line("N1,Y,7,11,Uno, dos, tres")));
    show_lyrics("lyrics_longest_part", feed(line("N1,Y,8,11,aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")));
    show("lyrics_keep_pose_and_voice", 0);
    show_lyrics("lyrics_off", feed(line("N1,Y,off")));
    show_lyrics("lyrics_uppercase_seq", feed(line("N1,Y,A,11,x")));
    show_lyrics("lyrics_part_0", feed(line("N1,Y,9,01,x")));
    show_lyrics("lyrics_part_after_count", feed(line("N1,Y,9,21,x")));
    show_lyrics("lyrics_too_many_parts", feed(line("N1,Y,9,15,x")));
    show_lyrics("lyrics_no_comma", feed(line("N1,Y,9,11x")));
    show_lyrics("lyrics_no_text_field", feed(line("N1,Y,9,11")));
    show_lyrics("lyrics_tab", feed(line("N1,Y,9,11,a\tb")));
    show_lyrics("lyrics_off_extra", feed(line("N1,Y,off,x")));
    show_lyrics("lyrics_empty", feed(line("N1,Y,")));
    show_lyrics("lyrics_seq_only", feed(line("N1,Y,9")));
    show_lyrics("lyrics_wrong_checksum", feed("$N1,Y,9,11,x*00\n"));
    show_lyrics("lyrics_seq_view", feed(line("N1,Y,b,12,old")) + feed(line("N1,Y,b,22, line")));
    show_lyrics("lyrics_seq_reused_first_part", feed(line("N1,Y,b,12,new")));
    show_lyrics("lyrics_seq_reused_done", feed(line("N1,Y,b,22, view")));
    show_next("next_off", feed(line("N1,Y,off")));
    show_next("next_view_has_none", feed(line("N1,Y,c,11,Linea")));
    show_next("next_complete", feed(line("N1,U,c,11,Siguiente")));
    show_next("next_repeat_keeps_it", feed(line("N1,Y,c,11,Linea")));
    show_next("next_new_view_has_none", feed(line("N1,Y,d,11,Otra")));
    show_next("next_first_part", feed(line("N1,U,d,12,uno")));
    show_next("next_second_part", feed(line("N1,U,d,22, dos")));
    show_next("next_out_of_order", feed(line("N1,Y,e,11,E")) + feed(line("N1,U,e,22,b")) + feed(line("N1,U,e,12,a")));
    show_next("next_commas", feed(line("N1,Y,f,11,F")) + feed(line("N1,U,f,11,Uno, dos, tres")));
    show_next("next_longest_part", feed(line("N1,U,f,11,aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")));
    show_next("next_other_view_ignored", feed(line("N1,Y,g,11,G")) + feed(line("N1,U,h,11,x")));
    show_next("next_reused_seq_forgets_parts", feed(line("N1,Y,h,11,H1")) + feed(line("N1,U,h,12,half")) +
              feed(line("N1,Y,i,11,I")) + feed(line("N1,Y,h,11,H2")) + feed(line("N1,U,h,22, rest")));
    show_next("next_empty_text", feed(line("N1,Y,j,11,J")) + feed(line("N1,U,j,11,")));
    show_next("next_cleared_by_empty", feed(line("N1,Y,k,11,K")) + feed(line("N1,U,k,11,x")) + feed(line("N1,U,k,11,")));
    show_next("next_with_note", feed(line("N1,Y,l,11,")) + feed(line("N1,U,l,11,Primera")));
    show_next("next_off_clears_it", feed(line("N1,Y,off")));
    show_next("next_after_off_ignored", feed(line("N1,U,l,11,x")));
    show_next("next_bad_lines_setup", feed(line("N1,Y,m,11,M")) + feed(line("N1,U,m,11,keep")));
    show_next("next_uppercase_seq", feed(line("N1,U,A,11,x")));
    show_next("next_part_0", feed(line("N1,U,m,01,x")));
    show_next("next_part_after_count", feed(line("N1,U,m,21,x")));
    show_next("next_too_many_parts", feed(line("N1,U,m,15,x")));
    show_next("next_no_comma", feed(line("N1,U,m,11x")));
    show_next("next_no_text_field", feed(line("N1,U,m,11")));
    show_next("next_tab", feed(line("N1,U,m,11,a\tb")));
    show_next("next_off_is_not_a_view", feed(line("N1,U,off")));
    show_next("next_empty_body", feed(line("N1,U,")));
    show_next("next_seq_only", feed(line("N1,U,m")));
    show_next("next_wrong_checksum", feed("$N1,U,m,11,x*00\n"));
    show_next("next_part_too_long", feed(line("N1,U,m,11,aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")));
    show("next_keeps_pose_and_voice", 0);
    printf("pose_index_parada=%d\n", link_pose_index("parada"));
    printf("pose_index_error=%d\n", link_pose_index("error"));
    printf("pose_index_unknown=%d\n", link_pose_index("dormida"));
    return 0;
}
'''

BELLY_DRIVER = r'''
#include <cstdio>
#include <string>
#include "narsil/head_protocol.h"

static std::string Escape(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\n') {
            out += "\\n";
        } else {
            out += c;
        }
    }
    return out;
}

static void Lyric(const char* name, char seq, const std::string& text) {
    std::string joined;
    for (const std::string& line : HeadLyricLines(seq, text)) {
        joined += (joined.empty() ? "" : "|") + Escape(line);
    }
    std::printf("%s=%s\n", name, joined.c_str());
}

static void LyricNext(const char* name, char seq, const std::string& text) {
    std::string joined;
    for (const std::string& line : HeadLyricNextLines(seq, text)) {
        joined += (joined.empty() ? "" : "|") + Escape(line);
    }
    std::printf("%s=%s\n", name, joined.c_str());
}

static int Count(HeadLineDetector& detector, const std::string& bytes, HeadRequest wanted) {
    int found = 0;
    for (char c : bytes) {
        if (detector.Feed(static_cast<uint8_t>(c)) == wanted) {
            found++;
        }
    }
    return found;
}

static int Feed(HeadLineDetector& detector, const std::string& bytes) {
    return Count(detector, bytes, HeadRequest::kHello);
}

int main() {
    std::printf("hello_line=%s\n", Escape(HeadLine("N1,H")).c_str());
    std::printf("pose_line=%s\n", Escape(HeadPoseLine("parada", 1)).c_str());
    std::printf("pose_line_2=%s\n", Escape(HeadPoseLine("necesita", 2)).c_str());
    std::printf("voice_listening=%s\n", Escape(HeadVoiceLine("listening")).c_str());
    std::printf("voice_speaking=%s\n", Escape(HeadVoiceLine("speaking")).c_str());
    std::printf("voice_idle=%s\n", Escape(HeadVoiceLine("idle")).c_str());
    std::printf("emotion_happy=%s\n", Escape(HeadEmotionLine("happy")).c_str());
    std::printf("emotion_sleepy=%s\n", Escape(HeadEmotionLine("sleepy")).c_str());
    std::printf("emotion_invalid=%s\n", Escape(HeadEmotionLine("Happy!")).c_str());
    std::printf("emotion_null=%s\n", Escape(HeadEmotionLine(nullptr)).c_str());
    std::printf("send_server_name=%s\n", HeadEmotionToSend("robot_2"));
    std::printf("send_max_length=%s\n", HeadEmotionToSend("abcdefghijklmno"));
    std::printf("send_too_long=%s\n", HeadEmotionToSend("abcdefghijklmnop"));
    std::printf("send_empty=%s\n", HeadEmotionToSend(""));

    const struct {
        const char* name;
        DeviceState state;
    } states[] = {
        {"unknown", kDeviceStateUnknown},
        {"starting", kDeviceStateStarting},
        {"wifi_configuring", kDeviceStateWifiConfiguring},
        {"idle", kDeviceStateIdle},
        {"connecting", kDeviceStateConnecting},
        {"listening", kDeviceStateListening},
        {"speaking", kDeviceStateSpeaking},
        {"notifying", kDeviceStateNotifying},
        {"upgrading", kDeviceStateUpgrading},
        {"activating", kDeviceStateActivating},
        {"audio_testing", kDeviceStateAudioTesting},
        {"fatal_error", kDeviceStateFatalError},
    };
    for (const auto& entry : states) {
        std::printf("state_%s=%s,%s\n", entry.name, HeadPoseForState(entry.state, "terminado"),
                    HeadVoiceForState(entry.state));
    }

    HeadLineDetector detector;
    std::printf("hello=%d\n", Feed(detector, "$N1,H*1B\n"));
    std::printf("hello_crlf=%d\n", Feed(detector, "$N1,H*1B\r\n"));
    std::printf("hello_after_garbage=%d\n", Feed(detector, "\x01\xff$N1,H*1B\n"));
    std::printf("hello_wrong_checksum=%d\n", Feed(detector, "$N1,H*1C\n"));
    std::printf("hello_other_line=%d\n", Feed(detector, "$N1,V,idle*2D\n"));
    std::printf("hello_after_long_garbage=%d\n", Feed(detector, std::string(200, 'z') + "$N1,H*1B\n"));
    std::printf("hello_too_long=%d\n", Feed(detector, "$N1,H*1B" + std::string(70, ' ') + "\n"));
    std::printf("hello_with_nul=%d\n", Feed(detector, std::string("$N1,H\0*1B\n", 10)));
    std::printf("wake=%d\n", Count(detector, "$N1,W*04\n", HeadRequest::kWake));
    std::printf("wake_crlf=%d\n", Count(detector, "$N1,W*04\r\n", HeadRequest::kWake));
    std::printf("wake_after_garbage=%d\n", Count(detector, "\x01$N1,W*04\n", HeadRequest::kWake));
    std::printf("wake_wrong_checksum=%d\n", Count(detector, "$N1,W*05\n", HeadRequest::kWake));
    std::printf("wake_with_field=%d\n", Count(detector, "$N1,W,1*19\n", HeadRequest::kWake));
    std::printf("wake_is_not_hello=%d\n", Count(detector, "$N1,W*04\n", HeadRequest::kHello));
    std::printf("hello_is_not_wake=%d\n", Count(detector, "$N1,H*1B\n", HeadRequest::kWake));
    std::printf("screen_on=%s\n", Escape(HeadScreenLine(true)).c_str());
    std::printf("screen_off=%s\n", Escape(HeadScreenLine(false)).c_str());
    std::printf("lit_belly_on=%d\n", HeadScreenLit(true, false));
    std::printf("lit_belly_off=%d\n", HeadScreenLit(false, false));
    std::printf("lit_belly_off_lyrics=%d\n", HeadScreenLit(false, true));
    std::printf("lit_belly_on_lyrics=%d\n", HeadScreenLit(true, true));
    std::printf("lyrics_off=%s\n", Escape(HeadLyricsOffLine()).c_str());
    Lyric("lyric_short", '3', "Primera l\xc3\xadnea inventada");
    Lyric("lyric_note", '4', "");
    Lyric("lyric_dollar_and_tab", '5', "Cuesta $5\tnada");
    LyricNext("next_short", '3', "Segunda l\xc3\xadnea inventada");
    LyricNext("next_empty", '3', "");
    LyricNext("next_dollar_and_tab", '5', "Cuesta $5\tnada");
    LyricNext("next_commas", '4', "Uno, dos, tres");
    std::printf("seq_after_0=%c\n", HeadNextLyricSeq('0'));
    std::printf("seq_after_9=%c\n", HeadNextLyricSeq('9'));
    std::printf("seq_after_a=%c\n", HeadNextLyricSeq('a'));
    std::printf("seq_after_z=%c\n", HeadNextLyricSeq('z'));
    std::printf("seq_after_other=%c\n", HeadNextLyricSeq('#'));
    Lyric("split_words", '6', SPLIT_WORDS);
    Lyric("split_no_space", '7', SPLIT_NO_SPACE);
    Lyric("split_too_long", '8', SPLIT_TOO_LONG);
    Lyric("split_spaced", '9', SPLIT_SPACED);
    LyricNext("nsplit_words", '6', SPLIT_WORDS);
    LyricNext("nsplit_no_space", '7', SPLIT_NO_SPACE);
    LyricNext("nsplit_too_long", '8', SPLIT_TOO_LONG);
    LyricNext("nsplit_spaced", '9', SPLIT_SPACED);
    return 0;
}
'''

HEAD_EXPECTED = {
    "guide_pose": "1,necesita,2,idle",
    "guide_voice": "1,necesita,2,listening",
    "wrong_checksum": "0,necesita,2,listening",
    "lowercase_hex": "1,necesita,2,idle",
    "crlf": "1,necesita,2,speaking",
    "garbage_before": "1,parada,1,speaking",
    "restart_on_dollar": "1,parada,1,listening",
    "version_2": "0,parada,1,listening",
    "unknown_pose": "0,parada,1,listening",
    "stage_0": "0,parada,1,listening",
    "stage_6": "0,parada,1,listening",
    "stage_12": "0,parada,1,listening",
    "missing_stage": "0,parada,1,listening",
    "extra_field": "0,parada,1,listening",
    "unknown_voice": "0,parada,1,listening",
    "unknown_type": "0,parada,1,listening",
    "hello_ignored": "0,parada,1,listening",
    "no_checksum": "0,parada,1,listening",
    "empty_line": "0,parada,1,listening",
    "too_long": "0,parada,1,listening",
    "long_garbage": "0,parada,1,listening",
    "after_overflow": "1,terminado,5,listening",
    "two_lines": "2,error,3,idle",
    "embedded_nul": "0,error,3,idle",
    "empty_pose": "0,error,3,idle",
    "empty_stage": "0,error,3,idle",
    "empty_voice": "0,error,3,idle",
    "trailing_comma": "0,error,3,idle",
    "only_star": "0,error,3,idle",
    "only_dollar": "0,error,3,idle",
    "empty_body": "0,error,3,idle",
    "emotion_line": "1,happy",
    "emotion_keeps_pose_and_voice": "0,error,3,idle",
    "emotion_server_name": "1,robot_2",
    "emotion_uppercase": "0,robot_2",
    "emotion_space": "0,robot_2",
    "emotion_too_long": "0,robot_2",
    "emotion_max_length": "1,abcdefghijklmno",
    "emotion_empty": "0,abcdefghijklmno",
    "emotion_extra_field": "0,abcdefghijklmno",
    "light_off": "1,1,0,000000,0,0",
    "light_on": "1,2,0,000000,0,0",
    "light_bri": "1,3,50,000000,0,0",
    "light_bri_0": "1,3,0,000000,0,0",
    "light_bri_100": "1,3,100,000000,0,0",
    "light_bri_101": "0,0,0,000000,0,0",
    "light_bri_negative": "0,0,0,000000,0,0",
    "light_bri_text": "0,0,0,000000,0,0",
    "light_bri_four_digits": "0,0,0,000000,0,0",
    "light_bri_missing": "0,0,0,000000,0,0",
    "light_rgb": "1,4,0,ff0080,0,0",
    "light_rgb_uppercase": "1,4,0,ff0080,0,0",
    "light_rgb_short": "0,0,0,000000,0,0",
    "light_rgb_not_hex": "0,0,0,000000,0,0",
    "light_white": "1,5,0,000000,126,129",
    "light_white_256": "0,0,0,000000,0,0",
    "light_white_missing": "0,0,0,000000,0,0",
    "light_too_many_fields": "0,0,0,000000,0,0",
    "light_unknown": "0,0,0,000000,0,0",
    "light_extra_field": "0,0,0,000000,0,0",
    "light_wrong_checksum": "0,0,0,000000,0,0",
    "light_keeps_pose_and_voice": "1,error,3,idle",
    "light_keeps_emotion": "0,abcdefghijklmno",
    "screen_starts_on": "0,on,abcdefghijklmno",
    "screen_off": "1,off,abcdefghijklmno",
    "screen_off_again": "1,off,abcdefghijklmno",
    "screen_unknown_value": "0,off,abcdefghijklmno",
    "screen_extra_field": "0,off,abcdefghijklmno",
    "screen_missing_value": "0,off,abcdefghijklmno",
    "screen_uppercase": "0,off,abcdefghijklmno",
    "screen_wrong_checksum": "0,off,abcdefghijklmno",
    "screen_on": "1,on,abcdefghijklmno",
    "screen_keeps_pose_and_voice": "2,error,3,idle",
    "backlight_on": "100",
    "backlight_off": "0",
    "backlight_silent_belly": "20",
    "backlight_silent_belly_after_off": "20",
    "lyrics_initial": "0,0,",
    "lyrics_line": "1,2,Hola",
    "lyrics_note": "1,1,",
    "lyrics_first_part": "1,1,",
    "lyrics_second_part": "1,2,Una línea partida",
    "lyrics_parts_out_of_order": "2,2,ab",
    "lyrics_repeat": "2,2,ab",
    "lyrics_new_view": "2,2,ab",
    "lyrics_old_part_dropped": "1,2,ab",
    "lyrics_new_view_done": "2,2,yz",
    "lyrics_commas": "1,2,Uno, dos, tres",
    "lyrics_longest_part": "1,2," + "a" * 50,
    "lyrics_keep_pose_and_voice": "0,error,3,idle",
    "lyrics_off": "1,0,",
    "lyrics_uppercase_seq": "0,0,",
    "lyrics_part_0": "0,0,",
    "lyrics_part_after_count": "0,0,",
    "lyrics_too_many_parts": "0,0,",
    "lyrics_no_comma": "0,0,",
    "lyrics_no_text_field": "0,0,",
    "lyrics_tab": "0,0,",
    "lyrics_off_extra": "0,0,",
    "lyrics_empty": "0,0,",
    "lyrics_seq_only": "0,0,",
    "lyrics_wrong_checksum": "0,0,",
    "lyrics_seq_view": "2,2,old line",
    "lyrics_seq_reused_first_part": "1,2,old line",
    "lyrics_seq_reused_done": "1,2,new view",
    "next_off": "1,0,,",
    "next_view_has_none": "1,2,Linea,",
    "next_complete": "1,2,Linea,Siguiente",
    "next_repeat_keeps_it": "1,2,Linea,Siguiente",
    "next_new_view_has_none": "1,2,Otra,",
    "next_first_part": "1,2,Otra,",
    "next_second_part": "1,2,Otra,uno dos",
    "next_out_of_order": "3,2,E,ab",
    "next_commas": "2,2,F,Uno, dos, tres",
    "next_longest_part": "1,2,F," + "a" * 50,
    "next_other_view_ignored": "2,2,G,",
    "next_reused_seq_forgets_parts": "5,2,H2,",
    "next_empty_text": "2,2,J,",
    "next_cleared_by_empty": "3,2,K,",
    "next_with_note": "2,1,,Primera",
    "next_off_clears_it": "1,0,,",
    "next_after_off_ignored": "1,0,,",
    "next_bad_lines_setup": "2,2,M,keep",
    "next_uppercase_seq": "0,2,M,keep",
    "next_part_0": "0,2,M,keep",
    "next_part_after_count": "0,2,M,keep",
    "next_too_many_parts": "0,2,M,keep",
    "next_no_comma": "0,2,M,keep",
    "next_no_text_field": "0,2,M,keep",
    "next_tab": "0,2,M,keep",
    "next_off_is_not_a_view": "0,2,M,keep",
    "next_empty_body": "0,2,M,keep",
    "next_seq_only": "0,2,M,keep",
    "next_wrong_checksum": "0,2,M,keep",
    "next_part_too_long": "0,2,M,keep",
    "next_keeps_pose_and_voice": "0,error,3,idle",
    "pose_index_parada": "0",
    "pose_index_error": "4",
    "pose_index_unknown": "-1",
}

BELLY_EXPECTED = {
    "hello_line": "$N1,H*1B\\n",
    "pose_line": "$N1,P,parada,1*35\\n",
    "pose_line_2": "$N1,P,necesita,2*33\\n",
    "voice_listening": "$N1,V,listening*40\\n",
    "voice_speaking": "$N1,V,speaking*25\\n",
    "voice_idle": "$N1,V,idle*2D\\n",
    "emotion_happy": "$N1,E,happy*4A\\n",
    "emotion_sleepy": "$N1,E,sleepy*2C\\n",
    "emotion_invalid": "$N1,E,neutral*4F\\n",
    "emotion_null": "$N1,E,neutral*4F\\n",
    "send_server_name": "robot_2",
    "send_max_length": "abcdefghijklmno",
    "send_too_long": "neutral",
    "send_empty": "neutral",
    "state_unknown": "terminado,idle",
    "state_starting": "trabajando,idle",
    "state_wifi_configuring": "necesita,idle",
    "state_idle": "terminado,idle",
    "state_connecting": "trabajando,idle",
    "state_listening": "terminado,listening",
    "state_speaking": "terminado,speaking",
    "state_notifying": "terminado,idle",
    "state_upgrading": "trabajando,idle",
    "state_activating": "trabajando,idle",
    "state_audio_testing": "necesita,listening",
    "state_fatal_error": "error,idle",
    "hello": "1",
    "hello_crlf": "1",
    "hello_after_garbage": "1",
    "hello_wrong_checksum": "0",
    "hello_other_line": "0",
    "hello_after_long_garbage": "1",
    "hello_too_long": "0",
    "hello_with_nul": "0",
    "wake": "1",
    "wake_crlf": "1",
    "wake_after_garbage": "1",
    "wake_wrong_checksum": "0",
    "wake_with_field": "0",
    "wake_is_not_hello": "0",
    "hello_is_not_wake": "0",
    "lit_belly_on": "1",
    "lit_belly_off": "0",
    "lit_belly_off_lyrics": "1",
    "lit_belly_on_lyrics": "1",
}


SPLIT_TEXTS = {
    "SPLIT_WORDS": "Una línea larga inventada para probar que el corte cae justo antes de un espacio",
    "SPLIT_NO_SPACE": "a" + "ñ" * 59,
    "SPLIT_TOO_LONG": "palabra " * 80,
    "SPLIT_SPACED": "a " + "x" * 50 + " " + "y" * 67,
}


def c_string(text):
    return '"' + "".join(f"\\{byte:03o}" for byte in text.encode("utf-8")) + '"'


SPLIT_DEFINITIONS = "".join(
    f"static const std::string {name} = {c_string(text)};\n" for name, text in SPLIT_TEXTS.items()
)


def framed(body):
    checksum = 0
    for byte in body.encode("utf-8"):
        checksum ^= byte
    return f"${body}*{checksum:02X}\\n"


BELLY_EXPECTED.update(
    {
        "screen_on": framed("N1,S,on"),
        "screen_off": framed("N1,S,off"),
        "lyrics_off": framed("N1,Y,off"),
        "lyric_short": framed("N1,Y,3,11,Primera línea inventada"),
        "lyric_note": framed("N1,Y,4,11,"),
        "lyric_dollar_and_tab": framed("N1,Y,5,11,Cuesta S5 nada"),
        "next_short": framed("N1,U,3,11,Segunda línea inventada"),
        "next_empty": "",
        "next_dollar_and_tab": framed("N1,U,5,11,Cuesta S5 nada"),
        "next_commas": framed("N1,U,4,11,Uno, dos, tres"),
        "seq_after_0": "1",
        "seq_after_9": "a",
        "seq_after_a": "b",
        "seq_after_z": "0",
        "seq_after_other": "0",
    }
)
HEAD_EXPECTED["wake_line"] = framed("N1,W")


def lyric_parts(value, kind="Y"):
    parts = []
    for line in value.split("|"):
        assert line.endswith("\\n"), line
        frame = line[: -len("\\n")]
        assert len(frame.encode("utf-8")) <= 64, frame
        body = frame[1:-3]
        assert framed(body) == line, line
        _, body_kind, seq, position, text = body.split(",", 4)
        assert body_kind == kind, body
        parts.append((seq, position, text))
    return parts


ROUND_TRIP_DRIVER = r'''
#include <stdio.h>
#include "link_proto.h"

int main(int argc, char **argv) {
    static head_state_t state;
    static link_reader_t reader;
    link_reader_reset(&reader);
    int c, valid = 0;
    while ((c = getchar()) != EOF) {
        if (link_reader_feed(&reader, (uint8_t)c, &state)) valid++;
    }
    if (argc > 1 && argv[1][0] == 'n') {
        printf("%s", state.lyrics_next);
        return 0;
    }
    if (argc > 1 && argv[1][0] == 's') {
        printf("%d,%s", valid, state.screen_off ? "off" : "on");
        return 0;
    }
    printf("%d,%d,%s", valid, (int)state.lyrics, state.lyrics_text);
    return 0;
}
'''


def belly_lines_as_sent(value):
    return value.replace("|", "").replace("\\n", "\n").encode("utf-8")


def run_driver(compiler_env, default, source, suffix, args):
    compiler = shlex.split(os.environ.get(compiler_env, default))
    if not compiler or shutil.which(compiler[0]) is None:
        raise unittest.SkipTest(f"requires a host compiler ({default})")
    with tempfile.TemporaryDirectory() as directory:
        driver = Path(directory) / f"driver{suffix}"
        driver.write_text(source)
        binary = Path(directory) / "driver"
        subprocess.run(
            [*compiler, "-Wall", "-Wextra", "-Werror", *args, str(driver), "-o", str(binary)],
            check=True,
        )
        output = subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout
    return dict(line.split("=", 1) for line in output.splitlines())


class HeadLinkProtocolTest(unittest.TestCase):
    def test_head_parses_guide_lines_and_rejects_bad_ones(self):
        results = run_driver(
            "CC",
            "cc",
            HEAD_DRIVER,
            ".c",
            ["-std=c11", f"-I{ROOT / 'head' / 'main'}", str(ROOT / "head" / "main" / "link_proto.c")],
        )
        self.assertEqual(results, HEAD_EXPECTED)

    def belly_results(self):
        return run_driver(
            "CXX",
            "c++",
            BELLY_DRIVER.replace('#include "narsil/head_protocol.h"\n', '#include "narsil/head_protocol.h"\n'
                                 + SPLIT_DEFINITIONS),
            ".cc",
            ["-std=c++17", f"-I{ROOT / 'main'}", str(ROOT / "main" / "narsil" / "head_protocol.cc")],
        )

    def test_belly_formats_lines_maps_states_and_detects_hello(self):
        results = self.belly_results()
        self.assertEqual({k: v for k, v in results.items() if not k.startswith(("split_", "nsplit_"))}, BELLY_EXPECTED)

    def test_belly_splits_long_lyrics_into_lines_that_fit_the_link(self):
        results = self.belly_results()
        for name, seq, text in (
            ("split_words", "6", SPLIT_TEXTS["SPLIT_WORDS"]),
            ("split_no_space", "7", SPLIT_TEXTS["SPLIT_NO_SPACE"]),
            ("split_spaced", "9", SPLIT_TEXTS["SPLIT_SPACED"]),
        ):
            with self.subTest(name=name):
                parts = lyric_parts(results[name])
                self.assertGreater(len(parts), 1)
                self.assertEqual({seq for seq, _, _ in parts}, {seq})
                self.assertEqual(
                    [position for _, position, _ in parts], [f"{k}{len(parts)}" for k in range(1, len(parts) + 1)]
                )
                self.assertEqual("".join(part for _, _, part in parts), text)
        for name in ("split_words", "split_no_space", "split_spaced"):
            with self.subTest(full_parts=name):
                parts = lyric_parts(results[name])
                self.assertTrue(all(len(part.encode("utf-8")) >= 47 for _, _, part in parts[:-1]))
        self.assertEqual(len(lyric_parts(results["split_spaced"])), 3)
        self.assertTrue(all(len(lyric_parts(results[name])) <= 4 for name in results if name.startswith("split_")))
        too_long = lyric_parts(results["split_too_long"])
        self.assertEqual([position for _, position, _ in too_long][-1], "44")
        self.assertTrue(SPLIT_TEXTS["SPLIT_TOO_LONG"].startswith("".join(part for _, _, part in too_long)))

    def test_belly_splits_the_next_line_like_the_current_one(self):
        results = self.belly_results()
        for name, seq, text in (
            ("nsplit_words", "6", SPLIT_TEXTS["SPLIT_WORDS"]),
            ("nsplit_no_space", "7", SPLIT_TEXTS["SPLIT_NO_SPACE"]),
            ("nsplit_spaced", "9", SPLIT_TEXTS["SPLIT_SPACED"]),
        ):
            with self.subTest(name=name):
                parts = lyric_parts(results[name], "U")
                self.assertGreater(len(parts), 1)
                self.assertEqual({seq for seq, _, _ in parts}, {seq})
                self.assertEqual(
                    [position for _, position, _ in parts], [f"{k}{len(parts)}" for k in range(1, len(parts) + 1)]
                )
                self.assertEqual("".join(part for _, _, part in parts), text)
                self.assertTrue(all(len(part.encode("utf-8")) >= 47 for _, _, part in parts[:-1]))
                # The same text splits the same way as a current line.
                self.assertEqual(
                    [part for _, _, part in parts],
                    [part for _, _, part in lyric_parts(results[name[1:]])],
                )
        too_long = lyric_parts(results["nsplit_too_long"], "U")
        self.assertEqual([position for _, position, _ in too_long][-1], "44")
        self.assertTrue(SPLIT_TEXTS["SPLIT_TOO_LONG"].startswith("".join(part for _, _, part in too_long)))

    def test_the_head_shows_what_the_belly_sends(self):
        results = self.belly_results()
        compiler = shlex.split(os.environ.get("CC", "cc"))
        if not compiler or shutil.which(compiler[0]) is None:
            raise unittest.SkipTest("requires a host compiler (cc)")
        with tempfile.TemporaryDirectory() as directory:
            driver = Path(directory) / "round_trip.c"
            driver.write_text(ROUND_TRIP_DRIVER)
            binary = Path(directory) / "round_trip"
            subprocess.run(
                [*compiler, "-Wall", "-Wextra", "-Werror", "-std=c11", f"-I{ROOT / 'head' / 'main'}", str(driver),
                 str(ROOT / "head" / "main" / "link_proto.c"), "-o", str(binary)],
                check=True,
            )

            def head_after(*names, field=None):
                sent = b"".join(belly_lines_as_sent(results[name]) for name in names)
                args = [str(binary)] if field is None else [str(binary), field]
                return subprocess.run(args, input=sent, check=True, capture_output=True).stdout.decode("utf-8")

            self.assertEqual(head_after("lyric_short"), "1,2,Primera línea inventada")
            self.assertEqual(head_after("lyric_note"), "1,1,")
            self.assertEqual(head_after("lyric_short", "lyrics_off"), "2,0,")
            # The belly turns the head dark and lights it again; lyrics are left as they are.
            self.assertEqual(head_after("screen_off", field="screen"), "1,off")
            self.assertEqual(head_after("screen_off", "screen_on", field="screen"), "2,on")
            self.assertEqual(head_after("lyric_short", "screen_off"), "2,2,Primera línea inventada")
            for name in ("split_words", "split_no_space", "split_spaced"):
                with self.subTest(name=name):
                    parts = len(lyric_parts(results[name]))
                    self.assertEqual(head_after(name), f"{parts},2,{SPLIT_TEXTS[name.upper()]}")

            # The next line the belly sends after a view shows under it on the head.
            self.assertEqual(head_after("lyric_short", "next_short"), "2,2,Primera línea inventada")
            self.assertEqual(head_after("lyric_short", "next_short", field="next"), "Segunda línea inventada")
            self.assertEqual(head_after("lyric_note", "next_commas", field="next"), "Uno, dos, tres")
            self.assertEqual(head_after("lyric_short", field="next"), "")
            # The belly repeats the whole view every few seconds: the next line stays.
            self.assertEqual(
                head_after("lyric_short", "next_short", "lyric_short", "next_short", "lyric_short", field="next"),
                "Segunda línea inventada",
            )
            # A new view has no next line until its own U lines arrive.
            self.assertEqual(head_after("lyric_short", "next_short", "lyric_note", field="next"), "")
            self.assertEqual(head_after("lyric_short", "next_short", "lyrics_off", field="next"), "")
            for name in ("split_words", "split_no_space", "split_spaced"):
                with self.subTest(next_of=name):
                    parts = len(lyric_parts(results[name]))
                    sent = len(lyric_parts(results["n" + name], "U"))
                    self.assertEqual(head_after(name, "n" + name), f"{parts + sent},2,{SPLIT_TEXTS[name.upper()]}")
                    self.assertEqual(head_after(name, "n" + name, field="next"), SPLIT_TEXTS[name.upper()])


if __name__ == "__main__":
    unittest.main()
