#!/usr/bin/env python3
"""Losslessly encode the existing teapot mesh without fetching source data."""
from collections import Counter
from pathlib import Path
import re
import sys


def pack(src):
    text = src.read_text(encoding="utf-8")
    notice, text = text.split("static const int16_t vertices[][3] = {")
    coords, links = text.split("static const uint16_t edges[][2] = {")
    vertices = [tuple(map(int, row.split(","))) for row in re.findall(r"{([-0-9,]+)}", coords)]
    edges = [tuple(map(int, row.split(","))) for row in re.findall(r"{([0-9,]+)}", links)]
    if not vertices or not edges or len(set(edges)) != len(edges):
        raise ValueError("empty mesh or duplicate edges")
    points, codes = {}, []
    for x, y, z in vertices:
        a, b = sorted((abs(x), abs(y)))
        key = points.setdefault((a, b, z), len(points))
        if key > 255:
            raise ValueError("too many distinct vertex prototypes")
        codes.append(key | ((abs(x) > abs(y)) << 8) | ((x < 0) << 9) | ((y < 0) << 10))
    # Each vertex code has five spare bits. Mark the most frequent forward
    # connections there and retain all other links as explicit pairs.
    offsets = [n for n, _ in Counter(b-a for a,b in edges).most_common(5)]
    other = []
    for a, b in edges:
        if not 0 <= a < b < len(vertices):
            raise ValueError("invalid edge")
        if b-a in offsets:
            codes[a] |= 1 << (11 + offsets.index(b-a))
        else:
            other.append((a, b))
    lines = [notice, "/* Packed by scripts/pack_teapot.py */"]
    for typ, name, values, suffix in (
            ("int16_t", "points", points, "[3]"),
            ("uint16_t", "codes", codes, ""),
            ("uint16_t", "offsets", offsets, ""),
            ("uint16_t", "other", other, "[2]")):
        lines.append(f"static const {typ} {name}[]{suffix} = {{")
        items = ["{" + ",".join(map(str, v)) + "}" if suffix else str(v) for v in values]
        for j in range(0, len(items), 8):
            lines.append("    " + ", ".join(items[j:j+8]) + ",")
        lines.append("};")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_bytes(pack(Path(sys.argv[1])).encode("utf-8"))
