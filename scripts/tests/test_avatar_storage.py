"""Keep the user-avatar canvas, the browser conversion and the storage layout in sync."""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
STORAGE_HEADER = ROOT / "main" / "avatar_storage.h"
BOARD_SOURCE = ROOT / "main" / "boards" / "sunton" / "esp32-8048s050c" / "sunton_voice_board.cc"
PANEL_UI = ROOT / "main" / "panel" / "panel_ui.cc"
PARTITION_TABLE = ROOT / "partitions" / "v2" / "16m_sunton_avatar.csv"

# nvs.h: a blob is limited to 508000 bytes or 97.6% of the partition, minus 4000.
NVS_BLOB_LIMIT = 508000
AVATAR_PARTITION_BYTES = 512 * 1024


def constant(source, pattern, label):
    match = re.search(pattern, source)
    if match is None:
        raise AssertionError("%s is missing" % label)
    return int(match.group(1))


class AvatarStorageTests(unittest.TestCase):
    def setUp(self):
        self.header = STORAGE_HEADER.read_text()
        self.board = BOARD_SOURCE.read_text()
        self.panel = PANEL_UI.read_text()

    def test_canvas_matches_the_builtin_avatar_and_the_panel(self):
        storage = constant(self.header, r"constexpr int kCanvas = (\d+);", "avatar::kCanvas")
        builtin = constant(self.board, r"constexpr int kAvatarCanvas = (\d+);", "kAvatarCanvas")
        browser = constant(self.panel, r"const AVATAR_SIZE = (\d+);", "panel AVATAR_SIZE")
        self.assertEqual(storage, builtin, "user avatar canvas differs from the built-in avatar")
        self.assertEqual(storage, browser, "the panel converts to a different canvas size")

    def test_canvas_bytes_fit_one_nvs_blob_and_the_partition(self):
        canvas = constant(self.header, r"constexpr int kCanvas = (\d+);", "avatar::kCanvas")
        pixel_bytes = canvas * canvas * 2
        self.assertLessEqual(pixel_bytes, NVS_BLOB_LIMIT, "one blob would not fit in NVS")
        self.assertLessEqual(pixel_bytes, AVATAR_PARTITION_BYTES // 2,
                             "the partition has no room for a working and a new copy")

    def test_partition_table_ends_at_the_flash_size(self):
        rows = []
        for line in PARTITION_TABLE.read_text().splitlines():
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            rows.append([cell.strip() for cell in line.split(",")])
        self.assertEqual(len(rows[-1]), 6, "last partition row is incomplete")
        offset = int(rows[-1][3], 16)
        size = int(rows[-1][4], 16)
        self.assertEqual(offset + size, 16 * 1024 * 1024, "the avatar partition must end flash")
        self.assertEqual(rows[-1][0], "avatar_data", "the last partition is not avatar_data")
        self.assertEqual(int(rows[-1][4], 16), AVATAR_PARTITION_BYTES,
                         "the avatar partition size changed; update the storage budget")


if __name__ == "__main__":
    unittest.main()
