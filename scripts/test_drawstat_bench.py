"""Protocol fixtures for the passive display benchmark. Never opens a device."""
import unittest
from unittest.mock import patch
from drawstat_bench import presentation_sample


def reply(tick, frames, sync="timer"):
    return (
        f"sync={sync} period=4000000 tick={tick} slots=999 frames={frames} "
        "skipped=0 late=0 commits=13 shown=12 fresh=13 rejected=0 polls=50 "
        "history=0 forced=1 expired=0 dma=99 faults=0 px=1234 win=17 "
        f"resets=0 probe_err=0\nhist_ms 0 0 0 {frames} 0 0 0 0 0 0 0 0\n"
    )


class Fixture:
    def __init__(self, *responses):
        self.responses = iter(responses)

    def cmd(self, line):
        if line != "ui present":
            raise AssertionError(line)
        return next(self.responses)


class TestDisplay(unittest.TestCase):
    @patch("drawstat_bench.time.sleep")
    def test_rollover(self, _sleep):
        s = presentation_sample(Fixture(reply(2**32-200, 1), reply(800, 61)), 1)
        self.assertEqual(s["per_second"]["frames"], 60)
        self.assertEqual(s["per_second"]["fresh"], 0)
        self.assertEqual(s["draw_ms_upper_bound"][99], 6)
        self.assertIsNone(s["panel_hz_at_end"])

    @patch("drawstat_bench.time.sleep")
    def test_idle_scan(self, _sleep):
        s = presentation_sample(Fixture(reply(100, 4), reply(1100, 4, "scan")), 1)
        self.assertEqual(s["panel_hz_at_end"], 60)
        self.assertIsNone(s["draw_ms_upper_bound"][50])

    @patch("drawstat_bench.time.sleep")
    def test_spectrum(self, _sleep):
        a = reply(0, 0) + "view=3 span_s=10 rows=2 fft_n=45 extra=9"
        b = reply(1000, 59) + "view=3 span_s=10 rows=8 fft_n=108 extra=13"
        rates = presentation_sample(Fixture(a, b), 1)["per_second"]
        self.assertEqual((rates["rows"], rates["fft_n"], rates["extra"]), (6, 63, 4))
        with self.assertRaises(ValueError):
            presentation_sample(Fixture(a, b.replace("span_s=10", "span_s=2")), 1)

    @patch("drawstat_bench.time.sleep")
    def test_invalid_samples(self, _sleep):
        for end in ("", reply(5, 6), reply(1100, 1)):
            with self.assertRaises(ValueError):
                presentation_sample(Fixture(reply(100, 5), end), 1)


if __name__ == "__main__":
    unittest.main()
