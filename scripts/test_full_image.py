import json, os, tempfile, unittest

import full_image


class FullImage(unittest.TestCase):
    def test_each_file_lands_at_its_address(self):
        img = full_image.join([(0x8000, b"P" * 100), (0x1000, b"B" * 50), (0x10000, b"A" * 7)])
        self.assertEqual(img[:0x1000], b"\xff" * 0x1000)      # the classic ESP32 starts at 0x1000
        self.assertEqual(img[0x1000:0x1033], b"B" * 50 + b"\xff")
        self.assertEqual(img[0x8000:0x8064], b"P" * 100)
        self.assertEqual(img[0x10000:], b"A" * 7)             # and ends with the application

    def test_overlap_is_refused(self):
        with self.assertRaises(ValueError):
            full_image.join([(0, b"x" * 0x8001), (0x8000, b"y")])
        full_image.join([(0, b"x" * 0x8000), (0x8000, b"y")])

    def test_from_a_manifest(self):
        with tempfile.TemporaryDirectory() as d:
            for n, b in (("b-bootloader.bin", b"\xe9boot"), ("b.bin", b"\xe9app")):
                with open(os.path.join(d, n), "wb") as f:
                    f.write(b)
            m = os.path.join(d, "b.manifest.json")
            with open(m, "w") as f:
                json.dump({"builds": [{"parts": [{"path": "b.bin", "offset": 65536}, {"path": "b-bootloader.bin", "offset": 0}]}]}, f)
            out = os.path.join(d, "b-full.bin")
            full_image.main(m, out)
            with open(out, "rb") as f:
                img = f.read()
            self.assertEqual((img[:5], img[65536:], len(img)), (b"\xe9boot", b"\xe9app", 65540))


if __name__ == "__main__":
    unittest.main()
