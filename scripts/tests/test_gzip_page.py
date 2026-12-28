import gzip
import unittest
from pathlib import Path

from scripts.gzip_page import pack


ROOT = Path(__file__).resolve().parents[2]


class GzipPageTest(unittest.TestCase):
    def test_wifi_page_round_trip(self):
        page = (ROOT / "third_party/esp-wifi-connect/assets/wifi_configuration.html").read_bytes()
        data = pack(page)
        self.assertEqual(gzip.decompress(data), page)
        self.assertEqual(data[4:8], bytes(4))
        self.assertLess(len(data), len(page))

    def test_panel_includes_icons(self):
        panel = ROOT / "main/panel"
        page = (panel / "panel_ui.html").read_bytes()
        icons = (panel / "ha_icons.inc").read_bytes()
        data = pack(page, icons)
        html = gzip.decompress(data)
        self.assertIn(b"const haIcons =", html)
        self.assertNotIn(b"/* HA_ICONS */", html)
        self.assertLess(len(data), len(page))

    def test_missing_or_duplicate_icon_marker_fails_build(self):
        for page in (b"", b"/* HA_ICONS */" * 2):
            with self.assertRaises(ValueError):
                pack(page, b'R"ICONS(test)ICONS"')
