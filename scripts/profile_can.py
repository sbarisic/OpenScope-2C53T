"""Measure instructions per CAN bank in linked Cortex-M4 code via Unicorn.

This is a deterministic workload comparison, not cycle timing. It excludes
interrupts, SPI, DMA and UI work. Use compare_can_rtl.py for RTL equivalence.
"""
import argparse
from itertools import groupby
from pathlib import Path
from statistics import median
import struct

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0

from compare_display_fft import Engine, INPUT


def banks(bits, nominal, data, count):
    """Repeat one wire fixture, accumulating time in sixteenths of a sample."""
    slow, fast = 200000 // nominal, 200000 // data
    now = 12 * slow
    levels = [1] * ((now + 15) // 16)
    while len(levels) < 4096 * count:
        for i, bit in enumerate(bits):
            # BRS and the CRC delimiter change periods at the 80% sample point.
            duration = slow if bit < 2 else fast
            if i and bit >= 2 > bits[i-1]:
                duration = (4*slow + fast) // 5
            if i and bit < 2 <= bits[i-1]:
                duration = (4*fast + slow) // 5
            now += duration
            levels.extend([bit & 1] * (((now + 15) // 16) - len(levels)))
    for tag in range(count):
        samples = levels[tag*4096:(tag+1)*4096]
        header = struct.pack("<4sH", b"\x00\xc3\x31\xd3", tag)
        runs = bytearray()
        for level, group in groupby(samples):
            left = len(list(group))
            while left:
                n = min(left, 128)
                runs.append((level << 7) | (n - 1))
                left -= n
        if len(runs) >= 512:
            packed = int("".join(map(str, samples)), 2).to_bytes(512, "big")
            yield header + b"\0\0" + packed
        else:
            flags = bytes((2 | ((len(runs) >> 8) << 2), len(runs) & 255))
            yield header + flags + bytes(runs).ljust(512, b"\0")


def profile(elf, bits, row, nominal, data, fill=None):
    engine = Engine(elf)
    pool = engine.sym["pool"]
    engine.call("cm_start", pool)
    instructions = 0

    def count(*_):
        nonlocal instructions
        instructions += 1

    hook = engine.u.hook_add(UC_HOOK_CODE, count)
    costs = []
    for packet in banks(bits, nominal, data, 15):
        engine.u.mem_write(INPUT, packet)
        instructions = 0
        engine.call("cr_bank", pool, INPUT)
        assert engine.u.reg_read(UC_ARM_REG_R0) == 1
        costs.append(instructions)
    engine.u.hook_del(hook)
    ticks, missed, crc, stuff, form, gaps = struct.unpack(
        "<QQ4I", engine.u.mem_read(pool+8, 32))
    assert ticks == 15*4096 and not (missed or crc or stuff or form or gaps)
    engine.call("cm_back", pool, 0)
    addr = engine.u.reg_read(UC_ARM_REG_R0)
    assert addr
    ticks, ident, flags, dlc, length, _, payload = struct.unpack(
        "<QIBBBB64s", engine.u.mem_read(addr, 80))
    code = row % 50
    assert ticks > 10*4096 and ident == (0x18da1234 if row >= 50 else 0x280)
    assert flags == (32 | (row >= 50) | ((code >= 18) << 2) | ((code >= 34) << 3))
    assert dlc == (code if code < 18 else (code-18) % 16)
    assert length == (64 if dlc == 15 else dlc)
    if fill is None:
        assert payload[:length] == bytes(39*i % 256 for i in range(length))
    else:
        assert payload[:length] == bytes([fill])*length
        print(f"packed {fill:02X} payload")
    print(f"{row:3} {nominal:7} {data if code >= 34 else '-':>5} {length:5}"
          f" {max(costs[:4]):11} {median(costs[4:]):9} {max(costs[4:]):9}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    opts = parser.parse_args()
    fixture = Path(__file__).resolve().parents[1] / "firmware/tests/fixtures/can_wire.txt"
    rows = fixture.read_text().splitlines()
    print("row nominal  data bytes warm-up max    median       max")
    for row, nominal, data in (
        (8, 1000, 2000), (58, 1000, 2000), (33, 1000, 2000), (83, 1000, 2000),
        (49, 500, 1000), (49, 500, 2000), (99, 500, 2000), (49, 1000, 2000),
        (99, 1000, 2000), (34, 1000, 2000),
    ):
        profile(opts.elf, list(map(int, rows[row])), row, nominal, data)
    dense = fixture.with_name("can_dense.txt").read_text().splitlines()
    assert len(dense) == 2
    for fill, bits in zip((0x55, 0xaa), dense):
        profile(opts.elf, list(map(int, bits)), 49, 1000, 2000, fill)


if __name__ == "__main__":
    main()
