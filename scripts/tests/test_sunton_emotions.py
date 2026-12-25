"""Keep the Sunton emotion plates, the manifest, the firmware table and CMake in sync."""

import json
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
AVATAR_DIR = ROOT / "main" / "boards" / "sunton" / "esp32-8048s050c" / "avatar"
EMOTION_DIR = AVATAR_DIR / "emotions"
BOARD_SOURCE = ROOT / "main" / "boards" / "sunton" / "esp32-8048s050c" / "sunton_voice_board.cc"
CMAKE = ROOT / "main" / "CMakeLists.txt"

try:
    from PIL import Image

    HAS_PIL = True
except ImportError:
    HAS_PIL = False


class SuntonEmotionTests(unittest.TestCase):
    def manifest(self):
        with (EMOTION_DIR / "manifest.json").open() as handle:
            return json.load(handle)

    def test_manifest_names_have_plates(self):
        names = self.manifest()["emotions"]
        self.assertGreaterEqual(len(names), 8)
        for name in names:
            path = EMOTION_DIR / ("sunton_emotion_%s.jpg" % name)
            self.assertTrue(path.is_file(), "%s is missing" % path)

    @unittest.skipUnless(HAS_PIL, "requires Pillow")
    def test_plates_are_square_320_jpegs(self):
        for name in self.manifest()["emotions"]:
            path = EMOTION_DIR / ("sunton_emotion_%s.jpg" % name)
            with Image.open(path) as image:
                self.assertEqual(image.format, "JPEG", "%s is not a JPEG" % path)
                self.assertEqual(image.size, (320, 320), "%s has the wrong size" % path)

    def test_firmware_table_matches_the_manifest(self):
        source = BOARD_SOURCE.read_text()
        table = re.search(r"const EmotionPlate kEmotionPlates\[\] = \{(.*?)\};", source, re.S)
        self.assertIsNotNone(table, "kEmotionPlates is missing")
        ids = set(re.findall(r'\{"([a-z]+)", sunton_emotion_\1_jpg', table.group(1)))
        names = set(self.manifest()["emotions"])
        self.assertEqual(ids, names, "the plate table disagrees with manifest.json")
        for name in names:
            self.assertIn("sunton_emotion_%s_jpg" % name, source.replace("_length", ""))

    def test_cmake_embeds_every_plate(self):
        cmake = CMAKE.read_text()
        start = cmake.index("set(SUNTON_AVATAR_EMBED_FILES")
        end = cmake.index("set(MAIN_PRIV_REQUIRES_EXTRA", start)
        block = cmake[start:end]
        for name in self.manifest()["emotions"]:
            filename = "avatar/emotions/sunton_emotion_%s.jpg" % name
            self.assertIn(filename, block, "%s is not embedded" % filename)


if __name__ == "__main__":
    unittest.main()
