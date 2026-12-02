import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class FastForwardMusicTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("c++"), "C++ compiler required")
    def test_prepared_and_paused_bgm(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / "music-test.exe"
            subprocess.run(
                ["c++", "-std=c++17", "-I" + str(ROOT / "frontend"),
                 "-I" + str(ROOT / "melonDS/src"),
                 str(ROOT / "tests/test_fast_forward_music.cpp"), "-o", str(exe)],
                check=True,
            )
            subprocess.run([str(exe)], check=True)
