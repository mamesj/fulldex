// Boundless Black 2 (IMWE), a hack with a game code of its own: the list plays it as a hack of Black 2,
// by its file's name, with a save of its own and Black 2's function table. A synthetic header only.
#include "../frontend/launcher.h"
#include <cassert>
#include <string>

int main(int argc, char** argv)
{
    assert(argc == 2);
    const std::string path = argv[1];
    assert(std::string(OwnCodeHackBase("IMWE")) == "IREO");
    assert(!OwnCodeHackBase("IREO") && !OwnCodeHackBase("IREJ"));
    assert(BaseGameCode("IMWE") == "IREO" && IsGame("IMWE", "IREO"));
    assert(FuncsCode("IMWE") == "IREO" && FuncsCode("IREO") == "IREO" && FuncsCode("IREJ") == "IREJ");
    assert(Launcher::Order("IMWE") == Launcher::Order("IREO"));
    assert(Launcher::Known("IMWE"));
    const std::string folder = path.substr(0, path.find_last_of("/\\"));
    Launcher::BeginScan(folder);
    Launcher::Game game;
    assert(Launcher::ReadGame(path, folder, game));
    Launcher::EndScan();
    assert(game.code == "IMWE");
    assert(game.known && game.hack);
    assert(game.baseSave.empty()); // (never Black 2's save: AdoptHackSaves leaves it alone)
    assert(game.saveName == "boundless-black2.sav"); // (same as the previous Windows integration)
    assert(game.name == "BOUNDLESS BLACK 2 V1.0");
    assert(Launcher::IsHack(game));
}
