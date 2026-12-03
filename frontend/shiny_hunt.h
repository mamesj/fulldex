#pragma once
#include "companion_data.h"
#include "state_slots.h"
#include <cmath>
#include <ctime>
#include <fstream>
#include <string>

// SHINY HUNT (COMPANION): a counter for a hunt, kept beside the save (<save>.shinyhunt) and apart
// from it and from save states, as the Nuzlocke tracker is. While on, each wild battle that starts
// counts as an encounter, and the first wild Pokemon met becomes the target (each encounter with it
// counted too). +1 ENCOUNTER counts one by hand: a soft reset for a legendary, an egg hatched. Time
// is counted only while the game runs with the hunt on. The odds are the DS games': 1 in 8,192.
// Nothing about the game is read but the battle's Pokemon, and nothing in it is changed.
class ShinyHunt
{
    std::string file;
    bool enabled = false, wasBattle = false;
    int encounters = 0, targetSeen = 0, target = 0, manual = 0;
    long long seconds = 0;
    time_t lastTick = 0;
public:
    void Load(const std::string& path)
    {
        file = path; enabled = false; wasBattle = false; encounters = targetSeen = target = manual = 0; seconds = 0; lastTick = 0;
        std::ifstream in(file);
        std::string header; int version = 0, on = 0;
        if (!(in >> header >> version >> on) || header != "FULLDEX_HUNT" || version != 1) return;
        enabled = on != 0;
        in >> encounters >> targetSeen >> target >> manual >> seconds;
        if (encounters < 0 || target < 0 || target > 1025) { encounters = targetSeen = target = manual = 0; seconds = 0; }
    }
    bool Save() const
    {
        if (file.empty()) return false;
        return StateSlots::Save(file, [&](const std::string& pending) {
            std::ofstream out(pending);
            out << "FULLDEX_HUNT 1 " << enabled << '\n' << encounters << ' ' << targetSeen << ' ' << target << ' ' << manual << ' ' << seconds << '\n';
            out.close();
            return (bool)out;
        });
    }
    bool Enabled() const { return enabled; }
    int Encounters() const { return encounters + manual; }
    int TargetSeen() const { return targetSeen; }
    int Target() const { return target; }
    int Manual() const { return manual; }
    long long Seconds() const { return seconds; }
    bool SetEnabled(bool on) { enabled = on; wasBattle = false; lastTick = 0; return Save(); }
    bool Reset() { encounters = targetSeen = target = manual = 0; seconds = 0; wasBattle = false; lastTick = 0; return Save(); }
    bool AddOne() { manual++; return Save(); }
    bool SetTarget(int species) { target = species; targetSeen = 0; return Save(); }
    // The chance, 0 to 1, of having met at least one shiny in this many encounters at 1 in odds.
    static double ChanceBy(int n, double odds = 8192.0) { return n <= 0 ? 0.0 : 1.0 - std::pow(1.0 - 1.0 / odds, (double)n); }
    // Called with each companion read while the game runs: a wild battle starting counts; the time goes on.
    bool Observe(const Companion::Snapshot& s)
    {
        if (!enabled) return true;
        bool changed = false;
        const time_t now = time(nullptr);
        if (lastTick && now > lastTick && now - lastTick < 10) { seconds += now - lastTick; if (seconds % 30 == 0) changed = true; }
        lastTick = now;
        if (!s.ready) return !changed || Save();
        const bool battle = s.battlers.size() > 1 && s.battlers[1].species > 0;
        if (battle && !wasBattle && !s.trainerBattle)
        {
            encounters++;
            const int sp = s.battlers[1].species;
            if (!target) target = sp;
            if (sp == target) targetSeen++;
            changed = true;
        }
        wasBattle = battle;
        return !changed || Save();
    }
};
