#!/usr/bin/env python3
"""Exercise the actual guest h2txdiag offline with synthetic SPI responses."""
from argparse import ArgumentParser
from pathlib import Path
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_PC, UC_ARM_REG_LR

from audit_firmware_memory import payload
from compare_display_fft import Engine


def replay(path, design):
    expected = payload(design)[0]
    engine = Engine(path)
    engine.u.mem_map(0x40010000, 0x10000)  # idle GPIO inputs, no board I/O
    sent = bytearray()
    samples, totals = [], []

    def stub(u, address, size, name):
        a = u.reg_read(UC_ARM_REG_R0)
        if name == "spi3_raw_xfer":
            sent.append(a)
            u.reg_write(UC_ARM_REG_R0, (len(sent)-1) % 256)
        elif name == "usb_debug_printf":
            fmt = bytes(u.mem_read(a, 64)).split(b"\0")[0]
            if b"%02X" in fmt:
                samples.append(u.reg_read(UC_ARM_REG_R1))
                if fmt.count(b"%02X") == 2:
                    samples.append(u.reg_read(UC_ARM_REG_R2))
            if b"Total non-FF" in fmt:
                totals.append(u.reg_read(UC_ARM_REG_R1))
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    for func in ("spi3_raw_xfer", "usb_debug_printf", "usb_send_str"):
        pc = engine.sym[func]
        engine.u.hook_add(UC_HOOK_CODE, stub, func, begin=pc, end=pc)
    engine.call("cmd_spi3_h2txdiag")
    assert sent == b"\x3b\0" + expected + b"\x3a\0" + b"\xff"*16
    rx = bytes(i % 256 for i in range(len(sent)))
    body = rx[2:-18]
    assert totals == [len(body)-body.count(0xff)-body.count(0xee)]
    assert bytes(samples) == (rx[:2] + body[:16] + body[26:34] + body[160:164] +
                              body[320:324] + body[87040:87044] + body[-16:] + rx[-18:])
    print(path, len(body), "bytes, all replay windows and counter match")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("design", choices=["stock", "debugclk", "own", "stream"])
    parser.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    for elf in args.images:
        replay(elf, args.design)
