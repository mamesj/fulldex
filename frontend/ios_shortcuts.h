#pragma once
#include "ios_game_link.h"

namespace IosShortcuts
{
// The writer receives only card labels and the same opaque links as Copy Game Link.
using Entries = std::vector<std::pair<std::string, std::string>>;
inline Entries Games(const std::vector<Launcher::Game>& games, const std::string& root)
{
    std::map<std::string, unsigned> counts;
    Entries result;
    for (const auto& game : games)
    {
        if (!IosGameLink::Playable(game)) continue;
        std::string link = IosGameLink::CopyUrl(game, root);
        ++counts[link];
        result.emplace_back(Launcher::ShortName(game), std::move(link));
    }
    // Resolve rejects ambiguous IDs. Never publish a link that would silently
    // choose between two copies, even if the launcher has duplicate rows.
    result.erase(std::remove_if(result.begin(), result.end(),
        [&](const auto& entry) { return counts.at(entry.second) != 1; }), result.end());
    std::sort(result.begin(), result.end());
    return result;
}

std::string Dictionary(const Entries& games);
bool Publish(const std::string& documents, const std::string& json);

// An empty result means a guest whose launch target cannot be established.
std::string CopyTarget(const std::string& link, const char* host, const char* home, const char* bundle);
std::string CopyTarget(const std::string& link);

// Cold intents can arrive before SDL is initialized. Only the launcher thread
// consumes requests. Leaving the list closes the gate for the entire game.
struct LauncherSession
{
    LauncherSession();
    ~LauncherSession();
    LauncherSession(const LauncherSession&) = delete;
    LauncherSession& operator=(const LauncherSession&) = delete;
    void collect(std::string& pending);
};
}
