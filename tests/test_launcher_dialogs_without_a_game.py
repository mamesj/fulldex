"""Optional real-launcher regression (#421); set SSR_TEST_LAUNCHER to the Linux binary.

Quit Fulldex? and the Theme Gallery's Try It are not about a game, so they work with none chosen: no ROMs yet,
or a tab with no game in it, as Home is until the player adds one.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = os.environ.get('SSR_TEST_LAUNCHER', '')
TAB_ALL, TAB_GBA = '1', '3'


@unittest.skipUnless(sys.platform.startswith('linux') and BINARY and shutil.which('cc'),
                     'Built Linux launcher and C compiler required')
class LauncherDialogsWithoutAGameTests(unittest.TestCase):
    def launch(self, keys, rom=False, relay='', **extra):
        """The launcher with those keys pressed; whether it was quit (else it closes by itself after its picture)."""
        with tempfile.TemporaryDirectory(prefix='launcher-dialogs-') as folder:
            temp = Path(folder)
            binary = temp / 'ssrecomp'
            shutil.copy2(BINARY, binary)
            (temp / 'roms').mkdir()
            (temp / 'settings').mkdir()
            if rom:
                # A synthetic header only: no game code or assets.
                header = bytearray(0x1000)
                header[:12] = b'TEST FIXTURE'
                header[12:16] = b'CPUE'
                (temp / 'roms/Synthetic.nds').write_bytes(header)
            (temp / 'settings.cfg').write_text('setup_done=1\n')
            (temp / 'settings/fulldex-relay.txt').write_text(relay)
            injector = temp / 'keys.so'
            subprocess.run(['cc', '-shared', '-fPIC', str(ROOT / 'tests/launcher_keys.c'), '-lSDL2', '-ldl',
                            '-o', str(injector)], check=True)
            shot = temp / 'list.bmp'
            env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', LD_PRELOAD=str(injector),
                       SSR_TEST_KEYS=keys, SSR_LIST_SIZE='1280x720', SSR_LIST_SHOT=str(shot), SSR_LIST_SHOT_WAIT='6',
                       FULLDEX_UPDATE_URL='http://127.0.0.1:0/unavailable', **extra)
            subprocess.run([str(binary)], cwd=temp, env=env, check=True, timeout=60,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return not shot.exists()

    def test_quit_with_no_roms(self):
        self.assertTrue(self.launch('Escape,Up,Return'), 'Quit did not close the launcher')

    def test_quit_on_a_tab_with_no_game(self):
        self.assertTrue(self.launch('Escape,Up,Return', rom=True, SSR_LIST_TAB=TAB_GBA), 'Quit did not close the launcher')

    def test_quit_on_the_tab_it_opens_on(self):
        # (Home, which has no game in it until the player adds one.)
        self.assertTrue(self.launch('Escape,Up,Return', rom=True), 'Quit did not close the launcher')

    def test_quit_with_a_game_chosen(self):
        self.assertTrue(self.launch('Escape,Up,Return', rom=True, SSR_LIST_TAB=TAB_ALL), 'Quit did not close the launcher')

    def test_cancel_keeps_the_launcher_open(self):
        self.assertFalse(self.launch('Escape,Return'))

    def test_try_a_gallery_theme_with_no_roms(self):
        self.check_try_it()

    def test_try_a_gallery_theme_with_a_game_chosen(self):
        self.check_try_it(rom=True, SSR_LIST_TAB=TAB_ALL)

    def check_try_it(self, **launch):
        asked = []

        class Relay(BaseHTTPRequestHandler):
            def do_GET(self):
                asked.append(self.path)
                listing = self.path.startswith('/v2/themes?')
                body = b'{"themes":[{"code":"TESTCODE","name":"Synthetic","author":"Test","size":1}]}' if listing else b'{}'
                self.send_response(200 if listing else 404)
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        relay = ThreadingHTTPServer(('127.0.0.1', 0), Relay)
        self.addCleanup(relay.server_close)
        threading.Thread(target=relay.serve_forever, daemon=True).start()
        self.addCleanup(relay.shutdown)
        # (The Launcher page's Theme Gallery opens on Share A Theme: right to the first theme, its card, then Try It.)
        self.launch('Right,Return,Return', relay=f'http://127.0.0.1:{relay.server_port}',
                    SSR_LIST_LAUNCHER='5', SSR_LIST_PAGE='4,1', **launch)
        self.assertTrue(any(path.startswith('/v2/themes?') for path in asked), asked)
        self.assertIn('/v2/themes/TESTCODE', asked, 'Try It did not download the theme')


if __name__ == '__main__':
    unittest.main()
