"""Replay the 2C53T V1.2.0 voltage conversion with a local APP image and Unicorn 2."""
import argparse
import hashlib
from pathlib import Path
import struct

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_MCLASS, UC_MODE_THUMB
from unicorn.arm_const import (UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP)

SHA256 = "a17c5c35c97bb898f15672a1747bc1041d8ed507c16999ddba0d1e4e2ec0c760"
BOUNDS = (3680, 3740, 3770, 3790, 3820, 3870, 3920, 3980, 4060)
PCT = (5, 15, 30, 40, 50, 60, 70, 80, 90, 100)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    image = parser.parse_args().app.read_bytes()
    if hashlib.sha256(image).hexdigest() != SHA256:
        parser.error("Expected the unmodified APP_2C53T_V1.2.0_251015.bin")
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.mem_map(0x08000000, 1 << 20)
    cpu.mem_write(0x08007000, image)
    cpu.mem_map(0x20000000, 0x40000)
    cpu.reg_write(UC_ARM_REG_SP, 0x20030000)
    cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000)
    cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
    voltage = None

    def before_comparison(uc, *_):
        nonlocal voltage
        words = struct.pack("<II", uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1))
        voltage, = struct.unpack("<d", words)

    cpu.hook_add(UC_HOOK_CODE, before_comparison, begin=0x08009D62, end=0x08009D62)
    previous = None
    for raw in range(4096):
        voltage = None
        cpu.reg_write(UC_ARM_REG_R0, raw)
        cpu.emu_start(0x08009D41, 0x08009E4C, count=20000)
        pct = cpu.reg_read(UC_ARM_REG_R1)
        band = sum(raw * 7200 >= mv * 4096 for mv in BOUNDS)
        expected, = struct.unpack("<f", struct.pack("<f", raw * 7.2 / 4096))
        if (cpu.reg_read(UC_ARM_REG_PC) != 0x08009E4C or
                voltage != expected or pct != PCT[band]):
            raise ValueError((raw, voltage, expected, pct, PCT[band]))
        if pct != previous:
            print(f"{raw:4d}  {voltage:.6f} V  {pct:3d}%")
        previous = pct
    print("All 4096 stock conversions and bands match.")


if __name__ == "__main__":
    main()
