#!/usr/bin/env python3
"""Regression fixtures for the post-link audit, independent of the Arm tools."""
import struct
import unittest
import re
import zlib

from audit_firmware_memory import (HEADER, ROOT, Symbol, check_boot_assets,
                                   check_payload, duplicates, owners)
from boot_asset import payload


class MemoryAudit(unittest.TestCase):
    def setUp(self):
        self.data = bytes(range(192))
        self.raw = struct.pack("<II", 12, len(self.data)) + b"alt\0" + self.data
        self.sym = Symbol(12, len(self.data), "fpga_h2_cal_table", ".rodata", "fpga_payload.o")
        self.addrs = {"fpga_payload": 0, "fpga_payload_name": 8}

    def test_retained_only(self):
        text = ("Discarded input sections\n .rodata  0x0  0xc0 unused.o\n"
                "Linker script and memory map\n .rodata.live\n  0xc  0xc0 fpga_payload.o\n")
        self.assertEqual(owners(text), [(12, 192, "fpga_payload.o")])
        alias = Symbol(12, 192, "alias", ".rodata", "alias.o")
        pad = [Symbol(x, 192, "pad", ".rodata", "a.o") for x in (204, 396)]
        self.assertFalse(list(duplicates([alias, self.sym, *pad], self.raw + bytes(384), 0)))
        other = Symbol(204, 192, "second", ".rodata", "b.o")
        groups = list(duplicates([self.sym, alias, other], self.raw + self.data, 0))
        self.assertEqual([x["potential"] for x in groups], [192])

    def test_unaligned_subrange(self):
        other = Symbol(204, 196, "outer", ".rodata", "b.o")
        groups = list(duplicates([self.sym, other], self.raw + b"abc" + self.data + b"!", 0))
        self.assertEqual([(x["offsets"], x["bytes"]) for x in groups], [([0, 3], 192)])

    def test_compressed_can_members(self):
        header = (HEADER / "can_payload.h").read_text(encoding="utf-8")
        raw, symbols, addresses = b"", [], {}
        for name, body in re.findall(r"(can_image_\d_packed)\[\] = \{([^}]+)", header):
            data = bytes(int(x, 16) for x in re.findall(r"0x(..)", body))
            symbols.append(Symbol(len(raw), len(data), name, ".rodata", "fpga.o"))
            addresses[name] = len(raw)
            raw += data
        self.assertEqual(len(symbols), 2)
        sizes = check_boot_assets(raw, 0, symbols, addresses)
        self.assertEqual(sum(sizes.values()), len(raw))
        with self.assertRaises(ValueError):
            check_boot_assets(raw, 0, symbols[:1], addresses)
        with self.assertRaises(ValueError):
            check_boot_assets(raw + raw, 0, symbols, addresses)
        with self.assertRaises(ValueError):
            check_boot_assets(raw, 0, symbols, dict(addresses, twiddleCoef_rfft_4096=0))

    def test_splash_requires_exact_end_and_single_copy(self):
        image = payload(ROOT / "firmware/src/ui/splash_image.h", False)
        obj = zlib.compressobj(6, wbits=-15)
        stream = obj.compress(image) + obj.flush()
        def verify(data, tail=b""):
            sym = Symbol(0, len(data), "splash_packed", ".rodata", "status_bar.o")
            return check_boot_assets(data + tail, 0, [sym], {sym.name: 0})

        self.assertEqual(verify(stream), {"splash_packed": len(stream)})
        with self.assertRaises(ValueError):
            verify(stream + b"\x00")
        with self.assertRaises(ValueError):
            verify(stream[:-1])
        with self.assertRaises(ValueError):
            verify(stream, image)

    def test_selection(self):
        check_payload(self.raw, 0, self.data, "alt", [self.sym], self.addrs)
        check_payload(b"unused", 0, self.data, None, [], {}, 0)
        for raw, label in [(self.raw + self.data, "alt"), (self.raw, "bad"),
                           (self.raw[:-1], "alt"), (bytes(8) + self.raw[8:], "alt")]:
            with self.assertRaises(ValueError):
                check_payload(raw, 0, self.data, label, [self.sym], self.addrs)
        with self.assertRaises(ValueError):
            check_payload(b"packed" + self.data, 0, self.data, None, [], {}, 0)


if __name__ == "__main__":
    unittest.main()
