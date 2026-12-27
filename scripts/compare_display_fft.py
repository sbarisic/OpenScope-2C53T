"""Compare two linked 2C53T guest images in a Cortex-M4 emulator, offline.

Requires Python unicorn and arm-none-eabi-nm. Supply the reference and candidate
.elf paths with matching .bin files alongside. No serial port or hardware I/O.
"""
import argparse
import math
import random
from pathlib import Path
import struct
import subprocess

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_M4, UC_ARM_REG_C1_C0_2,
    UC_ARM_REG_FPEXC, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_PC)

BASE, END, RAM = 0x08007000, 0x080ff000, 0x20000000
CONFIG, INPUT, RESULT = RAM+0x38000, RAM+0x39000, RAM+0x3c000


class Engine:
    def __init__(self, path):
        symbols = subprocess.check_output(["arm-none-eabi-nm", path], text=True)
        self.sym = {s[2]: int(s[0], 16) for line in symbols.splitlines()
                    if len(s := line.split()) == 3 and s[1] != "U"}
        u = self.u = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
        u.mem_map(BASE, 0x100000)
        u.mem_write(BASE, path.with_suffix(".bin").read_bytes())
        u.mem_map(RAM, 0x40000)
        u.mem_map(0xe0001000, 0x1000)  # DWT optional stage counters
        n = self.sym["_edata"]-self.sym["_sdata"]
        u.mem_write(RAM, bytes(u.mem_read(self.sym["_sidata"], n)))
        u.reg_write(UC_ARM_REG_C1_C0_2, 0xf << 20)
        u.reg_write(UC_ARM_REG_FPEXC, 1 << 30)

    def call(self, name, *args):
        u = self.u
        u.reg_write(UC_ARM_REG_SP, self.sym["_estack"])
        u.reg_write(UC_ARM_REG_LR, END | 1)
        for i, v in enumerate(args):
            u.reg_write(UC_ARM_REG_R0+i, v)
        u.emu_start(self.sym[name] | 1, END, count=10000000)
        assert u.reg_read(UC_ARM_REG_PC) == END, name

    def init(self, window):
        # AAPCS, -fshort-enums is off in this build's 24-byte configuration.
        self.u.mem_write(CONFIG, struct.pack("<IfffBBBxHH", window, 1250000, 0, 80,
                                             4, 4, 1, 1, 2047))
        self.call("fft_init", CONFIG)

    def process(self, samples):
        self.u.mem_write(INPUT, struct.pack(f"<{len(samples)}h", *samples))
        self.u.mem_write(RESULT, bytes(256))
        self.call("fft_process", INPUT, len(samples), RESULT)
        result = bytes(self.u.mem_read(RESULT, 192))
        assert struct.unpack_from("<H", result, 16)[0] == 2048
        buffers = [bytes(self.u.mem_read(addr, 8192))
                   for addr in struct.unpack_from("<III", result)]
        return [result[12:], *buffers]


def test_inputs():
    for n, f, g in [(1023, 0, 0), (1023, 10000, 0), (1023, 31123, 32002),
                    (1023, 31123, 62246), (4096, 62500, 210000)]:
        yield (n, f, g), [round(16000*math.sin(2*math.pi*i*f/1250000)
                                + 8000*math.sin(2*math.pi*i*g/1250000)) for i in range(n)]
    rng = random.Random(511)
    for n in (1, 8, 1023, 2048, 4095, 4096):
        yield (n, "noise"), [rng.randint(-32768, 32767) for _ in range(n)]
        yield (n, "rails"), [32767, -32768] * (n//2) + [32767] * (n%2)
        yield (n, "impulse"), [0] * (n-1) + [32767]
        yield (n, "silence"), [0] * n


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    opts = parser.parse_args()
    ref, new = Engine(opts.reference), Engine(opts.candidate)
    cases = 0
    for window in range(5):
        ref.init(window)
        new.init(window)
        for label, samples in test_inputs():
            a, b = ref.process(samples), new.process(samples)
            for x, y, field in zip(a, b, ("peaks and metadata", "live", "average", "hold")):
                assert x == y, (window, label, field, "first byte",
                                next(k for k in range(len(x)) if x[k] != y[k]))
            cases += 1
    print(f"PASS {cases} ARM CMSIS comparisons, 2048 bins, average, hold and peak metadata")


if __name__ == "__main__":
    main()
