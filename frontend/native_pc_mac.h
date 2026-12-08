// Put On This Mac: Pokemon Black's or White's code built on this Mac from the player's ROM, as Put On This PC does it
// on Windows (n3ds_setup.h kind 6) and Linux, with the same dialog (the launcher's dialog 21). The game then plays
// inside FullDex, whose program holds eidos's host (the native DS kit: SSR_MAC_NATIVE_DS, frontend/native_ios.h):
// the build makes ds/native/<fulldex-native-game>/<it>.bundle, linked against FullDex's own program, with
// <it>.roms.txt beside it (the ROMs it was made from). The Mac Native Builder (FullDex-Native-Builder-<v>-mac.tar.xz:
// eidos, CMake and Ninja) is downloaded once into ds/builder/tools-mac; the rest of what the build needs (the
// WebAssembly compilers, wasm2c, SDL3's headers) eidos's own scripts download into the work folder. The C compiler,
// Python and git are Apple's Command Line Tools, which macOS offers to install the first time (xcode-select).
// Included by n3ds.h (a Mac with the kit), inside namespace N3ds.
#pragma once
// (its system headers are included by n3ds.h, before namespace N3ds)

inline const char* kNativeMacToolsUrl = "https://github.com/mamesj/fulldex/releases/download/fulldex-native-builder-1.9.1/FullDex-Native-Builder-1.9.1-mac.tar.xz";

// (as n3ds_setup.h: one game library per game, whatever the ROM's language)
inline std::string NativeFolder(const std::string& code)
{
    const std::string c = code.substr(0, 3);
    return c == "IPK" ? "fulldex-native-heartgold" : c == "IPG" ? "fulldex-native-soulsilver" : c == "CPU" ? "fulldex-native-platinum" : c == "IRA" ? "fulldex-native-white" : "fulldex-native-black";
}

// The Mac Native Builder's tools: downloaded once, again when FullDex names a newer download; FULLDEX_NATIVE_TOOLS
// names a folder to use instead (the tar.xz unpacked by hand).
inline std::string NativeToolsDir(const std::string& appDir)
{
    if (const char* t = getenv("FULLDEX_NATIVE_TOOLS")) if (*t) return t;
    return appDir + "/ds/builder/tools-mac";
}
inline std::string NativeWorkDir(const std::string& appDir, const std::string&) { return appDir + "/ds/builder/work"; }
inline std::string NativePcDir(const std::string& appDir, const std::string& code) { return appDir + "/ds/native/" + NativeFolder(code); }
inline bool NativeHaveTools(const std::string& appDir)
{
    std::error_code ec;
    const std::string t = NativeToolsDir(appDir);
    for (const char* f : { "/eidos/fulldex/native_build.py", "/bin/cmake", "/bin/ninja" })
        if (!std::filesystem::exists(t + f, ec)) return false;
    if (const char* e = getenv("FULLDEX_NATIVE_TOOLS")) if (*e) return true;
    std::ifstream f(t + "/fulldex-tools.txt");
    std::string got;
    std::getline(f, got);
    return got == kNativeMacToolsUrl;
}
// Apple's Command Line Tools (clang, Python 3, git): there, or macOS asked to install them (false).
inline bool NativeHaveCompiler()
{
    std::error_code ec;
    if (std::filesystem::exists("/Library/Developer/CommandLineTools/usr/bin/clang", ec)) return true;
    // (Xcode itself has them too: xcode-select names the one in use)
    if (FILE* p = popen("/usr/bin/xcode-select -p 2>/dev/null", "r"))
    {
        char dir[1024] = {};
        const bool got = fgets(dir, sizeof dir, p) != nullptr;
        pclose(p);
        std::string d = got ? dir : "";
        while (!d.empty() && (d.back() == '\n' || d.back() == '\r')) d.pop_back();
        if (!d.empty() && std::filesystem::exists(d + "/usr/bin/clang", ec)) return true;
    }
    // (macOS's own window offering them; the player installs them and chooses Put On This Mac again)
    if (system("/usr/bin/xcode-select --install >/dev/null 2>&1") != 0) {}
    return false;
}
// FullDex's own program, which the game's code is linked against (it holds eidos's host).
inline std::string NativeLoader()
{
    char path[PATH_MAX] = {};
    uint32_t size = sizeof path;
    if (_NSGetExecutablePath(path, &size) != 0) return "";
    char real[PATH_MAX] = {};
    return realpath(path, real) ? std::string(real) : std::string(path);
}

// The environment for what FullDex starts: its own, with these added. Made before fork: the child of a fork may
// only exec. (Apple's tools first in PATH, then the system's.)
inline std::vector<std::string> NativeEnv(const std::vector<std::pair<std::string, std::string>>& add)
{
    std::vector<std::string> env;
    for (char** e = environ; e && *e; e++)
    {
        const std::string s = *e, name = s.substr(0, s.find('='));
        if (name == "DYLD_LIBRARY_PATH" || name == "DYLD_INSERT_LIBRARIES" || name == "PYTHONHOME" || name == "PYTHONPATH") continue;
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
    const std::string base = appDir + "/ds/builder", tar = base + "/tools-mac-download.tar.xz", unp = base + "/unpacked-mac";
    fs::create_directories(base, ec);
    fs::remove_all(unp, ec);
    auto log = [](const std::string& l) { fprintf(stderr, "[ds setup] %s\n", l.c_str()); };
    const std::vector<std::pair<std::string, std::string>> env = { { "FD_URL", kNativeMacToolsUrl }, { "FD_TAR", tar }, { "FD_UNP", unp } };
    int code = NativeRun("/usr/bin/curl -L --fail --silent --show-error -o \"$FD_TAR\" \"$FD_URL\"", env, base, log, group);
    if (code != 0) { fs::remove(tar, ec); why = "Couldn't download the tools. Check the internet connection and try again."; return false; }
    fs::create_directories(unp, ec);
    code = NativeRun("/usr/bin/tar -xJf \"$FD_TAR\" -C \"$FD_UNP\" && /usr/bin/xattr -dr com.apple.quarantine \"$FD_UNP\" 2>/dev/null; true", env, base, log, group);
    fs::remove(tar, ec);
    if (code != 0) { fs::remove_all(unp, ec); why = "Couldn't unpack the tools."; return false; }
    // (the tools folder is the one holding eidos/fulldex/native_build.py, wherever the archive put it)
    fs::path found;
    for (fs::recursive_directory_iterator it(unp, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename() == "native_build.py" && it->path().parent_path().filename() == "fulldex" && it->path().parent_path().parent_path().filename() == "eidos")
        { found = it->path().parent_path().parent_path().parent_path(); break; }
    if (found.empty()) { fs::remove_all(unp, ec); why = "The tools download was not complete. Try again."; return false; }
    const std::string t = NativeToolsDir(appDir);
    fs::remove_all(t, ec);
    fs::rename(found, t, ec);
    fs::remove_all(unp, ec);
    if (ec) { why = "Couldn't put the tools in place."; return false; }
    { std::ofstream f(t + "/fulldex-tools.txt"); f << kNativeMacToolsUrl << "\n"; }
    return NativeHaveTools(appDir);
}

// The build, as the Windows batch file: the old library first removed, the builder, then the work folder's generated
// game code and objects removed (its downloads kept for next time).
inline const char* kNativeBlackMacSh =
    "cd \"$FD_NTOOLS\" && [ -f eidos/fulldex/native_build.py ] || { echo 'error: tools'; exit 1; }\n"
    "export PATH=\"$FD_NTOOLS/bin:/Library/Developer/CommandLineTools/usr/bin:/usr/bin:/bin:/usr/sbin:/sbin:$PATH\"\n"
    "mkdir -p \"$FD_OUT\" && rm -rf \"$FD_OUT/$FD_NAME.bundle\"\n"
    "/usr/bin/python3 -u eidos/fulldex/native_build.py --rom \"$FD_GAME\" --work \"$FD_WORK\" --target mac \\\n"
    "  --bundle-loader \"$FD_LOADER\" --jobs \"$FD_JOBS\" --out \"$FD_OUT/$FD_NAME.bundle\" || exit 1\n"
    "[ -f \"$FD_OUT/$FD_NAME.bundle\" ] || { echo 'error: build'; exit 1; }\n"
    "echo 'step: copy'\n"
    "for d in gen aletheia module mac; do rm -rf \"$FD_WORK/$d\"; done\n"
    "echo done\n";

struct SetupJob
{
    std::mutex m;
    LooseThread th;
    std::atomic<bool> running { false };
    bool open = false;   // the dialog shown (Keep Using FullDex hides it while it works)
    bool told = true;    // the one note at its end given
    int kind = 6;        // (only Put On This Mac here)
    int screen = 1;      // 1 working, 2 done, 3 failed
    int step = 0;        // 0 tools, 1 the game's build, 2 the Mac's library, 3 tidying up
    bool needTools = false, stopped = false;
    int done = 0, total = 0; // (the build: the game's code compiled so far, of how many)
    std::string appDir, id, code, name, rom, out, error;
    std::chrono::steady_clock::time_point started {}, stepAt {};
    std::atomic<pid_t> group { 0 }; // (the process group working now, ended by Stop)
};
inline SetupJob& SJ() { static SetupJob j; return j; }

inline void SetupStart(const std::string& drive, bool toFolder);
// Black's or White's menu: Put On This Mac. Opens the dialog where it stands and starts.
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
}
inline void SetupOpenAndGo(const std::string& appDir, const Launcher::Game& g, int kind)
{
    SetupOpen(appDir, g, kind);
    if (!SJ().running) SetupStart("", false);
}
inline bool SetupOpenNow() { return SJ().open; }

inline void SetupStart(const std::string&, bool)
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
        j.needTools = !NativeHaveTools(j.appDir);
        j.out = NativePcDir(j.appDir, j.code);
        j.started = j.stepAt = std::chrono::steady_clock::now();
    }
    j.running = true;
    j.th = std::thread([]() {
        SetupJob& j = SJ();
        std::string appDir, code, rom, out, name;
        bool needTools;
        {
            std::lock_guard<std::mutex> l(j.m);
            appDir = j.appDir; code = j.code; rom = j.rom; out = j.out; name = j.name; needTools = j.needTools;
        }
        auto fail = [&](const std::string& why) { std::lock_guard<std::mutex> l(j.m); if (j.error.empty()) j.error = why; };
        auto step = [&](int s) { std::lock_guard<std::mutex> l(j.m); j.step = s; j.stepAt = std::chrono::steady_clock::now(); };
        auto stopped = [&]() { std::lock_guard<std::mutex> l(j.m); return j.stopped; };
        namespace fs = std::filesystem;
        std::error_code ec;
        std::string why;
        if (!NativeHaveCompiler())
            fail("Put On This Mac needs Apple's Command Line Tools. Install them from the window that opened, then try again.");
        if (j.error.empty() && needTools && !NativeHaveTools(appDir) && !NativeGetTools(appDir, why, &j.group)) fail(stopped() ? "Stopped. Nothing was finished." : why);
        const std::string loader = NativeLoader();
        if (j.error.empty() && loader.empty()) fail("Building it didn't work. Try again; if it fails again, please report it with this Mac's log.");
        if (j.error.empty())
        {
            // (room for the build here: about 4 GB the first time, 2 GB after)
            struct statvfs sv {};
            fs::create_directories(out, ec);
            if (statvfs(appDir.c_str(), &sv) == 0)
            {
                const bool cached = fs::is_directory(NativeWorkDir(appDir, code) + "/cache/wasm", ec);
                const double needGb = cached ? 2.0 : 4.5;
                const double haveGb = (double)sv.f_bavail * (double)sv.f_frsize / (1024.0 * 1024 * 1024);
                if (haveGb < needGb)
                {
                    char t[160];
                    snprintf(t, sizeof t, "Not enough space: it needs %.1f GB free and there is %.1f GB.", needGb, haveGb);
                    fail(t);
                }
            }
        }
        if (j.error.empty())
        {
            const long cpus = sysconf(_SC_NPROCESSORS_ONLN);
            const std::vector<std::pair<std::string, std::string>> env = {
                { "FD_NTOOLS", NativeToolsDir(appDir) }, { "FD_WORK", NativeWorkDir(appDir, code) }, { "FD_GAME", rom },
                { "FD_OUT", out }, { "FD_NAME", NativeFolder(code) }, { "FD_LOADER", loader }, { "FD_JOBS", std::to_string(cpus > 0 ? cpus : 2) } };
            fs::create_directories(NativeWorkDir(appDir, code), ec);
            step(1);
            const int rc = NativeRun(kNativeBlackMacSh, env, appDir,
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
                             : "Building it didn't work. Try again; if it fails again, please report it with this Mac's log.");
                    }
                }, &j.group);
            if (stopped()) fail("Stopped. Nothing was finished.");
            if (rc != 0) fail("Building it didn't work. Try again; if it fails again, please report it with this Mac's log.");
        }
        {
            std::lock_guard<std::mutex> l(j.m);
            j.screen = j.error.empty() ? 2 : 3;
        }
        j.running = false;
    });
}

// The note once, when it ends with the dialog hidden (Keep Using FullDex). "" otherwise.
inline std::string SetupNote()
{
    SetupJob& j = SJ();
    std::lock_guard<std::mutex> l(j.m);
    if (j.told || j.running || j.open) return "";
    j.told = true;
    std::string n = j.name;
    for (char& ch : n) ch = (char)toupper((unsigned char)ch);
    if (j.screen == 3) return "COULDN'T FINISH " + n + ": CHOOSE IT AGAIN IN THE GAME'S OPTIONS";
    return n + " IS READY ON THIS MAC";
}
inline std::string SetupBusyNote()
{
    SetupJob& j = SJ();
    std::lock_guard<std::mutex> l(j.m);
    if (!j.running || j.open) return "";
    std::string n = j.name;
    for (char& ch : n) ch = (char)toupper((unsigned char)ch);
    return "MAKING " + n + " FOR THIS MAC: THE GAME'S OPTIONS SHOW HOW IT IS GOING";
}
inline bool SetupDrop(const std::string&) { return false; } // (no HD texture packs for a native DS game)

// The dialog, as Windows' kind 6: building (with how far it is), ready, or couldn't finish.
inline void SetupFill(Launcher::GlassFocus& F)
{
    SetupJob& j = SJ();
    std::lock_guard<std::mutex> l(j.m);
    Launcher::SetupView& v = Launcher::SetupShown();
    v = Launcher::SetupView();
    F.dItems.clear();
    F.dPaths.clear();
    const std::string n = j.name;
    v.steps = { "Build", "Done" };
    if (j.screen == 1)
    {
        v.step = 0;
        F.dTitle = "Building " + n + " For This Mac";
        F.dMsg = "You can keep using FullDex: the game's options show how it is going.";
        auto row = [&](const std::string& t, int s) { v.list.push_back({ t, j.step > s ? 2 : j.step == s ? 1 : 0 }); };
        if (j.needTools) row("Getting the tools (once)", 0);
        row("Building the game from your ROM", 1);
        row("Making the Mac program", 2);
        // (how far: each step's usual minutes, the one under way by its time so far; the first build also makes
        // wasm2c and downloads the WebAssembly compilers)
        double est[4] = { j.needTools ? 1.0 : 0.0, j.needTools ? 9.0 : 5.0, 1.5, 0.1 };
        double total = 0, doneMin = 0;
        for (int s = 0; s < 4; s++) total += est[s];
        for (int s = 0; s < j.step && s < 4; s++) doneMin += est[s];
        const double inStep = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.stepAt).count() / 60.0;
        // (the game's build counts only its longest part, its last two thirds; the Mac's library's count is all of it)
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
    if (j.screen == 2)
    {
        v.step = 1;
        F.dTitle = n + " Is Ready On This Mac";
        F.dMsg = "Play " + n + " as usual: it now runs as a native Mac game.";
        F.dItems = { "Done" }; F.dPaths = { "#close" };
        return;
    }
    F.dTitle = "Couldn't Finish";
    F.dMsg = j.error;
    F.dItems = { "Try Again", "Close" };
    F.dPaths = { "#again", "#close" };
}

// A row chosen in the dialog: true while it stays open.
inline bool SetupPick(const std::string& pick)
{
    SetupJob& j = SJ();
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
