#pragma once
// FullDex 1.9.3 iOS engine kit. Its title framework, when present, is
// installed by Put On My iPhone and signed together with the app.
#include "n3ds.h"
#include "ios_game_link.h"
#include <SDL.h>
#include <fstream>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include "omega_ios.h"

namespace N3ds
{
inline bool IosBuilt(const Launcher::Game& g)
{
#ifdef SSR_IOS_3DS_MODES
    const auto id = IdOf(g);
    if (id.empty() || g.comingSoon || g.rom.empty()) return false;
    // Use the same executable root as omega, including inside LiveContainer.
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (!size) return false;
    std::vector<char> exe(size);
    if (_NSGetExecutablePath(exe.data(), &size) != 0) return false;
    const auto name = "omega_" + id;
    const auto path = std::filesystem::path(exe.data()).parent_path() / "Frameworks" / (name + ".framework") / name;
    return IsFile(path.string()) && dlopen_preflight(path.c_str());
#else
    return false;
#endif
}

inline void AddIos(const std::vector<std::string>& romDirs, const std::string& appDir, std::vector<Launcher::Game>& games)
{
    ProgramHere() = true;
    SkipNote().clear(); SkipRank() = 0;
    for (const std::string& dir : romDirs)
    {
        DIR* d = opendir(dir.c_str());
        if (!d) continue;
        while (dirent* e = readdir(d))
        {
            std::string path = dir + "/" + e->d_name;
            if (!EndsWith(path, ".3ds") && !EndsWith(path, ".cci") && !EndsWith(path, ".cia")) continue;
            if (!IsFile(path)) continue;
            const Title* t = Check(path);
            if (!t) continue;
            bool dup = false;
            for (const Launcher::Game& o : games) dup |= o.platform == Launcher::N3DS && o.code == t->code;
            if (dup) continue;
            games.push_back(Make(*t, path, appDir + "/3ds/" + t->id));
            games.back().built = IosBuilt(games.back());
        }
        closedir(d);
    }
}

// The 1.9.3 engine (c91a522) selects omega_<id> from the final component
// of its fourth argument, and reads the game and save beneath that directory.
// A terminal ParentDir has no file_name() in Rust. Keep the same directory
// for the interpreter without moving the signed framework or copying saves.
inline const char* IosModeError(const Launcher::Game& g, IosGameLink::Mode mode)
{
    using IosGameLink::Mode;
    if (mode == Mode::Automatic) return nullptr;
#ifndef SSR_IOS_3DS_MODES
    return "THIS 3DS ENGINE DOES NOT SUPPORT MODE SELECTION";
#else
    if (mode == Mode::Native && !IosBuilt(g)) return "NO LOADABLE NATIVE BUILD FOR THIS 3DS GAME";
    std::error_code ec;
    const auto data = g.folder + "/data";
    std::filesystem::create_directories(data, ec);
    if (ec || !std::filesystem::equivalent(data + "/..", g.folder, ec)) return "CHECK THE 3DS DATA FOLDER";
    // Per-game engine overrides are read after framework selection.
    const auto path = data + "/env.txt";
    if (!std::filesystem::exists(path, ec) && !ec) return nullptr;
    std::ifstream env(path);
    std::string line;
    while (std::getline(env, line))
    {
        const auto start = line.find_first_not_of(" \t");
        if (start != std::string::npos && line[start] != '#' &&
            line.substr(start, line.find_first_of(" \t=", start) - start) == "ZAKURO_RECOMPILED")
            return "3DS MODE OVERRIDDEN IN DATA/ENV.TXT";
    }
    return env.eof() ? nullptr : "CANNOT READ 3DS DATA/ENV.TXT";
#endif
}

inline std::string IosTitleDir(const Launcher::Game& g, IosGameLink::Mode mode)
{
    return mode == IosGameLink::Mode::Emulator ? g.folder + "/data/.." : g.folder;
}

// Plays it in a full-screen window of its own (the list's window is closed by then), the engine drawing
// with Vulkan on MoltenVK (the app's Frameworks) into a Metal view on it; "Restart game" (3) starts it again.
inline int PlayIos(const std::string& appDir, const Launcher::Game& g, IosGameLink::Mode mode)
{
    std::error_code ec;
    std::filesystem::create_directories(g.folder + "/data", ec);
    const std::string own = appDir + "/3ds/engine";
    std::filesystem::create_directories(own, ec);
    MarkDecrypted(g.rom);
    char* base = SDL_GetBasePath();
    const std::string titles = std::string(base ? base : "./") + "3ds/titles";
    if (base) SDL_free(base);
    for (;;)
    {
        if (const char* error = IosModeError(g, mode))
        {
            fprintf(stderr, "[3ds] %s\n", error);
            return -1;
        }
        const auto titleDir = IosTitleDir(g, mode);
        SDL_Window* w = SDL_CreateWindow(g.name.c_str(), SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 0, 0,
            SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_METAL | SDL_WINDOW_SHOWN);
        if (!w) { fprintf(stderr, "[3ds] no window for %s: %s\n", g.name.c_str(), SDL_GetError()); return -1; }
        const auto runtimeLog = RuntimeDiagnostics::Before(g.folder);
        fprintf(stderr, "[3ds] %s: playing from %s\n", g.name.c_str(), g.rom.c_str());
        const int code = omega_ios_start(w, titles.c_str(), own.c_str(), titleDir.c_str(), g.rom.c_str());
        RuntimeDiagnostics::AppendChanged(g.folder, runtimeLog);
        SDL_DestroyWindow(w);
        fprintf(stderr, "[3ds] %s ended (%d)%s\n", g.name.c_str(), code,
                code == 1 ? ": see 3ds/<title id>/data/log.txt (and panic.txt, start-error.txt)" : "");
        if (code != 3) return code;
    }
}
}
