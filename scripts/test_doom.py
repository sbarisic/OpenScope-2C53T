"""Exercise the host-side installer with synthetic data only."""
import hashlib
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

import doom


class InstallerTests(unittest.TestCase):
    def test_incremental_backup_refreshes_crc_protected_headers(self):
        def header(value):
            body = struct.pack('<7I', value, 0, 0, 0, 0, 0, 0)
            return body + struct.pack('<I', doom.CRC(body))
        old = bytearray(1 << 24)
        new = bytearray(old)
        for start in [doom.GAME, doom.STATE, *doom.SLOTS.values()]:
            old[start:start+32] = header(1)
            new[start:start+32] = header(2)
        self.assertEqual(doom.CRC(old), doom.CRC(new))
        new[doom.GAME+0x40000] = 3
        new[doom.GAME+0x80000] = 4
        def read_crc(port, command, *args):
            _, start, n = command.split()
            chunk = new[int(start):int(start)+int(n)]
            return f'CRC {doom.CRC(chunk):08X}'.encode()
        with tempfile.TemporaryDirectory() as home, patch.object(Path, 'home', return_value=Path(home)):
            path = Path.home()/'OpenScope-backups'/'test'
            path.mkdir(parents=True)
            (path/(hashlib.sha256(old).hexdigest()+'.bin')).write_bytes(old)
            package = new[doom.GAME:doom.GAME+0xc0000]
            package[0x80000] = 5
            with patch.object(doom,'line',read_crc), patch.object(doom,'dump',
                    lambda port, a, n: new[a:a+n]):
                actual = doom.backup(None,'test',incremental=True,package=package)
                self.assertEqual(actual, new)

    def test_bad_layouts(self):
        image = bytearray(b'\xff' * (1 << 24))
        image[0x200000:0x209000] = bytes(9*4096)
        image[0x20000b:0x200018] = bytes.fromhex('0010010100020002000ef80200')
        image[0x2001fe:0x200200] = b'\x55\xaa'
        self.assertFalse(doom.geometry(image))
        image[doom.GAME] = 0
        with self.assertRaisesRegex(ValueError, 'not erased'):
            doom.geometry(image)
        image[doom.GAME] = 255
        image[0x201000+500] = 1
        with self.assertRaisesRegex(ValueError, 'different FAT'):
            doom.geometry(image)
        image[0x203000+500] = 1
        with self.assertRaisesRegex(ValueError, 'allocated'):
            doom.geometry(image)

    def test_cache_transfer(self):
        data = bytearray(1 << 24)
        for key, base in doom.SLOTS.items():
            body = key.encode() * (8192 + 2944)
            struct.pack_into('<4sII', data, base, b'FWC1', len(body), doom.CRC(body))
            data[base+4096:base+4096+len(body)] = body
        def read(port, a, n):
            self.assertEqual(n % doom.SECTOR, 0)
            return data[a:a+n]
        with patch.object(doom, 'dump', read):
            snap = doom.read_slots(None)
            self.assertEqual(doom.slot_image(snap, 'a'), b'a'*(8192+2944))
            data[doom.SLOTS['b']+4096] ^= 1
            with self.assertRaisesRegex(ValueError, 'CRC'):
                doom.read_slots(None)

    def test_rejects_bad_readback(self):
        with patch.object(doom, 'line', return_value=b'CRC 00000000'):
            with self.assertRaisesRegex(ValueError, 'readback'):
                doom.check_range(None, doom.GAME, b'game file')

    def test_bad_chunk_ack_prevents_commit(self):
        class Port:
            def write(self, data):
                pass
            def read_until(self, delimiter):
                return b'ERR\r\n'
        with patch.object(doom, 'line') as command:
            with self.assertRaisesRegex(ValueError, 'block failed'):
                doom.send(Port(), bytes(4096))
            self.assertEqual([c.args[1].split()[0] for c in command.call_args_list],
                             ['alloc', 'begin', 'block'])


if __name__ == '__main__':
    unittest.main()
