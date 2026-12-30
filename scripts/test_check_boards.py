"""Tests for scripts/check_boards.py: a board missing from a list is found.

    python3 -m unittest test_check_boards     (from scripts/)
"""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import check_boards as cb  # noqa: E402

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
ID_H = """enum BoardId : uint8_t {
    BOARD_UNKNOWN = 0,
    BOARD_RAK_4631_NRF52840 = 1,
    BOARD_HELTEC_V4_ESP32S3 = 2,
    BOARD_COUNT
};
    static const char* const NAMES[BOARD_COUNT] = {
        nullptr,
        "rak-4631-nrf52840",
        "heltec-v4-esp32s3",
    };
"""
PLACES = [("platformio.ini", "[env:{name}]", "the build"), ("web.html", 'value="{name}"', "the web list"), ("cfg.h", "AGN_BOARD_{NAME}", "pins")]


def tree(d, **files):
    os.makedirs(os.path.join(d, "lib/mesh"))
    files.setdefault("board_id", ID_H)
    files.setdefault("ini", "[env:rak-4631-nrf52840]\n[env:heltec-v4-esp32s3]\n[env:native]\n[env:lilygo-tdeck-nodeonly]\n")
    files.setdefault("web", '<option value="rak-4631-nrf52840"><option value="heltec-v4-esp32s3">')
    files.setdefault("cfg", "#if defined(AGN_BOARD_RAK_4631_NRF52840)\n#elif defined(AGN_BOARD_HELTEC_V4_ESP32S3)\n")
    for path, key in (("lib/mesh/board_id.h", "board_id"), ("platformio.ini", "ini"), ("web.html", "web"), ("cfg.h", "cfg")):
        if files[key] is not None:
            open(os.path.join(d, path), "w").write(files[key])
    return d


class Check(unittest.TestCase):
    def run_in(self, **files):
        with tempfile.TemporaryDirectory() as d:
            return cb.check(tree(d, **files), PLACES, {})

    def test_every_board_everywhere(self):
        self.assertEqual(self.run_in(), [])

    def test_a_board_missing_from_one_list(self):
        bad = self.run_in(web='<option value="rak-4631-nrf52840">')
        self.assertEqual(len(bad), 1)
        self.assertIn("heltec-v4-esp32s3: not in web.html (the web list)", bad[0])

    def test_the_c_name_is_checked_in_capitals(self):
        bad = self.run_in(cfg="#if defined(AGN_BOARD_RAK_4631_NRF52840)\n")
        self.assertEqual(len(bad), 1)
        self.assertIn("AGN_BOARD_HELTEC_V4_ESP32S3", bad[0])

    def test_a_build_without_a_number(self):
        bad = self.run_in(ini="[env:rak-4631-nrf52840]\n[env:heltec-v4-esp32s3]\n[env:new-board-esp32c6]\n[env:native]\n")
        self.assertEqual(bad, ["new-board-esp32c6: built by platformio.ini but has no number in lib/mesh/board_id.h"])

    def test_numbers_and_names_out_of_step(self):
        bad = self.run_in(board_id=ID_H.replace('"rak-4631-nrf52840",\n        "heltec-v4-esp32s3",', '"heltec-v4-esp32s3",\n        "rak-4631-nrf52840",'))
        self.assertEqual(len(bad), 1)
        self.assertIn("is name number 1, but BOARD_HELTEC_V4_ESP32S3 is 2", bad[0])
        bad = self.run_in(board_id=ID_H.replace('        "heltec-v4-esp32s3",\n', ""))
        self.assertIn("2 numbers but 1 names", bad[0])

    def test_a_list_that_is_gone(self):
        bad = self.run_in(web=None)
        self.assertEqual(bad, ["web.html: cannot be read (the web list)"])

    def test_a_board_left_out_on_purpose(self):
        with tempfile.TemporaryDirectory() as d:
            tree(d, web='<option value="rak-4631-nrf52840">')
            self.assertEqual(cb.check(d, PLACES, {"heltec-v4-esp32s3": {"web.html": "no web flashing"}}), [])

    def test_this_repository(self):
        self.assertEqual(cb.check(ROOT), [])


if __name__ == "__main__":
    unittest.main()
