"""Protocol and snapshot archive tests for the verified CH1 route."""
import base64
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from openscope import cli, proto
from openscope.device import Device, DeviceError, Nak


def lane(ch, fid=42, flags=0x46, tb=4, rate=125_000_000, skip=1, count=1024):
    hdr = struct.pack("<IBBBBHHIIHH", fid, ch, flags, tb, 4, count, 24, rate, 250000, 32, skip)
    return proto.Frame(0x94, hdr + bytes([255]) + bytes([ch + 100]) * (count - 1))


def pair(fid):
    return lane(0, fid), lane(1, fid)


class LaneTests(unittest.TestCase):
    def setUp(self):
        self.dev = Device(Mock())
        self.dev.request_many = Mock()
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.path = Path(temp.name) / "test.scope.jsonl"
        self.args = cli.build_parser().parse_args(["ch1-lanes", "--out", str(self.path), "--frames", "2"])

    def records(self):
        return [json.loads(row) for row in self.path.read_text().splitlines()]

    def test_explicit_route_command(self):
        self.dev.request_many.return_value = pair(2)
        a, b = self.dev.ch1_lanes()
        self.dev.request_many.assert_called_once_with(0x2A, b"", expect=(0x94,), count=2)
        self.assertEqual((a.channel, b.channel, len(b.body)), (0, 1, 1023))

    def test_refuse_malformed(self):
        for frames in [pair(3), pair(0), pair(2)[::-1], (lane(0), lane(0)),
                       (lane(0, tb=5), lane(1, tb=5)), (lane(0), lane(1, tb=2)),
                       (lane(0), lane(1, fid=44)), (lane(0), lane(1, count=1023)),
                       (lane(0, rate=0), lane(1)), (lane(0), lane(1, skip=2))] + [
                           (lane(0, flags=f), lane(1)) for f in (2, 0x40, 0x4a, 0x52, 0xc2)]:
            self.dev.request_many.return_value = frames
            with self.assertRaises(proto.ProtocolError):
                self.dev.ch1_lanes()

    @patch("time.sleep")
    def test_archive_ignores_duplicates(self, sleep):
        self.dev.request_many.side_effect = [pair(42), pair(42), pair(48)]
        self.assertEqual(cli._ch1_lanes(self.dev, self.args), 0)
        header, a, b, end = self.records()
        self.assertFalse(header["continuous"])
        self.assertEqual((a["id"], b["id"], end["records"], end["skippedCommits"]), (42, 48, 2, 2))
        self.assertTrue(b["pairedCh1"])
        self.assertEqual(b["rate"], 125_000_000)
        for key, code in (("first", 100), ("second", 101)):
            self.assertEqual(base64.b64decode(b[key]["samples"]), bytes([code]) * 1023)
            self.assertEqual(b[key]["millivoltsPerCode"], 7.8125)

    def test_nak_never_falls_back(self):
        self.dev.request_many.side_effect = Nak(0x2A, 7)
        with self.assertRaisesRegex(DeviceError, "CH1 alone"):
            cli._ch1_lanes(self.dev, self.args)
        self.assertFalse(self.path.exists())
        self.dev.request_many.assert_called_once()

    @patch("time.monotonic_ns", side_effect=[0, 1, 3_000_001_000])
    def test_stop_keeps_partial(self, clock):
        self.dev.request_many.return_value = pair(42)
        with self.assertRaisesRegex(DeviceError, "held"):
            cli._ch1_lanes(self.dev, self.args)
        header, record, end = self.records()
        self.assertEqual((end["records"], end["reason"]), (1, "Interrupted"))

    def test_no_overwrite(self):
        self.path.write_text("original")
        self.dev.request_many.return_value = pair(42)
        with self.assertRaises(FileExistsError):
            cli._ch1_lanes(self.dev, self.args)
        self.assertEqual(self.path.read_text(), "original")
