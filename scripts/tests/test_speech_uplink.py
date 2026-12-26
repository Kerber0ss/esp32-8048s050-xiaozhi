"""Run the firmware's Opus uplink policy with move-only packets on the host."""

import os
import pathlib
import shlex
import shutil
import subprocess
import tempfile
import unittest


class SpeechUplinkTest(unittest.TestCase):
    def test_auto_silence_speech_tail_reset_and_manual(self):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        if not compiler or not shutil.which(compiler[0]):
            self.skipTest("host C++ compiler unavailable")
        driver = r"""
#include "speech_uplink.h"
#include <cassert>
#include <memory>
#include <vector>

int main() {
    SpeechUplink<std::unique_ptr<int>, 60> uplink;
    std::vector<int> sent;
    auto feed = [&](int sequence, bool speech) {
        uplink.Push(std::make_unique<int>(sequence), speech, [&](auto frame) {
            assert(frame);
            sent.push_back(*frame);
        });
    };
    uplink.Reset(true);
    for (int i = 0; i < 48; ++i) feed(i, false);
    assert((sent == std::vector<int>{14, 29, 44}));
    sent.clear();
    feed(48, true);
    assert((sent == std::vector<int>{45, 46, 47, 48}));
    for (int i = 49; i <= 69; ++i) feed(i, i == 49);
    assert(sent.size() == 25);
    for (int i = 0; i < 25; ++i) assert(sent[i] == 45 + i);
    feed(70, false);
    feed(71, false);
    assert(sent.size() == 25);
    uplink.Reset(true);
    sent.clear();
    feed(72, true);
    assert((sent == std::vector<int>{72}));
    uplink.Reset(true);
    feed(73, false);
    assert(sent.size() == 1);
    uplink.Reset(false);
    feed(74, false);
    feed(75, true);
    assert((sent == std::vector<int>{72, 74, 75}));
}
"""
        include = pathlib.Path(__file__).resolve().parents[2] / "main" / "audio"
        with tempfile.TemporaryDirectory() as tmp:
            binary = pathlib.Path(tmp) / "uplink"
            subprocess.run(compiler + ["-std=c++23", "-I", str(include), "-x", "c++",
                                       "-", "-o", str(binary)], input=driver, text=True, check=True)
            subprocess.run([binary], check=True)
