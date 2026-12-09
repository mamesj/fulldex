// Put On This PC on Linux (x86-64, the Steam Deck included): a native DS game's own Linux program, built on this PC
// from the player's ROM, as n3ds_setup.h does it on Windows (kind 6) and with the same dialog (the launcher's
// dialog 21) and the same words. The Linux Native Builder (FullDex-Native-Builder-1.9-linux.tar.xz: the
// builders, eidos, and the Linux kit with zig, CMake, Ninja, wasm2c, libntr and SDL3) is downloaded once into
// ds/builder/tools-linux with curl (or wget) and tar; the build needs python3, which the Steam Deck and the
// desktop Linux distributions have. Platinum, HeartGold and SoulSilver: plat/plat_build_linux.py and
// hgss/hgss_build_linux.py; Black and White: eidos/fulldex/native_build.py --target linux. Each program goes in
// ds/native/<fulldex-native-game>/ and is played as on Windows: started in its folder with FULLDEX_ROM,
// FULLDEX_SAVE, FULLDEX_LANG and FULLDEX_TITLE, what it prints in native.log beside it, FullDex waiting until it
// ends. Put On My Switch (kind 4, 1.9.1) as on Windows: the native Switch program built here from the player's ROM by the same
// builders, with the Linux kit's zig as clang and ld.lld, and the Switch kit (devkitPro's libraries and our host objects, the
// same files as Windows', with a Linux elf2nro) downloaded once more into ds/builder/tools-linux/switch-kit; then copied to
// the Switch's SD card (a mounted card with /switch, /atmosphere or /Nintendo on it) or saved in a folder.
// Included by n3ds.h (Linux), inside namespace N3ds. PC_NATIVE
#pragma once
// (its system headers are included by n3ds.h, before namespace N3ds)
#include "n3ds_texpacks.h" // (a 3DS game's HD Texture Pack, kind 5, as on Windows; #266)

inline const char* kNativeLinuxToolsUrl = "https://github.com/mamesj/fulldex/releases/download/fulldex-native-builder-1.9/FullDex-Native-Builder-1.9-linux.tar.xz";
// (Put On My Switch: the Switch kit for Linux, downloaded the first time it is used; the tools folder's switch-kit)
inline const char* kNativeLinuxSwitchKitUrl = "https://github.com/mamesj/fulldex/releases/download/fulldex-native-builder-1.9.1/FullDex-Native-SwitchKit-1.9.1-linux.tar.xz";

// (as n3ds_setup.h: one program per game, whatever the ROM's language)
inline std::string NativeFolder(const std::string& code)
{
    const std::string c = code.substr(0, 3);
    return c == "IPK" ? "fulldex-native-heartgold" : c == "IPG" ? "fulldex-native-soulsilver" : c == "CPU" ? "fulldex-native-platinum" : c == "IRA" ? "fulldex-native-white" : "fulldex-native-black";
}
inline bool NativeIsHgss(const std::string& code) { return !code.compare(0, 3, "IPK") || !code.compare(0, 3, "IPG"); }
inline bool NativeIsPlat(const std::string& code) { return !code.compare(0, 3, "CPU"); }

// The Linux Native Builder's tools: downloaded once, again when FullDex names a newer download;
// FULLDEX_NATIVE_TOOLS names a folder to use instead (the tar.xz unpacked by hand).
inline std::string NativeToolsDir(const std::string& appDir)
{
    if (const char* t = getenv("FULLDEX_NATIVE_TOOLS")) if (*t) return t;
    return appDir + "/ds/builder/tools-linux";
}
inline std::string NativeWorkDir(const std::string& appDir, const std::string& code) { return appDir + (NativeIsHgss(code) ? "/ds/builder/work-hgss" : NativeIsPlat(code) ? "/ds/builder/work-plat" : "/ds/builder/work"); }
inline std::string NativePcDir(const std::string& appDir, const std::string& code) { return appDir + "/ds/native/" + NativeFolder(code); }
inline bool NativeHaveTools(const std::string& appDir)
{
    std::error_code ec;
    const std::string t = NativeToolsDir(appDir);
    for (const char* f : { "/eidos/fulldex/native_build.py", "/plat/plat_build_linux.py", "/hgss/hgss_build_linux.py", "/linux-kit/zig/zig" })
        if (!std::filesystem::is_regular_file(t + f, ec)) return false;
    if (const char* e = getenv("FULLDEX_NATIVE_TOOLS")) if (*e) return true;
    std::ifstream f(t + "/fulldex-tools.txt");
    std::string got;
    std::getline(f, got);
    return got == kNativeLinuxToolsUrl;
}

// The environment for a program FullDex starts: its own, less what an AppImage or a Python of its own put in
// front of the system's (the builders want the system's python3, the programs their own SDL3 beside them),
// with these added. Made before fork: the child of a fork may only exec.
inline std::vector<std::string> NativeEnv(const std::vector<std::pair<std::string, std::string>>& add)
{
    std::vector<std::string> env;
    for (char** e = environ; e && *e; e++)
    {
        const std::string s = *e, name = s.substr(0, s.find('='));
        if (name == "LD_LIBRARY_PATH" || name == "LD_PRELOAD" || name == "PYTHONHOME" || name == "PYTHONPATH") continue;
        bool replaced = false;
        for (const auto& a : add) replaced |= a.first == name;
        if (!replaced) env.push_back(s);
    }
    for (const auto& a : add) env.push_back(a.first + "=" + a.second);
    return env;
}

// A shell script run with its output line by line to take; its exit code (-1: could not start it). Its own process
// group (*group), so Stop ends everything it started.
inline int NativeRun(const std::string& script, const std::vector<std::pair<std::string, std::string>>& add, const std::string& dir,
                     const std::function<void(const std::string&)>& take, std::atomic<pid_t>* group = nullptr)
{
    const std::vector<std::string> env = NativeEnv(add);
    std::vector<char*> envp;
    for (const std::string& e : env) envp.push_back(const_cast<char*>(e.c_str()));
    envp.push_back(nullptr);
    int fd[2];
    if (pipe(fd) != 0) return -1;
    const pid_t pid = fork();
    if (pid == 0)
    {
        setpgid(0, 0);
        dup2(fd[1], 1);
        dup2(fd[1], 2);
        close(fd[0]);
        close(fd[1]);
        const int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) { dup2(nul, 0); close(nul); }
        if (!dir.empty() && chdir(dir.c_str()) != 0) _exit(127);
        execle("/bin/sh", "sh", "-c", script.c_str(), (char*)nullptr, envp.data());
        _exit(127);
    }
    close(fd[1]);
    if (pid < 0) { close(fd[0]); return -1; }
    setpgid(pid, pid);
    if (group) *group = pid;
    std::string line;
    char buf[512];
    for (;;)
    {
        const ssize_t got = read(fd[0], buf, sizeof buf);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        for (ssize_t i = 0; i < got; i++)
        {
            if (buf[i] == '\n') { take(line); line.clear(); }
            else line += buf[i];
        }
    }
    if (!line.empty()) take(line);
    close(fd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (group) *group = 0;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

// The tools, downloaded once: false and why when they could not be.
inline bool NativeGetTools(const std::string& appDir, std::string& why, std::atomic<pid_t>* group)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::string base = appDir + "/ds/builder", tar = base + "/tools-linux-download.tar.xz", unp = base + "/unpacked-linux";
    fs::create_directories(base, ec);
    fs::remove_all(unp, ec);
    auto log = [](const std::string& l) { fprintf(stderr, "[ds setup] %s\n", l.c_str()); };
    const std::vector<std::pair<std::string, std::string>> env = { { "FD_URL", kNativeLinuxToolsUrl }, { "FD_TAR", tar }, { "FD_UNP", unp } };
    int code = NativeRun("if command -v curl >/dev/null 2>&1; then curl -L --fail --silent --show-error -o \"$FD_TAR\" \"$FD_URL\";"
                         " else wget -q -O \"$FD_TAR\" \"$FD_URL\"; fi", env, base, log, group);
    if (code != 0) { fs::remove(tar, ec); why = "Couldn't download the tools. Check the internet connection and try again."; return false; }
    fs::create_directories(unp, ec);
    code = NativeRun("tar -xJf \"$FD_TAR\" -C \"$FD_UNP\"", env, base, log, group);
    fs::remove(tar, ec);
    if (code != 0) { fs::remove_all(unp, ec); why = "Couldn't unpack the tools."; return false; }
    // (the tools folder is the one holding linux-kit/zig/zig, wherever the archive put it)
    fs::path found;
    for (fs::recursive_directory_iterator it(unp, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename() == "zig" && it->path().parent_path().filename() == "zig" && it->path().parent_path().parent_path().filename() == "linux-kit")
        { found = it->path().parent_path().parent_path().parent_path(); break; }
    if (found.empty()) { fs::remove_all(unp, ec); why = "The tools download was not complete. Try again."; return false; }
    const std::string t = NativeToolsDir(appDir);
    fs::remove_all(t, ec);
    fs::rename(found, t, ec);
    fs::remove_all(unp, ec);
    if (ec) { why = "Couldn't put the tools in place."; return false; }
    { std::ofstream f(t + "/fulldex-tools.txt"); f << kNativeLinuxToolsUrl << "\n"; }
    return NativeHaveTools(appDir);
}

// Put On My Switch: the Switch kit in the tools folder (switch-kit, with its elf2nro), and the one it was downloaded as.
inline bool NativeHaveSwitchKit(const std::string& appDir)
{
    std::error_code ec;
    const std::string k = NativeToolsDir(appDir) + "/switch-kit";
    for (const char* f : { "/switch.ld", "/bin/elf2nro", "/lib/libnx.a", "/icon.jpg" })
        if (!std::filesystem::is_regular_file(k + f, ec)) return false;
    if (const char* e = getenv("FULLDEX_NATIVE_TOOLS")) if (*e) return true;
    std::ifstream f(k + "/fulldex-switchkit.txt");
    std::string got;
    std::getline(f, got);
    return got == kNativeLinuxSwitchKitUrl;
}
inline bool NativeGetSwitchKit(const std::string& appDir, std::string& why, std::atomic<pid_t>* group)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::string base = appDir + "/ds/builder", tar = base + "/switchkit-linux-download.tar.xz", unp = base + "/unpacked-switchkit";
    fs::create_directories(base, ec);
    fs::remove_all(unp, ec);
    auto log = [](const std::string& l) { fprintf(stderr, "[ds setup] %s\n", l.c_str()); };
    const std::vector<std::pair<std::string, std::string>> env = { { "FD_URL", kNativeLinuxSwitchKitUrl }, { "FD_TAR", tar }, { "FD_UNP", unp } };
    int code = NativeRun("if command -v curl >/dev/null 2>&1; then curl -L --fail --silent --show-error -o \"$FD_TAR\" \"$FD_URL\";"
                         " else wget -q -O \"$FD_TAR\" \"$FD_URL\"; fi", env, base, log, group);
    if (code != 0) { fs::remove(tar, ec); why = "Couldn't download the tools. Check the internet connection and try again."; return false; }
    fs::create_directories(unp, ec);
    code = NativeRun("tar -xJf \"$FD_TAR\" -C \"$FD_UNP\"", env, base, log, group);
    fs::remove(tar, ec);
    if (code != 0) { fs::remove_all(unp, ec); why = "Couldn't unpack the tools."; return false; }
    // (the kit is the folder holding switch.ld and bin/elf2nro, wherever the archive put it)
    fs::path found;
    for (fs::recursive_directory_iterator it(unp, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename() == "switch.ld" && fs::is_regular_file(it->path().parent_path() / "bin" / "elf2nro", ec)) { found = it->path().parent_path(); break; }
    if (found.empty()) { fs::remove_all(unp, ec); why = "The tools download was not complete. Try again."; return false; }
    const std::string k = NativeToolsDir(appDir) + "/switch-kit";
    fs::remove_all(k, ec);
    fs::create_directories(NativeToolsDir(appDir), ec);
    fs::rename(found, k, ec);
    fs::remove_all(unp, ec);
    if (ec) { why = "Couldn't put the tools in place."; return false; }
    { std::ofstream f(k + "/fulldex-switchkit.txt"); f << kNativeLinuxSwitchKitUrl << "\n"; }
    return NativeHaveSwitchKit(appDir);
}

// Put On My Switch: the Linux kit's zig as the builders' clang and ld.lld (its own headers for the Switch's freestanding C),
// the native Switch program built from the player's ROM, then copied to the card (or the folder) as the Windows batch files do.
#define FD_SWITCH_TOOLS_SH \
    "cd \"$FD_NTOOLS\" || { echo 'error: tools'; exit 1; }\n" \
    "K=\"$FD_NTOOLS/switch-kit\"; Z=\"$FD_NTOOLS/linux-kit/zig/zig\"; B=\"$FD_WORK/bin\"\n" \
    "[ -x \"$Z\" ] && [ -x \"$K/bin/elf2nro\" ] || { echo 'error: tools'; exit 1; }\n" \
    "mkdir -p \"$B\" && printf '#!/bin/sh\\nexec \"%s\" clang -resource-dir \"%s\" \"$@\"\\n' \"$Z\" \"$FD_NTOOLS/linux-kit/zig/lib\" > \"$B/clang\" &&\n" \
    "  printf '#!/bin/sh\\nexec \"%s\" ld.lld \"$@\"\\n' \"$Z\" > \"$B/ld.lld\" && chmod +x \"$B/clang\" \"$B/ld.lld\" || { echo 'error: tools'; exit 1; }\n" \
    "export ZIG_GLOBAL_CACHE_DIR=\"$FD_WORK/zig-cache\" PATH=\"$FD_NTOOLS/linux-kit/bin:$PATH\"\n" \
    "rm -f \"$FD_WORK/$FD_NAME.nro\"\n"
#define FD_SWITCH_COPY_SH \
    "[ -f \"$FD_WORK/$FD_NAME.nro\" ] || { echo 'error: build'; exit 1; }\n" \
    "echo 'step: copy'\n" \
    "mkdir -p \"$FD_OUT\" && cp -f \"$FD_WORK/$FD_NAME.nro\" \"$FD_OUT/$FD_NAME.nro\" && sync || { echo 'error: copy'; exit 1; }\n" \
    "if [ -f \"$FD_WORK/$FD_NAME.roms.txt\" ]; then cat \"$FD_WORK/$FD_NAME.roms.txt\" >> \"$FD_OUT/roms.txt\"; fi\n"
inline const char* kNativeBlackSwitchSh =
    FD_SWITCH_TOOLS_SH
    "python3 -u eidos/fulldex/native_build.py --rom \"$FD_GAME\" --work \"$FD_WORK\" --target switch --switch-kit \"$K\" \\\n"
    "  --wasm2c \"$FD_NTOOLS/linux-kit/bin/wasm2c\" --clang \"$B/clang\" --lld \"$B/ld.lld\" --elf2nro \"$K/bin/elf2nro\" --jobs \"$FD_JOBS\" \\\n"
    "  --out \"$FD_WORK/$FD_NAME.nro\" || exit 1\n"
    FD_SWITCH_COPY_SH
    "for d in gen aletheia module host-switch switch; do rm -rf \"$FD_WORK/$d\"; done\n"
    "echo done\n";
inline const char* kNativeHgssSwitchSh =
    FD_SWITCH_TOOLS_SH
    "python3 -u -I hgss/hgss_build.py --rom \"$FD_GAME\" --work \"$FD_WORK\" --kit \"$K\" --clang \"$B/clang\" --lld \"$B/ld.lld\" \\\n"
    "  --elf2nro \"$K/bin/elf2nro\" --jobs \"$FD_JOBS\" --out \"$FD_WORK/$FD_NAME.nro\" || exit 1\n"
    FD_SWITCH_COPY_SH
    "for d in tree pokeheartgold-pc obj_heartgold obj_soulsilver out; do rm -rf \"$FD_WORK/$d\"; done\n"
    "echo done\n";
inline const char* kNativePlatSwitchSh =
    FD_SWITCH_TOOLS_SH
    "python3 -u -I plat/plat_build.py --rom \"$FD_GAME\" --work \"$FD_WORK\" --kit \"$K\" --clang \"$B/clang\" --lld \"$B/ld.lld\" \\\n"
    "  --elf2nro \"$K/bin/elf2nro\" --jobs \"$FD_JOBS\" --out \"$FD_WORK/$FD_NAME.nro\" || exit 1\n"
    FD_SWITCH_COPY_SH
    "for d in tree obj out; do rm -rf \"$FD_WORK/$d\"; done\n"
    "echo done\n";

// Put On My Switch: a mounted card that looks like a Switch's SD card (where desktops and the Steam Deck mount removable
// media: /media/<user>/*, /run/media/<user>/*, /run/media/*, /media/*, /mnt/*), its name and room.
struct SdCard { std::string root, label; double freeGb = 0; };
inline std::vector<SdCard> FindSdCards()
{
    namespace fs = std::filesystem;
    std::vector<SdCard> out;
    std::vector<std::string> bases;
    const char* u = getenv("USER");
    if (u && *u) { bases.push_back(std::string("/media/") + u); bases.push_back(std::string("/run/media/") + u); }
    for (const char* b : { "/run/media", "/media", "/mnt" }) bases.push_back(b);
    if (const char* t = getenv("FULLDEX_TEST_SD_ROOT")) if (*t) bases.insert(bases.begin(), t);
    std::error_code ec;
    for (const std::string& b : bases)
        for (fs::directory_iterator it(b, ec), end; !ec && it != end; it.increment(ec))
        {
            std::error_code e2;
            const fs::path p = it->path();
            if (!fs::is_directory(p, e2)) continue;
            if (!fs::is_directory(p / "switch", e2) && !fs::is_directory(p / "atmosphere", e2) && !fs::is_directory(p / "Nintendo", e2)) continue;
            bool seen = false;
            for (const SdCard& c : out) seen |= fs::equivalent(c.root, p, e2);
            if (seen) continue;
            SdCard c;
            c.root = p.string();
            c.label = p.filename().string();
            struct statvfs sv {};
            if (statvfs(c.root.c_str(), &sv) == 0) c.freeGb = (double)sv.f_bavail * (double)sv.f_frsize / (1024.0 * 1024 * 1024);
            out.push_back(c);
        }
    return out;
}

// The builds, as the Windows batch files: the old program first removed, the builder, then the work folder's
// laid-out game and objects removed (its downloads kept for next time).
inline const char* kNativePlatPcSh =
    "cd \"$FD_NTOOLS\" && [ -f plat/plat_build_linux.py ] || { echo 'error: tools'; exit 1; }\n"
    "rm -f \"$FD_OUT/$FD_NAME\"\n"
    "python3 -u -I plat/plat_build_linux.py --rom \"$FD_GAME\" --work \"$FD_WORK\" --kit \"$FD_NTOOLS/linux-kit\" --jobs \"$FD_JOBS\" --out \"$FD_OUT/..\" || exit 1\n"
    "[ -x \"$FD_OUT/$FD_NAME\" ] || { echo 'error: build'; exit 1; }\n"
    "echo 'step: copy'\n"
    "for d in tree obj_linux out-linux; do rm -rf \"$FD_WORK/$d\"; done\n"
    "echo done\n";
inline const char* kNativeHgssPcSh =
    "cd \"$FD_NTOOLS\" && [ -f hgss/hgss_build_linux.py ] || { echo 'error: tools'; exit 1; }\n"
    "rm -f \"$FD_OUT/$FD_NAME\"\n"
    "python3 -u -I hgss/hgss_build_linux.py --rom \"$FD_GAME\" --work \"$FD_WORK\" --kit \"$FD_NTOOLS/linux-kit\" --jobs \"$FD_JOBS\" --out \"$FD_OUT/..\" || exit 1\n"
    "[ -x \"$FD_OUT/$FD_NAME\" ] || { echo 'error: build'; exit 1; }\n"
    "echo 'step: copy'\n"
    "for d in tree pokeheartgold-pc obj_linux_heartgold obj_linux_soulsilver out-linux; do rm -rf \"$FD_WORK/$d\"; done\n"
    "echo done\n";
inline const char* kNativeBlackPcSh =
    "cd \"$FD_NTOOLS\" && [ -f eidos/fulldex/native_build.py ] || { echo 'error: tools'; exit 1; }\n"
    "mkdir -p \"$FD_OUT\" && rm -f \"$FD_OUT/$FD_NAME\"\n"
    "python3 -u eidos/fulldex/native_build.py --rom \"$FD_GAME\" --work \"$FD_WORK\" --target linux --linux-kit \"$FD_NTOOLS/linux-kit/black\" \\\n"
    "  --jobs \"$FD_JOBS\" --out \"$FD_OUT/$FD_NAME\" || exit 1\n"
    "[ -x \"$FD_OUT/$FD_NAME\" ] || { echo 'error: build'; exit 1; }\n"
    "echo 'step: copy'\n"
    "for d in gen aletheia module linux; do rm -rf \"$FD_WORK/$d\"; done\n"
    "echo done\n";

struct SetupJob
{
    std::mutex m;
    LooseThread th;
    std::atomic<bool> running { false };
    bool open = false;   // the dialog shown (Keep Using FullDex hides it while it works)
    bool told = true;    // the one note at its end given
    int kind = 6;        // 6 Put On This PC; 4 Put On My Switch; 5 a 3DS game's HD Texture Pack (for playing here, as on Windows)
    int screen = 1;      // 0 where it goes (kind 4), 1 working, 2 done, 3 failed
    bool toFolder = false;              // (kind 4: saved in a folder, not on a card)
    std::string drive;                  // (kind 4: the card it goes on)
    std::vector<SdCard> cards;          // (kind 4: the cards found, looked for again every 2 seconds while screen 0 shows)
    std::chrono::steady_clock::time_point lastScan {};
    int step = 0;        // 0 tools, 1 the game's build, 2 the PC program, 3 tidying up
    bool needTools = false, stopped = false;
    int done = 0, total = 0; // (the build: the game's code compiled so far, of how many)
    std::string appDir, id, code, name, rom, out, error;
    std::chrono::steady_clock::time_point started {}, stepAt {};
    std::atomic<pid_t> group { 0 }; // (the process group working now, ended by Stop)
    TexPacks packs;       // (kind 5: HD texture packs dropped on the dialog, n3ds_texpacks.h)
    int packPictures = 0; // (kind 5: the packs' pictures put in so far)
    std::atomic<int> installed { -1 }; // (kind 5: the pictures of the pack the game has now, -1 while counted)
    bool removing = false; // (kind 5: taking the pack out, not adding)
};
inline SetupJob& SJ() { static SetupJob j; return j; }

inline void SetupStart(const std::string& drive, bool toFolder);
// A native DS game's menu: Put On This PC (kind 6). Opens the dialog where it stands and starts.
inline void SetupOpen(const std::string& appDir, const Launcher::Game& g, int kind)
{
    SetupJob& j = SJ();
    std::lock_guard<std::mutex> l(j.m);
    j.open = true;
    if (j.running) return; // (working on one already: shown as it goes)
    j.kind = kind;
    j.screen = 1;
    j.appDir = appDir;
    j.id = IdOf(g);
    j.code = g.code;
    j.name = SetupName(g.name);
    j.rom = g.rom;
    j.error.clear();
    if (kind == 4)
    {
        j.screen = 0;
        j.cards = FindSdCards();
        j.lastScan = std::chrono::steady_clock::now();
    }
    if (kind == 5)
    {
        // (kind 5: the game's own data folder, where the engine reads its pack, hd.rs; what is in it counted on a thread)
        j.screen = 0;
        j.packs.clear();
        j.out = g.folder + "/data/hd-textures";
        j.installed = -1;
        const std::string dir = j.out;
        RunInBackground([dir]() { int n = 0; unsigned long long b = 0; TexFolderScan(dir, n, b, nullptr); SJ().installed = n; });
    }
}
inline void SetupOpenAndGo(const std::string& appDir, const Launcher::Game& g, int kind)
{
    SetupOpen(appDir, g, kind);
    if (kind != 5 && kind != 4 && !SJ().running) SetupStart("", false);
}
inline bool SetupOpenNow() { return SJ().open; }

inline void SetupStart(const std::string& drive, bool toFolder)
{
    SetupJob& j = SJ();
    if (j.running) return;
    if (j.th.joinable()) j.th.join();
    {
        std::lock_guard<std::mutex> l(j.m);
        j.screen = 1;
        j.step = 0;
        j.error.clear();
        j.done = j.total = 0;
        j.told = false;
        j.stopped = false;
        j.needTools = !NativeHaveTools(j.appDir) || (j.kind == 4 && !NativeHaveSwitchKit(j.appDir));
        if (j.kind == 4) { j.drive = drive; j.toFolder = toFolder; }
        j.out = j.kind != 4 ? NativePcDir(j.appDir, j.code)
              : j.toFolder ? j.appDir + "/ds/for-switch/" + NativeFolder(j.code) : j.drive + "/switch/" + NativeFolder(j.code);
        j.started = j.stepAt = std::chrono::steady_clock::now();
    }
    j.running = true;
    j.th = std::thread([]() {
        SetupJob& j = SJ();
        std::string appDir, code, rom, out, name;
        bool needTools, sw;
        {
            std::lock_guard<std::mutex> l(j.m);
            appDir = j.appDir; code = j.code; rom = j.rom; out = j.out; name = j.name; needTools = j.needTools; sw = j.kind == 4;
        }
        auto fail = [&](const std::string& why) { std::lock_guard<std::mutex> l(j.m); if (j.error.empty()) j.error = why; };
        auto step = [&](int s) { std::lock_guard<std::mutex> l(j.m); j.step = s; j.stepAt = std::chrono::steady_clock::now(); };
        auto stopped = [&]() { std::lock_guard<std::mutex> l(j.m); return j.stopped; };
        namespace fs = std::filesystem;
        std::error_code ec;
        std::string why;
        if (needTools && !NativeHaveTools(appDir) && !NativeGetTools(appDir, why, &j.group)) fail(stopped() ? "Stopped. Nothing was finished." : why);
        if (sw && j.error.empty() && !NativeHaveSwitchKit(appDir) && !NativeGetSwitchKit(appDir, why, &j.group)) fail(stopped() ? "Stopped. Nothing was finished." : why);
        if (j.error.empty())
        {
            // (room for the build here: HeartGold, SoulSilver and Platinum about 1 GB, Black and White about 4 GB the first time)
            struct statvfs sv {};
            if (!sw) fs::create_directories(out, ec);
            if (statvfs(appDir.c_str(), &sv) == 0)
            {
                const bool decomp = NativeIsHgss(code) || NativeIsPlat(code);
                const bool cached = decomp ? fs::is_directory(NativeWorkDir(appDir, code), ec) : fs::is_directory(NativeWorkDir(appDir, code) + "/cache/wasm", ec);
                const double needGb = decomp ? (cached ? 1.0 : 1.5) : cached ? 2.0 : 4.5;
                const double haveGb = (double)sv.f_bavail * (double)sv.f_frsize / (1024.0 * 1024 * 1024);
                if (haveGb < needGb)
                {
                    char t[160];
                    snprintf(t, sizeof t, "Not enough space: it needs %.1f GB free and there is %.1f GB.", needGb, haveGb);
                    fail(t);
                }
            }
            // (kind 4: the card needs room for the program, under 100 MB)
            if (sw && j.error.empty())
            {
                const std::string where = fs::path(out).parent_path().string();
                fs::create_directories(where, ec);
                struct statvfs cv {};
                if (statvfs(where.c_str(), &cv) != 0) fail("Couldn't write to the SD card. Is it still in this PC?");
                else if ((double)cv.f_bavail * (double)cv.f_frsize < 0.1 * 1024 * 1024 * 1024) fail("Not enough space: it needs 0.1 GB free and there is less.");
            }
        }
        if (j.error.empty())
        {
            const long cpus = sysconf(_SC_NPROCESSORS_ONLN);
            const std::vector<std::pair<std::string, std::string>> env = {
                { "FD_NTOOLS", NativeToolsDir(appDir) }, { "FD_WORK", NativeWorkDir(appDir, code) }, { "FD_GAME", rom },
                { "FD_OUT", out }, { "FD_NAME", NativeFolder(code) }, { "FD_JOBS", std::to_string(cpus > 0 ? cpus : 2) } };
            fs::create_directories(NativeWorkDir(appDir, code), ec);
            step(1);
            const int rc = NativeRun(sw ? (NativeIsHgss(code) ? kNativeHgssSwitchSh : NativeIsPlat(code) ? kNativePlatSwitchSh : kNativeBlackSwitchSh)
                                        : NativeIsHgss(code) ? kNativeHgssPcSh : NativeIsPlat(code) ? kNativePlatPcSh : kNativeBlackPcSh, env, appDir,
                [&](const std::string& l) {
                    fprintf(stderr, "[ds setup] %s\n", l.c_str());
                    int a = 0, b = 0;
                    if ((sscanf(l.c_str(), "compiled %d of %d", &a, &b) == 2 || sscanf(l.c_str(), "built %d of %d", &a, &b) == 2) && b > 0) { std::lock_guard<std::mutex> lk(j.m); j.done = a; j.total = b; }
                    if (l == "step: host" || l == "step: link") { step(2); std::lock_guard<std::mutex> lk(j.m); j.done = j.total = 0; }
                    else if (l == "step: copy") step(3);
                    else if (l.rfind("error: ", 0) == 0)
                    {
                        const std::string e = l.substr(7);
                        fail(e.rfind("this ROM", 0) == 0 || e.rfind("no ROM", 0) == 0 ? "This ROM can't be used: it needs a clean, unmodified dump of " + name + "."
                             : e == "tools" ? "The tools are missing. Try again to download them."
                             : e == "copy" ? "Couldn't write to the SD card. Is it still in this PC?"
                             : "Building it didn't work. Try again; if it fails again, please report it with this PC's log.");
                    }
                }, &j.group);
            if (stopped()) fail("Stopped. Nothing was finished.");
            if (rc != 0) fail("Building it didn't work. Try again; if it fails again, please report it with this PC's log.");
        }
        {
            std::lock_guard<std::mutex> l(j.m);
            j.screen = j.error.empty() ? 2 : 3;
        }
        j.running = false;
    });
}

// Put On This PC, once built: the game's Linux program, when the player's ROM holds the code it was made from
// (FNV-1a over ARM9, ARM7, the overlay tables and every overlay, as on Windows and the Switch), from the clean
// games or the ROMs the builder checked (<program>.roms.txt beside it). "" otherwise: the emulator plays it.
inline uint64_t NativePcFingerprint(const std::string& rom)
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
inline std::string NativePcProgram(const std::string& appDir, const Launcher::Game& g)
{
    if (!Launcher::NativeDsBuildable(g)) return "";
    const std::string dir = NativePcDir(appDir, g.code), name = NativeFolder(g.code), exe = dir + "/" + name;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(exe, ec) || access(exe.c_str(), X_OK) != 0) return "";
    const uint64_t fp = NativePcFingerprint(g.rom);
    fprintf(stderr, "[native] %s: code fingerprint %016llx\n", g.rom.c_str(), (unsigned long long)fp);
    if (!fp) return "";
    // (the clean games, as the Switch's and Windows' lists: Platinum's two printings and Renegade Platinum 1.3.0,
    // HeartGold, SoulSilver, Black, White)
    static const uint64_t known[] = { 0x6dc8045b90a8107bull, 0x43ded1ef0c4e2011ull, 0xc98477d767ebadb1ull, 0xa5f1e66c24f9bae2ull,
                                      0x91f66e58cc459dfaull, 0x4277fdeb1e4b5b4bull, 0x9c42252467ff2ec7ull };
    const std::string c = g.code.substr(0, 3);
    const int first = c == "CPU" ? 0 : c == "IPK" ? 3 : c == "IPG" ? 4 : c == "IRB" ? 5 : 6, count = c == "CPU" ? 3 : 1;
    for (int i = first; i < first + count; i++)
        if (fp == known[i]) return exe;
    for (const std::string& l : { dir + "/" + name + ".roms.txt", dir + "/roms.txt" })
        if (FILE* rf = fopen(l.c_str(), "r"))
        {
            char line[128], cc[16];
            unsigned long long v = 0;
            while (fgets(line, sizeof line, rf))
                if (sscanf(line, "%15s %llx", cc, &v) == 2 && v == fp) { fclose(rf); return exe; }
            fclose(rf);
        }
    return "";
}
// Plays it: the program started in its own folder (its settings there) with FullDex's ROM, save and language, what
// it prints in native.log beside it, FullDex waiting until it ends. false when it could not be started (the
// emulator plays it then).
inline bool NativePcPlay(const std::string& exe, const Launcher::Game& g, const std::string& save, const char* lang, const std::string& title)
{
    const std::string dir = std::filesystem::path(exe).parent_path().string(), logPath = dir + "/native.log";
    const std::vector<std::string> env = NativeEnv({ { "FULLDEX_ROM", g.rom }, { "FULLDEX_SAVE", save }, { "FULLDEX_LANG", lang }, { "FULLDEX_TITLE", title } });
    std::vector<char*> envp;
    for (const std::string& e : env) envp.push_back(const_cast<char*>(e.c_str()));
    envp.push_back(nullptr);
    int ex[2]; // (exec's errno back to here when it fails; closed by a successful exec)
    if (pipe2(ex, O_CLOEXEC) != 0) return false;
    const pid_t pid = fork();
    if (pid == 0)
    {
        close(ex[0]);
        const int logFd = open(logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (logFd >= 0) { dup2(logFd, 1); dup2(logFd, 2); close(logFd); }
        const int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) { dup2(nul, 0); close(nul); }
        int err = 0;
        if (chdir(dir.c_str()) == 0) execle(exe.c_str(), exe.c_str(), (char*)nullptr, envp.data());
        err = errno;
        (void)!write(ex[1], &err, sizeof err);
        _exit(127);
    }
    close(ex[1]);
    if (pid < 0) { close(ex[0]); fprintf(stderr, "[native] %s: could not start %s\n", g.name.c_str(), exe.c_str()); return false; }
    int err = 0;
    ssize_t got;
    while ((got = read(ex[0], &err, sizeof err)) < 0 && errno == EINTR) {}
    close(ex[0]);
    int st = 0;
    if (got > 0)
    {
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        fprintf(stderr, "[native] %s: could not start %s (%s)\n", g.name.c_str(), exe.c_str(), strerror(err));
        return false;
    }
    fprintf(stderr, "[native] %s: playing with %s\n", g.name.c_str(), exe.c_str());
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    fprintf(stderr, "[native] %s ended (%d)\n", g.name.c_str(), WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    return true;
}

// The note once, when it ends with the dialog hidden (Keep Using FullDex). "" otherwise.
inline std::string SetupNote()
{
    SetupJob& j = SJ();
    std::lock_guard<std::mutex> l(j.m);
    if (j.told || j.running || j.open || j.kind == 5) return "";
    j.told = true;
    std::string n = j.name;
    for (char& ch : n) ch = (char)toupper((unsigned char)ch);
    if (j.screen == 3) return "COULDN'T FINISH " + n + ": CHOOSE IT AGAIN IN THE GAME'S OPTIONS";
    if (j.kind == 4) return n + " IS READY FOR YOUR SWITCH";
    return n + " IS READY ON THIS PC";
}
inline std::string SetupBusyNote()
{
    SetupJob& j = SJ();
    std::lock_guard<std::mutex> l(j.m);
    if (!j.running || j.open || j.kind == 5) return "";
    std::string n = j.name;
    for (char& ch : n) ch = (char)toupper((unsigned char)ch);
    if (j.kind == 4) return "PUTTING " + n + " ON YOUR SWITCH: THE GAME'S OPTIONS SHOW HOW IT IS GOING";
    return "MAKING " + n + " FOR THIS PC: THE GAME'S OPTIONS SHOW HOW IT IS GOING";
}
// A folder or archive dropped on FullDex's window while a 3DS game's HD Texture Pack dialog is open: a pack for it,
// checked on a thread (how many pictures). False: not one for the dialog (the window takes it as a ROM).
inline bool SetupDrop(const std::string& path)
{
    SetupJob& j = SJ();
    std::shared_ptr<TexPack> p;
    {
        std::lock_guard<std::mutex> l(j.m);
        if (!j.open || j.kind != 5 || j.screen != 0) return false;
        std::error_code ec;
        if (!std::filesystem::is_directory(W(path), ec) && !IsTexArchive(path)) return false;
        for (const auto& o : j.packs) if (o->path == path) return true; // (dropped again)
        p = std::make_shared<TexPack>();
        p->path = path;
        p->name = TexPackName(path);
        for (const auto& o : j.packs) if (o->name == p->name) p->name += " (" + std::to_string(j.packs.size() + 1) + ")";
        j.packs.push_back(p);
    }
    RunInBackground([p]() { TexCheck(p); });
    return true;
}

// Kind 5: the packs dropped on the dialog put in the game's data folder (or the pack it has taken out), on a thread.
inline void SetupTexStart(bool remove)
{
    SetupJob& j = SJ();
    if (j.running) return;
    if (j.th.joinable()) j.th.join();
    {
        std::lock_guard<std::mutex> l(j.m);
        j.screen = 1;
        j.removing = remove;
        j.error.clear();
        j.packPictures = 0;
        j.told = true; // (no note at its end: its dialog shows how it went)
        for (auto& p : j.packs) p->added = false;
        j.started = j.stepAt = std::chrono::steady_clock::now();
    }
    j.running = true;
    j.th = std::thread([remove]() {
        SetupJob& j = SJ();
        std::string dest;
        { std::lock_guard<std::mutex> l(j.m); dest = j.out; }
        namespace fs = std::filesystem;
        std::error_code ec;
        if (remove)
        {
            fs::remove_all(W(dest), ec);
            fprintf(stderr, "[3ds setup] HD texture pack taken out of %s: %s\n", dest.c_str(), ec ? ec.message().c_str() : "done");
            if (ec) { std::lock_guard<std::mutex> l(j.m); j.error = "Couldn't remove the HD texture pack. Is the game still open?"; }
        }
        else
        {
            for (;;)
            {
                std::shared_ptr<TexPack> next;
                int before = 0;
                {
                    std::lock_guard<std::mutex> l(j.m);
                    for (auto& p : j.packs) if (!p->added && p->pictures != 0) { next = p; break; }
                    before = j.packPictures;
                }
                if (!next) break;
                while (next->pictures < 0) std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if (next->pictures == 0) { std::lock_guard<std::mutex> l(j.m); next->added = true; continue; }
                const auto t0 = std::chrono::steady_clock::now();
                const bool ok = TexCopy(*next, dest, [&](int n) { std::lock_guard<std::mutex> l(j.m); j.packPictures = before + n; }, nullptr);
                fprintf(stderr, "[3ds setup] texture pack %s for playing here: %s in %.1f s\n", next->name.c_str(), ok ? "added" : "FAILED",
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
                std::lock_guard<std::mutex> l(j.m);
                next->added = true;
                if (!ok) { j.error = "Couldn't add the HD texture pack. Is there room for it?"; break; }
            }
        }
        int n = 0; unsigned long long b = 0;
        TexFolderScan(dest, n, b, nullptr);
        j.installed = n;
        {
            std::lock_guard<std::mutex> l(j.m);
            if (!remove) j.packs.erase(std::remove_if(j.packs.begin(), j.packs.end(), [](const std::shared_ptr<TexPack>& p) { return p->added; }), j.packs.end());
            j.screen = j.error.empty() ? 2 : 3;
        }
        j.running = false;
    });
}

// Kind 5's dialog (j.m held), with Windows' words: what an HD texture pack is, the pack the game has and the ones dropped.
inline void SetupTexFill(Launcher::GlassFocus& F, Launcher::SetupView& v, const SetupJob& j)
{
    const std::string n = j.name;
    const int have = j.installed;
    const std::string off = "  Turn it off at any time in the game's menu: 3DS, HD textures.";
    auto packRows = [&]() {
        for (const auto& p : j.packs)
        {
            const int c = p->pictures;
            v.list.push_back({ c < 0 ? "HD texture pack " + p->name + ": checking it"
                               : c == 0 ? "HD texture pack " + p->name + ": no pictures in it"
                               : "HD texture pack " + p->name + ": " + std::to_string(c) + " pictures", c < 0 ? 1 : c == 0 ? 0 : 2 });
        }
    };
    if (j.screen == 0)
    {
        bool dropped = !j.packs.empty(), ready = false;
        for (const auto& p : j.packs) ready |= p->pictures > 0;
        F.dTitle = "HD Texture Pack For " + n;
        F.dMsg = "An HD texture pack swaps the game's textures for sharper ones made by fans.  It is optional: " + n + " plays as normal without one."
                 "  To add one, drag the pack's folder or zip file onto this window." + (have > 0 ? off : std::string());
        v.list.push_back({ have < 0 ? std::string("Looking for an installed pack") : have == 0 ? std::string("No HD texture pack installed") : "Installed: " + std::to_string(have) + " pictures", have < 0 ? 1 : have == 0 ? 0 : 2 });
        packRows();
        if (ready) { F.dItems.push_back("Add The Pack"); F.dPaths.push_back("#texadd"); }
        if (have > 0) { F.dItems.push_back("Remove The Installed Pack"); F.dPaths.push_back("#texremove"); }
        if (dropped) { F.dItems.push_back("Clear The Dropped Packs"); F.dPaths.push_back("#nopacks"); }
        F.dItems.push_back("Close"); F.dPaths.push_back("#close");
        return;
    }
    if (j.screen == 1)
    {
        F.dTitle = j.removing ? "Removing The HD Texture Pack" : "Adding The HD Texture Pack";
        F.dMsg = "A big pack takes a minute or two.";
        if (!j.removing)
        {
            int all = 0;
            for (const auto& p : j.packs) if (p->pictures > 0) all += p->pictures;
            packRows();
            v.progress = all > 0 ? std::min(0.99f, (float)j.packPictures / all) : 0.f;
            v.under = std::to_string(j.packPictures) + " of " + std::to_string(all) + " pictures";
        }
        F.dItems = { "Keep Using FullDex" }; F.dPaths = { "#hide" };
        return;
    }
    if (j.screen == 2)
    {
        if (j.removing) { F.dTitle = "HD Texture Pack Removed"; F.dMsg = n + " plays with its own textures again."; }
        else { F.dTitle = n + " Has Its HD Textures"; F.dMsg = "Added " + std::to_string(j.packPictures) + " pictures. You see them the next time you play " + n + "." + off; }
        F.dItems = { "Done" }; F.dPaths = { "#close" };
        return;
    }
    F.dTitle = "Couldn't Finish";
    F.dMsg = j.error;
    F.dItems = { "Try Again", "Close" };
    F.dPaths = { "#again", "#close" };
}

// The dialog, as Windows' kind 6: building (with how far it is), ready, or couldn't finish.
inline void SetupFill(Launcher::GlassFocus& F)
{
    SetupJob& j = SJ();
    std::lock_guard<std::mutex> l(j.m);
    Launcher::SetupView& v = Launcher::SetupShown();
    v = Launcher::SetupView();
    F.dItems.clear();
    F.dPaths.clear();
    if (j.kind == 5) { SetupTexFill(F, v, j); return; }
    const std::string n = j.name;
    const bool sw = j.kind == 4;
    v.steps = sw ? std::vector<std::string> { "Pick Where It Goes", "Build", "Done" } : std::vector<std::string> { "Build", "Done" };
    if (sw && j.screen == 0)
    {
        // (Windows' words; the cards looked for again every 2 seconds, so one put in shows up)
        if (std::chrono::steady_clock::now() - j.lastScan > std::chrono::seconds(2))
        {
            j.cards = FindSdCards();
            j.lastScan = std::chrono::steady_clock::now();
        }
        v.step = 0;
        F.dTitle = "Put " + n + " On Your Switch";
        F.dMsg = "Take the SD card out of your Switch and put it in this PC: FullDex makes " + n + " a native Switch game from your own ROM and puts it on the card. It takes about 10 minutes."
                 + std::string(!NativeHaveTools(j.appDir) ? "  The first time, FullDex also downloads the tools it needs (about 800 MB)."
                               : !NativeHaveSwitchKit(j.appDir) ? "  The first time, FullDex also downloads the Switch tools (about 35 MB)." : "")
                 + (j.cards.empty() ? "  No SD card found yet: put it in and it shows up here." : "");
        for (const SdCard& c : j.cards)
        {
            F.dItems.push_back("SD Card (" + c.label + ")");
            F.dPaths.push_back("#card:" + c.root);
        }
        F.dItems.push_back("Save To A Folder Instead"); F.dPaths.push_back("#folder");
        F.dItems.push_back("Cancel"); F.dPaths.push_back("#close");
        return;
    }
    if (j.screen == 1)
    {
        v.step = sw ? 1 : 0;
        F.dTitle = sw ? "Building " + n + " For Your Switch" : "Building " + n + " For This PC";
        F.dMsg = sw && !j.toFolder ? "Leave the SD card in. You can keep using FullDex: the game's options show how it is going."
                                   : "You can keep using FullDex: the game's options show how it is going.";
        auto row = [&](const std::string& t, int s) { v.list.push_back({ t, j.step > s ? 2 : j.step == s ? 1 : 0 }); };
        if (j.needTools) row(sw ? "Getting the Switch tools (once)" : "Getting the tools (once)", 0);
        row("Building the game from your ROM", 1);
        if (sw)
        {
            row("Making the Switch program", 2);
            row(j.toFolder ? "Saving it in a folder" : "Copying it to the SD card (" + std::filesystem::path(j.drive).filename().string() + ")", 3); // (its name, as Windows' "E:")
        }
        else row("Making the PC program", 2);
        // (how far: each step's usual minutes, the one under way by its time so far)
        const bool decomp = NativeIsHgss(j.code) || NativeIsPlat(j.code);
        double est[4] = { j.needTools ? 2.0 : 0.0, decomp ? 2.5 : (j.needTools ? 7.0 : 5.0), decomp ? 0.3 : 2.5, 0.1 };
        double total = 0, doneMin = 0;
        for (int s = 0; s < 4; s++) total += est[s];
        for (int s = 0; s < j.step && s < 4; s++) doneMin += est[s];
        const double inStep = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.stepAt).count() / 60.0;
        // (the game's build counts only its longest part, its last two thirds; the PC program's count is all of it)
        if (j.step == 1 && j.total > 0) doneMin += est[1] * std::max(std::min(inStep / est[1], 0.33), std::min(0.97, 0.33 + 0.64 * j.done / j.total));
        else if (j.step == 2 && j.total > 0) doneMin += est[2] * std::min(0.97, (double)j.done / j.total);
        else if (j.step < 4) doneMin += std::min(inStep, est[j.step] * 0.95);
        v.progress = total > 0 ? (float)std::min(0.99, doneMin / total) : 0.f;
        const int left = std::max(1, (int)std::lround(total - doneMin));
        v.under = left <= 1 ? "About a minute left" : "About " + std::to_string(left) + " minutes left";
        F.dItems = { "Keep Using FullDex", "Stop" };
        F.dPaths = { "#hide", "#stop" };
        return;
    }
    if (j.screen == 2 && sw)
    {
        v.step = 2;
        if (!j.toFolder)
        {
            F.dTitle = n + " Is On Your SD Card";
            F.dMsg = "Now, on your Switch: put the SD card back in, open FullDex and play " + n + " as usual: it now runs as a native Switch game.";
            F.dItems = { "Done" }; F.dPaths = { "#close" };
        }
        else
        {
            F.dTitle = n + " Is Ready For Your Switch";
            F.dMsg = "Copy the folder " + NativeFolder(j.code) + " into /switch/ on your Switch's SD card.  Then open FullDex on your Switch and play " + n + " as usual: it now runs as a native Switch game.";
            F.dItems = { "Open The Folder", "Done" }; F.dPaths = { "#open", "#close" };
        }
        return;
    }
    if (j.screen == 2)
    {
        v.step = 1;
        F.dTitle = n + " Is Ready On This PC";
        F.dMsg = "Play " + n + " as usual: it now runs as a native PC game.";
        F.dItems = { "Done" }; F.dPaths = { "#close" };
        return;
    }
    F.dTitle = "Couldn't Finish";
    F.dMsg = j.error + (sw && !j.toFolder ? "  Nothing else on your SD card was changed." : "");
    F.dItems = { "Try Again", "Close" };
    F.dPaths = { "#again", "#close" };
}

// A row chosen in the dialog: true while it stays open.
inline bool SetupPick(const std::string& pick)
{
    SetupJob& j = SJ();
    if (pick.rfind("#card:", 0) == 0) { SetupStart(pick.substr(6), false); return true; }
    if (pick == "#folder") { SetupStart("", true); return true; }
    if (pick == "#open")
    {
        // (the folder it was saved in, in the desktop's file manager)
        std::string dir;
        { std::lock_guard<std::mutex> l(j.m); dir = std::filesystem::path(j.out).parent_path().string(); }
        RunInBackground([dir]() { NativeRun("xdg-open \"$FD_DIR\" >/dev/null 2>&1", { { "FD_DIR", dir } }, "", [](const std::string&) {}); });
        return true;
    }
    if (pick == "#hide") { std::lock_guard<std::mutex> l(j.m); j.open = false; return false; }
    if (pick == "#stop")
    {
        // (the build stopped: every process it started ended with it)
        std::lock_guard<std::mutex> l(j.m);
        if (j.running)
        {
            j.stopped = true;
            j.error = "Stopped. Nothing was finished.";
            if (const pid_t g = j.group) kill(-g, SIGKILL);
        }
        j.open = false;
        j.told = true;
        return false;
    }
    if (pick == "#texadd") { SetupTexStart(false); return true; }
    if (pick == "#texremove") { SetupTexStart(true); return true; }
    if (pick == "#nopacks") { std::lock_guard<std::mutex> l(j.m); if (!j.running) j.packs.clear(); return true; }
    if (pick == "#again" && j.kind == 5) { std::lock_guard<std::mutex> l(j.m); j.screen = 0; j.error.clear(); return true; }
    if (pick == "#again" && j.kind == 4) { std::lock_guard<std::mutex> l(j.m); j.screen = 0; j.error.clear(); return true; }
    if (pick == "#again")
    {
        {
            std::lock_guard<std::mutex> l(j.m);
            j.screen = 1;
            j.error.clear();
        }
        SetupStart("", false);
        return true;
    }
    std::lock_guard<std::mutex> l(j.m);
    j.open = false;
    if (!j.running) j.told = true;
    return false;
}
