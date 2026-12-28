"""The voice image always uses the embedded face, including on legacy layouts."""

import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
BOARD_SOURCE = ROOT / "main/boards/sunton/esp32-8048s050c/sunton_voice_board.cc"
PARTITION_TABLE = ROOT / "partitions/v2/16m_sunton_avatar.csv"
AVATAR_PARTITION_BYTES = 512 * 1024


class AvatarStorageTests(unittest.TestCase):
    def test_only_the_embedded_face_is_used(self):
        board = BOARD_SOURCE.read_text()
        self.assertIn("sunton_avatar_base_rgb565", board)
        self.assertIn("kEmotionPlates", board)
        self.assertNotIn("avatar::Load", board)
        self.assertNotIn("avatar_storage.cc", (ROOT / "main/CMakeLists.txt").read_text())
        for name in ("panel_ui.html", "panel_server.cc"):
            source = (ROOT / "main/panel" / name).read_text()
            self.assertNotIn("/api/v1/avatar", source)
            self.assertNotIn("avatar-upload", source)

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
