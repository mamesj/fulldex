"""An APPIMAGE inherited from another program (#417): FullDex's own paths, shortcuts and updates leave it alone."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
LAUNCHER = os.environ.get('SSR_TEST_LAUNCHER', '')


def appimage(folder, name):
    """A mounted AppImage as its runtime makes one: the .AppImage file, and APPDIR where it is mounted."""
    image = folder / (name + '.AppImage')
    image.write_text(name)
    mount = folder / ('.mount_' + name)
    (mount / 'usr/bin').mkdir(parents=True)
    return image, mount


@unittest.skipUnless(sys.platform.startswith('linux') and shutil.which('c++'), 'Linux and a C++ compiler required')
class InheritedAppImageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.build.cleanup)
        cls.exe = Path(cls.build.name) / 'test-inherited-appimage'
        subprocess.run(['c++', '-std=c++17', '-pthread', '-I' + str(ROOT / 'frontend'),
                        str(ROOT / 'tests/test_inherited_appimage.cpp'), str(ROOT / 'frontend/updater.cpp'),
                        str(ROOT / 'frontend/launcher_cjk.cpp'), '-o', str(cls.exe)], check=True)

    def run_program(self, root, program, image, mount):
        """FullDex's program at `program`, started with that APPIMAGE and APPDIR; what it printed, and its shortcut."""
        shutil.copy2(self.exe, program)
        (program.parent / 'data').mkdir() # (as in the download: the updater leaves any other folder alone)
        (root / 'pack/pokemon-ds-wide').mkdir(parents=True)
        (root / 'pack/pokemon-ds-wide/pokemon-ds-wide').write_text('version 2')
        download = root / 'download'
        with tarfile.open(download, 'w:gz') as tar:
            tar.add(root / 'pack/pokemon-ds-wide', 'pokemon-ds-wide')
        env = {k: v for k, v in os.environ.items() if k not in ('APPIMAGE', 'APPDIR', 'XDG_DATA_HOME', 'XDG_CONFIG_HOME')}
        env.update(HOME=str(root), FULLDEX_UPDATE_URL='http://fake/releases.json', APPIMAGE=str(image), APPDIR=str(mount))
        digest = hashlib.sha256(download.read_bytes()).hexdigest()
        out = subprocess.run([str(program), str(program.parent), str(download), digest], env=env, check=True,
                             capture_output=True, text=True, timeout=60).stdout
        entry, = (root / '.local/share/applications').glob('*.desktop')
        return dict(line.split('=', 1) for line in out.splitlines()), entry.read_text()

    def test_another_programs_appimage_is_left_alone(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            image, mount = appimage(root, 'Frontend')
            program = root / 'pokemon-ds-wide/pokemon-ds-wide'
            program.parent.mkdir()
            said, entry = self.run_program(root, program, image, mount)
            self.assertEqual(image.read_bytes(), b'Frontend', 'the update went over the other program')
            self.assertFalse(Path(str(image) + '.old').exists())
            self.assertEqual(program.read_bytes()[:20], b'version 2', said['update'])
            self.assertEqual(said['program'], str(program))
            self.assertIn(f'Exec="{program}" --rom', entry)

    def test_a_folder_named_like_the_mount_is_not_the_mount(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            image, mount = appimage(root, 'Frontend')
            program = Path(str(mount) + '-2') / 'pokemon-ds-wide'
            program.parent.mkdir()
            said, _ = self.run_program(root, program, image, mount)
            self.assertEqual(said['program'], str(program))
            self.assertEqual(image.read_bytes(), b'Frontend')

    def test_fulldex_own_appimage_is_still_used(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            image, mount = appimage(root, 'FullDex')
            # (/tmp may itself be a link: APPDIR is then not the path the system gives for the program.)
            link = root / 'link'
            link.symlink_to(mount)
            said, entry = self.run_program(root, mount / 'usr/bin/pokemon-ds-wide', image, link)
            self.assertEqual(said['program'], str(image))
            self.assertIn(f'Exec="{image}" --rom', entry)
            self.assertEqual(Path(str(image) + '.old').read_text(), 'FullDex')
            self.assertNotEqual(image.read_bytes(), b'FullDex')


@unittest.skipUnless(sys.platform.startswith('linux') and LAUNCHER, 'Built Linux launcher required')
class InheritedAppImageLauncherTests(unittest.TestCase):
    """Optional, with the real launcher (SSR_TEST_LAUNCHER, the Linux binary): where its data folder is."""
    def data_folder(self, own):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            image, mount = appimage(root, 'FullDex' if own else 'Frontend')
            program = (mount / 'usr/bin' if own else root / 'pokemon-ds-wide') / 'pokemon-ds-wide'
            program.parent.mkdir(exist_ok=True)
            shutil.copy2(LAUNCHER, program)
            env = {k: v for k, v in os.environ.items() if k != 'XDG_DATA_HOME'}
            env.update(HOME=str(root), APPIMAGE=str(image), APPDIR=str(mount), SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy',
                       SSR_LIST_SHOT=str(root / 'list.bmp'), SSR_LIST_SHOT_WAIT='1', SSR_LIST_SIZE='1280x720',
                       FULLDEX_UPDATE_URL='http://127.0.0.1:0/unavailable')
            subprocess.run([str(program)], cwd=program.parent, env=env, timeout=60, check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return [str(log.parent.relative_to(root)) for log in root.rglob('game.log')]

    def test_beside_the_program_with_another_programs_appimage(self):
        self.assertEqual(self.data_folder(own=False), ['pokemon-ds-wide'])

    def test_in_the_users_data_folder_from_its_own_appimage(self):
        self.assertEqual(self.data_folder(own=True), ['.local/share/pokemon-ds-wide'])


if __name__ == '__main__':
    unittest.main()
