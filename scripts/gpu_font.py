"""Pack the existing 4-bit AA glyphs for constant-memory, random-access use."""
import re
import sys
from pathlib import Path


def pack(src):
    source = re.sub(r"/\*.*?\*/", "", src, flags=re.DOTALL)
    cells = re.findall(r"\{([^{}]+)\}", source)
    if len(cells) != 94:
        raise ValueError("expected 94 printable characters")
    offsets = []
    packed = bytearray()
    for cell in cells:
        glyph = bytes(int(x, 0) for x in cell.split(",") if x.strip())
        if len(glyph) != 64:
            raise ValueError("expected 8 x 16 pixel glyphs")
        offsets.append(len(packed))
        # One bit per pair of pixels. Mask and up to 64 literal bytes.
        mask = sum(bool(c) << i for i, c in enumerate(glyph))
        packed.extend(mask.to_bytes(8, "little"))
        packed.extend(c for c in glyph if c)
    lines = ["/* From can_font.h, see firmware/src/fonts/LICENSE-DejaVu.txt */"]
    for typ, name, data in [("uint16_t", "glyph_offset", offsets),
                            ("uint8_t", "glyph_bytes", packed)]:
        lines.append(f"static const {typ} {name}[] = {{")
        for i in range(0, len(data), 20):
            lines.append("    " + ",".join(map(str, data[i:i+20])) + ",")
        lines.append("};")
    return "\n".join(lines)+"\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_bytes(pack(Path(sys.argv[1]).read_text(encoding="utf-8")).encode())
