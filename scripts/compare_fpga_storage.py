#!/usr/bin/env python3
"""Offline FPGA storage experiment. No firmware or USB output.

Uses system zlib and liblz4. The small DEFLATE window is continuous.
Independent LZ4 blocks need only one 1 KiB output buffer per reader.
"""
import ctypes as ct
import ctypes.util
from hashlib import sha256
import struct
import zlib

from audit_firmware_memory import SOURCES, payload

HEADER = struct.Struct("<4sBBIII24s")
BLOCK = 1024
DEFLATE, LZ4 = 1, 2


def library():
    lib = ct.CDLL(ct.util.find_library("lz4") or "liblz4.so.1")
    for func in (lib.LZ4_compress_default, lib.LZ4_decompress_safe):
        func.argtypes = (ct.c_char_p, ct.c_void_p, ct.c_int, ct.c_int)
        func.restype = ct.c_int
    return lib


def blocks(data):
    for i in range(0, len(data), BLOCK):
        yield data[i:i+BLOCK]


def encode(data, name, algo, lib):
    if algo == DEFLATE:
        compressor = zlib.compressobj(9, wbits=-10)
        body = compressor.compress(data) + compressor.flush()
    elif algo == LZ4:
        buf = ct.create_string_buffer(BLOCK + BLOCK//255 + 16)
        body = bytearray()
        for part in blocks(data):
            size = lib.LZ4_compress_default(part, buf, len(part), len(buf))
            if size <= 0:
                raise ValueError("LZ4 compression")
            body += struct.pack("<H", size) + buf.raw[:size]
    else:
        raise ValueError("unknown format")
    return HEADER.pack(b"H2PK", 1, algo, len(body), len(data), zlib.crc32(data), name.encode()) + body


def decode(blob, name, lib):
    if len(blob) < HEADER.size:
        raise ValueError("short header")
    magic, version, algo, size, total, crc, label = HEADER.unpack_from(blob)
    if (magic != b"H2PK" or version != 1 or size != len(blob)-HEADER.size
            or total != 115638 or label != name.encode().ljust(24, b"\0")):
        raise ValueError("invalid metadata")
    body = blob[HEADER.size:]
    if algo == DEFLATE:
        decoder = zlib.decompressobj(wbits=-10)
        # Limit the host oracle to one extra byte to catch oversized output.
        raw = decoder.decompress(body, total+1)
        if not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
            raise ValueError("invalid DEFLATE boundary")
    elif algo == LZ4:
        raw = bytearray()
        buf = ct.create_string_buffer(BLOCK)
        pos = 0
        while len(raw) < total:
            if pos + 2 > size:
                raise ValueError("missing block")
            n = struct.unpack_from("<H", body, pos)[0]
            pos += 2
            want = min(BLOCK, total-len(raw))
            if not n or n > BLOCK+BLOCK//255+16 or pos+n > size:
                raise ValueError("bad block size")
            if lib.LZ4_decompress_safe(body[pos:pos+n], buf, n, want) != want:
                raise ValueError("bad block")
            raw.extend(buf.raw[:want])
            pos += n
        if pos != size:
            raise ValueError("unexpected data")
    else:
        raise ValueError("unknown format")
    if len(raw) != total or zlib.crc32(raw) != crc:
        raise ValueError("bad reconstruction")
    return bytes(raw)


def exercise(data, name, algo, lib):
    packed = encode(data, name, algo, lib)
    if packed != encode(data, name, algo, lib) or decode(packed, name, lib) != data:
        raise ValueError("round trip or determinism")
    invalid = [packed[:4], packed[:-1], packed + b"!"]
    for offset in (0, 4, 5, 6, 10, 14, 18, HEADER.size + 5):
        bad = bytearray(packed)
        bad[offset] ^= 0x80
        invalid.append(bytes(bad))
    if algo == LZ4:
        # First match refers to inaccessible history before any literal.
        invalid.append(packed[:HEADER.size+2] + b"\x00\x01\x00" + packed[HEADER.size+5:])
    for bad in invalid:
        try:
            decode(bad, name, lib)
        except (ValueError, zlib.error):
            continue
        raise ValueError("invalid fixture accepted")
    return len(packed)


if __name__ == "__main__":
    codec = library()
    for kind, (source, label) in SOURCES.items():
        if not source.exists():
            print(kind, "unverified, missing", source)
            continue
        data = payload(kind)[0]
        print(kind, sha256(data).hexdigest(), "raw", len(data),
              "deflate", exercise(data, label or kind, DEFLATE, codec),
              "lz4", exercise(data, label or kind, LZ4, codec))
