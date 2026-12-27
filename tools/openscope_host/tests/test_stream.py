import json
import struct
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest.mock import patch
from types import SimpleNamespace
from openscope import stream as s


def data(sid, first=0):
    p = struct.pack("<BBHIQII",2,0,512,sid,first,0,sid) + bytes(range(256))*2
    return s.packet(0xa2,p+struct.pack("<I",zlib.crc32(p)))


class Loop:
    in_waiting = 0

    def write(self, b):
        p = b[4:-1]
        if b[1] == 0x31:
            self.start = p
        live = b[1] != 0x32
        payload = bytes((2,2 if live else 1,0,0)) + p[:4]*2 + bytes(4)
        payload += struct.pack("<QQQI",0 if live else 512,0,0,0)+struct.pack("<I",s.CLOCK)+self.start[7:]
        self.pending = s.packet(0xa1,payload)
        if live:
            self.pending += data(int.from_bytes(p[:4],"little"))

    def read(self, n):
        b, self.pending = self.pending[:n], self.pending[n:]
        return b


class TestStream(unittest.TestCase):
    def test_pair_generator_ack(self):
        reader = s.Frames()
        replies = []
        for state in (1, 0):
            wire = s.packet(0x95, bytes([state]))
            for byte in wire:
                replies.extend(reader.feed(bytes([byte])))
        self.assertEqual(replies, [(0x95, b"\x01"), (0x95, b"\x00")])
        self.assertEqual(reader.errors, 0)
        self.assertEqual(list(reader.feed(s.packet(0x95, b"xx"))), [])
        self.assertEqual(reader.errors, 1)

    def test_fragmented(self):
        reader=s.Frames()
        out=[]
        for b in b"shell"+data(1)[:-1]+b"\0"+data(2):
            out.extend(reader.feed(bytes([b])))
        self.assertEqual(len(out),1)
        self.assertGreaterEqual(reader.errors,1)  # corrupt body contains two more AA candidates

    def test_serial(self):
        a,b = [SimpleNamespace(device=f"COM{i}",serial_number=str(i)) for i in (4,5)]
        with patch.object(s,"ports",return_value=[a,b]):
            self.assertRaises(s.NoDevice,s.select)
            a.device="COM9"
            self.assertEqual(s.select(identity="4").device,"COM9")
            self.assertRaises(s.NoDevice,s.select,identity="3")

    def test_capture(self):
        with tempfile.TemporaryDirectory() as t:
            p=Path(t)/"bench"
            args=SimpleNamespace(output=p,seconds=.005,range=0,source=0,ac=False,v1=False,
                                 divisor=50,rate=None)
            self.assertEqual(s.collect(Loop(),args,dict(mode=1,divisors=[50],codecs=255),"test"),0)
            self.assertEqual(p.with_suffix(".u8").read_bytes(),bytes(range(256))*2)

            import runpy
            check = runpy.run_path(str(Path(__file__).resolve().parents[3] /
                                       "scripts/check_ch1_recording.py"))["check"]
            index = p.with_suffix(".jsonl")
            self.assertEqual(check(index, True)["next"],512)
            p.with_suffix(".u8").write_bytes(bytes(512))
            self.assertRaises(ValueError, check, index)

    def test_vectors(self):
        fixtures=Path(__file__).resolve().parents[3]/"firmware/tests/fixtures"
        with tempfile.TemporaryDirectory() as t:
            for i,line in enumerate((fixtures/"stream_compact.hex").read_text().splitlines()):
                p=Path(t)/str(i)
                b=bytes.fromhex(line)
                p.write_bytes(b)
                group=4 if b[1]==0xa6 and b[17]>=130 else 59
                result=s.decode(s.decoder(),p,p.with_suffix(".u8"),p.with_suffix(".jsonl"),123,group,0,2)
                self.assertEqual(result["bad"]+result["rejected"],0)
                self.assertGreater(result["samples"],0)
            p.write_bytes(data(123)[:-8]+bytes(8))
            bad=s.decode(s.decoder(),p,p.with_suffix(".bad"),p.with_suffix(".log"),123,0,0,50)
            self.assertEqual(bad["samples"],0)
            self.assertGreater(bad["bad"],0)
