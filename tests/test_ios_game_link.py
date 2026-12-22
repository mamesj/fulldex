import plistlib
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class IosGameLinkTests(unittest.TestCase):
    def test_device_and_simulator_register_scheme(self):
        script = (ROOT / 'tools/ios/build_all.sh').read_text(encoding='utf-8')
        template = script.split('<<PLIST\n', 1)[1].split('\nPLIST', 1)[0]
        for platform in ('iPhoneOS', 'iPhoneSimulator'):
            xml = template.replace('$PLATFORM', platform).replace('$MIN_IOS', '14.0')
            info = plistlib.loads(xml.replace('$ICONS', '').replace('$GBA_DOCS', '').encode())
            self.assertIn('fulldex', [s for entry in info['CFBundleURLTypes']
                                      for s in entry['CFBundleURLSchemes']])

    @unittest.skipUnless(shutil.which('c++'), 'C++ compiler required')
    def test_game_links_and_menu(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'game-links'
            subprocess.run(['c++', '-std=c++17', '-pthread', '-DSSR_IOS', '-DSSR_PHONE',
                            '-I' + str(ROOT / 'frontend'), str(ROOT / 'tests/test_ios_game_link.cpp'),
                            '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
