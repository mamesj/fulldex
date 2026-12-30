from pathlib import Path
import shutil,subprocess,tempfile,unittest
ROOT=Path(__file__).resolve().parents[1]
class RomFolderTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('c++'),'C++ compiler required')
    def test_one_folder_per_rom(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);exe=root/'test-rom-folders'
            subprocess.run(['c++','-std=c++17','-Wall','-I'+str(ROOT/'frontend'),str(ROOT/'tests/test_rom_folders.cpp'),'-o',str(exe)],check=True)
            fixtures=root/'fixtures';fixtures.mkdir()
            subprocess.run([str(exe),str(fixtures)],check=True)
if __name__=='__main__':unittest.main()
