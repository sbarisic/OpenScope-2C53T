"""Omit blank rows from packed 4-bit UI fonts without rerasterizing them."""
import argparse
from pathlib import Path
import re


def trim(text):
    """Keep the original widths, advances and mapping. Store top and ink height."""
    def array(name):
        body = re.search(rf" {name}\[\] = \{{(.*?)\}};", text, re.S)[1]
        tokens = re.sub(r"/\*.*?\*/", "", body, flags=re.S).split(",")
        return [int(x, 0) for x in tokens if x.strip()]

    def assign(text, name, values):
        body = "\n".join("    " + ", ".join(map(str, values[i:i+16])) + ","
                         for i in range(0, len(values), 16))
        return re.sub(rf"( {name}\[\] = \{{).*?\}};",
                      lambda m: m[1] + "\n" + body + "\n};", text, flags=re.S)

    data, offsets, widths = map(array, ("data", "offsets", "widths"))
    height = int(re.search(r"\.height = (\d+)", text)[1])
    count = int(re.search(r"\.aa_count = (\d+)", text)[1])
    if not (count == len(widths) == len(offsets) and 0 < height <= 255 and ".rle = 0," in text):
        raise ValueError("expected an uncompressed coverage font")
    packed, starts = [], []
    for pos, width in zip(offsets, widths):
        if not 0 < width <= 255 or pos < 0:
            raise ValueError("invalid font metrics")
        stride = (width + 1) // 2
        rows = [data[i:i+stride] for i in range(pos, pos+height*stride, stride)]
        if len(rows[-1]) != stride:
            raise ValueError("truncated glyph")
        first = next((i for i, row in enumerate(rows) if any(row)), height)
        stop = max((i+1 for i, row in enumerate(rows) if any(row)), default=first)
        starts.append(len(packed))
        packed.extend((first, stop-first))
        for row in rows[first:stop]:
            packed.extend(row)
    if len(packed) >= len(data) or len(packed) >= 65536:
        raise ValueError("unexpected font storage size")
    for pos, begin, width in zip(offsets, starts, widths):
        top, ink = packed[begin:begin+2]
        stride = (width + 1) // 2
        saved = packed[begin+2:begin+2+ink*stride]
        full = [0]*(top*stride) + saved + [0]*((height-top-ink)*stride)
        if full != data[pos:pos+stride*height]:
            raise ValueError("glyph round trip failed")
    text = assign(assign(text, "data", packed), "offsets", starts)
    return text.replace(".rle = 0,", ".rle = FONT_TRIMMED,")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("src", type=Path)
    parser.add_argument("dst", type=Path)
    args = parser.parse_args()
    args.dst.write_bytes(trim(args.src.read_text(encoding="utf-8")).encode("utf-8"))
