"""Keep the built-in Sunton avatar sources, binaries and firmware constants in sync."""

import json
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))

import gen_sunton_avatar as gen  # noqa: E402

AVATAR_DIR = ROOT / "main" / "boards" / "sunton" / "esp32-8048s050c" / "avatar"
BOARD_SOURCE = ROOT / "main" / "boards" / "sunton" / "esp32-8048s050c" / "sunton_voice_board.cc"

try:
    import PIL  # noqa: F401

    HAS_PIL = True
except ImportError:
    HAS_PIL = False


class SuntonAvatarTests(unittest.TestCase):
    def manifest(self):
        with (AVATAR_DIR / "manifest.json").open() as handle:
            return json.load(handle)

    def board_source(self):
        return BOARD_SOURCE.read_text()

    @unittest.skipUnless(HAS_PIL, "requires Pillow")
    def test_committed_binaries_match_the_png_sources(self):
        gen.generate(check_only=True)

    @unittest.skipUnless(HAS_PIL, "requires Pillow")
    def test_layer_geometry_matches_the_firmware_constants(self):
        manifest = self.manifest()
        source = self.board_source()
        layers = {layer["id"]: layer for layer in manifest["layers"]}
        constants = {
            "kPatchBlinkL": layers["eyes_blink_l"],
            "kPatchBlinkR": layers["eyes_blink_r"],
            "kPatchMouth": layers["mouth_talk"],
        }
        for name, layer in constants.items():
            match = re.search(
                r"constexpr AvatarPatch %s\{(\d+), (\d+), (\d+), (\d+)\};" % name, source
            )
            self.assertIsNotNone(match, "%s is missing from the board source" % name)
            self.assertEqual(
                [int(group) for group in match.groups()],
                [layer["x"], layer["y"], layer["w"], layer["h"]],
                "%s disagrees with manifest.json" % name,
            )
        canvas = manifest["canvas"]
        self.assertIn(
            "constexpr int kAvatarCanvas = %d;" % canvas[0],
            source,
            "the avatar canvas disagrees with manifest.json",
        )

    def test_embedded_sizes_match_the_layer_planes(self):
        manifest = self.manifest()
        source = self.board_source()
        layers = {layer["id"]: layer for layer in manifest["layers"]}
        sizes = {
            "kAvatarBaseBytes": manifest["canvas"][0] * manifest["canvas"][1] * 2,
            "kAvatarBlinkLBytes": layers["eyes_blink_l"]["w"] * layers["eyes_blink_l"]["h"] * 3,
            "kAvatarBlinkRBytes": layers["eyes_blink_r"]["w"] * layers["eyes_blink_r"]["h"] * 3,
            "kAvatarMouthBytes": layers["mouth_talk"]["w"] * layers["mouth_talk"]["h"] * 3,
        }
        for name, size in sizes.items():
            match = re.search(r"constexpr uint32_t %s = ([^;]+);" % name, source)
            self.assertIsNotNone(match, "%s is missing from the board source" % name)
            # The constant is written as a literal product (e.g. 80u * 88u * 3u).
            factors = [int(part.strip().rstrip("u")) for part in match.group(1).split("*")]
            product = 1
            for factor in factors:
                product *= factor
            self.assertEqual(product, size, "%s disagrees with manifest.json" % name)

    def test_voice_cmake_embeds_the_avatar_planes(self):
        cmake = (ROOT / "main" / "CMakeLists.txt").read_text()
        start = cmake.index("set(SUNTON_AVATAR_EMBED_FILES")
        end = cmake.index("set(MAIN_PRIV_REQUIRES_EXTRA", start)
        block = cmake[start:end]
        self.assertIn("CONFIG_BOARD_TYPE_SUNTON_ESP32_8048S050C AND CONFIG_SUNTON_VOICE", block)
        for name in [*gen.PATCH_OUTPUTS.values(), gen.BASE_OUTPUT]:
            self.assertIn("avatar/" + name, block, "%s is not embedded" % name)
        self.assertIn("${SUNTON_AVATAR_EMBED_FILES}", cmake, "EMBED_FILES lost the avatar files")


if __name__ == "__main__":
    unittest.main()
