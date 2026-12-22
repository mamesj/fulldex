#pragma once
#include "launcher.h"
#include <string_view>

// UIKit delivers both document opens and custom URLs through SDL_DROPFILE. Resolve only
// against the scanned library. No part of a link is a filename to open or import.
namespace IosGameLink
{
inline constexpr size_t maxLength = 80;
inline constexpr std::string_view scheme = "fulldex:";
inline bool IsLink(std::string_view text)
{
    if (text.size() < scheme.size()) return false;
    for (size_t i = 0; i < scheme.size(); ++i)
    {
        const char c = text[i];
        if ((c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c) != scheme[i]) return false;
    }
    return true;
}

// The iOS sandbox path can change on an update. Hash the library-relative name
// with the game code so two copies (or hacks) can have separate icons.
inline std::string Id(const Launcher::Game& game, const std::string& root)
{
    const auto relative = std::filesystem::u8path(game.rom).lexically_relative(std::filesystem::u8path(root));
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : game.code + ":" + relative.generic_u8string())
        hash = (hash ^ c) * 1099511628211ULL;
    char id[17];
    std::snprintf(id, sizeof id, "%016llx", (unsigned long long)hash);
    return id;
}

enum class Mode { Automatic, Native, Emulator };
inline bool SupportsMode(const Launcher::Game& game)
{
    return game.platform == Launcher::DS || game.platform == Launcher::N3DS;
}
inline constexpr int unsupportedMode = -2;

inline std::string_view Suffix(Mode mode)
{
    if (mode == Mode::Native) return "&mode=native";
    if (mode == Mode::Emulator) return "&mode=emulator";
    return {};
}

// The only optional parameter is a single trailing mode. The caller still
// validates the entire remaining key, rejecting duplicates or extra fields.
inline Mode TakeMode(std::string_view& url)
{
    for (Mode mode : {Mode::Native, Mode::Emulator})
    {
        auto suffix = Suffix(mode);
        if (url.size() >= suffix.size() && url.substr(url.size() - suffix.size()) == suffix)
        {
            url.remove_suffix(suffix.size());
            return mode;
        }
    }
    return Mode::Automatic;
}

inline std::string CopyUrl(const Launcher::Game& game, const std::string& root, Mode mode = Mode::Automatic)
{
    return "fulldex://play?id=" + Id(game, root) + std::string(Suffix(mode));
}

inline bool Playable(const Launcher::Game& game)
{
    return !game.hidden && !game.comingSoon && !game.addRom && !game.needsSetup &&
        !game.rom.empty() && game.problem.empty() && (game.known || game.platform == Launcher::GBA);
}

// Accept the exact link or a short game code / DS title alias. Never choose by list
// order when two installed games match the same short link.
inline int Resolve(std::string_view url, const std::vector<Launcher::Game>& games, const std::string& root, Mode* requested = nullptr)
{
    if (requested) *requested = Mode::Automatic;
    if (!IsLink(url) || url.size() > maxLength) return -1;
    const Mode mode = TakeMode(url);
    constexpr std::string_view byId = "//play?id=", byGame = "//play?game=";
    std::string link(url.substr(scheme.size()));
    for (char& c : link) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    const bool exact = link.rfind(byId, 0) == 0;
    if (!exact && link.rfind(byGame, 0) != 0) return -1;
    const std::string key = link.substr(exact ? byId.size() : byGame.size());
    if (key.empty() || (exact && key.size() != 16) ||
        key.find_first_not_of(exact ? "0123456789abcdef" : "abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos) return -1;
    std::string code = key;
    for (char& c : code) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (!exact)
    {
        const std::string alias = key + ".sav";
        for (const auto& known : Launcher::KnownGames())
            if (alias == known.save) { code = known.code; break; }
    }

    int found = -1;
    for (size_t i = 0; i < games.size(); ++i)
    {
        const auto& game = games[i];
        if (!Playable(game)) continue;
        if (exact ? Id(game, root) != key : game.code != code) continue;
        if (found >= 0) return -1;
        found = (int)i;
    }
    if (found >= 0 && mode != Mode::Automatic && !SupportsMode(games[found])) return unsupportedMode;
    if (found >= 0 && requested) *requested = mode;
    return found;
}
}
