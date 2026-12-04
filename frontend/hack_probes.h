// Where a ROM hack rebuilt from the decompilation keeps the functions FullDex watches.
// Such a hack keeps most of HeartGold's code but moves it (and changes some of it), so the
// probes placed at HeartGold's addresses never run there and the one-screen layouts, the wide
// overworld and the rest go unrecognised. Each address was found by matching the function's
// code in the hack against SoulSilver's (bindings to other functions and constants left out);
// a function the hack changed is not listed, and its probe is left off.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace HackProbes
{
struct Probe
{
    const char* name;  // as in tools/focus_symbols.txt
    int overlay;       // the hack's own overlay number, -1 for the main program
    uint32_t addr;     // its first instruction (Thumb)
};
struct Hack
{
    const char* code;  // the ROM header's game code
    uint32_t arm9Size; // the ROM header's ARM9 size, which tells this build of the hack
    const char* title;
    const Probe* probes;
    unsigned count;
};

// Origin HeartGold 4.0.3 (Discord: supersora22). Not found, changed by the hack: Task_StartMenu,
// Task_StartMenu_WaitApp, BattleInput_CheckTouch, sub_0203D264, sub_0203D2EC, sub_0203D304.
inline const Probe kOriginHeartGold403[] = {
    {"TouchscreenListMenu_HandleInput", -1, 0x02017E48u},
    {"sub_0203D288", -1, 0x0203C900u},
    {"sub_0203D2CC", -1, 0x0203C944u},
    {"TouchSaveApp_HandleSaveConfirmation", 31, 0x02261BE4u},
    {"ov27_0225C434", 28, 0x0225EC74u},
    {"ov31_0225D7A0", 32, 0x02261A10u},
    {"TouchscreenHitbox_FindRectAtTouchHeld", -1, 0x02025814u},
    {"TouchscreenHitbox_FindRectAtTouchNew", -1, 0x02025834u},
    {"TouchscreenHitbox_FindHitboxAtTouchNew", -1, 0x020258ACu},
    {"TouchscreenHitbox_FindHitboxAtTouchHeld", -1, 0x02025854u},
    {"TouchscreenHitbox_TouchHeldIsIn", -1, 0x02025904u},
    {"TouchscreenHitbox_TouchNewIsIn", -1, 0x02025930u},
    {"FieldMap_Main", 1, 0x021E4C50u},
    {"EvolutionScene_Task", -1, 0x020743C0u},
    {"HandleWriteSaveAsync_NormalData", -1, 0x02028090u},
    {"HandleWriteSaveAsync_PCBoxes", -1, 0x02028DE8u},
};

inline const Hack kHacks[] = {
    {"IPKJ", 0x001138C4u, "Origin HeartGold 4.0.3", kOriginHeartGold403, sizeof kOriginHeartGold403 / sizeof kOriginHeartGold403[0]},
};

// The hack this ROM is, from its header, or null.
inline const Hack* Find(const char* romPath)
{
    FILE* f = fopen(romPath, "rb");
    if (!f) return nullptr;
    unsigned char h[0x30] = {};
    const bool ok = fread(h, 1, sizeof h, f) == sizeof h;
    fclose(f);
    if (!ok) return nullptr;
    uint32_t arm9Size;
    memcpy(&arm9Size, h + 0x2C, 4);
    for (const Hack& hack : kHacks)
        if (!memcmp(h + 0x0C, hack.code, 4) && arm9Size == hack.arm9Size) return &hack;
    return nullptr;
}
}
