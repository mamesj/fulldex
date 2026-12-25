"""The PS Vita's own parts, without the console: the DS games in its list (gba/frontend/ds_vita.h), with made-up
headers, and its package in a release's checksums (tools/updater/write_checksums.py)."""
import hashlib
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# (What ds_vita.h uses of games.h, which needs SDL and mGBA.)
GAMES = r'''
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <sys/stat.h>
namespace gbaw { namespace Games {
struct Game
{
    std::string rom, fileName, name, key, why;
    bool known = false, hasSave = false, ds = false;
    uint32_t colour = 0;
    std::vector<uint32_t> icon;
};
inline std::string Lower(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }
inline bool EndsWith(const std::string& s, const std::string& e)
{ const std::string l = Lower(s); return l.size() >= e.size() && !l.compare(l.size() - e.size(), e.size(), e); }
inline void MakeDir(const std::string& d) { mkdir(d.c_str(), 0777); }
inline bool ReadFile(const std::string& p, std::vector<uint8_t>& out)
{
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    out.clear();
    for (int c; (c = fgetc(f)) != EOF;) out.push_back((uint8_t)c);
    fclose(f);
    return true;
}
inline bool WriteFile(const std::string& p, const std::vector<uint8_t>& d)
{
    FILE* f = fopen(p.c_str(), "wb");
    if (!f) return false;
    const bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    return !fclose(f) && ok;
}
} }
'''

PROGRAM = r'''
#include "ds_vita.h"
#include <cassert>
#include <sstream>
using namespace gbaw;
int main(int argc, char** argv)
{
    const std::string data = argv[1], roms = data + "/roms", saves = data + "/saves";
    for (const auto& g : DsVita::Scan(roms, saves))
        printf("%s|%s|%s|%d|%d\n", g.fileName.c_str(), g.key.c_str(), g.why.c_str(), (int)g.icon.size(), (int)g.hasSave);
    Games::Game g;
    g.rom = roms + "/a.nds";
    g.key = "soulsilver";
    DsVita::KeepSave(saves, g.key);
    assert(DsVita::WriteLaunch(data, g, saves, "fr"));
    assert(DsVita::TakeLast(data) == "soulsilver");
    assert(DsVita::TakeLast(data).empty());
}
'''


# (kubridge_vita.h: the console's two drives are folders, the download is a file.)
KUBRIDGE = r'''
#include <algorithm>
#include <cassert>
#include <chrono>
#include <thread>
inline void SDL_Delay(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
#include "kubridge_vita.h"
namespace Achievements
{
bool HttpDownload(const std::string& url, const std::string&, int& status, std::string& body, std::string&)
{
    status = 200;
    body = url;
    return url != "offline";
}
}
namespace Updater
{
void Check(bool) {}
// (Not a real checksum: "good" is the expected file, "old" a release too old.)
std::string Sha256Hex(const std::string& d)
{
    return d == "good" ? gbaw::KuBridge::Sha256 : d == "old" ? "c4ec173cffb10b8272597bff939d9a65c458aef36b506bb33187a0784a6ae567" : "?";
}
}
int main() { printf("%d", (int)gbaw::KuBridge::Work()); }
'''
READY, INSTALLED, NOT_LOADED, FAILED = 3, 4, 5, 6


def rom(path, title, code, mark, encrypted=False, logo=True):
    r = bytearray(0x8000)
    r[0:len(title)] = title
    r[12:16] = code
    r[0x100] = mark
    if logo:
        r[0x15C:0x15E] = b'\x56\xCF'
    struct.pack_into('<I', r, 0x20, 0x4000)
    struct.pack_into('<I', r, 0x68, 0x6000)
    r[0x4000:0x4008] = b'\x12' * 8 if encrypted else bytes.fromhex('ffdeffe7ffdeffe7')
    path.write_bytes(r)


class VitaTest(unittest.TestCase):
    def test_ds_list(self):
        if not shutil.which('g++'):
            self.skipTest('g++ is not installed')
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / 'test.cpp').write_text(PROGRAM)
            (tmp / 'games.h').write_text(GAMES)
            shutil.copy(ROOT / 'gba/frontend/ds_vita.h', tmp)
            subprocess.run(['g++', '-std=c++17', '-DGBAW_VITA', '-I', ROOT / 'frontend',
                            tmp / 'test.cpp', '-o', tmp / 'test'], check=True)
            roms, saves = tmp / 'roms', tmp / 'saves'
            roms.mkdir()
            saves.mkdir()
            run = lambda: subprocess.run([tmp / 'test', tmp], check=True, capture_output=True, text=True).stdout.split('\n')[:-1]
            rom(roms / 'ss.nds', b'POKEMON SS', b'IPGE', 1)
            rom(roms / 'other.nds', b'SOME GAME', b'AAAE', 2)
            rom(roms / 'broken.nds', b'POKEMON SS', b'IPGE', 3, logo=False)
            (saves / 'soulsilver.sav').write_bytes(b'save')
            self.assertEqual(run(), ['ss.nds|soulsilver||1024|1'])
            self.assertEqual((saves / 'backups/soulsilver-before-last.sav').read_bytes(), b'save')
            self.assertEqual((tmp / 'ds/launch.txt').read_text(), f'{roms}/a.nds\n{saves}/soulsilver.sav\n2\n')
            # A hack of the same game, first by name: the original keeps its save.
            rom(roms / 'A Hack!.nds', b'POKEMON SS', b'IPGE', 4, encrypted=True)
            self.assertEqual(sorted(run()), ['A Hack!.nds|hack-a-hack|ENCRYPTED DUMP: IT MAY NOT START|1024|0',
                                             'ss.nds|soulsilver||1024|1'])

    def test_kubridge(self):
        if not shutil.which('g++'):
            self.skipTest('g++ is not installed')
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / 'test.cpp').write_text(KUBRIDGE)
            (tmp / 'games.h').write_text(GAMES)
            shutil.copy(ROOT / 'gba/frontend/kubridge_vita.h', tmp)
            subprocess.run(['g++', '-std=c++17', '-DGBAW_VITA', '-pthread', '-I', ROOT / 'frontend',
                            tmp / 'test.cpp', '-o', tmp / 'test'], check=True)
            count = 0

            def run(ur0=None, ux0=None, plugin=None, download='good', loaded=False):
                nonlocal count
                count += 1
                card = tmp / str(count)
                for drive, text in (('ur0', ur0), ('ux0', ux0)):
                    (card / drive / 'tai').mkdir(parents=True)
                    if text is not None:
                        (card / drive / 'tai/config.txt').write_bytes(text)
                if plugin is not None:
                    (card / 'ur0/tai/kubridge.skprx').write_bytes(plugin)
                env = {'FULLDEX_TAI': str(card), 'FULLDEX_KUBRIDGE_URL': download}
                if loaded:
                    env['FULLDEX_KUBRIDGE_LOADED'] = '1'
                state = int(subprocess.run([tmp / 'test'], env=env, check=True, capture_output=True, text=True).stdout)
                files = {str(f.relative_to(card)): f.read_bytes() for f in card.rglob('*') if f.is_file()}
                return state, files

            line = b'ur0:tai/kubridge.skprx'
            config = b'# mine\n*KERNEL\nur0:tai/a.skprx\n*main\nur0:tai/b.suprx'
            state, files = run(ur0=config)
            self.assertEqual(state, INSTALLED)
            self.assertEqual(files, {'ur0/tai/config.txt': config.replace(b'*KERNEL\n', b'*KERNEL\n' + line + b'\n'),
                                     'ur0/tai/config.txt.before-fulldex': config, 'ur0/tai/kubridge.skprx': b'good'})
            # The config in ux0: is the one in use when there is one; its line ends are kept.
            state, files = run(ur0=config, ux0=b'*main\r\nur0:tai/b.suprx')
            self.assertEqual((state, files['ur0/tai/config.txt']), (INSTALLED, config))
            self.assertEqual(files['ux0/tai/config.txt'], b'*main\r\nur0:tai/b.suprx\r\n*KERNEL\r\n' + line + b'\r\n')
            # In place already: nothing is written, whatever the version when it is not a known old one.
            there = b'*KERNEL\n' + line + b'\n'
            for loaded, expected in ((True, READY), (False, NOT_LOADED)):
                state, files = run(ur0=there, plugin=b'newer', loaded=loaded)
                self.assertEqual((state, files), (expected, {'ur0/tai/config.txt': there, 'ur0/tai/kubridge.skprx': b'newer'}))
            # Too old: replaced.
            state, files = run(ur0=there, plugin=b'old', loaded=True)
            self.assertEqual((state, files), (INSTALLED, {'ur0/tai/config.txt': there, 'ur0/tai/kubridge.skprx': b'good'}))
            # A line in a comment or in another section does not load it.
            for text in (b'*KERNEL\n#' + line + b'\n', b'*main\n' + line + b'\n'):
                state, files = run(ur0=text)
                self.assertEqual(state, INSTALLED)
                self.assertIn(b'*KERNEL\n' + line + b'\n', files['ur0/tai/config.txt'])
            # No network, another file than the expected one, no taiHEN: nothing changes.
            for download in ('offline', 'tampered'):
                self.assertEqual(run(ur0=config, download=download), (FAILED, {'ur0/tai/config.txt': config}))
            self.assertEqual(run(), (FAILED, {}))

    def test_release_checksums(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            name = 'pokemon-ds-wide-vita.vpk'
            (tmp / name).write_bytes(b'package')
            (tmp / 'id.txt').write_text('1700000000')
            subprocess.run([sys.executable, ROOT / 'tools/updater/write_checksums.py', tmp, '--build', f'{name}={tmp / "id.txt"}'],
                           check=True, capture_output=True)
            self.assertEqual((tmp / 'SHA256SUMS.txt').read_text(),
                             f'{hashlib.sha256(b"package").hexdigest()}  {name}\n# fulldex-build {name} 1700000000\n')
            # (The name the installed program looks for.)
            self.assertIn(f'"{name}"', (ROOT / 'frontend/updater.cpp').read_text(encoding='utf-8'))


if __name__ == '__main__':
    unittest.main()
