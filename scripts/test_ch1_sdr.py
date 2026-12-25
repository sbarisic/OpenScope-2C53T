import json
from pathlib import Path
import tempfile
import unittest

try:
    import numpy as np
    import scipy
except ImportError as exc:
    raise unittest.SkipTest("CH1 receiver tests require NumPy and SciPy") from exc

from scripts.ch1_sdr import OUT, tune, receive, demod


class TestReceiver(unittest.TestCase):
    def test_am_tracking_and_seams(self):
        for d in (2, 3, 5, 25, 50):
            fs = 12500000/d
            t = np.arange(600017)/fs
            x = 128+(30+10*np.cos(2*np.pi*1000*t))*np.cos(2*np.pi*50123*t)
            x += 24*np.cos(2*np.pi*83123*t)
            iq, tuned = tune(np.rint(x).astype('u1'), d, 50000, 5000, 400)
            self.assertAlmostEqual(tuned, 50123, delta=.25)
            self.assertEqual(len(iq), int(np.ceil(len(x)*OUT/fs)))
            amplitude = demod(iq, "am")
            expected = 30+10*np.cos(2*np.pi*1000*np.arange(len(iq))/OUT)
            self.assertLess(np.max(abs(amplitude-expected)[150:-150]), .5)
            self.assertLess(np.max(abs(np.diff(np.angle(iq[150:-150]*np.exp(
                -2j*np.pi*(50123-tuned)*np.arange(150,len(iq)-150)/OUT))))), .05)

    def test_fm_sign_and_deviation(self):
        t = np.arange(650001)/2500000
        x = 128+60*np.cos(2*np.pi*300000*t+2*np.sin(2*np.pi*1000*t))
        iq, _ = tune(np.rint(x).astype('u1'), 5, 300000, 9000)
        expected = 2000*np.cos(2*np.pi*1000*(np.arange(len(iq))-.5)/OUT)
        self.assertLess(np.std((demod(iq, "fm")-expected)[150:-150]), 10)

    def test_band_edges_and_no_signal(self):
        for f, cutoff, search in [(0, 5000, 0), (124000, 5000, 0), (9999, 9000, 1000),
                                  (50000, 19000, 0), (50000, 3000, 500)]:
            with self.assertRaises(ValueError):
                tune(np.full(10000, 128), 50, f, cutoff, search)

    def test_gap(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d)/"input.u8"
            p.write_bytes(bytes(512))
            entries = [dict(type="session", source=0, format="unsigned-8", rate=250000, start=0),
                       dict(type="data", first=0, offset=0, count=512),
                       dict(type="gap", first=512, count=512),
                       dict(type="end", next=1024, queueDrops=0, reason="Stopped")]
            p.with_suffix(".jsonl").write_text("\n".join(map(json.dumps, entries)))
            with self.assertRaisesRegex(ValueError, "missing samples"):
                receive(p, 50000, 5000)


if __name__ == "__main__":
    unittest.main()
