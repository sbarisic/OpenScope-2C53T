import unittest
import zlib
import cdc_flash as c


class Guard(unittest.TestCase):
    def test_select(self):
        blob = b"matching local binary"
        prefix = f"guest1 2C53T 08007000 080C0000 {len(blob)} {zlib.crc32(blob):08X} "
        self.assertEqual(c.guest_slot(prefix+"1", blob), "b")
        self.assertEqual(c.guest_slot(prefix+"2", blob), "a")
        for reply in (prefix+"0", "resident-v1", prefix+"1 extra", "", prefix+"4"):
            with self.assertRaises(ValueError):
                c.guest_slot(reply, blob)
        with self.assertRaises(ValueError):
            c.guest_slot(prefix+"1", blob, "a")
        with self.assertRaises(ValueError):
            c.guest_slot(prefix+"2", blob+b"X")

    def test_resident_refused_before_open(self):
        with self.assertRaises(ValueError):
            c.checked_guest(bytes(8192))


if __name__ == "__main__":
    unittest.main()
