"""Sign the application and its exact build dependencies for the Sunton panel."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

HEADER = struct.Struct("<8sII48s32s32s32s")
KEY = Path.home() / ".config/sunton/ota.pem"


def package(build, key):
    config = json.loads((build / "config/sdkconfig.json").read_text())
    if not (config.get("SUNTON_VOICE") and config.get("BOOTLOADER_APP_ROLLBACK_ENABLE")):
        raise ValueError("Requires voice firmware with rollback enabled")
    board = next(line.split("=", 1)[1] for line in (build / "CMakeCache.txt").read_text().splitlines()
                 if line.startswith("BOARD_NAME:"))
    if board not in ("esp32-8048s050c-voice", "esp32-8048s050c-voice-avatar-storage"):
        raise ValueError("Unsupported profile")
    app = (build / "xiaozhi.bin").read_bytes()
    assets = (build / "generated_assets.bin").read_bytes()
    table = (build / "partition_table/partition-table.bin").read_bytes()
    if not assets or len(table) != 3072 or app[:1] != b"\xe9" or len(app) > 0x3f0000:
        raise ValueError("Invalid build artifacts")
    header = HEADER.pack(b"SUNOTA01", len(app), len(assets), board.encode(),
                         *(hashlib.sha256(data).digest() for data in (table, assets, app)))
    signature = key.sign(header, ec.ECDSA(hashes.SHA256()))
    return header + b"".join(x.to_bytes(32, "big") for x in utils.decode_dss_signature(signature)) + app


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path("build"))
    parser.add_argument("--key", type=Path, default=KEY)
    args = parser.parse_args()
    private = serialization.load_pem_private_key(args.key.read_bytes(), password=None)
    public = private.public_key().public_bytes(serialization.Encoding.X962,
                                               serialization.PublicFormat.UncompressedPoint)
    if public != Path("main/panel/ota_public.pub").read_bytes():
        parser.error("Signing key does not match firmware")
    (args.build / "xiaozhi.ota").write_bytes(package(args.build, private))
