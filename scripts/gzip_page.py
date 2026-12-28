"""Pack a web page for ESP-IDF without timestamps or host paths."""

import gzip
import sys
from pathlib import Path


def pack(page, icons=None):
    if icons is not None:
        marker = b"/* HA_ICONS */"
        start = b'R"ICONS('
        end = b')ICONS"'
        if page.count(marker) != 1 or icons.count(start) != 1 or icons.count(end) != 1:
            raise ValueError("Expected one HA icon placeholder and one icon literal")
        page = page.replace(marker, icons.split(start)[1].split(end)[0])
    return gzip.compress(page, compresslevel=9, mtime=0)


if __name__ == "__main__":
    output, source, *extra = map(Path, sys.argv[1:])
    output.write_bytes(pack(source.read_bytes(), *(path.read_bytes() for path in extra)))
