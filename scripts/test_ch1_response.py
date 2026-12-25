import base64
import json
from pathlib import Path
import tempfile
import unittest

try:
    import numpy as np
except ImportError as exc:
    raise unittest.SkipTest("CH1 response tests require NumPy") from exc

from scripts.ch1_response import measure, archive, summarize, image_levels, reconstruct


class TestResponse(unittest.TestCase):
    def test_reconstruction_matches_windows_and_firmware(self):
        # Shared vector with test_ch1_pair.c and FastCh1MatchesFirmware.
        i=np.arange(1023)
        samples=reconstruct((i*37+13)%224,(i*73+19)%228)
        h=2166136261
        for value in samples:
            h=((h^int(value))*16777619)&0xffffffff
        self.assertEqual(h,0x768c4e09)

    def test_known_image_and_resolution_limit(self):
        fs=125000000
        hz=40000000
        phase=np.arange(1023)*2*np.pi*hz/fs
        x=110+50*np.sin(phase)
        y=105+51*np.sin(phase+np.pi*hz/fs)
        m=image_levels(x,y,fs,hz)
        self.assertAlmostEqual(m['raw_image_dbc'],20*np.log10(1/101),places=4)
        delayed=105+51.1225*np.sin(phase+2*np.pi*0.455*hz/fs)
        m=image_levels(np.rint(x),np.rint(delayed),fs,hz)
        self.assertLess(m['corrected_image_dbc'],m['raw_image_dbc']-15)
        self.assertFalse(image_levels(x,y,fs,62400000))
        with self.assertRaises(ValueError):
            measure(x,fs,hz,np.full(len(x),120))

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
            for record in frames[1:]:
                record.update(ordered=True,pairedCh1=True,second=dict(ch,channel=2))
            path.write_text("\n".join(map(json.dumps,frames)))
            self.assertIn("corrected_image_dbc",archive(path,5e6,True))
            for key in ('ordered','pairedCh1'):
                frames[1][key]=False
                path.write_text("\n".join(map(json.dumps,frames)))
                with self.assertRaises(ValueError):
                    archive(path,5e6,True)
                frames[1][key]=True


if __name__ == "__main__":
    unittest.main()
