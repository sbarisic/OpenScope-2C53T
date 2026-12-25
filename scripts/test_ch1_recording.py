import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from scripts.check_ch1_recording import check


class RecordingTests(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "capture.u8"
        self.path.write_bytes(bytes([1, 0, 3, 2]))
        self.rows = [
            dict(type="session", format="unsigned-8", source=1, rate=250000, start=512),
            dict(type="data", first=512, count=4, offset=0),
            dict(type="end", next=516, reason="Saved", queueDrops=0),
        ]

    def read(self, strict=True):
        self.path.with_suffix(".jsonl").write_text("".join(json.dumps(r) + "\n" for r in self.rows))
        return check(self.path, strict)

    def test_native_rate(self):
        self.rows[0].update(protocol=2, clockHz=12500000, divisor=13, rate=12500000 / 13)
        self.assertEqual(self.read()["samples"], 4)
        for key, invalid in [("protocol", 1), ("clockHz", 10000000), ("divisor", 12), ("rate", 961538)]:
            old = self.rows[0][key]
            self.rows[0][key] = invalid
            with self.assertRaises(ValueError):
                self.read()
            self.rows[0][key] = old

    def test_high_rate_patterns(self):
        for source, samples in [(4, [1]*4), (5, [1, 5, 9, 13]), (6, [1, 0, 3, 2])]:
            self.rows[0].update(source=source, protocol=2, divisor=3, rate=12500000 / 3)
            self.path.write_bytes(bytes(samples))
            self.assertEqual(self.read()["samples"], 4)
            self.path.write_bytes(bytes(4))
            with self.assertRaises(ValueError):
                self.read()
        self.rows[0].update(divisor=1, rate=12500000)
        self.path.write_bytes(bytes(samples))
        with self.assertRaises(ValueError):
            self.read()

    def test_loss(self):
        self.assertEqual(self.read()["samples"], 4)
        self.rows[0]["start"] = 0
        with self.assertRaises(ValueError):
            self.read(False)
        self.rows.insert(1, dict(type="gap", first=0, count=512))
        self.assertEqual(self.read(False)["missing"], 512)
        with self.assertRaises(ValueError):
            self.read()

    def test_corruption(self):
        for raw in (b"", bytes(4), bytes([1, 0, 3, 2, 0])):
            self.path.write_bytes(raw)
            with self.assertRaises(ValueError):
                self.read(False)

    def test_longest_run_tracks_file_and_source_separately(self):
        self.rows[0].update(source=0, start=9000)
        self.rows[1:] = [
            dict(type="gap", first=9000, count=17),
            dict(type="data", first=9017, offset=0, count=1),
            dict(type="gap", first=9018, count=100),
            dict(type="data", first=9118, offset=1, count=1),
            dict(type="data", first=9119, offset=2, count=1),
            dict(type="gap", first=9120, count=512),
            dict(type="data", first=9632, offset=3, count=1),
            dict(type="end", next=9633, reason="Saved", queueDrops=17),
        ]
        run=self.read(False)["longest"]
        self.assertEqual(run, dict(first=9118, offset=1, count=2, duration_s=2/250000))
        for field in ("count", "offset", "first"):
            self.rows[2][field]=float(self.rows[2][field])
            with self.assertRaises(ValueError):
                self.read(False)
            self.rows[2][field]=int(self.rows[2][field])

    def test_interruption(self):
        self.rows[-1]["reason"] = "Interrupted"
        self.assertEqual(self.read(False)["samples"], 4)
        with self.assertRaises(ValueError):
            self.read()
        self.rows.pop()
        with self.assertRaises(ValueError):
            self.read(False)
