"""Lossless DEFLATE of the instrument splash RLE."""
import re
import sys
import zlib
from pathlib import Path


def payload(src):
    text = src.read_text(encoding="utf-8").split("splash_image_rle[", 1)[1]
    raw = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", text))
    if len(raw) % 3 or sum(raw[::3]) != 320 * 240 or len(raw) > 65536:
        raise ValueError("invalid splash RLE")
    return raw


if __name__ == "__main__":
    raw = payload(Path(sys.argv[1]))
    enc = zlib.compressobj(9, wbits=-15)
    data = enc.compress(raw) + enc.flush()
    assert zlib.decompress(data, -15) == raw
    lines = [f"#define SPLASH_BYTES {len(raw)}", "static const uint8_t splash_packed[] = {"]
    for j in range(0, len(data), 16):
        lines.append("    " + "".join(f"0x{x:02x}," for x in data[j:j+16]))
    Path(sys.argv[2]).write_text("\n".join(lines+["};", ""]))
    print("splash", len(raw), "->", len(data))
