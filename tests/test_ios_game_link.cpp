#include "ios_shortcuts.h"
#include <cassert>

int main()
{
    using namespace IosGameLink;
    using Launcher::Game;
    const std::string root = "/one/Documents/roms";
    Game hg;
    hg.code = "IPKE";
    hg.known = true;
    hg.rom = root + "/English/Heart Gold #1.nds";
    Game other = hg;
    other.code = "IPGF";
    other.rom = root + "/French/SoulSilver.nds";
    Game gba = hg;
    gba.platform = Launcher::GBA;
    gba.code = "BPEE";
    gba.rom = root + "/GBA/Emerald.gba";
    std::vector<Game> games = {other, hg, gba};
    assert(Launcher::PopupCount() == 8 && Launcher::PopupItem(3) == 7);
    assert(Launcher::PopupLabel(hg, 7) == "Copy Game Link");
    assert(Launcher::PopupItem(4) == 2 && Launcher::PopupItem(7) == 6);
    const float u = Launcher::PopupScale(1.f, 410);
    const int rows = Launcher::PopupCount();
    assert(28*u + 16*u + rows*44*u + (rows-1)*4*u <= 410); // short iPad window
    assert(Launcher::PopupScale(1.f, 700) == 1.f);
    Launcher::PopupNativeBuilt() = true;
    assert(Launcher::PopupCount() == 9 && Launcher::PopupItem(4) == 7);
    assert(Launcher::PopupLabel(hg, Launcher::PopupItem(0)) == "Play (Native)");
    assert(Launcher::PopupLabel(hg, Launcher::PopupItem(1)) == "Play (Emulator)");
    assert(Launcher::PopupItem(8) == 6);
    Launcher::PopupNativeBuilt() = false;
    assert(!IsLink("/Inbox/game.gba"));
    assert(!IsLink("file:///roms/fulldex:"));
    assert(IsLink("FULLDEX:"));
    assert(Resolve("fulldex://play?game=heartgold", games, root) == 1);
    assert(Resolve("FuLlDeX://PLAY?game=ipKe", games, root) == 1);
    assert(Resolve("fulldex://play?game=soulsilver-fr", games, root) == 0);
    assert(Resolve("fulldex://play?game=soulsilver", games, root) == -1);
    assert(Resolve("fulldex://play?game=BPEE", games, root) == 2);
    assert(Resolve(CopyUrl(gba, root), games, root) == 2);
    const auto link = CopyUrl(hg, root);
    assert(link.find("Heart") == std::string::npos);
    Mode mode;
    assert(Resolve(link, games, root, &mode) == 1 && mode == Mode::Automatic);
    assert(Resolve(CopyUrl(hg, root, Mode::Native), games, root, &mode) == 1 && mode == Mode::Native);
    assert(Resolve(link + "&mode=emulator", games, root, &mode) == 1 && mode == Mode::Emulator);
    assert(Resolve("fulldex://play?game=heartgold&mode=native", games, root, &mode) == 1 && mode == Mode::Native);
    for (auto bad : {"&mode=", "&mode=other", "&mode=emulator&mode=native", "&mode=native&path=a"})
        assert(Resolve(link + bad, games, root, &mode) < 0 && mode == Mode::Automatic);
    assert(Resolve(CopyUrl(gba, root, Mode::Native), games, root, &mode) == unsupportedMode);
    Game ruby;
    ruby.platform = Launcher::N3DS;
    ruby.known = true;
    ruby.code = "ECRA";
    ruby.name = "Omega Ruby";
    ruby.rom = root + "/Omega Ruby.3ds";
    const auto catalog = IosShortcuts::Games({ruby}, root);
    assert(catalog.size() == 1 && catalog.front().second == CopyUrl(ruby, root));
    for (auto choice : {Mode::Native, Mode::Emulator})
    {
        const auto url = CopyUrl(ruby, root, choice);
        assert(Resolve(url, {ruby}, root, &mode) == 0 && mode == choice);
        assert(Resolve("fulldex://play?game=ECRA" + std::string(Suffix(choice)), {ruby}, root, &mode) == 0 && mode == choice);
        assert(Resolve(CopyUrl(gba, root, choice), games, root, &mode) == unsupportedMode);
    }
    assert(Resolve(catalog.front().second, {ruby}, root, &mode) == 0 && mode == Mode::Automatic);
    Game hack = hg;
    hack.hack = true;
    hack.rom = root + "/Hacks/Heart Gold #1.nds";
    games.push_back(hack);
    assert(Resolve("fulldex://play?game=heartgold", games, root) == -1);
    assert(Resolve(link, games, root) == 1);
    assert(Resolve(CopyUrl(hack, root), games, root) == 3);
    assert(Resolve(link, {hack}, root) == -1);
    assert(Resolve(link, {hg, hg}, root) == -1);
    Game moved = hg;
    moved.rom = "/new/Documents/roms/English/Heart Gold #1.nds";
    moved.customName = "My game";
    assert(Resolve(link, {moved}, "/new/Documents/roms") == 0);
    for (int i = 0; i < 5; ++i)
    {
        Game g = hg;
        if (i == 0) g.hidden = true;
        if (i == 1) g.comingSoon = true;
        if (i == 2) g.known = false;
        if (i == 3) g.rom.clear();
        if (i == 4) g.problem = "broken patch";
        assert(Resolve(link, {g}, root) == -1);
        assert(Resolve("fulldex://play?game=IPKE", {g}, root) == -1);
    }
    for (const char* url : {"", "fulldex:", "fulldex://play?", "fulldex://play?game=",
             "other://play?game=IPKE", "fulldex://play?game=IPKE&game=IPGF",
             "fulldex://play?game=IPKE#fragment", "fulldex://play?game=../game.gba",
             "fulldex://play?game=%49PKE", "fulldex://play?id=IPKE",
             "fulldex://play?game=IPKE&path=/foo", "fulldex://delete?game=IPKE"})
        assert(Resolve(url, {hg}, root) == -1);
    assert(Resolve(link + std::string(4096, 'x'), games, root) == -1);
    assert(Resolve(link, {}, root) == -1);
    assert(Resolve(link, {hg}, root) == 0);
}
