"""Reopen a backport recording and check byte offsets, gaps, CRC and test patterns."""
import argparse
import json
from pathlib import Path
import zlib


def pattern(first, source):
    tag = (first // 512) & 255
    if source == 4:
        return bytes((i >> 3) ^ tag for i in range(512))
    if source == 5:
        return bytes(((tag & 4) << 5) | (((i & 31) ^ (31 if i & 32 else 0)) << 2)
                     | (tag & 3) for i in range(512))
    return bytes((i ^ (i >> 8) ^ tag) & 255 for i in range(512))


def check(path, continuous=False):
    pos = offset = 0
    final = None
    with path.open(encoding="ascii") as index, path.with_suffix(".u8").open("rb") as data:
        meta = json.loads(index.readline())
        if meta["clock"] != 12500000 or not 2 <= meta["divisor"] <= 50:
            raise ValueError("Invalid clock or divisor")
        for line in index:
            if final is not None:
                raise ValueError("Unexpected data after trailer")
            block = json.loads(line)
            if "final" in block:
                final = block["final"]
                continue
            first = block["first"]
            if first < pos or first % 512 or first-pos != block["gap"] or \
                    block["offset"] != offset or block["count"] != 512:
                raise ValueError(f"Bad timeline at file offset {offset}")
            b = data.read(512)
            if len(b) != 512 or zlib.crc32(b) != block["crc"]:
                raise ValueError(f"Damaged samples at {first}")
            if meta["source"] and b != pattern(first, meta["source"]):
                raise ValueError(f"Pattern mismatch at {first}")
            pos = first+512
            offset += 512
        if data.read(1) or not offset or not final or final["samples"] != offset or \
                final["next"] != pos or final["gap"] != pos-offset:
            raise ValueError("Incomplete recording or invalid totals")
        if continuous and (not final["stopped"] or final["unknown_tail"] or
                           any(final[k] for k in ("gap","bad","wrong","rejected","rx_errors","error")) or
                           final["counters"] != [pos,0,0,0]):
            raise ValueError("Cannot establish uninterrupted capture")
        return final


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("index", type=Path)
    parser.add_argument("--continuous",action="store_true")
    args = parser.parse_args()
    print(check(args.index,args.continuous))
