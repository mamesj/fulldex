// A Black 2 hack in another language with Pokemon past 649: its later Pokemon known from the ROM,
// and shown in a battle. Everything here is made up: no game data.
#include "companion_rom.h"
#include <cassert>
#include <iostream>
using namespace Companion;

static void Put16(Bytes& b, size_t at, uint32_t v) { b[at] = (uint8_t)v; b[at + 1] = (uint8_t)(v >> 8); }
static void Put32(Bytes& b, size_t at, uint32_t v) { Put16(b, at, v); Put16(b, at + 2, v >> 16); }

static Bytes TextBank(const std::vector<std::string>& lines)
{
    Bytes b(20 + lines.size() * 8);
    Put16(b, 2, (uint32_t)lines.size());
    Put32(b, 12, 16);
    for (size_t i = 0; i < lines.size(); i++)
    {
        const size_t at = b.size(), n = lines[i].size() + 1;
        Put32(b, 20 + i * 8, (uint32_t)(at - 16));
        Put16(b, 24 + i * 8, (uint32_t)n);
        b.resize(at + n * 2);
        uint16_t key = 0x1234; // (undone from the last character, which is 0xFFFF, back)
        for (size_t j = n; j-- > 0;)
        {
            Put16(b, at + j * 2, (j + 1 == n ? 0xFFFF : (uint8_t)lines[i][j]) ^ key);
            key = (uint16_t)(key >> 3 | key << 13);
        }
    }
    return b;
}
static Bytes MakeNarc(const std::vector<Bytes>& files)
{
    Bytes fat(12 + files.size() * 8), img(8);
    memcpy(fat.data(), "BTAF", 4);
    Put32(fat, 4, (uint32_t)fat.size());
    Put16(fat, 8, (uint32_t)files.size());
    for (size_t i = 0; i < files.size(); i++)
    {
        Put32(fat, 12 + i * 8, (uint32_t)img.size() - 8);
        img.insert(img.end(), files[i].begin(), files[i].end());
        Put32(fat, 16 + i * 8, (uint32_t)img.size() - 8);
    }
    memcpy(img.data(), "GMIF", 4);
    Put32(img, 4, (uint32_t)img.size());
    Bytes out(16);
    memcpy(out.data(), "NARC", 4);
    Put16(out, 12, 16);
    out.insert(out.end(), fat.begin(), fat.end());
    out.insert(out.end(), img.begin(), img.end());
    return out;
}
// A ROM of a/0/0/2 (the text) and a/0/9/7 (the Pokedex's orders).
static Bytes MakeRom(const Bytes& text, const Bytes& orders)
{
    Bytes rom(0x400);
    const size_t fnt = 0x200, fat = 0x300;
    struct Dir { const char* name; int sub; };
    const std::vector<std::vector<Dir>> dirs = { { { "a", 1 } }, { { "0", 2 } }, { { "0", 3 }, { "9", 4 } }, { { "2", -1 } }, { { "7", -1 } } };
    size_t at = dirs.size() * 8;
    for (size_t d = 0; d < dirs.size(); d++)
    {
        Put32(rom, fnt + d * 8, (uint32_t)at);
        Put16(rom, fnt + d * 8 + 4, d == 4 ? 1 : 0); // (its first file's number)
        for (const Dir& e : dirs[d])
        {
            rom[fnt + at++] = (uint8_t)(1 | (e.sub >= 0 ? 0x80 : 0));
            rom[fnt + at++] = (uint8_t)e.name[0];
            if (e.sub >= 0) { Put16(rom, fnt + at, 0xF000 | e.sub); at += 2; }
        }
        at++;
    }
    Put32(rom, 0x40, fnt); Put32(rom, 0x44, (uint32_t)at);
    Put32(rom, 0x48, fat); Put32(rom, 0x4C, 16);
    int id = 0;
    for (const Bytes* f : { &text, &orders })
    {
        Put32(rom, fat + id * 8, (uint32_t)rom.size());
        rom.insert(rom.end(), f->begin(), f->end());
        Put32(rom, fat + id++ * 8 + 4, (uint32_t)rom.size());
    }
    return rom;
}

static void Names(const char* first, const char* pound, const char* surf)
{
    std::vector<std::string> species(714, "MON"), moves(560, "MOVE"), items(200, "ITEM");
    species[1] = first; species[25] = "Pikachu"; species[713] = "LATER";
    moves[1] = pound; moves[57] = surf;
    items[1] = "Master Ball";
    std::vector<Bytes> banks(404);
    banks[64] = TextBank(items); banks[90] = TextBank(species); banks[403] = TextBank(moves);
    Bytes order(650 * 2);
    for (int i = 0; i < 649; i++) Put16(order, i * 2, i + 1);
    Put16(order, 649 * 2, 713);
    const Bytes rom = MakeRom(MakeNarc(banks), MakeNarc({ {}, {}, {}, order }));
    Metadata m;
    m.Load(rom, "IREO", ProfileFor("IREO", 0));
    assert(m.species.size() == 714 && m.species[1] == first);
    assert(m.moves.size() == 560 && m.moves[1] == pound);
    assert(m.gen5National.size() == 650 && m.gen5Max == 713 && m.DexNumber(713) == 650);
}

static int BattleSpecies(int species, int maxSpecies)
{
    Profile p = ProfileFor("IREO", 0);
    p.maxSpecies = maxSpecies;
    Bytes ram(4 * 1024 * 1024);
    auto word = [&](uint32_t a, uint32_t v) { Put32(ram, a - 0x02000000, v); };
    const uint32_t save = 0x02100000; // (found by its party and Pokedex)
    word(save + p.party, 6); word(save + p.party + 4, 1); word(save + p.dex, 0xBEEFCAFE);
    const uint32_t sys = 0x02300000, procSys = sys + 0x100, proc = sys + 0x200, main = sys + 0x300, mon = sys + 0x600;
    word(p.system, sys); word(sys + 8, procSys); word(procSys + 8, proc);
    word(proc + 4, p.battleProc); word(proc + 0x14, main);
    word(main + 0xCC, mon);
    word(mon + 12, (uint32_t)species | 40u << 16); // (the most HP beside it)
    word(mon + 16, 30);
    ram[mon + 0x18 - 0x02000000] = 12;
    const Snapshot s = Read(p, [&](uint32_t a, void* out, size_t n) {
        if (a < 0x02000000 || a - 0x02000000 + n > ram.size()) return false;
        memcpy(out, ram.data() + a - 0x02000000, n);
        return true;
    });
    return s.battlers.empty() ? -1 : s.battlers[0].species;
}

int main()
{
    Names("Bulbasaur", "Pound", "Surf");
    Names("Bulbizarre", "Ecras'Face", "Surf"); // French
    Names("Bisasam", "Pfund", "Surfer");       // German
    assert(BattleSpecies(25, 649) == 25 && BattleSpecies(713, 713) == 713);
    assert(BattleSpecies(713, 649) == 0 && BattleSpecies(714, 713) == 0);
    std::cout << "PASS: a translated Black 2 hack's later Pokemon, by name and in battle\n";
}
