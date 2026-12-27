"""Replay can-rtl-check artifacts through the linked Cortex-M4 receiver.

Run after 'make -C firmware can-rtl-check'. No USB access. The input files
are deterministic synthetic CAN bit decisions and SPI bytes emitted by vvp.
"""
import argparse
from pathlib import Path
import struct

from unicorn.arm_const import UC_ARM_REG_R0
from compare_display_fft import Engine, INPUT


def capture(elf, data, spi):
    engine = Engine(elf)
    pool = engine.sym["pool"]
    engine.call("cm_start", pool)
    size = 520 if spi else 512
    assert data and len(data) % size == 0
    for pos in range(0, len(data), size):
        engine.u.mem_write(INPUT, data[pos:pos+size])
        if spi:
            engine.call("cr_bank", pool, INPUT)
            assert engine.u.reg_read(UC_ARM_REG_R0) == 1, pos // size
        else:
            engine.call("cr_feed", pool, INPUT, size)
    # cm_session begins with cr_rx, whose first two fields are pointers.
    ticks, missed = struct.unpack("<QQ", engine.u.mem_read(pool+8, 16))
    assert ticks == len(data)//size * 4096 and missed == 0
    frames = []
    for age in range(513):
        engine.call("cm_back", pool, age)
        addr = engine.u.reg_read(UC_ARM_REG_R0)
        if not addr:
            break
        frames.append(struct.unpack("<QIBBBB64s", engine.u.mem_read(addr, 80)))
    assert len(frames) == 102
    return frames[::-1]


def verify(frames):
    # Rows 0..99 of can_wire.txt plus two copies of the final switched
    # frame at a new rate after the packed noise bank forces loss of lock.
    lengths = (0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64)
    expected_data = bytes(39*i % 256 for i in range(64))
    last = -1
    for row, (ticks, ident, flags, dlc, length, _, data) in enumerate(frames):
        extended = row >= 50
        code = min(99, row) % 50
        rtr, fd, brs = 9 <= code < 18, code >= 18, code >= 34
        assert ticks > last and ident == (0x18da1234 if extended else 0x280), row
        last = ticks
        assert flags == (32 | extended | (rtr << 1) | (fd << 2) | (brs << 3)), row
        assert dlc == ((code-18) % 16 if fd else code % 9), row
        assert length == (0 if rtr else lengths[dlc]), row
        assert data[:length] == expected_data[:length], row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("directory", type=Path)
    opts = parser.parse_args()
    packed = capture(opts.elf, (opts.directory / "can.wave").read_bytes(), False)
    spi = capture(opts.elf, (opts.directory / "can.spi").read_bytes(), True)
    verify(spi)
    assert packed == spi, "packed and SPI frame records differ"
    print("PASS 102 linked ARM CAN records including FD, timestamps and reacquisition")


if __name__ == "__main__":
    main()
