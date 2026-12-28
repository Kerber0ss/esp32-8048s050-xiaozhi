import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]


class DiagnosticsTest(unittest.TestCase):
    def test_journal(self):
        code = r'''
#include "diagnostics.h"
#include <cassert>
using namespace diagnostics;
int main() {
    Journal log;
    assert(log.wake_to_listen == -1 && log.recognition_to_audio == -1);
    log.Record(Wake, 100);
    log.Record(Listen, 350);
    log.Record(Recognized, 600);
    log.Record(FirstAudio, 870);
    log.Record(FirstAudio, 900);
    assert(log.wake_to_listen == 250 && log.recognition_to_audio == 270);
    assert(log.counts[FirstAudio] == 1);
    log.Record(Listen, 950);
    log.Record(Recognized, 1000);
    log.Record(WifiDown, 1100);
    log.Record(FirstAudio, 1400);
    assert(log.recognition_to_audio == 270);
    for (int i = 0; i < 80; ++i)
        log.Record(HaError, 5000000000ULL + i);
    assert(log.counts[HaError] == 80 && log.written == 88);
    assert(log.entries[log.written % 64].ms == 5000000016ULL);
    assert(log.entries[(log.written-1) % 64].ms == 5000000079ULL);
}
'''
        with tempfile.TemporaryDirectory() as d:
            binary = Path(d) / "journal"
            subprocess.run(shlex.split(os.environ.get("CXX", "c++")) + [
                "-std=c++23", "-I", ROOT / "main", "-x", "c++", "-", "-o", binary
            ], input=code, text=True, check=True)
            subprocess.run([binary], check=True)

    def test_export_excludes_device_identifiers(self):
        source = (ROOT / "main/panel/panel_server.cc").read_text()
        handler = source.split("esp_err_t HandleDiagnostics(")[1].split("esp_err_t HandleStatus(")[0]
        for field in ("GetMacAddress", "GetIpAddress", "GetSsid", "PanelStorage", "token"):
            self.assertNotIn(field, handler)
