"""Run without connecting devices via python -m unittest discover -s tools/gen_fsk."""

import unittest
import numpy as np
from reverse_link import classify, encode, decode, crc


class TestGenLink(unittest.TestCase):
    def test_code(self):
        self.assertEqual(crc(b"123456789"), 0xF4)
        for msg in (b"GEN", b"\x00" * 3, b"\xff" * 3, b"\x01\xff\xaa"):
            values = np.array(list(map(int, encode(msg)))) * 2 - 1
            for j in range(len(values)):
                noisy = values.copy()
                noisy[j] *= -1
                self.assertEqual(decode(noisy), (msg, True))

    def test_phase_and_clock(self):
        # Independent 5 kS/s model. Start 1.4 ms later than predicted and
        # rotate continuously at the observed relative crystal error.
        rng = np.random.default_rng(42)
        for rate in (4, 5, 8, 10, 20, 25, 40, 50):
            hz = 24439
            bits = np.array(list(map(int, encode(b"ESP"))))
            freq = np.repeat(500 * (2 * bits - 1), 5000 // rate) + hz * 27.3e-6
            wave = np.exp(2j * np.pi * np.cumsum(freq) / 5000)
            z = np.pad(wave, (17, 40))
            z += 1.2 * (rng.normal(size=z.size) + 1j * rng.normal(size=z.size))
            y, _, ppm, _ = classify(z, 0, hz, rate, 64)
            self.assertEqual(decode(y), (b"ESP", True))
            self.assertLess(abs(ppm - 27.3), 1.5)


if __name__ == "__main__":
    unittest.main()
