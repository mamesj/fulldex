from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class TranslatedBlack2HackTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('c++'), 'C++ compiler required')
    def test_later_pokemon_in_a_translated_hack(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / ('translated.exe' if os.name == 'nt' else 'translated')
            subprocess.run(['c++', '-std=c++17', '-O1', '-I' + str(ROOT / 'frontend'),
                            str(ROOT / 'tests/test_translated_black2_hack.cpp'), '-o', str(exe)], check=True)
            result = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn('PASS', result.stdout)


if __name__ == '__main__':
    unittest.main()
