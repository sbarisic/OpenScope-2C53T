"""USB framing regression tests. No serial hardware required."""
from io import BytesIO
import unittest
from unittest.mock import patch
import zlib

import screenshot


class CaptureTest(unittest.TestCase):
    pixels = bytes.fromhex("afc01230")
    crc = zlib.crc32(pixels)

    def packet(self, header=None, trailer=None):
        a = self.crc if header is None else header
        b = self.crc if trailer is None else trailer
        first = f"SCREENBIN x=1 y=7 w=3 h=2 format=indexed4 len=4 crc32={a:08X}\r\n"
        last = f"\r\nSCREENBIN END crc32={b:08X}\r\n"
        return first.encode() + self.pixels + last.encode()

    def capture(self, wire, strict=True, chunk=11):
        buf = BytesIO(wire)
        with patch.object(screenshot.serial, 'Serial') as port, patch.object(screenshot.time, 'sleep'):
            conn = port.return_value.__enter__.return_value
            conn.read.side_effect = lambda n: buf.read(min(n,chunk))
            result = screenshot.capture('unused',region=(1,7,3,2),verify_trailer=strict,timeout=.1)
            conn.write.assert_called_with(b"screen dumpbin 1 7 3 2\r\n")
            return result

    def test_fragmented(self):
        for chunk in (1, 17, 4096):
            self.assertEqual(self.capture(b'> '+self.packet(),chunk=chunk),(3,2,self.pixels))
        self.assertEqual(self.capture(self.packet().split(b"\r\nSCREENBIN END")[0],False),(3,2,self.pixels))

    def test_reject(self):
        for wire, reason in [(self.packet(header=0),'display changed'),
                             (self.packet(trailer=0),'trailer CRC'),
                             (self.packet().replace(b'len=4',b'len=7'),'rectangle'),
                             (self.packet().replace(b'x=1',b'x=3'),'rectangle'),
                             (b'CAN display busy\r\n','display busy'),
                             (self.packet()[:-4],'missing SCREENBIN')]:
            with self.assertRaisesRegex(SystemExit,reason):
                self.capture(wire)


if __name__ == "__main__":
    unittest.main()
