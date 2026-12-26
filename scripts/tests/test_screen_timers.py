"""Check the screen schedules and the real neutral portrait on the host."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BOARD = ROOT / "main/boards/sunton/esp32-8048s050c"

TEST = r"""
#include <cassert>
#include <cstdio>
#include <vector>
#include "panel/screen_timers.h"
#include "avatar_background.h"
int main(int argc, char** argv) {
    panel::ScreenTimers t;
    assert(t.Valid() && !t.dark_enabled && !t.idle_enabled);
    assert(!t.ShouldDim(10000000));
    t.dark_enabled = 1;
    for (int m=0; m<1440; ++m)
        assert(t.DarkAt(m)==(m>=1260 || m<480));
    t.start=0; t.end=1;
    assert(t.DarkAt(0) && !t.DarkAt(1));
    t.start=t.end;
    assert(!t.Valid());
    t.start=50; t.end=1440;
    assert(!t.Valid());
    t.end=200;
    t.idle_enabled=1; t.delay=2;
    assert(t.Valid() && !t.ShouldDim(119999) && t.ShouldDim(120000));
    t.minutes=0;
    assert(t.Valid() && !t.ShouldDim(1999) && t.ShouldDim(2000));
    t.delay=0;
    assert(!t.Valid());
    t.delay=30; t.brightness=0;
    assert(!t.Valid());
    t.brightness=101;
    assert(!t.Valid());
    constexpr int w=sunton_avatar::kSide;
    std::vector<uint16_t> base(w*w);
    auto f=fopen(argv[1],"rb");
    assert(f && fread(base.data(),2,w*w,f)==w*w);
    fclose(f);
    auto frame=base;
    const uint16_t bg=0xe77e;
    sunton_avatar::Composite(reinterpret_cast<uint8_t*>(frame.data()),
                             reinterpret_cast<uint8_t*>(base.data()),bg);
    for(int i=0;i<w;++i){
        assert(frame[i]==bg && frame[w*i]==bg && frame[w*i+w-1]==bg);
    }
    // Include the dark eyes, mouth and all three animation patches.
    for(int y=142;y<282;++y)
        for(int x=(y<230?64:103);x<(y<230?252:197);++x)
            assert(frame[y*w+x]==base[y*w+x]);
}
"""


class ScreenTests(unittest.TestCase):
    def test_schedule_idle_and_avatar(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path / "test.cc").write_text(TEST)
            subprocess.run(["c++", "-std=c++20", "-I", ROOT / "main", "-I", BOARD,
                            "test.cc", "-o", "test"], cwd=path, check=True)
            subprocess.run([path / "test", BOARD / "avatar/sunton_avatar_base.rgb565"],
                           cwd=path, check=True)
