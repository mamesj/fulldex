// FullDex for iPhone and iPad: the DS games played natively (Put On My iPhone, native DS), as Put On This PC
// does on Windows. The player's PC builds the game's code from their own ROM into a framework of this app
// (Frameworks/fulldex-native-black.framework: n3ds_setup.h's NativeFolder names), which the sideloading tool
// signs with the rest. The host that plays it (eidos's, for Black and White: SSR_IOS_DS_KIT) is part of this
// program, and an app can start no other: the game plays here, in a window of its own, and the list comes
// back when it ends. A ROM the framework was not made from plays in the emulator, as before.
#pragma once
#ifdef SSR_IOS_NATIVE_DS

#include <SDL.h>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "launcher.h"

extern "C" int eidos_fulldex_start(void* window, const char* game_lib, const char* dir, const char* rom, const char* save,
                                   const char* lang, const char* log);

namespace NativeIos
{
// (n3ds_setup.h's, which is the PC's: one framework per game, whatever the ROM's language)
inline std::string Folder(const std::string& code)
{
    const std::string c = code.substr(0, 3);
    return c == "IPK" ? "fulldex-native-heartgold" : c == "IPG" ? "fulldex-native-soulsilver" : c == "CPU" ? "fulldex-native-platinum"
         : c == "IRA" ? "fulldex-native-white" : "fulldex-native-black";
}

// The ROM's code, as the PC's NativePcFingerprint and the Switch's NativeDsFingerprint: FNV-1a over ARM9, ARM7,
// the overlay tables and every overlay. 0 when it can't be read.
inline uint64_t Fingerprint(const std::string& rom)
{
    FILE* f = fopen(rom.c_str(), "rb");
    if (!f) return 0;
    uint64_t h = 0xcbf29ce484222325ull;
    std::vector<uint8_t> buf;
    auto part = [&](uint32_t off, uint32_t size) {
        if (size > 64u * 1024 * 1024) return false;
        buf.resize(size);
        if (fseeko(f, (off_t)off, SEEK_SET) != 0 || fread(buf.data(), 1, size, f) != size) return false;
        for (uint8_t b : buf) { h ^= b; h *= 0x100000001b3ull; }
        return true;
    };
    uint8_t hd[0x60];
    bool ok = fread(hd, 1, sizeof hd, f) == sizeof hd;
    auto u32 = [&](int o) { return (uint32_t)hd[o] | (uint32_t)hd[o + 1] << 8 | (uint32_t)hd[o + 2] << 16 | (uint32_t)hd[o + 3] << 24; };
    ok = ok && part(u32(0x20), u32(0x2C)) && part(u32(0x30), u32(0x3C));
    const uint32_t fat = ok ? u32(0x48) : 0;
    for (int tab = 0x50; ok && tab <= 0x58; tab += 8)
    {
        const uint32_t o = u32(tab), sz = u32(tab + 4);
        if (!part(o, sz)) { ok = false; break; }
        std::vector<uint8_t> table(buf);
        for (uint32_t i = 0; ok && i + 32 <= sz; i += 32)
        {
            const uint32_t id = table[i + 0x18] | table[i + 0x19] << 8 | table[i + 0x1A] << 16 | (uint32_t)table[i + 0x1B] << 24;
            uint8_t e[8];
            ok = fseeko(f, (off_t)fat + (off_t)id * 8, SEEK_SET) == 0 && fread(e, 1, 8, f) == 8;
            if (!ok) break;
            const uint32_t fs = e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24, fe = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
            ok = fe >= fs && part(fs, fe - fs);
        }
    }
    fclose(f);
    return ok ? h : 0;
}

// The game's framework in this app, when it was made from this ROM's code (roms.txt in it, as the PC's
// <program>.roms.txt). "" otherwise.
inline std::string Lib(const Launcher::Game& g)
{
    // (Black and White for now: eidos's host is the one in this program)
    if (g.platform != Launcher::DS || g.code.size() != 4 || (g.code.compare(0, 3, "IRB") && g.code.compare(0, 3, "IRA"))) return "";
    char* base = SDL_GetBasePath();
    const std::string name = Folder(g.code), fw = std::string(base ? base : "./") + "Frameworks/" + name + ".framework";
    if (base) SDL_free(base);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fw + "/" + name, ec)) return "";
    const uint64_t fp = Fingerprint(g.rom);
    fprintf(stderr, "[native] %s: code fingerprint %016llx\n", g.rom.c_str(), (unsigned long long)fp);
    if (!fp) return "";
    if (FILE* rf = fopen((fw + "/roms.txt").c_str(), "r"))
    {
        char line[128], cc[16];
        unsigned long long v = 0;
        while (fgets(line, sizeof line, rf))
            if (sscanf(line, "%15s %llx", cc, &v) == 2 && v == fp) { fclose(rf); return fw + "/" + name; }
        fclose(rf);
    }
    fprintf(stderr, "[native] %s: %s was made from another ROM: the emulator plays it\n", g.name.c_str(), name.c_str());
    return "";
}

// Plays it in a full-screen window of its own (the list's is closed by then), its folder ds/native/<name> in
// FullDex's (the game data, its profile, native.log), with FullDex's ROM, save and language. false when the
// window can't be made (the emulator plays it then).
inline bool Play(const std::string& appDir, const std::string& lib, const Launcher::Game& g, const std::string& save, const char* lang)
{
    const std::string dir = appDir + "/ds/native/" + Folder(g.code);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    SDL_Window* w = SDL_CreateWindow(g.name.c_str(), SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 0, 0,
        SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);
    if (!w) { fprintf(stderr, "[native] no window for %s: %s\n", g.name.c_str(), SDL_GetError()); return false; }
    fprintf(stderr, "[native] %s: playing with %s\n", g.name.c_str(), lib.c_str());
    const int code = eidos_fulldex_start(w, lib.c_str(), dir.c_str(), g.rom.c_str(), save.c_str(), lang, (dir + "/native.log").c_str());
    SDL_DestroyWindow(w);
    fprintf(stderr, "[native] %s ended (%d)%s\n", g.name.c_str(), code, code ? ": see ds/native/.../native.log" : "");
    return true;
}
} // namespace NativeIos

#endif
