"""Check the Web Serial installer manifest against a fake build directory."""

import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "gen_installer_manifest.py"
PAGE = ROOT / "installer" / "index.html"


class InstallerManifestTests(unittest.TestCase):
    def test_manifest_describes_the_full_image_and_the_file_is_copied(self):
        with tempfile.TemporaryDirectory() as directory:
            work = pathlib.Path(directory)
            build = work / "build"
            build.mkdir()
            image = bytes(range(256)) * 512  # 128 KiB of deterministic filler
            (build / "merged-binary.bin").write_bytes(image)
            output = work / "installer"
            result = subprocess.run(
                [sys.executable, str(SCRIPT), "--build-dir", str(build),
                 "--output-dir", str(output), "--version", "1.2.3",
                 "--source-sha", "a" * 40],
                capture_output=True, text=True,
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            manifest = json.loads((output / "manifest.json").read_text())
            self.assertEqual(manifest["schema_version"], 1)
            self.assertEqual(manifest["board"], "sunton/esp32-8048s050c")
            self.assertEqual(manifest["chip"], "esp32s3")
            self.assertEqual(manifest["version"], "1.2.3")
            part = manifest["parts"][0]
            self.assertEqual(part["offset"], 0)
            self.assertEqual(part["size"], len(image))
            self.assertEqual(part["sha256"], hashlib.sha256(image).hexdigest())
            copied = output / part["url"]
            self.assertEqual(copied.read_bytes(), image)

    def test_truncated_build_is_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            work = pathlib.Path(directory)
            build = work / "build"
            build.mkdir()
            (build / "merged-binary.bin").write_bytes(b"\x00" * 1024)
            result = subprocess.run(
                [sys.executable, str(SCRIPT), "--build-dir", str(build),
                 "--output-dir", str(work / "installer"), "--version", "1.2.3",
                 "--source-sha", "a" * 40],
                capture_output=True, text=True,
            )
            self.assertNotEqual(result.returncode, 0)

    def test_page_checks_the_hash_and_the_chip_before_flashing(self):
        page = PAGE.read_text()
        self.assertIn("manifest.json", page)
        self.assertIn("sha256Hex", page)
        self.assertIn("navigator.serial.requestPort", page)
        self.assertIn("eraseAll: true", page)
        self.assertIn("ESP32-S3", page)


if __name__ == "__main__":
    unittest.main()
