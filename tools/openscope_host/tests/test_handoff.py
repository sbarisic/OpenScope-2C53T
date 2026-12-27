import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch
from openscope import handoff as h


class Handoff(unittest.TestCase):
    def setUp(self):
        self.link = Mock(identity=None, requested="COM1")

    def run_modes(self, *m):
        with patch.object(h.stream, "select", return_value=Mock(serial_number="AB")), \
             patch.object(h.stream, "capabilities", side_effect=[dict(mode=x) for x in m]), \
             patch.object(h.time, "sleep"):
            h.instrument(self.link)

    def test_return(self):
        for mode in (1, 3, 6):
            self.link.reset_mock()
            self.run_modes(mode, 0)
            self.link.write.assert_called_once_with(h.stream.packet(0x34, b"FWC1"))
            self.assertEqual(self.link.identity, "AB")
            self.assertEqual(self.link.open.call_count, 2)

    def test_busy(self):
        for mode in (2, 4, 5, 11):
            with self.assertRaises(h.NoDevice):
                self.run_modes(mode)
            self.link.write.assert_not_called()

    def test_pending(self):
        with patch.object(h.stream, "request", return_value=b"\0\0\1"):
            with self.assertRaises(h.NoDevice):
                self.run_modes(0)

    def test_renumbered_reopen(self):
        from openscope.link import SerialLink
        link = SerialLink("COM1")
        link.identity = "AB"
        with patch.object(h.stream, "select", return_value=Mock(serial_number="AB", device="COM4")) as select, \
             patch.object(h.stream, "capabilities", return_value={"mode": 0}), \
             patch.object(h.stream, "request", return_value=bytes(3)), \
             patch.object(link, "open"):
            link.reopen()
            select.assert_called_once_with(None, "AB")
            self.assertEqual(link.reopens, 1)

    def test_owner(self):
        with tempfile.TemporaryDirectory() as d, patch.object(h, "mailbox", return_value=Path(d)/"owner"):
            with h.owner("AB") as stop:
                self.assertFalse(stop())
                with self.assertRaises(h.NoDevice):
                    h.finish_capture("AB", 0)
                self.assertFalse(stop())
            h.finish_capture("AB")
