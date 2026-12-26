"""Offline CDC client tests, including the Windows short-packet workaround."""
from io import BytesIO
import unittest
import zlib

import sdr

STATUS = b'OpenScope SDR v1\r\nBuild: test\r\nonline=1\r\ncache: A=1 B=2\r\n'


class Port:
    def __init__(self, data):
        self.data = BytesIO(data)
        self.writes = []

    def write(self, data):
        self.writes.append(data)

    def read_until(self, sep, limit):
        assert sep == b'\n'
        return self.data.readline(limit)

    def read(self, length):
        return self.data.read(length)


class Client(unittest.TestCase):
    def test_audio(self):
        pcm = bytes(5000)
        data = f'DATA 5000 {zlib.crc32(pcm):08X} epoch=1 rate=50000 first=0\r\n'.encode() + pcm
        port = Port(data)
        self.assertEqual(sdr.request(port, 'audio')[1], pcm)
        self.assertEqual(port.writes, [b'sdr audio\r\n'])
        with self.assertRaises(ValueError):
            sdr.request(Port(data[:-1]), 'audio')

    def test_status(self):
        port = Port(STATUS)
        status, data = sdr.request(port, 'view clock')
        self.assertIn('online=1', status)
        self.assertIsNone(data)
        self.assertEqual(port.writes, [b'sdr view clock\r\n'])

    def test_snapshots(self):
        for command, size in [('screen', 38432), ('bins', 320), ('iq', 16256), ('baseband', 12800), ('trace',3908), ('symbols',3616), ('history',3736)]:
            raw = bytes(i & 255 for i in range(size))
            header = f'DATA {size} {zlib.crc32(raw):08x} epoch=1\r\n'.encode()
            port = Port(header + raw + STATUS)
            self.assertEqual(sdr.request(port, command)[1], raw)
            self.assertEqual(port.writes[-1], b'sdr\r\n')
            self.assertEqual(port.data.read(), b'')
            with self.assertRaises(ValueError):
                sdr.request(Port(header + bytes(size) + STATUS), command)

    def test_malformed(self):
        for response in (b'ERR unknown\r\n', b'DATA 4294967295 FF\r\n',
                         b'DATA 320 FF\r\n', b'OpenScope 2C53T\r\n'):
            with self.assertRaises(ValueError):
                sdr.request(Port(response), 'bins')
        with self.assertRaises(ValueError):
            sdr.request(Port(b''), 'view clock\nsdr view home')


if __name__ == '__main__':
    unittest.main()
