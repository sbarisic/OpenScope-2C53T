"""Emit one quadrant for the 4096-point real and 2048-point complex transforms."""
import math
from pathlib import Path
import sys


def generate():
    # Match the scalar CMSIS decimal precision. test-fft-compact verifies
    # every generated coefficient against the linked library, including ±0.
    values = [f"{math.sin(math.pi * i / 2048):.9f}f" for i in range(1025)]
    rows = ["    " + ", ".join(values[i:i+8]) + "," for i in range(0, len(values), 8)]
    return "static const float fft_quarter[1025] = {\n" + "\n".join(rows) + "\n};\n"


if __name__ == "__main__":
    Path(sys.argv[1]).write_bytes(generate().encode("ascii"))
