import base64
import json
from pathlib import Path
import tempfile
import unittest

try:
    import numpy as np
except ImportError as exc:
    raise unittest.SkipTest("CH1 response tests require NumPy") from exc

from scripts.ch1_response import measure, archive, summarize


class TestResponse(unittest.TestCase):
    def test_sine_pair(self):
        phase = np.arange(1023)*2*np.pi*40/125
        a = 125+50*np.sin(phase)
        b = 117+51*np.sin(phase+2*np.pi*40e6*3.64e-9)
        m = measure(a,125e6,40e6,b)
        self.assertAlmostEqual(m["peak_counts"],50,places=4)
        self.assertAlmostEqual(m["gain_b_a"],1.02,places=4)
        self.assertAlmostEqual(m["delay_ns"],3.64,places=4)
        self.assertNotIn("edge_hz",m)

    def test_plateaus(self):
        x = np.where(np.arange(1023)%100<50,160.,80.)
        x[100::100] = 180
        x[50::100] = 70
        m = measure(x,100e6,1e6)
        self.assertAlmostEqual(m['overshoot_pct'],25)
        self.assertAlmostEqual(m['undershoot_pct'],12.5)
        self.assertAlmostEqual(m['edge_hz'],1e6)
        self.assertAlmostEqual(m['residual_ns'],0)
        self.assertAlmostEqual(m['plateau_rms_counts'],0)
        self.assertLess(m['rise_samples'],1)
        self.assertLess(m['fall_samples'],1)

    def test_phase_wrap(self):
        rows=[dict(phase_rad=p) for p in (np.pi-.01,-np.pi+.01)]
        s=summarize(rows,1e6)
        self.assertAlmostEqual(s["phase_spread_ns"],1.59155,places=4)
        self.assertGreater(s["phase_coherence"],.99)

    def test_declines(self):
        for x in (np.ones(1023)*127, np.arange(1023)%228):
            with self.assertRaises(ValueError):
                measure(x,125e6,5e6)
        with self.assertRaises(ValueError):
            measure(np.arange(1023)%100+50,125e6,70e6)

    def test_archive(self):
        x = (np.arange(1023)%25+100).astype('u1')
        ch = dict(channel=1,range=4,headSkip=1,samples=base64.b64encode(x).decode())
        frames = [dict(type="scope",version=1,format="base64-u8")]
        frames += [dict(type="capture",id=i,rate=125000000,timebase=4,first=ch,second=None)
                   for i in [2,2,6]]
        with tempfile.TemporaryDirectory() as d:
            path=Path(d)/"test.scope.jsonl"
            path.write_text("\n".join(map(json.dumps,frames)))
            m=archive(path,5e6,False)
            self.assertEqual((m['records'],m['repeated']),(2,1))
            with self.assertRaises(ValueError):
                archive(path,5e6,True)


if __name__ == "__main__":
    unittest.main()
