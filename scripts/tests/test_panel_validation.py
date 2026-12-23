"""Host tests for the local panel URL and input validation helpers."""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]

TEST_MAIN = r'''
#include "panel_validation.h"

#include <cassert>
#include <iostream>
#include <string>

using namespace panel;

int main() {
    ParsedUrl parsed;
    std::string error;

    assert(ParseHttpUrl("https://radio.example.com/stream?x=1", false, parsed, &error));
    assert(parsed.scheme == "https");
    assert(parsed.host == "radio.example.com");
    assert(parsed.port == 443);
    assert(parsed.path == "/stream?x=1");
    assert(parsed.origin() == "https://radio.example.com");

    assert(ParseHttpUrl("HTTP://Example.COM:8080", false, parsed, &error));
    assert(parsed.scheme == "http");
    assert(parsed.host == "Example.COM");
    assert(parsed.port == 8080);
    assert(parsed.path == "/");

    assert(!ParseHttpUrl("ftp://example.com/stream", false, parsed, &error));
    assert(!ParseHttpUrl("http://user:pass@example.com/stream", false, parsed, &error));
    assert(!ParseHttpUrl("http://example.com:0/stream", false, parsed, &error));
    assert(!ParseHttpUrl("http://example.com:99999/stream", false, parsed, &error));
    assert(!ParseHttpUrl("http:///stream", false, parsed, &error));
    assert(!ParseHttpUrl("http://exa mple.com/stream", false, parsed, &error));
    assert(!ParseHttpUrl("http://example.com/a b", false, parsed, &error));

    // Public radio streams reject local and private destinations.
    assert(!IsValidHttpUrl("http://192.168.1.20:8000/stream", false, &error));
    assert(!IsValidHttpUrl("http://10.0.0.5/stream", false, &error));
    assert(!IsValidHttpUrl("http://172.16.0.1/stream", false, &error));
    assert(!IsValidHttpUrl("http://127.0.0.1:8000/stream", false, &error));
    assert(!IsValidHttpUrl("http://169.254.1.1/stream", false, &error));
    assert(!IsValidHttpUrl("http://localhost:8000/stream", false, &error));
    assert(!IsValidHttpUrl("http://radio.local/stream", false, &error));
    assert(!IsValidHttpUrl("http://[::1]:8000/stream", false, &error));
    assert(!IsValidHttpUrl("http://[fe80::1]/stream", false, &error));
    assert(!IsValidHttpUrl("http://[fd00::1]/stream", false, &error));
    assert(!IsValidHttpUrl("http://2130706433/stream", false, &error));
    assert(!IsValidHttpUrl("http://0177.0.0.1/stream", false, &error));
    assert(IsValidHttpUrl("http://93.184.216.34/stream", false, &error));
    // Home Assistant is expected to live on the LAN.
    assert(IsValidHttpUrl("http://192.168.1.10:8123", true, &error));
    assert(IsValidHttpUrl("http://localhost:8123", true, &error));
    assert(IsValidHttpUrl("http://[::1]:8123", true, &error));

    assert(IsValidText("Radio Station", 64));
    assert(!IsValidText("", 64));
    assert(IsValidText("", 64, true));
    assert(!IsValidText("bad\nname", 64));
    assert(!IsValidText(std::string(65, 'a'), 64));

    assert(IsValidSecret("abcDEF123-_.", 512));
    assert(!IsValidSecret("", 512));
    assert(!IsValidSecret("token with space", 512));
    assert(!IsValidSecret("token\n", 512));

    assert(IsValidStationId("1a2b3c4d"));
    assert(IsValidStationId("00000000"));
    assert(!IsValidStationId(""));
    assert(!IsValidStationId("ABCDEF12"));
    assert(!IsValidStationId("../../x"));

    std::string joined;
    assert(JoinUrlPath("http://192.168.1.10:8123/", "/api/", joined, &error));
    assert(joined == "http://192.168.1.10:8123/api/");
    assert(JoinUrlPath("http://192.168.1.10:8123/ha/", "/api/", joined, &error));
    assert(joined == "http://192.168.1.10:8123/ha/api/");
    assert(!JoinUrlPath("http://192.168.1.10:8123", "api/", joined, &error));

    std::string resolved;
    assert(ResolveRedirect("http://radio.example.com/a/b", "https://other.example.com/c",
                           resolved, &error));
    assert(resolved == "https://other.example.com/c");
    assert(ResolveRedirect("http://radio.example.com/a/b", "//cdn.example.com/c", resolved,
                           &error));
    assert(resolved == "http://cdn.example.com/c");
    assert(ResolveRedirect("http://radio.example.com/a/b", "/new", resolved, &error));
    assert(resolved == "http://radio.example.com/new");
    assert(ResolveRedirect("http://radio.example.com/a/b", "next", resolved, &error));
    assert(resolved == "http://radio.example.com/a/next");
    assert(ResolveRedirect("http://radio.example.com/a/b", "?x=1", resolved, &error));
    assert(resolved == "http://radio.example.com/a/b?x=1");
    assert(!ResolveRedirect("http://radio.example.com/a/b", "", resolved, &error));

    std::cout << "ok\n";
    return 0;
}
'''


class PanelValidationTest(unittest.TestCase):
    def test_validation_helpers(self):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        if not compiler or shutil.which(compiler[0]) is None:
            self.skipTest("requires a host C++ compiler")
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            (path / "test.cpp").write_text(TEST_MAIN, encoding="utf-8")
            executable = path / "panel_validation_test"
            command = [*compiler, "-std=c++23", "-Wall", "-Wextra", "-Werror", "-I",
                       str(ROOT / "main" / "panel"), str(path / "test.cpp"),
                       str(ROOT / "main" / "panel" / "panel_validation.cc"),
                       "-o", str(executable)]
            build = subprocess.run(command, text=True, capture_output=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(executable)], text=True, capture_output=True)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(run.stdout.strip(), "ok")


if __name__ == "__main__":
    unittest.main()
