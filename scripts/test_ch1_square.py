import json
from pathlib import Path
import tempfile
import unittest

try:
    import numpy as np
except ImportError as exc:
    raise unittest.SkipTest("CH1 square-wave tests require NumPy") from exc

from scripts.ch1_square import analyze, measure


class TestSquare(unittest.TestCase):
    def test_partial_cycles_and_thresholds(self):
        for phase in (0, 3, 17, 24):
            raw = np.where((np.arange(1002)+phase) % 25 < 6, 134, 129).astype('u1')
            for size in (1, 7, 25, 100000):
                m = measure(raw, 250000, 10000, chunk=size)
                self.assertEqual((m['low'], m['high']), (130, 133))
                self.assertEqual(m['cycles'], 40 if phase == 24 else 39)
                self.assertEqual(m['first_rise'], 25-phase)
                self.assertEqual(m['last_rise'], 1001 if phase == 24 else 1000-phase)
                self.assertEqual(m['frequency_hz'], 10000)
                self.assertEqual(m['duty_percent'], 24)
                self.assertEqual(m['phase_rms_samples'], 0)
                self.assertEqual((m['min_high_samples'], m['min_low_samples']), (6, 19))

    def test_hysteresis_across_indeterminate_chunks(self):
        raw = np.tile([131, 130, 131, 130, 129, 130, 131, 130, 132, 131, 130, 132], 16).astype('u1')
        with self.assertRaisesRegex(ValueError, "indistinct"):
            measure(raw, 12000, 1000)
        for size in (1, 2, 3, 11, 12, 32):
            m = measure(raw, 12000, 1000, 129, 132, chunk=size)
            self.assertEqual(m['first_rise'], 8)
            self.assertEqual(m['cycles'], 15)
            self.assertEqual(m['min_high_samples'], 8)

    def test_fit_against_independent_regression(self):
        raw = np.where((np.arange(2600000)*20000.391/6250000) % 1 < .9, 134, 129).astype('u1')
        rise = np.flatnonzero(np.diff(raw.astype(int)) > 0)+1
        k = np.arange(len(rise))
        step, start = np.polyfit(k, rise, 1)
        rms = np.mean((rise-start-step*k)**2)**.5
        m = measure(raw, 6250000, 20000)
        self.assertAlmostEqual(m['frequency_hz'], 6250000/step, places=8)
        self.assertAlmostEqual(m['phase_rms_samples'], rms, places=8)
        self.assertEqual((m['shortest_samples'], m['longest_samples']), (312, 313))
        self.assertAlmostEqual(m['duty_percent'], 90, delta=.01)

    def test_invalid_signal_and_parameters(self):
        good = np.tile([120]*10+[150]*10, 12).astype('u1')
        for freq in (0, -1, 20000, float('nan'), 500):
            with self.assertRaises(ValueError):
                measure(good, 20000, freq)
        for low, high in ((124, None), (None, 132), (123, 123), (-1, 134), (123, 256)):
            with self.assertRaises(ValueError):
                measure(good, 20000, 1000, low, high)
        for signal in (good[:80], np.full_like(good, 123)):
            with self.assertRaises(ValueError):
                measure(signal, 20000, 1000, 124, 132)
        for rail in (0, 255):
            bad = good.copy()
            bad[3] = rail
            with self.assertRaisesRegex(ValueError, "clipping"):
                measure(bad, 20000, 1000)
        for start, end, value in ((45, 46, 150), (50, 60, 120)):
            bad = good.copy()
            bad[start:end] = value
            with self.assertRaisesRegex(ValueError, "unexpected period"):
                measure(bad, 20000, 1000)

    def test_recording_isolation(self):
        with tempfile.TemporaryDirectory() as d:
            raw = Path(d)/'input.u8'
            index = raw.with_suffix('.jsonl')
            raw.write_bytes(bytes(512)+bytes([129]*8+[134]*8)*64)
            entries = [dict(type="session", source=0, format="unsigned-8", rate=250000, start=512),
                       dict(type="data", first=512, offset=0, count=512),
                       dict(type="gap", first=1024, count=512),
                       dict(type="data", first=1536, offset=512, count=512),
                       dict(type="data", first=2048, offset=1024, count=512),
                       dict(type="end", next=2560, queueDrops=0, reason="Stopped")]

            def write():
                index.write_text("\n".join(map(json.dumps, entries)))

            write()
            with self.assertRaisesRegex(ValueError, "missing samples"):
                analyze(raw, 15625)
            m = analyze(index, 15625, longest=True)
            self.assertEqual((m['input_first'], m['input_offset'], m['input_samples']), (1536, 512, 1024))
            self.assertEqual(m['recording_missing'], 512)
            self.assertEqual(m['cycles'], 63)
            for i, key, value in ((0, 'source', 3), (-1, 'reason', 'Interrupted'),
                                  (-1, 'queueDrops', 1024), (-1, 'next', 2561)):
                old = entries[i][key]
                entries[i][key] = value
                write()
                with self.assertRaises(ValueError):
                    analyze(raw, 15625, longest=True)
                entries[i][key] = old


if __name__ == "__main__":
    unittest.main()
