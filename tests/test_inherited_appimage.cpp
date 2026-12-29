// APPIMAGE names FullDex only when FullDex runs from that AppImage. A frontend that is an AppImage itself
// passes its own to every program it starts (#417). Prints the program's path and its shortcuts' Exec, then
// installs an update made up here: the tests look at which files changed.
//   test-inherited-appimage <program folder> <download> <checksum of it>
#define STB_IMAGE_IMPLEMENTATION
#include "launcher.h"
#include "shortcuts.h"
#include "updater.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#if defined(__aarch64__)
#define ARCH "aarch64"
#else
#define ARCH "x86_64"
#endif

static std::string g_download, g_sum;
static std::string Asset(const char* name, const char* file)
{
    return std::string("{\"name\":\"") + name + "\",\"size\":5,\"updated_at\":\"2099-01-01T00:00:00Z\","
           "\"browser_download_url\":\"http://fake/download/" + file + "\"}";
}
// The internet, made up: the release has both Linux downloads, each with the same contents.
namespace Achievements
{
bool HttpPost(const std::string& url, const std::string&, const std::string&, const std::string&, int& status,
              std::string& body, std::string&)
{
    const std::string tar = "pokemon-ds-wide-pc-linux-" ARCH ".tar.gz", image = "pokemon-ds-wide-pc-linux-" ARCH ".AppImage";
    status = 200;
    if (url == "http://fake/releases.json")
        body = "[{\"tag_name\":\"v99.0\",\"html_url\":\"https://fake/v99\",\"draft\":false,\"prerelease\":false,\"assets\":[" +
               Asset(tar.c_str(), "tar") + "," + Asset(image.c_str(), "image") + "," + Asset("SHA256SUMS.txt", "sums") + "]}]";
    else if (url == "http://fake/download/sums") body = g_sum + "  " + tar + "\n" + g_sum + "  " + image + "\n";
    else if (url == "http://fake/download/tar" || url == "http://fake/download/image") body = g_download;
    else { status = 404; body.clear(); }
    return true;
}
bool HttpDownload(const std::string& url, const std::string& ua, int& status, std::string& body, std::string& error)
{
    return HttpPost(url, "", "", ua, status, body, error);
}
}

static Updater::Status Choose()
{
    const unsigned before = Updater::Get().serial;
    Updater::Choose();
    for (int i = 0; i < 1000; i++)
    {
        const Updater::Status s = Updater::Get();
        if (s.serial != before && s.state != Updater::State::Checking && s.state != Updater::State::Downloading) return s;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return Updater::Get();
}

int main(int argc, char** argv)
{
    if (argc != 4) return 2;
    std::ifstream in(argv[2], std::ios::binary);
    std::stringstream data;
    data << in.rdbuf();
    g_download = data.str();
    g_sum = argv[3];

    printf("program=%s\n", Shortcuts::ExecutablePath().c_str());
    Launcher::Game game;
    game.code = "CPUE";
    game.name = "Synthetic";
    game.rom = std::string(argv[1]) + "/roms/Synthetic.nds";
    game.known = true;
    std::string where;
    printf("shortcuts=%d\n", Shortcuts::Make(argv[1], { game }, where));

    Updater::Init(argv[1], argv[1]);
    Choose(); // (the first choice checks, the second installs)
    printf("update=%s\n", Choose().text.c_str());
    return 0;
}
