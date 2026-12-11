// tools/native/ntr_view.h -- FullDex's single-screen layouts in the native games on libntr (Platinum, HeartGold,
// SoulSilver), copied into libntr's simulator by tools/native/ntr_scenes.py (libraries/sim/src/fdx/).
//
// The layouts are FullDex's own code, not a copy: frontend/scene_gen5.h (which layout a frame shows, from the game
// functions that ran: main.cpp's pickSceneBw2, Platinum's among them), frontend/scene_gen4battle.h (a battle's
// commands and moves: main.cpp's gen4BattleInput), scene_settle.h (a layout held while it fades, a new one asked for
// a few frames) and the battle strip's keys (main.cpp: the arrows move the outline, A touches the chosen button), as
// eidos's host/fdx_view.cpp does for Black and White. What melonDS tells the emulator is told by the game instead:
// which watched functions ran (the fixes put FD_Watch at their top: plat_fixes.py), and the two screens as the
// simulator drew them. The simulator draws the Scene (ntr_render.h).
#pragma once
#ifndef FULLDEX_NO_MELONDS
#define FULLDEX_NO_MELONDS
#endif
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "scene_settle.h"
#include "scene_gen5.h"
#include "scene_gen4battle.h"
#include "sm_buttons.h"

// The game's side: FD_Watch(name, &slot) at the top of each watched function (slot: the game's own cache of the
// function's number here, -1 at first). The names are those the layouts look up (NtrView::Init).
extern "C" void FD_Watch(const char* name, int* slot);
// The game's code (CPUE, IPKE, IPGE): written by the fixes, weak (a game built without them has no layouts).
extern "C" const char* FD_GameCode(void) __attribute__((weak));

namespace NtrWatch
{
constexpr int kMax = 512;
inline std::vector<std::string>& Names() { static std::vector<std::string> n; return n; }
inline std::atomic<unsigned>* Hits() { static std::atomic<unsigned> h[kMax]; return h; }
inline std::atomic<bool>& Ready() { static std::atomic<bool> r { false }; return r; }
}

struct NtrView
{
    FuncWatch funcWatch;
    PtFuncs pt;
    Gen5Funcs bw2;
    Bw1Layouts bw1;
    int battleButtons = Bw1Layouts::BUTTONS_STRIP;
    bool manualFlip = false, wantBottom = false, cgearHidden = false, touchLargeNow = false;
    uint32_t frame = 0, battleStripUntil = 0;
    std::string gameCode;
    bool ptDexBtns = false;
    int contestDressFunc = -1, musicalDressFunc = -1;
    bool topFaded = false;
    int battleSel = 0, battleUnknown = 0;
    bool battleFightOnly = false, battleMega = false;
    std::unique_ptr<Gen4BattleInput> battleInput;
    std::unique_ptr<Gen5ScenePicker> picker;
    Scene scene;
    std::string lastLogged;
    bool on = false;
    unsigned seen[NtrWatch::kMax] = {};

    // code: the game's code; dir: a folder to write the ROM header PtFuncs reads the code from
    bool Init(const char* code, const std::string& dir, bool sunMoon)
    {
        if (!code || strlen(code) != 4) return false;
        gameCode = code;
        // (PtFuncs reads the code from a ROM: a header with it is enough, as eidos's fdx_rom_code_path.)
        const std::string hdr = dir + "/fulldex-native-code.bin";
        if (FILE* f = fopen(hdr.c_str(), "wb"))
        {
            unsigned char h[0x200] = {};
            memcpy(h, "POKEMON PL\0\0", 12);
            memcpy(h + 0x0C, code, 4);
            fwrite(h, 1, sizeof h, f);
            fclose(f);
        }
        // The names the layouts look up (a first pass finds none, the second the names watched).
        std::vector<std::string> names;
        {
            FuncWatch none;
            PtFuncs p;
            Gen5Funcs g;
            Bw1Layouts b;
            p.Init(hdr, none, names);
            if (!p.on) g.Find(none, names);
            b.Init(hdr, none, names);
        }
        for (const char* n : { "VisualCompetition_Main", "MUSICAL_DRESSUP_SYS_Main" }) names.push_back(n);
        if ((int)names.size() > NtrWatch::kMax) names.resize(NtrWatch::kMax);
        NtrWatch::Names() = names;
        NtrWatch::Ready() = true;
        funcWatch.LoadNames(names);
        std::vector<std::string> found;
        bw2.Find(funcWatch, found);
        bw1.Init(hdr, funcWatch, found);
        pt.Init(hdr, funcWatch, found);
        if (pt.on) bw2 = Gen5Funcs();
        bw1.battleButtons = battleButtons;
        contestDressFunc = funcWatch.Find("VisualCompetition_Main");
        musicalDressFunc = funcWatch.Find("MUSICAL_DRESSUP_SYS_Main");
        SmButtons::S().on = sunMoon;
        battleInput.reset(new Gen4BattleInput { funcWatch, pt, frame, battleStripUntil, gameCode, battleSel,
            battleFightOnly, battleMega, battleUnknown });
        picker.reset(new Gen5ScenePicker { funcWatch, pt, bw2, bw1, battleButtons, manualFlip, wantBottom, cgearHidden,
            touchLargeNow, frame, battleStripUntil, gameCode, ptDexBtns, contestDressFunc, musicalDressFunc,
            [this]() { return topFaded; }, []() { return false; },
            [this](float w, const ScreenImage* s) { return (*battleInput)(w, s); } });
        on = pt.on;
        fprintf(stderr, "[fdx-scenes] %s: %zu watched functions, layouts %s\n", code, names.size(), on ? "on" : "off");
        return on;
    }

    // One frame: the functions entered since the last, the layout for the two screens (256x192 0xRRGGBB, flags as
    // merged.h's LayerClass reads them, or null). topOnEngineA: the main engine draws the top screen.
    const Scene& Frame(float viewWidth, const ScreenImage* screens, bool topOnEngineA, bool userFlip)
    {
        funcWatch.NextFrame();
        std::atomic<unsigned>* hits = NtrWatch::Hits();
        for (int i = 0; i < (int)NtrWatch::Names().size(); i++)
        {
            const unsigned h = hits[i].load(std::memory_order_relaxed);
            if (h != seen[i]) { funcWatch.Entered(i); seen[i] = h; }
        }
        frame++;
        SmButtons::S().clock = frame;
        manualFlip = userFlip;
        wantBottom = false;
        picker->topOnEngineA = topOnEngineA;
        Scene picked = picker->Pick(viewWidth, screens);
        SceneAppHold(picked, frame, false, false, pt.on, funcWatch.Ran(pt.field, 2) || funcWatch.Ran(bw2.field, 16));
        SceneSettle(scene, picked, funcWatch.Ran(bw2.saveWrite, 8) || funcWatch.Ran(bw2.saveCrc, 8), false,
            ScreenBlank(screens[0].pixels) && ScreenBlank(screens[1].pixels), pt.on);
        // (FULLDEX_SCENE_LOG=1: each new layout and its pieces, for the tests)
        static const bool log = getenv("FULLDEX_SCENE_LOG") != nullptr;
        if (log && lastLogged != scene.name)
        {
            lastLogged = scene.name;
            fprintf(stderr, "[fdx-scenes] frame %u: %s (%zu pieces, redraw %d/%d)\n", frame, scene.name, scene.items.size(),
                scene.redrawSkip[0], scene.redrawSkip[1]);
            for (const Element& e : scene.items)
                fprintf(stderr, "  s%d %d,%d %dx%d at %.1f,%.1f x%.3f sx%.2f drop %02x a%d keys %06x cut %d,%d holes %d wide %d edge %d\n",
                    e.screen, e.sx, e.sy, e.sw, e.sh, e.dx, e.dy, e.scale, e.stretchX, e.drop, e.alpha, e.keys[0] & 0xFFFFFF,
                    e.cutX, e.cutY, e.holeCount, (int)scene.wide, (int)scene.edgeFill);
        }
        return scene;
    }

    // The battle strip's keys (main.cpp): while the commands or the moves are shown, the arrows move the outline
    // (battleSel) and A touches the chosen button, B in the moves touches CANCEL; those keys do not reach the game.
    // pressed: the DS keys held now (bit 0 A, 1 B, 4 RIGHT, 5 LEFT, 6 UP, 7 DOWN). Returns the keys to keep from the
    // game; touch: a touch to give it this frame (touching set).
    std::string stripKind;
    uint32_t prevStripKeys = 0, prevSmKeys = 0;
    int stripTouch = 0, stripTouchX = 0, stripTouchY = 0, lastMove = 0;
    uint32_t lastStripFrame = 0;
    bool smWasShown = false;
    int smTouch = 0, smX = 0, smY = 0, megaRow = 0;
    uint32_t Keys(uint32_t keys, const uint32_t* bottom, bool& touching, int& touchX, int& touchY)
    {
        enum { KEY_A = 0, KEY_B = 1, KEY_RIGHT = 4, KEY_LEFT = 5, KEY_UP = 6, KEY_DOWN = 7 };
        uint32_t hide = 0;
        {
            SmButtons::State& sm = SmButtons::S();
            if (SmButtons::Shown())
            {
                if (!smWasShown) { prevSmKeys = keys; sm.sel = SmButtons::FIGHT; smWasShown = true; }
                const uint32_t edge = keys & ~prevSmKeys;
                prevSmKeys = keys;
                const int keyOf[4] = { KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN };
                for (int k = 0; k < 4; k++)
                    if (edge & (1u << keyOf[k])) sm.sel = SmButtons::Move(sm.sel, k);
                if (edge & (1u << KEY_A))
                {
                    smTouch = 4;
                    smX = sm.touch[sm.sel][0];
                    smY = sm.touch[sm.sel][1];
                }
                hide |= (1u << KEY_LEFT) | (1u << KEY_RIGHT) | (1u << KEY_UP) | (1u << KEY_DOWN) | (1u << KEY_A);
            }
            else
                smWasShown = false;
            if (smTouch > 0)
            {
                touching = true;
                touchX = smX;
                touchY = smY;
                smTouch--;
            }
        }
        const bool cmd = !strcmp(scene.name, "battle-cmd") && !SmButtons::Shown(), moves = !strcmp(scene.name, "battle-moves");
        if (cmd || moves)
        {
            if (frame - lastStripFrame > 1800) lastMove = 0;
            lastStripFrame = frame;
            bool checkSel = false;
            if (stripKind != scene.name)
            {
                stripKind = scene.name;
                battleSel = moves ? lastMove : 0;
                checkSel = moves;
                prevStripKeys = keys;
            }
            const uint32_t edge = keys & ~prevStripKeys;
            prevStripKeys = keys;
            static const int cmdX[4] = { 128, 39, 216, 128 }, cmdY[4] = { 84, 168, 168, 172 };
            static const int movX[4] = { 64, 192, 64, 192 }, movY[4] = { 52, 52, 116, 116 };
            auto usable = [&](int i) {
                if (cmd) return !battleFightOnly || i == 0;
                if (i == 4) return battleMega;
                if (!bottom) return i == 0;
                for (int y = movY[i] - 16; y <= movY[i] - 12; y++)
                    for (int x = movX[i] - 28; x <= movX[i] + 28; x++)
                    {
                        const uint32_t c = bottom[y * 256 + x];
                        if (((c >> 16) & 0xFF) > 200 && ((c >> 8) & 0xFF) > 200 && (c & 0xFF) > (pt.on ? 140u : 200u))
                            return true;
                    }
                return false;
            };
            if (checkSel && !usable(battleSel)) battleSel = 0;
            static const int8_t cmdTo[4][4] = { { 1, 2, 0, 3 }, { 1, 3, 0, 1 }, { 3, 2, 0, 2 }, { 1, 2, 0, 3 } };
            static const int8_t movTo[4][4] = { { 0, 1, 0, 2 }, { 0, 1, 1, 3 }, { 2, 3, 0, 2 }, { 2, 3, 1, 3 } };
            const int keyOf[4] = { KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN };
            for (int k = 0; k < 4; k++)
                if (edge & (1u << keyOf[k]))
                {
                    if (moves && battleSel == 4)
                    {
                        if (keyOf[k] != KEY_LEFT) continue;
                        for (int to : { 2 * megaRow + 1, 2 * megaRow, 3 - 2 * megaRow, 2 - 2 * megaRow })
                            if (usable(to)) { battleSel = to; break; }
                        continue;
                    }
                    const int to = (cmd ? cmdTo : movTo)[battleSel][k];
                    if (moves && keyOf[k] == KEY_RIGHT && usable(4) && ((battleSel & 1) || !usable(to)))
                    {
                        megaRow = battleSel >> 1;
                        battleSel = 4;
                    }
                    else if (usable(to)) battleSel = to;
                }
            if (edge & (1u << KEY_A))
            {
                const int pick = battleSel;
                if (moves && pick == 4)
                {
                    if (usable(4)) { stripTouch = 4; stripTouchX = 212; stripTouchY = 172; }
                }
                else
                {
                    stripTouch = 4;
                    if (moves) lastMove = battleSel;
                    if (!pt.on) battleStripUntil = (cmd && pick == 0) ? frame + 20 : 0;
                    stripTouchX = cmd ? cmdX[pick] : movX[pick];
                    stripTouchY = cmd ? cmdY[pick] : movY[pick];
                }
            }
            if (moves && (edge & (1u << KEY_B)))
            {
                stripTouch = 4;
                if (!pt.on) battleStripUntil = frame + 20;
                stripTouchX = 128;
                stripTouchY = 172;
            }
            hide |= (1u << KEY_LEFT) | (1u << KEY_RIGHT) | (1u << KEY_UP) | (1u << KEY_DOWN) | (1u << KEY_A) | (1u << KEY_B);
        }
        else
            stripKind.clear();
        if (stripTouch > 0)
        {
            touching = true;
            touchX = stripTouchX;
            touchY = stripTouchY;
            stripTouch--;
        }
        return hide;
    }
};

// The game's watch (FD_Watch): the function's number among the names, looked up once into the game's slot.
extern "C" inline void FD_WatchImpl(const char* name, int* slot)
{
    if (!NtrWatch::Ready()) return;
    if (*slot == -1)
    {
        *slot = -2;
        const std::vector<std::string>& n = NtrWatch::Names();
        for (int i = 0; i < (int)n.size(); i++)
            if (n[i] == name) { *slot = i; break; }
    }
    if (*slot >= 0) NtrWatch::Hits()[*slot].fetch_add(1, std::memory_order_relaxed);
}
