// ONE FOLDER PER ROM (frontend/rom_folders.h): each case builds a roms folder and a saves folder under
// argv[1] and sets the ROMs' folders up as the launcher does.
#include "../frontend/rom_folders.h"

#include <cstdlib>
#include <iostream>

namespace fs = std::filesystem;
using GameFolders::Home;
using GameFolders::HomeOf;
using GameFolders::IsFile;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << "line " << __LINE__ << ": " #x "\n"; failures++; } } while (0)

static void Put(const std::string& path, const std::string& text)
{
    fs::create_directories(fs::u8path(path).parent_path());
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { std::cerr << "cannot write " << path << "\n"; std::exit(2); }
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
}
static std::string Get(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return "<none>";
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}
// One look at the roms folder, as when the list is made: the record read afresh.
static std::string Set(const std::string& saves, const std::string& rom, const RomFolders::Files& f)
{
    RomFolders::Record record;
    record.Load(saves);
    std::string log;
    return RomFolders::Prepare(rom, f, record, log);
}
static RomFolders::Files Save(const std::string& save)
{
    RomFolders::Files f;
    f.save = save;
    return f;
}

int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    const std::string root = argv[1];
    auto at = [&](const std::string& name) { return root + "/" + name; };

    // First setup: the save and its states copied, the originals left, the marker and cloud name written.
    {
        const std::string roms = at("a/roms"), saves = at("a/saves");
        const std::string rom = roms + "/X Legacy v1.0.3ds";
        Put(rom, "rom");
        Put(saves + "/hack-x.sav", "SAVE1");
        Put(saves + "/hack-x.sav.state1", "STATE1");
        Put(at("a/cheats/a.txt"), "[Code]\nD2000000 00000000\n");
        RomFolders::Files f = Save(saves + "/hack-x.sav");
        f.cheats = { at("a/cheats/a.txt") };
        const std::string home = Set(saves, rom, f);
        CHECK(home == roms + "/X Legacy v1.0");
        CHECK(Get(home + "/save.sav") == "SAVE1");
        CHECK(Get(home + "/states/save.sav.state1") == "STATE1");
        CHECK(Get(home + "/cheats.txt") == "[Code]\nD2000000 00000000\n");
        CHECK(Get(saves + "/hack-x.sav") == "SAVE1");
        CHECK(Get(home + "/cloud-name.txt") == "hack-x.sav\n");
        CHECK(GameFolders::FolderSystem(home) == "3ds");
        CHECK(Home(rom) == home);

        // A save deleted from the folder stays deleted.
        fs::remove(fs::u8path(home + "/save.sav"));
        CHECK(Set(saves, rom, f) == home);
        CHECK(!IsFile(home + "/save.sav"));
    }
    // A save already in the folder is never written over.
    {
        const std::string roms = at("b/roms"), saves = at("b/saves"), rom = roms + "/Game.nds";
        Put(rom, "rom");
        Put(roms + "/Game/save.sav", "MINE");
        Put(saves + "/game.sav", "OLD");
        CHECK(Set(saves, rom, Save(saves + "/game.sav")) == roms + "/Game");
        CHECK(Get(roms + "/Game/save.sav") == "MINE");
    }
    // A new version: renaming the folder is all it takes, and the cloud name stays.
    {
        const std::string roms = at("c/roms"), saves = at("c/saves");
        Put(roms + "/X Legacy v1.0.3ds", "rom");
        Put(saves + "/hack-x-legacy-v1-0.sav", "PROGRESS");
        CHECK(!Set(saves, roms + "/X Legacy v1.0.3ds", Save(saves + "/hack-x-legacy-v1-0.sav")).empty());
        Put(roms + "/Another Name.3ds", "rom2");
        fs::rename(fs::u8path(roms + "/X Legacy v1.0"), fs::u8path(roms + "/Another Name"));
        const std::string home = Set(saves, roms + "/Another Name.3ds", Save(saves + "/hack-another-name.sav"));
        CHECK(home == roms + "/Another Name");
        CHECK(Get(home + "/save.sav") == "PROGRESS");
        CHECK(Get(home + "/cloud-name.txt") == "hack-x-legacy-v1-0.sav\n");
    }
    // Only the version changed and the old ROM is gone: the folder is renamed for the new one.
    {
        const std::string roms = at("d/roms"), saves = at("d/saves");
        Put(roms + "/X Legacy v1.0.3ds", "rom");
        Put(saves + "/hack-x.sav", "PROGRESS");
        CHECK(!Set(saves, roms + "/X Legacy v1.0.3ds", Save(saves + "/hack-x.sav")).empty());
        fs::remove(fs::u8path(roms + "/X Legacy v1.0.3ds"));
        Put(roms + "/X Legacy v1.1.3ds", "new rom");
        const std::string home = Set(saves, roms + "/X Legacy v1.1.3ds", Save(saves + "/hack-x-legacy-v1-1.sav"));
        CHECK(home == roms + "/X Legacy v1.1");
        CHECK(Get(home + "/save.sav") == "PROGRESS");
        CHECK(!fs::exists(fs::u8path(roms + "/X Legacy v1.0")));
    }
    // Both versions kept: the old folder stays where it is.
    {
        const std::string roms = at("e/roms"), saves = at("e/saves");
        Put(roms + "/X Legacy v1.0.3ds", "rom");
        Put(saves + "/hack-x.sav", "PROGRESS");
        CHECK(!Set(saves, roms + "/X Legacy v1.0.3ds", Save(saves + "/hack-x.sav")).empty());
        Put(roms + "/X Legacy v1.1.3ds", "new rom");
        const std::string home = Set(saves, roms + "/X Legacy v1.1.3ds", Save(saves + "/hack-x.sav"));
        CHECK(home == roms + "/X Legacy v1.1");
        CHECK(Get(roms + "/X Legacy v1.0/save.sav") == "PROGRESS");
        CHECK(!IsFile(home + "/save.sav")); // (the shared old save went to the first; a new one starts empty)
    }
    // A ROM moved to another folder takes its folder with it.
    {
        const std::string roms = at("f/roms"), more = at("f/card"), saves = at("f/saves");
        Put(roms + "/Game.gba", "rom");
        Put(saves + "/game.sav", "PROGRESS");
        CHECK(!Set(saves, roms + "/Game.gba", Save(saves + "/game.sav")).empty());
        Put(more + "/Game.gba", "rom");
        fs::remove(fs::u8path(roms + "/Game.gba"));
        const std::string home = Set(saves, more + "/Game.gba", Save(saves + "/none.sav"));
        CHECK(home == more + "/Game");
        CHECK(Get(home + "/save.sav") == "PROGRESS");
        CHECK(!fs::exists(fs::u8path(roms + "/Game")));
    }
    // Two consoles with one name never share a folder, and neither takes the other's.
    {
        const std::string roms = at("g/roms"), saves = at("g/saves");
        Put(roms + "/Emerald.gba", "gba");
        Put(roms + "/Emerald.gbc", "gbc");
        Put(saves + "/emerald.sav", "GBA SAVE");
        Put(saves + "/hack-emerald.sav", "GB SAVE");
        const std::string a = Set(saves, roms + "/Emerald.gba", Save(saves + "/emerald.sav"));
        const std::string b = Set(saves, roms + "/Emerald.gbc", Save(saves + "/hack-emerald.sav"));
        CHECK(a == roms + "/Emerald");
        CHECK(b == roms + "/Emerald (GB)");
        CHECK(Get(a + "/save.sav") == "GBA SAVE");
        CHECK(Get(b + "/save.sav") == "GB SAVE");
        CHECK(Home(roms + "/Emerald.gba") == a && Home(roms + "/Emerald.gbc") == b);
        fs::remove(fs::u8path(roms + "/Emerald.gba"));
        Put(roms + "/more/Emerald.gbc", "moved gbc");
        fs::remove(fs::u8path(roms + "/Emerald.gbc"));
        const std::string c = Set(saves, roms + "/more/Emerald.gbc", Save(saves + "/none.sav"));
        CHECK(Get(c + "/save.sav") == "GB SAVE");
        CHECK(Get(a + "/save.sav") == "GBA SAVE");
    }
    // A patch beside the game it patches, under the same name, has its own folder.
    {
        const std::string roms = at("h/roms"), saves = at("h/saves");
        Put(roms + "/Platinum.nds", "nds");
        Put(roms + "/Platinum.xdelta", "patch");
        Put(saves + "/platinum.sav", "CLEAN");
        Put(saves + "/hack-platinum.sav", "HACK");
        const std::string a = Set(saves, roms + "/Platinum.nds", Save(saves + "/platinum.sav"));
        const std::string b = Set(saves, roms + "/Platinum.xdelta", Save(saves + "/hack-platinum.sav"));
        CHECK(a != b);
        CHECK(Get(a + "/save.sav") == "CLEAN" && Get(b + "/save.sav") == "HACK");
    }
    // A hack found late gives up the official game's cloud name.
    {
        const std::string roms = at("i/roms"), saves = at("i/saves"), rom = roms + "/Big Platinum.nds";
        Put(rom, "nds");
        Put(saves + "/platinum.sav", "P");
        const std::string home = Set(saves, rom, Save(saves + "/platinum.sav"));
        CHECK(Get(home + "/cloud-name.txt") == "platinum.sav\n");
        RomFolders::Files f = Save(saves + "/hack-big-platinum.sav");
        f.official = "platinum.sav";
        CHECK(Set(saves, rom, f) == home);
        CHECK(Get(home + "/cloud-name.txt") == "hack-big-platinum.sav\n");
    }
    // A folder that cannot be made (a file has its name): the game keeps its old places.
    {
        const std::string roms = at("j/roms"), saves = at("j/saves");
        Put(roms + "/Game.nds", "nds");
        Put(roms + "/Game", "a file in the way");
        Put(saves + "/game.sav", "KEEP");
        CHECK(Set(saves, roms + "/Game.nds", Save(saves + "/game.sav")).empty());
        CHECK(Get(saves + "/game.sav") == "KEEP");
    }
    // A save that cannot be copied: no folder is used, so the game never starts from nothing.
    {
        const std::string roms = at("k/roms"), saves = at("k/saves");
        Put(roms + "/Game.nds", "nds");
        Put(saves + "/game.sav", "KEEP");
        fs::create_directories(fs::u8path(roms + "/Game/save.sav.copying/in-the-way"));
        CHECK(Set(saves, roms + "/Game.nds", Save(saves + "/game.sav")).empty());
        CHECK(Home(roms + "/Game.nds").empty());
        CHECK(Get(saves + "/game.sav") == "KEEP");
    }
    // A 3DS game's cheats: the folder's handed to the program, the player's own file there kept aside.
    {
        const std::string home = at("l/roms/X"), base = at("l/3ds/data/cheats/0004000000055D00");
        Put(home + "/fulldex.txt", "x");
        Put(home + "/cheats.txt", "MINE");
        Put(base + ".txt", "THEIRS");
        RomFolders::CheatsToProgram(home, base);
        CHECK(Get(base + ".txt") == "MINE");
        CHECK(Get(base + ".before-folder.txt") == "THEIRS");
        Put(base + ".on", "Code\n");
        RomFolders::CheatsFromProgram(home, base);
        CHECK(Get(home + "/cheats-on.txt") == "Code\n");
        fs::remove(fs::u8path(home + "/cheats.txt"));
        RomFolders::CheatsToProgram(home, base);
        CHECK(!IsFile(base + ".txt"));
        CHECK(Get(base + ".before-folder.txt") == "THEIRS");
    }
    // Cover pictures.
    {
        const std::string home = at("m/roms/Game");
        fs::create_directories(fs::u8path(home));
        CHECK(RomFolders::CoverIn(home).empty());
        CHECK(RomFolders::SetCover(home, { 0x89, 'P', 'N', 'G' }));
        CHECK(RomFolders::CoverIn(home) == home + "/cover.png");
        CHECK(RomFolders::SetCover(home, { 0xFF, 0xD8, 0xFF }));
        CHECK(RomFolders::CoverIn(home) == home + "/cover.jpg");
        CHECK(IsFile(home + "/cover.old.png"));
    }
    if (failures) std::cerr << failures << " checks failed\n";
    return failures ? 1 : 0;
}
