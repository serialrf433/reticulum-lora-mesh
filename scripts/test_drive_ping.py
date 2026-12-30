"""Tests for scripts/drive_ping.py: reading the node's `[ping]` lines.

    python3 -m unittest test_drive_ping     (from scripts/)
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import drive_ping as dp  # noqa: E402

T = "B03EF63A3E429A2C5D7448B3E23C0693"


class Parse(unittest.TestCase):
    def test_answer_with_both_ways(self):
        r = dp.parse("[ping] %s seq=7 ms=1840 out=E30BAA52/-97/-4b,B03EF63A/-71/9 back=C7576F3E/-60/11\r\n" % T, T.lower())
        self.assertEqual((r["seq"], r["answered"], r["ms"], r["hops_out"], r["hops_back"]), (7, 1, 1840, 2, 1))
        self.assertEqual((r["weakest_dbm"], r["weakest_snr"]), (-97, -4))
        self.assertEqual(r["way_out"], "E30BAA52/-97/-4b,B03EF63A/-71/9")
        self.assertEqual(dp.hops(r["way_out"])[0], ("E30BAA52", -97, -4, True))

    def test_no_hops_listed(self):
        r = dp.parse("[ping] %s seq=8 ms=310 out=- back=-" % T, T)
        self.assertEqual((r["hops_out"], r["hops_back"], r["weakest_dbm"]), (0, 0, ""))

    def test_no_answer(self):
        r = dp.parse("[ping] %s seq=9 no answer" % T, T)
        self.assertEqual((r["seq"], r["answered"], r["ms"]), (9, 0, ""))

    def test_other_lines(self):
        for line in ["ping seq=3 sent", "ping got=4 answered=4", "[ping] %s seq=1 ms=5 out=-" % T,
                     "[ping] %s seq=9 no answer" % ("0" * 32), "[RX] beacon  src=%s seq=94" % T, ""]:
            self.assertIsNone(dp.parse(line, T), line)

    def test_every_column_is_filled(self):
        for line in ["[ping] %s seq=9 no answer" % T, "[ping] %s seq=8 ms=310 out=- back=-" % T]:
            self.assertEqual(set(dp.parse(line, T)) | {"time", "note"}, set(dp.COLS))


if __name__ == "__main__":
    unittest.main()
