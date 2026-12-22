#pragma once
// iOS NTR subset of release-1.9.3 frontend/native_ios.h. Put On My iPhone
// supplies the framework at install time. Never load code from Documents.
#include <SDL.h>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include <cstdlib>
#include <dlfcn.h>
#include <unistd.h>

#include "launcher.h"
#include "native_firmware.h"

namespace NativeIos
{
inline std::string Folder(const std::string& code)
{
    const std::string c = code.substr(0, 3);
    if (c == "IPK") return "fulldex-native-heartgold";
    if (c == "IPG") return "fulldex-native-soulsilver";
    if (c == "CPU") return "fulldex-native-platinum";
    return "";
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

inline std::string Lib(const Launcher::Game& g)
{
    if (g.platform != Launcher::DS || g.code.size() != 4 || g.rom.empty()) return "";
    const std::string name = Folder(g.code);
    if (name.empty()) return "";
    char* base = SDL_GetBasePath();
    if (!base) return "";
    const std::string fw = std::string(base) + "Frameworks/" + name + ".framework";
    SDL_free(base);
    const std::string lib = fw + "/" + name, roms = fw + "/roms.txt";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(lib, ec)) return "";
    const uint64_t fp = Fingerprint(g.rom);
    fprintf(stderr, "[native] %s: code fingerprint %016llx\n", g.rom.c_str(), (unsigned long long)fp);
    if (!fp) return "";
    if (FILE* rf = fopen(roms.c_str(), "r"))
    {
        char line[128], cc[16];
        unsigned long long v = 0;
        while (fgets(line, sizeof line, rf))
            if (sscanf(line, "%15s %llx", cc, &v) == 2 && v == fp) { fclose(rf); return lib; }
        fclose(rf);
    }
    fprintf(stderr, "[native] %s: %s was made from another ROM\n", g.name.c_str(), name.c_str());
    return "";
}

inline void Play(const std::string& appDir, const std::string& lib, const Launcher::Game& g,
                 const std::string& save, const char* lang)
{
    const std::string dir = appDir + "/ds/native/" + Folder(g.code);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) return;
    const std::filesystem::path fw = std::filesystem::path(lib).parent_path();
    for (const char* f : { "header.bin", "language.csv" })   // (the game's own: new with each framework)
        if (std::filesystem::exists(fw / f, ec))
            std::filesystem::copy_file(fw / f, std::filesystem::path(dir) / f, std::filesystem::copy_options::overwrite_existing, ec);
    if (!std::filesystem::exists(std::filesystem::path(dir) / "firmware.bin", ec) && std::filesystem::exists(fw / "firmware.bin", ec))
        std::filesystem::copy_file(fw / "firmware.bin", std::filesystem::path(dir) / "firmware.bin", ec);   // (then the game's, kept)
    NativeFirmware::Ensure(dir); // (none beside the framework either: the default, native_firmware.h)
    void* h = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "[native] %s: could not load %s: %s\n", g.name.c_str(), lib.c_str(), dlerror()); return; }
    auto ntrMain = (int (*)(int, char**))dlsym(h, "ntr_main");
    if (!ntrMain) { fprintf(stderr, "[native] %s: no ntr_main in %s\n", g.name.c_str(), lib.c_str()); dlclose(h); return; }
    if (chdir(dir.c_str()) != 0) { fprintf(stderr, "[native] %s: no folder %s\n", g.name.c_str(), dir.c_str()); dlclose(h); return; }
    setenv("FULLDEX_ROM", g.rom.c_str(), 1);
    setenv("FULLDEX_SAVE", save.c_str(), 1);
    setenv("FULLDEX_LANG", lang, 1);
    setenv("FULLDEX_TITLE", g.name.c_str(), 1);
    fprintf(stderr, "[native] %s: playing with %s\n", g.name.c_str(), lib.c_str());
    fflush(stderr);
    freopen((dir + "/native.log").c_str(), "w", stderr);
    setvbuf(stderr, nullptr, _IONBF, 0);   // (as a terminal's: every line in the log at once)
    static char a0[] = "fulldex-native";
    char* argv[] = { a0, nullptr };
    const int code = ntrMain(1, argv);   // (only when the game returns: its pause menu's Quit ends the app)
    fprintf(stderr, "[native] %s ended (%d)\n", g.name.c_str(), code);
    exit(code);
}
} // namespace NativeIos
