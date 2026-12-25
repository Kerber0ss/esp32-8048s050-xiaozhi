#!/usr/bin/env python3
"""Build the Web Serial installer page manifest from a finished build.

The page (installer/index.html) flashes one complete image at offset 0, so it
needs the merged binary plus its SHA-256 and size. The binaries are copied next
to the page so GitHub Pages serves them from the same origin.
"""

import argparse
import hashlib
import json
import shutil
from pathlib import Path

PART = "merged-binary.bin"


def build_manifest(build_dir, version, source_sha, variant, output_dir):
    image = Path(build_dir) / PART
    if not image.is_file():
        raise SystemExit(f"{image} is missing; run the build first")
    data = image.read_bytes()
    if len(data) < 0x10000:
        raise SystemExit(f"{image} is truncated ({len(data)} bytes)")
    output_dir = Path(output_dir)
    firmware_dir = output_dir / "firmware"
    firmware_dir.mkdir(parents=True, exist_ok=True)
    target = firmware_dir / PART
    shutil.copyfile(image, target)
    return {
        "schema_version": 1,
        "board": "sunton/esp32-8048s050c",
        "variant": variant,
        "chip": "esp32s3",
        "version": version,
        "source_sha": source_sha,
        "parts": [
            {
                "name": PART,
                "url": f"firmware/{PART}",
                "offset": 0,
                "size": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
            }
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", default="build")
    parser.add_argument("--output-dir", default="installer")
    parser.add_argument("--version", required=True)
    parser.add_argument("--source-sha", required=True)
    parser.add_argument("--variant", default="esp32-8048s050c-voice")
    args = parser.parse_args()
    manifest = build_manifest(args.build_dir, args.version, args.source_sha, args.variant,
                              args.output_dir)
    path = Path(args.output_dir) / "manifest.json"
    path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {path}: {manifest['parts'][0]['size']} bytes, "
          f"sha256 {manifest['parts'][0]['sha256']}")


if __name__ == "__main__":
    main()
