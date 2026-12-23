"""Convert stock-shaped GPU serial data to independent LZ4 blocks."""
import ctypes as c
from ctypes.util import find_library
from pathlib import Path
import struct
import sys
import zlib


def pack(data):
    lib = c.CDLL(find_library("lz4") or "liblz4.so.1")
    encoded = bytearray()
    for i in range(0, len(data), 1024):
        raw = data[i:i+1024]
        buf = c.create_string_buffer(1100)
        n = lib.LZ4_compress_default(raw, buf, len(raw), len(buf))
        check = c.create_string_buffer(1024)
        if not n or lib.LZ4_decompress_safe(buf, check, n, len(check)) != len(raw) or check.raw[:len(raw)] != raw:
            raise ValueError(f"block {i} failed verification")
        encoded.extend(struct.pack("<H", n) + buf.raw[:n])
    return encoded


if __name__ == "__main__":
    bits = "".join(Path(sys.argv[1]).read_text().split())
    data = int(bits, 2).to_bytes(len(bits) // 8, "big")
    if len(data) != 115638:
        raise ValueError("unexpected wire length")
    encoded = pack(data)
    lines = [f"#define GPU_IMAGE_CRC 0x{zlib.crc32(data):08x}u",
             f"#define GPU_IMAGE_SIZE {len(data)}u",
             "static const uint8_t gpu_image[] = {"]
    for i in range(0, len(encoded), 24):
        lines.append(",".join(map(str, encoded[i:i+24])) + ",")
    Path(sys.argv[2]).write_text("\n".join(lines + ["};", ""]))
    print(f"{len(data)} -> {len(encoded)} bytes, CRC32 {zlib.crc32(data):08x}")
