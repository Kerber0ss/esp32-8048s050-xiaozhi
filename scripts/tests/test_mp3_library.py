"""Check music navigation without opening a filesystem or enabling a bus."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
RADIO = ROOT / "main/radio"

DRIVER = r'''
#include "mp3_library.h"
#include <cassert>
using namespace mp3;
int main() {
    assert(IsTrack("Music/Пример 01.Mp3"));
    for (auto s : {"..", "../a.mp3", "a/../b.mp3", "/a.mp3", "C:/a.mp3",
                   "a//b.mp3", "a/.mp3", "file.mp3.txt", "a\\b.mp3", "./a.mp3"})
        assert(!IsTrack(s));
    assert(Join("", "rock") == "rock");
    assert(Join("rock", "1.mp3") == "rock/1.mp3");
#ifdef FAKE_CARD
    assert(Ready());
    auto root = Browse("", 0);
    assert(root.more && root.entries.size()==2);
    assert(root.entries[0].folder && root.entries[0].name=="Music");
    assert(!root.entries[1].folder && root.entries[1].name=="one.MP3");
    assert(!Browse("../bad", 0).error.empty());
    assert(!Browse("Music", 70000).error.empty());
    assert(Browse("Music", 1).entries[0].name=="two.mp3");
    assert(!Open("../bad.mp3", 0));
    assert(!Open("Music/two.mp3", 123));
#else
    assert(!Ready());
    assert(!Browse("",0).error.empty());
    assert(!Open("Music/two.mp3",0));
#endif
}
'''

FAKE = r'''
struct Card : Storage {
    bool Ready() const override { return true; }
    Page CachedPage(const std::string& folder, unsigned page) override {
        if (folder.empty()) return {{{"Music",true},{"one.MP3",false},{"..",true},
                                   {"bad/entry",true},{"cover.jpg",false}},true,{}};
        assert(folder=="Music" && page==1);
        return {{{"two.mp3",false}},false,{}};
    }
    std::unique_ptr<File> Open(const std::string& path, size_t offset) override {
        assert(path=="Music/two.mp3" && offset==123);
        return {};
    }
};
Storage* Backend() { static Card card; return &card; }
'''


class Mp3LibraryTests(unittest.TestCase):
    def test_disabled_and_simulated_storage(self):
        source = (RADIO / "mp3_library.cc").read_text()
        disabled = "Storage* Backend() { return nullptr; }"
        self.assertIn(disabled, source)
        with tempfile.TemporaryDirectory() as tmp:
            for fake in (False, True):
                # Replace only the unbound driver in a temporary host translation unit.
                code = ("#include <cassert>\n#define FAKE_CARD\n" +
                        source.replace(disabled, FAKE)) if fake else source
                subprocess.run(["c++", "-std=c++20", f"-I{RADIO}", "-x", "c++", "-", "-o", "test"],
                               input=code + "\n" + DRIVER, text=True, cwd=tmp, check=True)
                subprocess.run(["./test"], cwd=tmp, check=True)

    def test_touch_controls_and_voice_gate(self):
        board = (ROOT / "main/boards/sunton/esp32-8048s050c/sunton_voice_board.cc").read_text()
        for item in ("MATERIAL_SYMBOLS_MUSIC_NOTE", "SetOutputVolume", "SetBrightness",
                     "lv_keyboard_create", "lv_textarea_set_password_mode", "SetDefaultSsid"):
            self.assertIn(item, board)
        server = (ROOT / "main/mcp_server.cc").read_text()
        block = server.split("if (mp3::Ready()) {", 1)[1].split("// Internet radio.", 1)[0]
        for action in ("list", "play", "stop"):
            self.assertIn("self.mp3." + action, block)
