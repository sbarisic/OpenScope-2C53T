"""Synthetic FM playback checks. No serial port or audio device is opened."""
import unittest
import numpy as np
from fm_radio import Audio


class Playback(unittest.TestCase):
    def tone(self, hz):
        audio = Audio()
        audio.gain = 1
        for seq in range(5):
            n = seq*2500 + np.arange(2500)
            pcm = (16000*np.sin(n*(2*np.pi*hz/50000))).astype('<i2')
            audio.feed(dict(rate=50000, epoch=1, first=seq*2500), pcm.tobytes())
        out = np.empty((12000, 1))
        audio.output(out, len(out), None, type("Flags", (), {"output_underflow": False}))
        self.assertEqual(audio.played, 12000)
        self.assertEqual(audio.gaps + audio.underruns, 0)
        return out[2400:, 0]

    def test_audio(self):
        y = self.tone(1000)
        self.assertGreater(np.std(y), .3)
        self.assertLess(np.std(y[48:] - y[:-48]), .001)
        self.assertLess(np.std(self.tone(19000)), .001)

    def test_gap(self):
        audio = Audio()
        for seq in [0, 2500, 7500]:
            audio.feed(dict(rate=50000, epoch=1, first=seq), bytes(5000))
        self.assertEqual(audio.gaps, 1)
        self.assertEqual(len(audio.frames), 1)
        audio.feed(dict(rate=50000, epoch=2, first=0), bytes(5000))
        self.assertEqual(audio.gaps, 1)
        self.assertEqual(len(audio.frames), 1)


if __name__ == '__main__':
    unittest.main()
