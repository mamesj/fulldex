#pragma once
// ONE FOLDER PER ROM (game_folders.h): beside each ROM, a folder named after it that holds its save.sav,
// cheats.txt, cover picture and states/, so a new version of a hack keeps everything by renaming the folder.
// The launcher sets each folder up and copies the game's files into it the first time; the files where they
// were are left alone. A folder whose ROM was moved, or replaced by a new version, goes with the ROM.
//
// Standalone: game_folders.h and rom_library.h only.

#include "game_folders.h"
#include "rom_library.h"

#include <chrono>
#include <map>
#include <set>
#include <utility>

namespace RomFolders
{
namespace fs = std::filesystem;
using GameFolders::IsFile;
using GameFolders::kAbout;
using GameFolders::kSave;

// Where a game's files are now. Of each list the first file there is is taken.
struct Files
{
    std::string save;              // its save (saves/black2.sav or saves/Black 2/save.sav), there or not
    std::string states;            // the states folder FullDex used ("": beside the save)
    std::string gbaStates, gbaKey; // a GBA game's states: <gbaStates>/<gbaKey>.*
    std::string explored;          // a GBA game's explored map
    std::string official;          // a hack: its game's cloud save name, which is not the hack's to keep
    std::vector<std::string> cheats, cheatsOn, codesOn, covers;
};

inline std::string Lower(std::string s) { return GameFolders::Lower(s); }
inline bool SamePath(const std::string& a, const std::string& b)
{
    std::error_code e;
    return a == b || (fs::equivalent(fs::u8path(a), fs::u8path(b), e) && !e);
}

// The folders set up before and the saves copied into them (saves/rom-folders.txt: a folder, a tab, the
// save), as read when the list was made. A save copied then is not copied into another folder later, so a
// deleted save stays deleted; two ROMs that shared a save both get it the first time.
struct Record
{
    std::string file;
    std::set<std::string> homes, copied;
    // (This pass's looks at the folders, kept so a big library isn't walked once for every game: the folder
    // names the ROMs in a folder go by, and the folders left behind that a ROM of a folder could take.)
    std::map<std::string, std::set<std::string>> roms;
    std::map<std::string, std::vector<std::string>> behind;
    void Load(const std::string& savesDir)
    {
        file = savesDir + "/rom-folders.txt";
        homes.clear();
        copied.clear();
        if (FILE* f = fopen(file.c_str(), "rb"))
        {
            char buf[4096];
            while (fgets(buf, sizeof buf, f))
            {
                std::string l = buf;
                while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
                const size_t tab = l.find('\t');
                if (tab == std::string::npos) continue;
                homes.insert(l.substr(0, tab));
                if (tab + 1 < l.size()) copied.insert(l.substr(tab + 1));
            }
            fclose(f);
        }
    }
    void Add(const std::string& home, const std::string& from)
    {
        if (from.empty() && homes.count(home)) return;
        homes.insert(home);
        std::error_code e;
        if (!file.empty()) fs::create_directories(fs::u8path(file).parent_path(), e);
        if (FILE* f = fopen(file.c_str(), "ab")) { fprintf(f, "%s\t%s\n", home.c_str(), from.c_str()); fclose(f); }
    }
};

// One file copied, checked and given the old one's time (a 3DS save: the newest wins). Never over a file.
inline bool Copy(const fs::path& from, const fs::path& to)
{
    std::error_code e;
    if (fs::exists(to, e)) return true;
    fs::create_directories(to.parent_path(), e);
    const fs::path tmp = fs::u8path(to.u8string() + ".copying");
    if (!GameFolders::CopyBytes(from, tmp) || !GameFolders::SameBytes(from, tmp)) { fs::remove(tmp, e); return false; }
    const auto when = fs::last_write_time(from, e);
    if (!e) fs::last_write_time(tmp, when, e);
    e.clear();
    fs::rename(tmp, to, e);
    if (e) { fs::remove(tmp, e); return false; }
    return true;
}
// The files of a folder, not of the folders in it.
inline std::vector<fs::path> FilesIn(const fs::path& dir)
{
    std::vector<fs::path> out;
    std::error_code e;
    for (fs::directory_iterator it(dir, e), end; !e && it != end; it.increment(e))
    {
        std::error_code one;
        if (it->is_regular_file(one)) out.push_back(it->path());
    }
    return out;
}
inline bool StartsWith(const std::string& s, const std::string& with) { return s.compare(0, with.size(), with) == 0; }

// A save and what goes with it into the ROM's folder: a game folder's whole (states, cheats, backups), else
// the loose save with <save>.* beside it, its states and backups. save.sav is copied last, so a copy cut
// short is done again. False: the save itself could not be copied.
inline bool CopyGame(const Files& f, const std::string& home, std::string& log)
{
    const fs::path save = fs::u8path(f.save), to = fs::u8path(home);
    const std::string name = save.filename().u8string();
    std::vector<std::pair<fs::path, fs::path>> list;
    std::error_code e;
    if (GameFolders::InFolder(f.save))
    {
        const fs::path dir = save.parent_path();
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, e), end; !e && it != end; it.increment(e))
        {
            std::error_code one;
            if (!it->is_regular_file(one) || it->path().filename().u8string() == kAbout) continue;
            const fs::path rel = it->path().lexically_relative(dir);
            if (rel != fs::u8path(kSave)) list.push_back({ it->path(), to / rel });
        }
    }
    else
    {
        const fs::path dir = save.has_parent_path() ? save.parent_path() : fs::path(".");
        auto with = [&](const fs::path& from, bool statesOnly) {
            const std::string n = from.filename().u8string();
            if (n.size() <= name.size() || !StartsWith(n, name + ".")) return;
            const std::string as = kSave + n.substr(name.size());
            const bool state = n.find(".state", name.size()) != std::string::npos;
            if (state) list.push_back({ from, to / "states" / fs::u8path(as) });
            else if (!statesOnly) list.push_back({ from, to / fs::u8path(as) });
        };
        for (const fs::path& p : FilesIn(dir)) with(p, false);
        if (!f.states.empty())
            for (const fs::path& p : FilesIn(fs::u8path(f.states))) with(p, true);
        const std::string stem = save.stem().u8string();
        for (const fs::path& p : FilesIn(dir / "backups"))
        {
            const std::string n = p.filename().u8string();
            if (n.size() > stem.size() + 1 && StartsWith(n, stem + "-") && isdigit((unsigned char)n[stem.size() + 1]))
                list.push_back({ p, to / "backups" / fs::u8path("save" + n.substr(stem.size())) });
        }
    }
    if (!f.gbaKey.empty() && !f.gbaStates.empty())
        for (const fs::path& p : FilesIn(fs::u8path(f.gbaStates)))
        {
            const std::string n = p.filename().u8string();
            if (StartsWith(n, f.gbaKey + ".")) list.push_back({ p, to / "states" / fs::u8path("save" + n.substr(f.gbaKey.size())) });
        }
    if (!f.explored.empty() && IsFile(f.explored)) list.push_back({ fs::u8path(f.explored), to / fs::u8path(std::string(kSave) + ".explored") });
    for (const auto& c : list)
        if (!Copy(c.first, c.second)) log += "NOT COPIED: " + c.first.u8string() + "\n";
    if (!Copy(save, to / kSave)) { log += "NOT COPIED: " + f.save + "\n"; return false; }
    log += f.save + " copied to " + home + "\n";
    return true;
}
// The first file there of `from` copied to `to`, unless `to` is there.
inline void CopyFirst(const std::vector<std::string>& from, const std::string& to, std::string& log)
{
    if (IsFile(to)) return;
    for (const std::string& p : from)
        if (IsFile(p))
        {
            if (Copy(fs::u8path(p), fs::u8path(to))) log += p + " copied to " + to + "\n";
            else log += "NOT COPIED: " + p + "\n";
            return;
        }
}

// ---------------------------------------------------------------------------------------------
// The cover picture: cover.png, cover.jpg or cover.jpeg (in any letters) in the ROM's folder.
inline bool IsCoverName(const std::string& n)
{
    const std::string l = Lower(n);
    return l == "cover.png" || l == "cover.jpg" || l == "cover.jpeg";
}
inline std::string CoverIn(const std::string& home)
{
    if (home.empty()) return "";
    std::vector<fs::path> all = FilesIn(fs::u8path(home));
    std::sort(all.begin(), all.end());
    for (const fs::path& p : all)
        if (IsCoverName(p.filename().u8string())) return p.u8string();
    return "";
}
// The folder's pictures moved aside (cover.old.png), for another one or the game's own.
inline void SetCoverAside(const std::string& home)
{
    std::error_code e;
    for (const fs::path& p : FilesIn(fs::u8path(home)))
        if (IsCoverName(p.filename().u8string()))
        {
            const fs::path old = p.parent_path() / fs::u8path("cover.old" + Lower(p.extension().u8string()));
            fs::remove(old, e);
            fs::rename(p, old, e);
        }
}
inline bool SetCover(const std::string& home, const std::vector<unsigned char>& data)
{
    if (home.empty() || data.empty()) return false;
    const std::string ext = data[0] == 0x89 ? ".png" : ".jpg";
    const std::string tmp = home + "/cover" + ext + ".copying";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const bool wrote = fwrite(data.data(), 1, data.size(), f) == data.size();
    std::error_code e;
    if (fclose(f) != 0 || !wrote) { fs::remove(fs::u8path(tmp), e); return false; }
    SetCoverAside(home);
    fs::rename(fs::u8path(tmp), fs::u8path(home + "/cover" + ext), e);
    return !e;
}

// Whether rom's folder has a save written after other's (or other has none there).
inline bool SavedMoreLately(const std::string& rom, const std::string& other)
{
    auto when = [](const std::string& r, fs::file_time_type& t) {
        const std::string home = GameFolders::Home(r);
        if (home.empty()) return false;
        std::error_code e;
        t = fs::last_write_time(fs::u8path(home + "/" + kSave), e);
        return !e;
    };
    fs::file_time_type a {}, b {};
    if (!when(rom, a)) return false;
    return !when(other, b) || a > b;
}

// ---------------------------------------------------------------------------------------------
// A folder left behind: its ROM moved, or replaced by a new version.

// A name without its version numbers, lower case ("X Legacy v1.1" and "X Legacy 1.0": "x legacy").
inline std::string WithoutVersion(const std::string& name, bool& had)
{
    std::string out, word;
    had = false;
    auto flush = [&]() {
        if (word.empty()) return;
        if (GameFolders::IsVersion(word)) had = true;
        else out += (out.empty() ? "" : " ") + Lower(word);
        word.clear();
    };
    for (char c : name)
    {
        if (c == ' ' || c == '_' || c == '-' || c == '(' || c == ')' || c == '[' || c == ']') flush();
        else word += c;
    }
    flush();
    return out;
}
inline bool IsRomName(const std::string& n)
{
    const std::string l = Lower(n);
    return RomLibrary::Wanted(l) && !(l.size() > 4 && (l.compare(l.size() - 4, 4, ".zip") == 0));
}
// Whether a ROM in dir has that folder as its own (any kind of ROM, zipped ones too).
inline bool HasRomFor(const std::string& dir, const std::string& name, Record& record)
{
    auto it = record.roms.find(dir);
    if (it == record.roms.end())
    {
        it = record.roms.emplace(dir, std::set<std::string>()).first;
        for (const fs::path& p : FilesIn(fs::u8path(dir)))
            if (RomLibrary::Wanted(p.filename().u8string())) it->second.insert(Lower(GameFolders::BaseName(GameFolders::HomeOf(p.u8string()))));
    }
    return it->second.count(Lower(name)) > 0;
}
// A folder FullDex made that is free to move: it has a save, no ROM beside it whose folder it is, and holds no
// ROM or 3DS mod of its own.
inline bool LeftBehind(const std::string& dir, Record& record)
{
    if (!IsFile(dir + "/" + kAbout) || !IsFile(dir + "/" + kSave) ||
        HasRomFor(GameFolders::DirName(dir), GameFolders::BaseName(dir), record)) return false;
    std::error_code e;
    for (const char* m : { "romfs", "exefs", "exheader.bin", "code.ips", "code.bps" })
        if (fs::exists(fs::u8path(dir) / m, e)) return false;
    for (const fs::path& p : FilesIn(fs::u8path(dir)))
        if (IsRomName(p.filename().u8string())) return false;
    return true;
}
// A folder's name without the console HomeOf adds to keep two apart ("Emerald (GB)": "Emerald").
inline std::string WithoutConsole(const std::string& name, const std::string& system)
{
    const std::string tag = " (" + GameFolders::Upper(system) + ")";
    return !system.empty() && name.size() > tag.size() && name.compare(name.size() - tag.size(), tag.size(), tag) == 0
        ? name.substr(0, name.size() - tag.size())
        : name;
}
// The one folder left behind that is this ROM's: one of its name elsewhere (the ROM was moved), else one of
// its name but for the version number (a new version replaced it). "" when there is none, or more than one.
inline std::string Orphan(const std::string& home, const std::string& system, Record& record)
{
    const std::string parent = GameFolders::DirName(home), stem = WithoutConsole(GameFolders::BaseName(home), system);
    auto found = record.behind.find(parent);
    if (found == record.behind.end())
    {
        std::set<std::string> seen = record.homes;
        std::error_code e;
        for (fs::directory_iterator it(fs::u8path(parent), e), end; !e && it != end; it.increment(e))
        {
            std::error_code one;
            if (it->is_directory(one)) seen.insert(parent + "/" + it->path().filename().u8string());
        }
        found = record.behind.emplace(parent, std::vector<std::string>()).first;
        for (const std::string& d : seen)
            if (LeftBehind(d, record)) found->second.push_back(d);
    }
    bool mine = false;
    const std::string bare = WithoutVersion(stem, mine);
    std::vector<std::string> moved, newer;
    for (const std::string& d : found->second)
    {
        // (One taken earlier in this pass has no save any more; another console's is never this ROM's.)
        if (SamePath(d, home) || !IsFile(d + "/" + kSave)) continue;
        const std::string made = GameFolders::FolderSystem(d);
        if (!system.empty() && !made.empty() && made != system) continue;
        const std::string n = WithoutConsole(GameFolders::BaseName(d), made);
        bool theirs = false;
        if (Lower(n) == Lower(stem)) moved.push_back(d);
        else if (!bare.empty() && WithoutVersion(n, theirs) == bare && (mine || theirs)) newer.push_back(d);
    }
    // (The same folder under two spellings of its path counts once.)
    auto one = [](std::vector<std::string>& v) {
        for (size_t i = 1; i < v.size();)
            if (SamePath(v[0], v[i])) v.erase(v.begin() + i);
            else i++;
        return v.size() == 1 ? v[0] : std::string();
    };
    return !moved.empty() ? one(moved) : one(newer);
}
// A folder's files moved into another (made if it isn't there), never over a file. Its save's cloud name
// goes with it.
inline bool MoveFolder(const std::string& from, const std::string& to, std::string& log)
{
    std::error_code e;
    const fs::path a = fs::u8path(from), b = fs::u8path(to);
    if (!fs::exists(b, e))
    {
        fs::rename(a, b, e);
        if (!e) { log += "renamed " + from + " to " + to + "\n"; return true; }
        e.clear();
    }
    std::vector<fs::path> all;
    for (fs::recursive_directory_iterator it(a, fs::directory_options::skip_permission_denied, e), end; !e && it != end; it.increment(e))
    {
        std::error_code one;
        if (it->is_regular_file(one)) all.push_back(it->path());
    }
    if (e) return false;
    // (save.sav last: a move cut short is done again.)
    std::stable_partition(all.begin(), all.end(), [&](const fs::path& p) { return p.lexically_relative(a) != fs::u8path(kSave); });
    for (const fs::path& p : all)
    {
        const fs::path rel = p.lexically_relative(a), dest = b / rel;
        if (rel == fs::u8path("cloud-name.txt")) fs::remove(dest, e);
        if (fs::exists(dest, e)) continue;
        fs::create_directories(dest.parent_path(), e);
        fs::rename(p, dest, e);
        if (e)
        {
            e.clear();
            if (!Copy(p, dest)) { log += "NOT MOVED: " + p.u8string() + "\n"; return false; }
        }
        fs::remove(p, e);
    }
    // (The emptied folders.)
    std::vector<fs::path> dirs;
    for (fs::recursive_directory_iterator it(a, fs::directory_options::skip_permission_denied, e), end; !e && it != end; it.increment(e))
    {
        std::error_code one;
        if (it->is_directory(one)) dirs.push_back(it->path());
    }
    std::sort(dirs.rbegin(), dirs.rend());
    for (const fs::path& d : dirs) fs::remove(d, e);
    fs::remove(a / kAbout, e);
    fs::remove(a, e);
    log += "moved " + from + " to " + to + "\n";
    return true;
}

// ---------------------------------------------------------------------------------------------
// The name cloud saves know the folder by (cloud-name.txt), so renaming it keeps its cloud save: the name
// its save had, unless another ROM's folder has that one (two versions kept), then one of its own.
inline void KeepCloudName(const std::string& home, const std::string& name, const Record& record)
{
    const std::string now = GameFolders::KeptName(home);
    std::string want = now.empty() ? name : now;
    std::set<std::string> others = record.homes;
    const std::string parent = GameFolders::DirName(home);
    std::error_code e;
    for (fs::directory_iterator it(fs::u8path(parent), e), end; !e && it != end; it.increment(e))
    {
        std::error_code one;
        if (it->is_directory(one)) others.insert(parent + "/" + it->path().filename().u8string());
    }
    for (const std::string& d : others)
        if (!SamePath(d, home) && IsFile(d + "/" + kAbout) && GameFolders::KeptName(d) == want)
        {
            const std::string slug = GameFolders::Slug(GameFolders::BaseName(home));
            want = "hack-" + (slug.empty() ? std::string("game") : slug) + ".sav";
            break;
        }
    if (want.size() < 5 || want == now) return;
    if (FILE* f = fopen(GameFolders::CloudNameFile(home).c_str(), "w")) { fputs((want + "\n").c_str(), f); fclose(f); }
}

// A folder set up before its ROM was known to be a hack gives up the official game's cloud name for its own.
inline void OwnCloudName(const std::string& home, const std::string& official, const std::string& own)
{
    if (official.empty() || own == official || GameFolders::KeptName(home) != official) return;
    if (FILE* f = fopen(GameFolders::CloudNameFile(home).c_str(), "w")) { fputs((own + "\n").c_str(), f); fclose(f); }
}

inline bool WriteAbout(const std::string& home, const std::string& system)
{
    FILE* f = fopen((home + "/" + kAbout).c_str(), "w");
    if (!f) return false;
    const bool ok = fputs("FullDex keeps one game's files here: the ROM with this folder's name, beside it.\n"
                          "\n"
                          "  save.sav            the save\n"
                          "  cheats.txt          your own cheat codes: a name on one line, its code lines under it\n"
                          "  cover.png or .jpg   the picture in the game list\n"
                          "  states/             save states (a 3DS game's stay in FullDex's 3ds folder)\n"
                          "\n"
                          "A new version of the game: rename this folder to the new ROM's file name, without\n"
                          "its extension (for X Legacy v1.1.3ds: X Legacy v1.1). FullDex does it itself when\n"
                          "only the version number changed and the old ROM is gone.\n", f) >= 0;
    const bool told = system.empty() || fprintf(f, "\nsystem: %s\n", system.c_str()) > 0;
    return fclose(f) == 0 && ok && told;
}

// Sets up a ROM's folder (made beside it, its files copied in the first time) and returns it. "" when it
// can't be used: the game's files stay where they are. `log` says what was done.
inline std::string Prepare(const std::string& rom, const Files& f, Record& record, std::string& log)
{
    const std::string home = GameFolders::HomeOf(rom);
    if (home.empty()) return "";
    const fs::path h = fs::u8path(home);
    std::error_code e;
    const bool mods = fs::is_directory(fs::u8path(rom), e); // (a 3DS hack made of mods: its own folder)
    if (fs::exists(h, e) && !fs::is_directory(h, e)) return "";
    const std::string save = home + "/" + kSave;
    if (!mods && !IsFile(save))
    {
        const std::string old = Orphan(home, GameFolders::SystemOf(rom), record);
        if (!old.empty()) MoveFolder(old, home, log);
    }
    e.clear();
    fs::create_directories(h, e);
    if (!fs::is_directory(h, e)) return "";
    const bool first = !IsFile(home + "/" + kAbout);
    bool copied = false;
    if (!IsFile(save) && IsFile(f.save) && !SamePath(f.save, save) && !record.copied.count(f.save))
    {
        if (!CopyGame(f, home, log)) return "";
        copied = true;
    }
    if (first)
    {
        CopyFirst(f.cheats, home + "/cheats.txt", log);
        CopyFirst(f.cheatsOn, home + "/cheats-on.txt", log);
        CopyFirst(f.codesOn, home + "/codes-on.txt", log);
        if (CoverIn(home).empty())
            for (const std::string& c : f.covers)
                if (IsFile(c))
                {
                    const std::string ext = Lower(fs::u8path(c).extension().u8string());
                    CopyFirst({ c }, home + "/cover" + (ext == ".png" || ext == ".jpeg" ? ext : std::string(".jpg")), log);
                    break;
                }
        KeepCloudName(home, GameFolders::FileKey(f.save), record);
        if (!WriteAbout(home, GameFolders::SystemOf(rom)))
        {
            if (copied) fs::remove(fs::u8path(save), e);
            return "";
        }
    }
    OwnCloudName(home, f.official, GameFolders::FileKey(f.save));
    record.Add(home, copied ? f.save : std::string());
    return home;
}

// ---------------------------------------------------------------------------------------------
// A 3DS game's program reads cheats from its own folder (data/cheats/<title id>.txt, and .on for those
// on): the ROM folder's cheats.txt is put there before the game, and which are on brought back after. A
// file of the player's own there is left alone when the ROM folder has no cheats.txt.
inline void Replace(const std::string& from, const std::string& to)
{
    std::error_code e;
    if (IsFile(to) && GameFolders::SameBytes(fs::u8path(from), fs::u8path(to))) return;
    fs::remove(fs::u8path(to), e);
    Copy(fs::u8path(from), fs::u8path(to));
}
inline void CheatsToProgram(const std::string& home, const std::string& base)
{
    const std::string mine = home + "/cheats.txt", theirs = base + ".txt", ours = base + ".fulldex";
    std::error_code e;
    if (IsFile(mine))
    {
        if (IsFile(theirs) && !IsFile(ours) && !GameFolders::SameBytes(fs::u8path(mine), fs::u8path(theirs)))
            Copy(fs::u8path(theirs), fs::u8path(base + ".before-folder.txt"));
        Replace(mine, theirs);
        Replace(mine, ours);
    }
    else if (IsFile(ours))
    {
        if (IsFile(theirs) && GameFolders::SameBytes(fs::u8path(theirs), fs::u8path(ours))) fs::remove(fs::u8path(theirs), e);
        fs::remove(fs::u8path(ours), e);
    }
    if (IsFile(home + "/cheats-on.txt")) Replace(home + "/cheats-on.txt", base + ".on");
}
inline void CheatsFromProgram(const std::string& home, const std::string& base)
{
    if (IsFile(base + ".on") && IsFile(home + "/" + kAbout)) Replace(base + ".on", home + "/cheats-on.txt");
}
} // namespace RomFolders
