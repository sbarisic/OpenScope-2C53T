#!/usr/bin/env bash
# Run with a .fs path to check the built header, or no arguments for a synthetic vector.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if (($#)); then
    input=$(realpath "$1")
    include=$(dirname "$input")
else
    include=$tmp
    input=$tmp/test.fs
    PYTHONPATH="$root/fpga/tools" python3 -B - "$input" <<'PY'
from gpu_pack import SIZE, pack
from pathlib import Path
import sys
n = 65536 - (SIZE + 7) // 8
data = bytes(i % 255 + 1 for i in range(n - 1)) + bytes(SIZE - n) + b'\x81'
Path(sys.argv[1]).write_text(''.join(f'{v:08b}' for v in data))
try:
    pack(bytes([1]) * SIZE)
except ValueError:
    pass
else:
    raise AssertionError('oversized sparse stream accepted')
PY
    python3 "$root/fpga/tools/gpu_pack.py" "$input" "$include/gpu_image.h"
fi
cd "$root/firmware"
gcc -std=c11 -O2 -Wall -Wextra -Werror -DRS3_MANAGER \
    -Isrc/gpu -Isrc/dsp -I"$include" tests/gpu_config.c src/drivers/boot_asset.c -o "$tmp/check"
"$tmp/check" "$input"
