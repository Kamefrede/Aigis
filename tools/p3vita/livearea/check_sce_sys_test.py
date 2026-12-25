#!/usr/bin/env python3
"""The checker passes the pictures we ship and names each fault a Vita refuses."""

import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
SHIPPED = HERE.parents[2] / "packaging/vita/sce_sys"


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def png(width, height, colour=3, bits=8, trns=False):
    row = bytes(1 + (width * (3 if colour == 2 else 1) * bits + 7) // 8)
    out = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, bits, colour, 0, 0, 0))
    out += chunk(b"PLTE", bytes(6)) + (chunk(b"tRNS", b"\0") if trns else b"")
    return out + chunk(b"IDAT", zlib.compress(row * height)) + chunk(b"IEND", b"")


class CheckSceSys(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.dir = Path(scratch.name) / "sce_sys"
        shutil.copytree(SHIPPED, self.dir)

    def refuses(self, fault):
        run = subprocess.run([sys.executable, HERE / "check-sce-sys.py", self.dir], capture_output=True, text=True)
        self.assertEqual((run.returncode, run.stderr.strip()), (1, fault))
        print(f"refused: {fault}")

    def test_shipped(self):
        subprocess.run([sys.executable, HERE / "check-sce-sys.py", self.dir], check=True, stdout=subprocess.DEVNULL)

    def test_wrong_size(self):
        (self.dir / "icon0.png").write_bytes(png(127, 128))
        self.refuses("icon0.png: is 127x128, not 128x128")

    def test_rgb(self):
        (self.dir / "icon0.png").write_bytes(png(128, 128, colour=2))
        self.refuses("icon0.png: has colour type 2, not 3 (indexed)")

    def test_four_bits(self):
        (self.dir / "icon0.png").write_bytes(png(128, 128, bits=4))
        self.refuses("icon0.png: has 4 bits, not 8")

    def test_transparency(self):
        (self.dir / "pic0.png").write_bytes(png(960, 544, trns=True))
        self.refuses("pic0.png: has a tRNS chunk")

    def test_missing_icon(self):
        (self.dir / "icon0.png").unlink()
        self.refuses("icon0.png: missing")

    def test_template_names_a_missing_file(self):
        template = self.dir / "livearea/contents/template.xml"
        template.write_text(template.read_text().replace("bg.png", "bg0.png"))
        self.refuses("livearea/contents/template.xml: names bg0.png, which does not exist")

    def test_broken_template(self):
        (self.dir / "livearea/contents/template.xml").write_text("<livearea>")
        self.refuses("livearea/contents/template.xml: is not well formed: no element found: line 1, column 10")


if __name__ == "__main__":
    unittest.main()
