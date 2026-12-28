"""Check the radio resampler math and the wiring that is visible without a board."""

import os
import pathlib
import shlex
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
PLAYER = ROOT / "main" / "radio" / "radio_player.cc"
PANEL_SERVER = ROOT / "main" / "panel" / "panel_server.cc"
PANEL_UI = ROOT / "main" / "panel" / "panel_ui.html"
APPLICATION = ROOT / "main" / "application.cc"
MCP_SERVER = ROOT / "main" / "mcp_server.cc"
CMAKE = ROOT / "main" / "CMakeLists.txt"


class RadioResamplerTests(unittest.TestCase):
    def compile_and_run(self, driver):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        if not compiler or shutil.which(compiler[0]) is None:
            self.skipTest("requires a host C++ compiler")
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)
            source = path / "resampler.cc"
            source.write_text(driver, encoding="utf-8")
            executable = path / "resampler"
            compiled = subprocess.run(
                compiler + ["-std=c++23", str(source), "-o", str(executable)],
                capture_output=True, text=True,
            )
            self.assertEqual(compiled.returncode, 0, compiled.stdout + compiled.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_resampler_keeps_a_constant_level_and_the_rate_ratio(self):
        text = PLAYER.read_text()
        start = text.index("class Resampler")
        end = text.index("\n};", start) + len("\n};")
        resampler = text[start:end]
        driver = f'''
            #include <cassert>
            #include <cmath>
            #include <cstddef>
            #include <cstdint>
            #include <vector>

            {resampler}

            int main() {{
                Resampler resampler;
                std::vector<int16_t> out;
                // A constant level must survive interpolation untouched.
                resampler.Reset(44100, 24000);
                std::vector<int16_t> flat(4096, 1000);
                out.clear();
                resampler.Process(flat.data(), flat.size(), &out);
                assert(!out.empty());
                for (auto sample : out) {{
                    assert(std::abs(sample - 1000) <= 1);
                }}

                // 44100 -> 24000 keeps roughly the same duration.
                resampler.Reset(44100, 24000);
                out.clear();
                std::vector<int16_t> ramp(44100);
                for (size_t i = 0; i < ramp.size(); ++i) {{
                    ramp[i] = static_cast<int16_t>(i % 2000);
                }}
                resampler.Process(ramp.data(), ramp.size(), &out);
                const long expected = 24000;
                const long delta = static_cast<long>(out.size()) - expected;
                assert(delta >= -3 && delta <= 3);

                // Chunk boundaries must not shift the phase: one call and two
                // halves produce the same samples.
                Resampler once;
                once.Reset(48000, 24000);
                std::vector<int16_t> whole;
                std::vector<int16_t> sine(4800);
                for (size_t i = 0; i < sine.size(); ++i) {{
                    sine[i] = static_cast<int16_t>(10000 * std::sin(i * 0.05));
                }}
                once.Process(sine.data(), sine.size(), &whole);
                Resampler split;
                split.Reset(48000, 24000);
                std::vector<int16_t> halves;
                split.Process(sine.data(), 2000, &halves);
                split.Process(sine.data() + 2000, sine.size() - 2000, &halves);
                assert(halves.size() + 1 >= whole.size());
                for (size_t i = 0; i + 1 < halves.size() && i < whole.size(); ++i) {{
                    assert(std::abs(halves[i] - whole[i]) <= 1);
                }}
                // Network and MPEG boundaries need not align with output ticks.
                for (int rate : {{8000, 22050, 44100, 48000}}) {{
                    once.Reset(rate, 24000);
                    split.Reset(rate, 24000);
                    whole.clear();
                    halves.clear();
                    once.Process(ramp.data(), ramp.size(), &whole);
                    size_t offset = 0;
                    while (offset < ramp.size()) {{
                        size_t n = 1 + offset % 1152;
                        if (n > ramp.size() - offset) n = ramp.size() - offset;
                        split.Process(ramp.data() + offset, n, &halves);
                        offset += n;
                    }}
                    assert(whole == halves);
                    assert(whole.size() == ((ramp.size() - 1) * 24000 + rate - 1) / rate);
                }}
                return 0;
            }}
        '''
        self.compile_and_run(driver)


    def test_handoff_closes_chat_only_for_playable_states(self):
        app = APPLICATION.read_text()
        method = app[app.index("bool Application::PrepareRadioPlayback()"):
                     app.index("void Application::AbortSpeaking")]
        self.compile_and_run(r"""
            #include <cassert>
            enum State { kDeviceStateIdle, kDeviceStateSpeaking, kDeviceStateListening,
                         kDeviceStateNotifying, kDeviceStateUpgrading };
            constexpr int kAbortReasonNone = 0;
            struct Application {
                State state;
                int closed = 0, aborted = 0;
                Application* protocol_ = this;
                struct Audio { int resets = 0; void ResetDecoder() { ++resets; } } audio_service_;
                State GetDeviceState() { return state; }
                bool SetDeviceState(State s) { state = s; return true; }
                bool IsAudioChannelOpened() { return true; }
                void CloseAudioChannel() { ++closed; }
                void AbortSpeaking(int) { ++aborted; }
                bool PrepareRadioPlayback();
            };
        """ + method + r"""
            int main() {
                for (int i = 0; i <= kDeviceStateUpgrading; ++i) {
                    Application app{static_cast<State>(i)};
                    bool allowed = i <= kDeviceStateListening;
                    assert(app.PrepareRadioPlayback() == allowed);
                    assert(app.closed == allowed && app.audio_service_.resets == allowed);
                    assert(app.aborted == (i == kDeviceStateSpeaking));
                    assert(app.state == (allowed ? kDeviceStateIdle : i));
                }
                Application local{kDeviceStateIdle};
                local.protocol_ = nullptr;
                assert(local.PrepareRadioPlayback() && !local.closed);
            }
        """)


SEARCH = ROOT / "main" / "radio" / "radio_search.cc"


def function(source, signature):
    start = source.index(signature)
    brace = source.index("{", start)
    depth, end = 1, brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


class RadioQueryTests(unittest.TestCase):
    def test_stream_quality_and_roks_mounts(self):
        header = ROOT / "main/radio/radio_quality.h"
        self.compile_and_run(f'#include "{header}"\n' + r"""
            #include <cassert>
            using namespace radio;
            int main() {
                assert(!AllowedRate(0) && !AllowedRate(-1) && !AllowedRate(129));
                assert(AllowedRate(128) && AllowedRate(32) && AllowedRate(64));
                assert(RateRank(64) < RateRank(32) && RateRank(32) < RateRank(128));
                assert(ParseRate("128") == 128);
                assert(ParseRate("128junk") == 0 && ParseRate("4294967297") == 0);
                assert(RoksRate("http://online.radioroks.ua/RadioROKS") == 128);
                assert(RoksRate("https://online.radioroks.ua/RadioROKS_Live") == 32);
                assert(!AllowedRate(RoksRate("https://online.radioroks.ua/RadioROKS_HD?x")));
                assert(!RoksRate("http://other.example/RadioROKS"));
            }
        """)

    def test_cyrillic_queries_become_latin_and_country_filters(self):
        source = SEARCH.read_text()
        parts = [
            function(source, "std::string Transliterate(const std::string& value)"),
            function(source, "std::string CountryCode(const std::string& query)"),
            function(source, "std::string StripQueryWords(const std::string& query)"),
        ]
        driver = "\n".join([
            "#include <algorithm>",
            "#include <cassert>",
            "#include <cctype>",
            "#include <cstring>",
            "#include <string>",
            *parts,
            'int main() {',
            # The station is named "Radio ROKS" in Radio Browser; the spoken
            # query is Cyrillic, so the name only matches after transliteration.
            '    assert(Transliterate("рокс") == "roks");',
            '    assert(Transliterate("Радио РОКС") == "radio roks");',
            '    assert(StripQueryWords("радио рокс украина") == "рокс");',
            '    assert(StripQueryWords("radio roks ukraine") == "roks ukraine");',
            '    assert(CountryCode("рокс украина") == "UA");',
            '    assert(CountryCode("наше радио беларусь") == "BY");',
            '    assert(CountryCode("рокс") == "");',
            '    return 0;',
            '}',
        ])
        self.compile_and_run(driver)

    # Reuse the compiler harness from the resampler test.
    compile_and_run = RadioResamplerTests.compile_and_run


class RadioWiringTests(unittest.TestCase):
    def test_panel_registers_the_playback_endpoints_within_its_handler_limit(self):
        server = PANEL_SERVER.read_text()
        table = server.split("const HandlerEntry kHandlers[] = {", 1)[1].split("};", 1)[0]
        self.assertIn("config.max_uri_handlers = sizeof(kHandlers) / sizeof(kHandlers[0]);", server)
        for path in ("/api/v1/radio/playback", "/api/v1/radio/play", "/api/v1/radio/stop",
                     "/api/v1/home-assistant/entities", "/api/v1/home-assistant/dashboard"):
            self.assertIn('"' + path + '"', table)

    def test_panel_ui_drives_the_playback_api(self):
        ui = PANEL_UI.read_text()
        self.assertIn("id=\"radio-playback\"", ui)
        self.assertIn("'/api/v1/radio/playback'", ui)
        self.assertIn("'/api/v1/radio/play'", ui)
        self.assertIn("'/api/v1/radio/stop'", ui)

    def test_conversation_takes_the_speaker_from_the_radio(self):
        application = APPLICATION.read_text()
        self.assertIn("RadioPlayer::GetInstance().Pause()", application)
        self.assertIn("RadioPlayer::GetInstance().Resume()", application)

    def test_mcp_exposes_the_radio_tools(self):
        server = MCP_SERVER.read_text()
        for tool in ("self.radio.search", "self.radio.play", "self.radio.stop",
                     "self.radio.add_favorite"):
            self.assertIn('"' + tool + '"', server)

    def test_module_switches_reach_the_services(self):
        server = PANEL_SERVER.read_text()
        self.assertIn('"radio_enabled"', server)
        self.assertIn('"weather_enabled"', server)
        self.assertIn('"ha_enabled"', server)
        self.assertIn("GetModules().radio", (ROOT / "main/radio/radio_player.cc").read_text())
        self.assertIn("GetModules().weather",
                      (ROOT / "main/weather/weather_service.cc").read_text())
        ui = PANEL_UI.read_text()
        for box in ("mod-radio", "mod-weather", "mod-ha"):
            self.assertIn('id="' + box + '"', ui)

    def test_retired_widgets_do_not_hide_radio(self):
        ui = PANEL_UI.read_text()
        for box in ("w-weather", "w-radio"):
            self.assertNotIn(box, ui)
        board = (ROOT / "main/boards/sunton/esp32-8048s050c/sunton_voice_board.cc").read_text()
        self.assertNotIn("radio_widget", board)
        self.assertIn("radio_enabled = modules_.radio;", board)
        self.assertIn("EnsureStationListLocked", board)
        self.assertIn("OnRadioPageClicked", board)
        self.assertIn("ShowPageLocked", board)
        self.assertIn("CreateRailLocked", board)
        self.assertIn("OnStationRowClicked", board)

    def test_home_assistant_page_has_entities_and_toggle(self):
        board = (ROOT / "main/boards/sunton/esp32-8048s050c/sunton_voice_board.cc").read_text()
        self.assertIn("RefreshHaPageLocked", board)
        self.assertIn("ha::RefreshAsync(entity_id)", board)
        client = (ROOT / "main/home_assistant/ha_client.cc").read_text()
        self.assertIn('Request("/api/template"', client)
        self.assertIn("/api/services/", client)
        self.assertIn('"home_assistant/ha_client.cc"', (ROOT / "main/CMakeLists.txt").read_text())

    def test_clock_shows_only_hours_and_minutes(self):
        display = (ROOT / "main/display/lvgl_display/lvgl_display.cc").read_text()
        self.assertIn('"%H:%M"', display)
        self.assertNotIn("%d.%m.%Y", display)

    def test_starter_station_is_inserted_once(self):
        application = APPLICATION.read_text()
        self.assertIn("ConsumeSeedFlag", application)
        self.assertIn('seed.bitrate = 128;', application)
        self.assertNotIn("RadioROKS_HD", application)
        storage = (ROOT / "main/panel/panel_storage.cc").read_text()
        self.assertIn("bool PanelStorage::ConsumeSeedFlag", storage)

    def test_weather_line_is_published_to_the_display(self):
        self.assertIn("SetWeatherText",
                      (ROOT / "main/weather/weather_service.cc").read_text())
        board = (ROOT / "main/boards/sunton/esp32-8048s050c/sunton_voice_board.cc").read_text()
        self.assertIn("void SetWeatherText(const std::string& text) override", board)

    def test_cmake_builds_the_radio_module(self):
        cmake = CMAKE.read_text()
        self.assertIn('"radio/radio_player.cc"', cmake)
        self.assertIn('"radio/radio_search.cc"', cmake)


if __name__ == "__main__":
    unittest.main()
