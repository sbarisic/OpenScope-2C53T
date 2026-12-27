import struct
import unittest
from ch1_response import edge, estimate, pair, np, proto


def trials(delay=.45, same_phase=False, noise=0, skew=0):
    rng=np.random.default_rng(42)
    for direction in (1,-1):
        for i in range(64):
            phase=0 if same_phase else (i*13%64)/64
            def wave(offset):
                x=(np.arange(1024)-512-phase+offset)*direction
                return 115+72*np.tanh(x/6)+rng.normal(0,noise,1024)
            yield wave(0), wave(delay+direction*skew)*1.02-4


class TestPair(unittest.TestCase):
    def test_alignment(self):
        r=estimate(trials(noise=.02))
        self.assertAlmostEqual(r["gain"],1/1.02,places=3)
        self.assertAlmostEqual(r["bias_counts"],4/1.02,places=1)
        self.assertAlmostEqual(r["delay_ps"],3600,delta=20)
        self.assertFalse(r["rejected"])
        self.assertFalse(r["qualified"])
        print(r)

    def test_refusals(self):
        for rows in (trials(delay=0),trials(same_phase=True),trials(skew=.12),trials(noise=.5)):
            self.assertTrue(estimate(rows)["rejected"])
        a,b=next(trials())
        a[0]=255
        edge(a)
        a[100]=227
        self.assertRaises(ValueError,edge,a)
        self.assertRaises(ValueError,edge,np.ones(1024)*110)

    def test_lane_contract(self):
        def lane(k,gen=2,flags=0x42):
            hdr=struct.pack("<IBBBBHHIIHH",gen,k,flags,4,0,1024,24,125000000,0,0,1)
            return proto.Frame(0x94,hdr+bytes(1024))
        self.assertEqual(pair([lane(0),lane(1)])["generation"],2)
        for b in (lane(0),lane(1,4),lane(1,2,2)):
            self.assertRaises(ValueError,pair,[lane(0),b])


if __name__=="__main__":
    unittest.main()
