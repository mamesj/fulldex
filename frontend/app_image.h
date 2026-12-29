// The AppImage this program runs from (Linux). APPIMAGE by itself does not say so: a program that is an
// AppImage passes its own to all it starts, and FullDex's tar.gz started from such a frontend took the
// frontend's AppImage for its own (#417). The AppImage runtime sets APPDIR with it, the folder the AppImage
// is mounted on, and only a program from that AppImage is in there.
#pragma once

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace AppImage
{
// The .AppImage file, or "" when the program does not run from one.
inline std::string Path()
{
#if defined(__linux__) && !defined(__ANDROID__)
    const char* image = getenv("APPIMAGE");
    const char* mount = getenv("APPDIR");
    if (!image || !*image || !mount || !*mount) return std::string();
    std::error_code dirError, exeError;
    const std::filesystem::path dir = std::filesystem::canonical(mount, dirError);
    const std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", exeError);
    if (dirError || exeError) return std::string();
    // (Folder by folder: .mount_A is not .mount_AB.)
    if (std::mismatch(dir.begin(), dir.end(), exe.begin(), exe.end()).first == dir.end()) return image;
#endif
    return std::string();
}
}
