// The DS games on the PS Vita (tools/vita): found here for the player's list, played by DSVita, a program of its own in
// the same package (tools/vita/build-ds.sh) as the 3DS games are on the other platforms. It is told the game in a small
// file and starts FullDex again when the game is over.
#pragma once
#ifdef GBAW_VITA
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>

#include "ds_known_games.h"
#include "games.h"

namespace gbaw
{
namespace DsVita
{

struct Info
{
    std::string code, title; // the header's
    uint32_t print = 0;      // the header's fingerprint: two ROMs with one game code (a game and its hack) differ in it
    bool encrypted = false;  // a dump with its secure area still encrypted
    std::vector<uint32_t> icon; // 32 x 32, 0xAARRGGBB, or empty
};

inline uint32_t Le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// A DS ROM's header and icon. (Only those are read: the ROMs are up to 512 MB.)
inline bool Read(const std::string& path, Info& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t h[0x200];
    bool ok = fread(h, 1, sizeof h, f) == sizeof h;
    // (The logo's checksum, the same in every DS game: anything else is not one.)
    ok = ok && h[0x15C] == 0x56 && h[0x15D] == 0xCF;
    if (ok)
    {
        for (int i = 0; i < 12 && h[i]; i++) out.title += (char)h[i];
        for (int i = 12; i < 16; i++) out.code += (char)h[i];
        out.print = 2166136261u;
        for (uint8_t b : h) out.print = (out.print ^ b) * 16777619u;
        uint8_t secure[8];
        static const uint8_t decrypted[8] = { 0xFF, 0xDE, 0xFF, 0xE7, 0xFF, 0xDE, 0xFF, 0xE7 }, blank[8] = {};
        if (Le32(h + 0x20) == 0x4000 && !fseek(f, 0x4000, SEEK_SET) && fread(secure, 1, 8, f) == 8)
            out.encrypted = memcmp(secure, decrypted, 8) && memcmp(secure, blank, 8);
        const uint32_t banner = Le32(h + 0x68);
        uint8_t b[0x240];
        if (banner && banner < 0x7FFFF000u && !fseek(f, (long)banner, SEEK_SET) && fread(b, 1, sizeof b, f) == sizeof b)
        {
            out.icon.resize(32 * 32);
            for (int i = 0; i < 32 * 32; i++)
            {
                // (Tiles of 8 x 8, four across, two pixels a byte; colour 0 is clear.)
                const int x = i % 32, y = i / 32, at = (y / 8 * 4 + x / 8) * 32 + (y % 8) * 4 + (x % 8) / 2;
                const int c = b[0x20 + at] >> (x & 1 ? 4 : 0) & 15;
                const unsigned v = b[0x220 + c * 2] | b[0x221 + c * 2] << 8;
                auto up = [](unsigned n) { n &= 31; return n << 3 | n >> 2; };
                out.icon[i] = c ? 0xFF000000u | up(v) << 16 | up(v >> 5) << 8 | up(v >> 10) : 0;
            }
        }
    }
    fclose(f);
    return ok;
}

// The save of a ROM hack, as the launcher names it: hack-blaze-black.sav.
inline std::string HackKey(const std::string& file)
{
    std::string k;
    for (char c : Games::Lower(file.substr(0, file.rfind('.'))))
        if (isalnum((unsigned char)c)) k += c;
        else if (!k.empty() && k.back() != '-') k += '-';
    while (!k.empty() && k.back() == '-') k.pop_back();
    return "hack-" + (k.empty() ? std::string("game") : k);
}

// The DS Pokemon games in the ROMs folder. A game's own save (soulsilver.sav) belongs to the first ROM found with that
// game code and stays with it (saves/ds-roms.txt): another ROM with the same code, a hack, gets a save of its own.
inline std::vector<Games::Game> Scan(const std::string& roms, const std::string& saves)
{
    std::vector<std::string> files;
    if (DIR* d = opendir(roms.c_str()))
    {
        while (dirent* e = readdir(d))
            if (e->d_name[0] != '.' && Games::EndsWith(e->d_name, ".nds")) files.push_back(e->d_name);
        closedir(d);
    }
    std::sort(files.begin(), files.end());
    const std::string claimsFile = saves + "/ds-roms.txt";
    std::map<std::string, uint32_t> claims;
    if (FILE* f = fopen(claimsFile.c_str(), "r"))
    {
        char code[8];
        unsigned print;
        while (fscanf(f, "%7s %x", code, &print) == 2) claims[code] = print;
        fclose(f);
    }
    const size_t before = claims.size();
    std::vector<Games::Game> out;
    std::set<std::string> keys;
    for (const std::string& n : files)
    {
        Info info;
        if (!Read(roms + "/" + n, info)) continue;
        const Launcher::KnownGame* known = Launcher::Known(info.code);
        if (!known && info.title.compare(0, 4, "POKE") != 0) continue; // (Pokemon games only, as in the other lists)
        Games::Game g;
        g.ds = true;
        g.rom = roms + "/" + n;
        g.fileName = n;
        g.icon = info.icon;
        g.colour = 0xFF3A4A78;
        if (known)
        {
            if (!claims.count(info.code)) claims[info.code] = info.print;
            g.known = claims[info.code] == info.print;
        }
        const std::string save = known ? known->save : "";
        g.key = g.known ? save.substr(0, save.rfind('.')) : HackKey(n);
        if (!keys.insert(g.key).second) // (a second copy of the same ROM)
        {
            g.known = false;
            g.key = HackKey(n);
            if (!keys.insert(g.key).second) continue;
        }
        g.name = g.known ? known->name : n.substr(0, n.rfind('.'));
        g.why = info.encrypted ? "ENCRYPTED DUMP: IT MAY NOT START" : "";
        struct stat st;
        g.hasSave = !stat((saves + "/" + g.key + ".sav").c_str(), &st) && st.st_size > 0;
        out.push_back(g);
    }
    if (claims.size() != before)
        if (FILE* f = fopen(claimsFile.c_str(), "w"))
        {
            for (const auto& c : claims) fprintf(f, "%s %08x\n", c.first.c_str(), c.second);
            fclose(f);
        }
    return out;
}

// A copy of the save as it was before this session (saves/backups/soulsilver-before-last.sav).
inline void KeepSave(const std::string& saves, const std::string& key)
{
    std::vector<uint8_t> data;
    if (!Games::ReadFile(saves + "/" + key + ".sav", data) || data.empty()) return;
    Games::MakeDir(saves + "/backups");
    Games::WriteFile(saves + "/backups/" + key + "-before-last.sav", data);
}

// What DSVita reads as it starts: the ROM, the save and the DS's own language number, a line each.
// (dsvita's src/fulldex.rs, tools/vita/patches/dsvita.patch.)
inline bool WriteLaunch(const std::string& data, const Games::Game& g, const std::string& saves, const std::string& language)
{
    static const std::map<std::string, int> numbers = { { "ja", 0 }, { "en", 1 }, { "fr", 2 }, { "de", 3 }, { "it", 4 }, { "es", 5 } };
    const auto n = numbers.find(language);
    Games::MakeDir(data + "/ds");
    const std::string text = g.rom + "\n" + saves + "/" + g.key + ".sav\n" + std::to_string(n == numbers.end() ? 1 : n->second) + "\n";
    return Games::WriteFile(data + "/ds/launch.txt", std::vector<uint8_t>(text.begin(), text.end())) &&
           Games::WriteFile(data + "/ds/last.txt", std::vector<uint8_t>(g.key.begin(), g.key.end()));
}
// The game played last, once, for the list to be on it again.
inline std::string TakeLast(const std::string& data)
{
    std::vector<uint8_t> key;
    if (!Games::ReadFile(data + "/ds/last.txt", key)) return "";
    remove((data + "/ds/last.txt").c_str());
    return std::string(key.begin(), key.end());
}

}
}
#endif
