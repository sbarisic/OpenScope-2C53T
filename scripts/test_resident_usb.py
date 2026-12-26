"""Offline checks for bounded RS2 service requests. Run with the sealed set."""
import io
import struct
import sys
import unittest
import zlib
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch
import resident_usb as usb


class Service:
    def __init__(self, target, legacy):
        self.target = target
        self.legacy = legacy
        self.tx = 0
        self.gen = 8
        self.phase = 6
        self.sent = {}

    def write(self, line):
        packet = bytes.fromhex(line.decode())
        assert zlib.crc32(packet[:-4]) == int.from_bytes(packet[-4:], 'little')
        op, tx, role, arg = struct.unpack_from('<4I', packet)
        part = packet[16:-4]
        self.answer = b'OK\r\n'
        if op == 0:
            self.answer = f'RS2 2C53T {self.gen} 8 {self.phase} {self.target} 0 {self.tx} 0\r\n'.encode()
        elif op == 2:
            assert len(part) == 640 and arg == 8 and role == self.target and tx
            self.tx = tx
        elif op == 3:
            assert self.tx == tx and 0 < len(part) <= 512
            data = self.sent.setdefault(role, bytearray())
            assert len(data) == arg
            data.extend(part)
        elif op == 4:
            assert tx == self.tx
            self.phase = 1
            if not self.legacy:
                self.gen += 1
        elif op == 7:
            assert self.legacy
            self.gen += 1
            if self.target == 5:
                self.answer = b'ERR\r\n'
        else:
            raise AssertionError(op)

    def read_until(self, sep, limit):
        return self.answer


class TestService(unittest.TestCase):
    def test_components(self):
        for target in range(6):
            for legacy in (False, True):
                port = Service(target, legacy)
                with redirect_stdout(io.StringIO()):
                    tx = usb.stage(port, folder, target, 8)
                self.assertEqual(port.tx, tx)
                expected = range(1, 5) if target == 5 else [target]
                self.assertEqual(list(port.sent), list(expected))
                for i in expected:
                    self.assertEqual(port.sent[i], (folder/(usb.NAMES[i]+'.rs2')).read_bytes())

    def test_lower_requires_separate_flag(self):
        with patch.object(sys, 'argv', ['service', '--serial', 'test', '--role', 'scope',
                                        '--confirm', '42', 'apply']), patch.object(usb, 'cdc_flash') as cdc:
            with self.assertRaises(SystemExit), patch('sys.stderr', io.StringIO()):
                usb.main()
            cdc.stream_ports.assert_not_called()


folder = Path(__file__).resolve().parents[1]/'firmware/build-resident/set'
if __name__ == '__main__':
    if len(sys.argv) > 1 and not sys.argv[1].startswith('-'):
        folder = Path(sys.argv.pop(1))
    unittest.main()
