// kubridge, the kernel plugin the DS games' program needs on the PS Vita (tools/vita/build-ds.sh): put in place by
// FullDex as it starts, and from then on loaded by the console each time it is turned on. It has no licence that lets
// FullDex's package bring it along, so the official file is downloaded, once, and checked against its SHA-256.
#pragma once
#ifdef GBAW_VITA
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
#include <sys/stat.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/vshbridge.h>
#endif

#include "games.h"
#include "updater.h"

namespace Achievements
{
bool HttpDownload(const std::string& url, const std::string& userAgent, int& status, std::string& body, std::string& error);
}

namespace gbaw
{
namespace KuBridge
{

constexpr const char* Url = "https://github.com/bythos14/kubridge/releases/download/v0.3.1_hotfix/kubridge.skprx";
constexpr const char* Sha256 = "93361eafcdb17a5f40ad063ccdb4f1554ed831783559905f8f2bdea2535582d7";
constexpr const char* Place = "ur0:tai/kubridge.skprx";

// The releases before it, too old for DSVita. (Any other file is left alone: it may be a newer one.)
inline bool TooOld(const std::string& sha)
{
    return sha == "0773d8d23e1d6e3e177788f073e16ae154bb38ba4d1df523cad9a92998107106" || // 0.1
           sha == "03fd15397936eb7060e64cae948635ea6b7846ef871466d39eccaf5c1ce1a063" || // 0.2
           sha == "c4ec173cffb10b8272597bff939d9a65c458aef36b506bb33187a0784a6ae567";   // 0.3
}

// ---- taiHEN's config.txt: sections that start with *, a plugin's path a line, # for comments.

inline std::string Trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
// kubridge's path in the *KERNEL section, or "".
inline std::string Listed(const std::string& config)
{
    bool kernel = false;
    for (size_t at = 0; at < config.size();)
    {
        const size_t eol = std::min(config.find('\n', at), config.size());
        const std::string line = Trim(config.substr(at, eol - at));
        at = eol + 1;
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '*') kernel = line == "*KERNEL";
        else if (kernel && Games::EndsWith(line, "kubridge.skprx")) return line;
    }
    return "";
}
// The same config with kubridge first in its *KERNEL section; every other byte stays as it was.
inline std::string WithPlugin(const std::string& config)
{
    const std::string eol = config.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    for (size_t at = 0; at < config.size();)
    {
        const size_t end = config.find('\n', at);
        if (Trim(config.substr(at, end == std::string::npos ? end : end - at)) == "*KERNEL")
        {
            if (end == std::string::npos) return config + eol + Place + eol;
            return config.substr(0, end + 1) + Place + eol + config.substr(end + 1);
        }
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return config + (config.empty() || config.back() == '\n' ? "" : eol) + "*KERNEL" + eol + Place + eol;
}

// ---- Putting it in place.

// Installed: just now. NotLoaded: in place already, but this start of the console did not load it (not restarted since, or
// started without plugins).
enum class State { Idle, Working, Writing, Ready, Installed, NotLoaded, Failed };
inline std::atomic<State> state{ State::Idle };

// (On a PC, to try it: ux0: and ur0: are folders in FULLDEX_TAI.)
inline std::string Real(const std::string& path)
{
#ifdef __vita__
    return path;
#else
    const char* root = getenv("FULLDEX_TAI");
    std::string p = path;
    const size_t colon = p.find(':');
    if (colon != std::string::npos) p.replace(colon, 1, "/");
    return std::string(root ? root : "/nonexistent") + "/" + p;
#endif
}
inline bool Exists(const std::string& path)
{
    struct stat st;
    return !stat(Real(path).c_str(), &st);
}
inline bool Load(const std::string& path, std::string& out)
{
    std::vector<uint8_t> d;
    if (!Games::ReadFile(Real(path), d)) return false;
    out.assign(d.begin(), d.end());
    return true;
}
// Written, then read again: a card that is full or failing must not go unnoticed here.
inline bool Store(const std::string& path, const std::string& text)
{
    std::string back;
    return Games::WriteFile(Real(path), std::vector<uint8_t>(text.begin(), text.end())) && Load(path, back) && back == text;
}
inline bool Loaded()
{
#ifdef __vita__
    int unused[2] = {};
    return _vshKernelSearchModuleByName("kubridge", unused) >= 0;
#else
    return getenv("FULLDEX_KUBRIDGE_LOADED") != nullptr;
#endif
}

inline State Work()
{
    // (taiHEN reads the one in ux0:tai, and the one in ur0:tai when there is none.)
    const std::string configPath = Exists("ux0:tai/config.txt") ? "ux0:tai/config.txt" : "ur0:tai/config.txt";
    std::string config, file, error;
    if (!Load(configPath, config))
    {
        fprintf(stderr, "[kubridge] no taiHEN config.txt: nothing to do\n");
        return Loaded() ? State::Ready : State::Failed;
    }
    const std::string listed = Listed(config);
    if (listed.empty() && Loaded()) return State::Ready; // (loaded in a way of the player's own)
    const std::string place = listed.empty() ? Place : listed;
    const bool have = Load(place, file) && !file.empty() && !TooOld(Updater::Sha256Hex(file));
    if (have && !listed.empty()) return Loaded() ? State::Ready : State::NotLoaded;
    if (!have)
    {
        int status = 0;
        const char* url = Url;
#ifndef __vita__
        if (const char* test = getenv("FULLDEX_KUBRIDGE_URL")) url = test;
#endif
        fprintf(stderr, "[kubridge] downloading %s\n", url);
        if (!Achievements::HttpDownload(url, "FullDex", status, file, error) || status != 200)
        {
            fprintf(stderr, "[kubridge] download: %s (HTTP %d)\n", error.c_str(), status);
            return State::Failed;
        }
        if (Updater::Sha256Hex(file) != Sha256)
        {
            fprintf(stderr, "[kubridge] the download is not the expected file: nothing changed\n");
            return State::Failed;
        }
    }
    state = State::Writing;
    if (!have)
    {
        std::string old;
        const bool had = Load(place, old);
        if (!Store(place, file))
        {
            fprintf(stderr, "[kubridge] can't write %s\n", place.c_str());
            if (had) Store(place, old);
            else remove(Real(place).c_str());
            return State::Failed;
        }
    }
    if (listed.empty())
    {
        // (The plugin is in place before the config names it, and the config as it was is kept beside it.)
        if (!Store(configPath + ".before-fulldex", config))
        {
            fprintf(stderr, "[kubridge] can't keep a copy of %s: not changed\n", configPath.c_str());
            return State::Failed;
        }
        if (!Store(configPath, WithPlugin(config)))
        {
            const bool restored = Store(configPath, config);
            fprintf(stderr, "[kubridge] can't write %s: %s\n", configPath.c_str(), restored ? "as it was" : "restore it from .before-fulldex");
            return State::Failed;
        }
    }
    fprintf(stderr, "[kubridge] installed in %s, listed in %s\n", place.c_str(), configPath.c_str());
    return State::Installed;
}

// Started on its own thread; the check for a new FullDex comes after it, not beside it.
inline void Begin(bool thenCheckUpdates)
{
    if (state == State::Working || state == State::Writing) return;
    state = State::Working;
    std::thread([thenCheckUpdates] {
        state = Work();
        if (thenCheckUpdates) Updater::Check(true);
    }).detach();
}
// Before the program ends: never in the middle of a write.
inline void Settle()
{
    while (state == State::Writing) SDL_Delay(10);
}
inline void RestartConsole()
{
    fprintf(stderr, "[kubridge] restarting the console\n");
    fflush(stderr);
#ifdef __vita__
    scePowerRequestColdReset();
    sceKernelDelayThread(10 * 1000 * 1000);
#endif
}

}
}
#endif
