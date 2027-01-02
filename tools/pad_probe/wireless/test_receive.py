"""Protocol checks without hardware or access to the LAN."""

import io
import queue
import struct
import socket
import time
import unittest
from types import SimpleNamespace
from unittest.mock import patch

import receive


class Device:
    def __init__(self):
        self.config = 0

    def shell(self, line):
        if line.startswith("spi3 xfer e7"):
            self.cmd = bytes.fromhex(line[10:])
            self.config = self.cmd[-2:]
            return ""
        if line.startswith("spi3 xfer e6"):
            return "MISO: 00 C3 E6 57 49 01 " + self.config.hex(" ").upper()
        raise AssertionError(line)


class Link:
    """Loop a complete packet back through the parser with one fault at a time."""

    def __init__(self, change):
        self.replies = queue.Queue()
        self.change = change

    @property
    def in_waiting(self):
        return self.replies.qsize()

    def write(self, data):
        if data == b"status\n":
            self.replies.put(b"IQ1 idle pins=1 net=1 ip=127.0.0.1")
        elif data.startswith(b"sender"):
            self.replies.put(b"OK")
        else:
            _, cfg, _, token, _ = data.split()
            self.cfg, self.token = int(cfg), int(token)
            self.replies.put(b"READY")

    def readline(self):
        return self.replies.get(timeout=1)

    def recv(self, n):
        if hasattr(self, "done"):
            time.sleep(0.02)
            raise socket.timeout
        self.done = True
        sent = 1
        self.replies.put(
            f"END sent={sent} us=1440 frames=1 tail=0 pins=1 gaps=0 ring=0 drops=0 dma=0 invalid=0 crc=0".encode()
        )
        seq = [65535, 0, 1 if self.change != "gap" else 2]
        crc = 65535
        for _ in range(480):
            crc = receive.crc_entry(crc & 255) ^ (crc >> 8)
        return (
            receive.HEADER.pack(self.token, 0, self.cfg, *seq, crc, crc, crc, 0)
            + bytes(1439)
            + bytes([int(self.change == "crc")])
        )


class Tests(unittest.TestCase):
    def test_crc(self):
        self.assertTrue(receive.check_crc(bytes.fromhex("01 03 00 00 00 0a"), 0xCDC5))

    def test_tuning(self):
        d = Device()
        receive.tune(d, 3125000, 0x2319)
        self.assertEqual(d.cmd, struct.pack(">BIH", 0xE7, 1 << 30, 0x2319))
        receive.tune(d)
        self.assertEqual(d.config, bytes(2))

    def test_capture(self):
        a = SimpleNamespace(
            hz=1500000, gain=1, div=25, core=0, ms=1, forward=None, test=False
        )
        for change in ("none", "gap", "crc"):
            link = Link(change)
            buf = io.BytesIO()
            with patch.object(receive.socket, "socket") as mock:
                sock = mock.return_value.__enter__.return_value
                sock.getsockname.return_value = ("127.0.0.1", 1)
                sock.recv.side_effect = link.recv
                result = receive.run(Device(), link, a, buf)
            self.assertEqual(result["bad"], int(change == "crc"))
            self.assertEqual(result["holes"], int(change == "gap"))
            self.assertEqual(result["clean"], change == "none")
            self.assertEqual(len(buf.getvalue()), 0 if change == "crc" else 1440)


if __name__ == "__main__":
    unittest.main()
