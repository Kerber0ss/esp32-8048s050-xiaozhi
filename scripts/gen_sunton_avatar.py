#!/usr/bin/env python3
"""Regenerate the built-in Sunton voice avatar layer binaries.

The voice firmware embeds these files with EMBED_FILES (see main/CMakeLists.txt)
and draws them directly with LVGL, so the device never decodes a PNG:

  sunton_avatar_base.rgb565        RGB565 plane of base.png (320x320 canvas)
  sunton_avatar_blink_l.rgb565a8   RGB565 plane + A8 plane of eyes_blink_l.png
  sunton_avatar_blink_r.rgb565a8   RGB565 plane + A8 plane of eyes_blink_r.png
  sunton_avatar_mouth.rgb565a8     RGB565 plane + A8 plane of mouth_talk.png

RGB565A8 is planar for LVGL: a w*2-bytes-per-row colour plane followed by an
A8 plane of w bytes per row (lv_draw_sw takes the mask stride as half of the
colour stride). The binary tRNS mask becomes alpha 0 on the transparent index
and 255 everywhere else; the soft patch borders are already blended into the
PNG RGB, so no alpha math is needed on the device.

Artistic pixels are untouched: every palette entry maps to its RGB565
quantisation, nothing is redrawn or resampled. Layer placement comes from
manifest.json and is cross-checked against the PNG text chunks.

Usage:
  python3 scripts/gen_sunton_avatar.py          # write the binaries
  python3 scripts/gen_sunton_avatar.py --check  # compare with committed files
"""

import argparse
import json
import pathlib
import sys

try:
    from PIL import Image
except ImportError:  # pragma: no cover - exercised through --check/tests
    Image = None

ROOT = pathlib.Path(__file__).resolve().parents[1]
AVATAR_DIR = ROOT / "main" / "boards" / "sunton" / "esp32-8048s050c" / "avatar"

BASE_SOURCE = "base.png"
BASE_OUTPUT = "sunton_avatar_base.rgb565"
# manifest layer id -> generated file name (embedded symbol prefixes follow).
PATCH_OUTPUTS = {
    "eyes_blink_l": "sunton_avatar_blink_l.rgb565a8",
    "eyes_blink_r": "sunton_avatar_blink_r.rgb565a8",
    "mouth_talk": "sunton_avatar_mouth.rgb565a8",
}


class AvatarError(RuntimeError):
    pass


def _transparent_index(im):
    """Return the single tRNS palette index of a P-mode patch, or None."""
    transparency = im.info.get("transparency")
    if transparency is None:
        return None
    if isinstance(transparency, int):
        return transparency
    if isinstance(transparency, tuple):
        # (r, g, b) key form: find the palette entry that matches.
        palette = im.getpalette()
        for index in range(len(palette) // 3):
            entry = tuple(palette[3 * index : 3 * index + 3])
            if entry == transparency[:3]:
                return index
        raise AvatarError("tRNS colour key not found in the palette")
    raise AvatarError("unsupported tRNS form: %r" % (transparency,))


def _palette_lut(im):
    """Map every palette index to its little-endian RGB565 value."""
    palette = im.getpalette()
    if not palette:
        raise AvatarError("%s: P-mode image without a palette" % im.path)
    indices = im.tobytes()
    if max(indices) >= len(palette) // 3:
        raise AvatarError("%s: pixel index outside the palette" % im.path)
    lut = []
    for index in range(len(palette) // 3):
        r, g, b = palette[3 * index : 3 * index + 3]
        value = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        lut.append(bytes((value & 0xFF, value >> 8)))
    return lut


def build_base(im):
    """RGB565 plane, stride w*2, no padding."""
    if im.mode != "P":
        raise AvatarError("%s: expected P-mode, got %s" % (im.path, im.mode))
    if _transparent_index(im) is not None:
        raise AvatarError("%s: base must be opaque" % im.path)
    lut = _palette_lut(im)
    plane = bytearray()
    for index in im.tobytes():
        plane += lut[index]
    return bytes(plane)


def build_patch(im):
    """RGB565 plane followed by the A8 plane (w bytes per row)."""
    if im.mode != "P":
        raise AvatarError("%s: expected P-mode, got %s" % (im.path, im.mode))
    transparent = _transparent_index(im)
    if transparent is None:
        raise AvatarError("%s: patch without a tRNS mask" % im.path)
    lut = _palette_lut(im)
    indices = im.tobytes()
    plane = bytearray()
    alpha = bytearray(len(indices))
    for position, index in enumerate(indices):
        plane += lut[index]
        alpha[position] = 0 if index == transparent else 255
    return bytes(plane) + bytes(alpha)


def load_manifest():
    manifest_path = AVATAR_DIR / "manifest.json"
    with manifest_path.open() as handle:
        return json.load(handle)


def _check_patch_chunk(im, layer):
    text = getattr(im, "text", {})
    expected = {
        "layer": layer["id"],
        "x": str(layer["x"]),
        "y": str(layer["y"]),
        "w": str(layer["w"]),
        "h": str(layer["h"]),
        "origin": "top-left",
    }
    for key, value in expected.items():
        if key in text and text[key] != value:
            raise AvatarError(
                "%s: text chunk %s=%r disagrees with manifest %s"
                % (im.path, key, text[key], value)
            )


def generate(check_only=False):
    """Return {file name: bytes}; raises AvatarError on any mismatch."""
    if Image is None:
        raise AvatarError("Pillow is required to regenerate the avatar layers")
    manifest = load_manifest()
    canvas = tuple(manifest["canvas"])
    layers = {layer["id"]: layer for layer in manifest["layers"]}

    results = {}
    base_im = Image.open(AVATAR_DIR / BASE_SOURCE)
    base_im.load()
    if base_im.size != canvas:
        raise AvatarError(
            "%s: size %s disagrees with canvas %s" % (base_im.path, base_im.size, canvas)
        )
    results[BASE_OUTPUT] = build_base(base_im)

    for layer_id, output in PATCH_OUTPUTS.items():
        layer = layers[layer_id]
        im = Image.open(AVATAR_DIR / layer["file"])
        im.load()
        if im.size != (layer["w"], layer["h"]):
            raise AvatarError(
                "%s: size %s disagrees with manifest %dx%d"
                % (im.path, im.size, layer["w"], layer["h"])
            )
        _check_patch_chunk(im, layer)
        data = build_patch(im)
        expected = layer["w"] * layer["h"] * 3
        if len(data) != expected:
            raise AvatarError("%s: generated %d bytes, expected %d" % (im.path, len(data), expected))
        results[output] = data

    if check_only:
        for name, data in results.items():
            path = AVATAR_DIR / name
            if not path.exists():
                raise AvatarError("%s is missing; run the converter" % name)
            if path.read_bytes() != data:
                raise AvatarError("%s differs from the PNG sources; rerun the converter" % name)
    else:
        for name, data in results.items():
            (AVATAR_DIR / name).write_bytes(data)
    return results


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--check",
        action="store_true",
        help="compare the committed binaries with the PNG sources without writing",
    )
    args = parser.parse_args(argv)
    try:
        results = generate(check_only=args.check)
    except (AvatarError, OSError) as error:
        print("gen_sunton_avatar: %s" % error, file=sys.stderr)
        return 1
    for name, data in sorted(results.items()):
        print("%-34s %7d bytes" % (name, len(data)))
    total = sum(len(data) for data in results.values())
    print("total %d bytes (%.1f KiB) -> %s" % (total, total / 1024, AVATAR_DIR.relative_to(ROOT)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
