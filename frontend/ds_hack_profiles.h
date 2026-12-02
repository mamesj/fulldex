#pragma once
// Named DS hacks that changed their cartridge code. Never rewrite the player's ROM.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace DsHackProfiles
{
struct Profile
{
    const char *code, *base, *title, *name, *save;
    uint32_t saveMemType; // melonDS flash type; Boundless uses an expanded 1 MiB save.
};
inline constexpr Profile profiles[] = {
    { "IMWE", "IREO", "POKEMON B2", "Pokemon Boundless Black 2", "boundless-black2.sav", 7 },
};
inline const Profile* Find(const std::string& code)
{
    for (const auto& p : profiles) if (code == p.code) return &p;
    return nullptr;
}
inline const Profile* Match(const uint8_t* header, size_t size)
{
    if (!header || size < 0x20) return nullptr;
    for (const auto& p : profiles)
        // IMWE is also a real non-Pokemon cartridge: the code alone is not enough.
        if (!std::memcmp(header + 12, p.code, 4) &&
            !std::memcmp(header, p.title, std::strlen(p.title)) &&
            header[std::strlen(p.title)] == 0) return &p;
    return nullptr;
}
inline uint32_t CartridgeCode(const Profile& p)
{
    const auto* c = reinterpret_cast<const unsigned char*>(p.base);
    return uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16 | uint32_t(c[3]) << 24;
}
// Regional games still need their own table; only named hacks reuse a base table.
inline std::string FunctionCode(const std::string& code)
{
    const auto* p = Find(code);
    return p ? p->base : code;
}
}
