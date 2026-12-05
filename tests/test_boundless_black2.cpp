// Boundless Black 2 in a battle, in the overworld and in the Companion, ROM-free: synthetic screens
// (pixels and layer flags) and a synthetic memory. Build with C++17 and SDL2, run with
// SDL_VIDEODRIVER=dummy.
#include "gpucompose.h"
#include "gen5strip.h"
#include "companion_rom.h"
#include "gamecode.h"
#include <cassert>
#include <cstdio>

using namespace Companion;

struct Screen
{
    std::vector<uint32_t> px = std::vector<uint32_t>(256 * 192, 0xFF383838);
    std::vector<uint8_t> fl = std::vector<uint8_t>(256 * 192, 0x00); // (the backdrop)
    void Fill(int x0, int y0, int x1, int y1, uint32_t c, uint8_t layer)
    {
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) { px[y * 256 + x] = 0xFF000000 | c; fl[y * 256 + x] = layer; }
    }
    ScreenImage Image() const { return { px.data(), fl.data() }; }
};

static int Count(const Scene& sc, int screen, int sx, int sy, int sw, int sh)
{
    int n = 0;
    for (const Element& e : sc.items) n += e.screen == screen && e.sx == sx && e.sy == sy && e.sw == sw && e.sh == sh && e.alpha;
    return n;
}
// (A drawn piece: not a TouchArea, which is laid over its button not drawn.)
static const Element* Find(const Scene& sc, int screen, int sx, int sy, int sw, int sh)
{
    for (const Element& e : sc.items)
        if (e.screen == screen && e.sx == sx && e.sy == sy && e.sw == sw && e.sh == sh && e.alpha) return &e;
    return nullptr;
}

// The hack's Mega Evolution button: its Key Stone on BG2 below the moves, at the right end of them.
static void MegaButton()
{
    Screen top, touch;
    // The moves two by two (BG1) with the backdrop between them and at the sides; back below (BG0).
    touch.Fill(2, 34, 125, 77, 0x303030, LAYER_BG1);
    touch.Fill(130, 34, 253, 77, 0x303030, LAYER_BG1);
    touch.Fill(2, 82, 125, 125, 0x303030, LAYER_BG1);
    touch.Fill(130, 82, 253, 125, 0x303030, LAYER_BG1);
    touch.Fill(176, 150, 255, 190, 0x20A2FB, LAYER_BG0);
    ScreenImage none[2] = { top.Image(), touch.Image() };
    assert(Gen5Strip::Black2Mega(none[1]) == -1);
    Scene plain;
    Gen5Strip::Black2(plain, 290, none, true, {});
    assert(!Count(plain, 1, 112, 144, 32, 32) && !plain.black2MegaShown);
    touch.Fill(114, 146, 141, 173, 0x9A9A9A, LAYER_BG2);
    ScreenImage screens[2] = { top.Image(), touch.Image() };
    assert(Gen5Strip::Black2Mega(screens[1]) == 112);
    Scene sc;
    Gen5Strip::Black2(sc, 290, screens, true, {});
    const Element* key = Find(sc, 1, 112, 144, 32, 32);
    assert(sc.black2MegaShown);
    assert(key && !(key->drop & LAYER_BG2) && (key->drop & LAYER_BACKDROP) && (key->drop & LAYER_BG1));
    const Element* moves = Find(sc, 1, 0, 32, 256, 96);
    assert(moves);
    // (Right of the moves, inside the view.)
    assert(key->dx > moves->dx + 256 * moves->scale && key->dx + 32 * key->scale <= 290);
    // (Keep the move/target geometry the same when the game is already polling for a target:
    // the prior move menu's stone can still be present in the background.)
    Scene targeting;
    Gen5Strip::Black2(targeting, 290, screens, true, {}, true, true);
    assert(!Count(targeting, 1, 112, 144, 32, 32) && !targeting.black2MegaShown);
    const Element* targets = Find(targeting, 1, 0, 32, 256, 96);
    const Element* plainMoves = Find(plain, 1, 0, 32, 256, 96);
    assert(targets && plainMoves && targets->dx == plainMoves->dx && targets->scale == plainMoves->scale);
    // A double battle's: 32 pixels right.
    Screen twin = touch;
    twin.Fill(114, 146, 141, 173, 0x383838, 0x00);
    twin.Fill(146, 146, 173, 173, 0x9A9A9A, LAYER_BG2);
    assert(Gen5Strip::Black2Mega(twin.Image()) == 144);
}

static void MegaNavigation()
{
    using Nav = Gen5Strip::Black2MegaNav;
    Screen touch;
    auto rightEdge = [&] { return Gen5Strip::Black2MegaAtRightEdge(touch.px.data()); };
    assert(!rightEdge());
    touch.Fill(2, 34, 4, 44, 0xC31028, LAYER_OBJ); // The left move's brackets.
    touch.Fill(157, 47, 167, 50, 0xEFEFEF, LAYER_OBJ); // A move exists to the right.
    assert(!rightEdge());
    touch.Fill(157, 47, 167, 50, 0x383838, LAYER_BG1); // No right move in this row.
    assert(rightEdge());
    touch.Fill(2, 34, 4, 44, 0x383838, LAYER_BG1);
    touch.Fill(251, 82, 253, 92, 0xC31028, LAYER_OBJ);
    assert(rightEdge()); // Bottom row's rightmost move.

    Nav nav;
    assert(nav.Update(Nav::Right, false, true, false) == Nav::Right);
    assert(nav.Update(Nav::Right, true, true, false) == Nav::Right); // Not a fresh press.
    nav.Update(0, true, true, false);
    assert(nav.Update(Nav::Right, true, false, false) == Nav::Right && !nav.focused);
    nav.Update(0, true, true, false);
    assert(nav.Update(Nav::Right, true, true, false) == 0 && nav.focused);
    assert(nav.Update(Nav::A, true, true, false) == Nav::Y);
    assert(nav.Update(Nav::A, true, true, false) == 0);
    assert(nav.Update(Nav::Left | Nav::A, true, true, false) == 0 && !nav.focused);
    assert(nav.Update(Nav::Left | Nav::A, false, false, false) == 0);
    nav.Update(0, true, true, false);
    assert(nav.Update(Nav::A, true, true, false) == Nav::A);
    assert(nav.Update(Nav::Y, true, true, false) == Nav::Y);
    assert(nav.Update(Nav::Right, true, true, false) == 0 && nav.focused);
    assert(nav.Update(Nav::B, true, true, false) == Nav::B && !nav.focused);
    assert(nav.Update(Nav::Right, true, true, false) == 0 && nav.focused);
    assert(nav.Update(0, true, true, true) == 0 && !nav.focused);
}

// TERRAIN and WEATHER: sprites over the command menu's Ball, in the view's corner instead; the right
// one's tab end, under the cursor's bracket on FIGHT!, from the copy kept without it.
static void FieldEffects()
{
    Screen touch;
    touch.Fill(0, 16, 255, 191, 0xA21020, LAYER_BG1);
    touch.Fill(163, 20, 202, 52, 0xE3D361, LAYER_OBJ);
    touch.Fill(211, 20, 250, 52, 0x204979, LAYER_OBJ);
    touch.Fill(239, 20, 248, 27, 0xF3F3FB, LAYER_OBJ); // (the end of the right one's word)
    std::vector<uint32_t> keptPixels(256 * 192, 0);
    Gen5Strip::KeptTab kept{ keptPixels.data(), 7 };
    Scene sc;
    const float w = Gen5Strip::Black2FieldEffects(sc, touch.Image(), -20, 2, 0.75f, &kept);
    assert(std::abs(w - 88 * 0.75f) < 0.01f);
    const Element* left = Find(sc, 1, 163, 20, 40, 33);
    const Element* right = Find(sc, 1, 211, 20, 40, 33);
    assert(left && right && left->dx == -20 && std::abs(right->dx - (-20 + 48 * 0.75f)) < 0.01f);
    assert(left->drop & LAYER_BG1 && !(left->drop & LAYER_OBJ));
    assert(kept.valid && (keptPixels[24 * 256 + 245] & 0xFFFFFF) == 0xF3F3FB && keptPixels[24 * 256 + 205] == 0);
    // The bracket over it: the tab's end from the kept copy (screen 7), the rest live; the corner below
    // the end from the kept copy too, the tab's own there, the kept one's where the bracket's outline
    // (0x282828) is over it.
    touch.Fill(241, 22, 255, 28, 0xC31028, LAYER_OBJ);
    touch.Fill(248, 29, 250, 31, 0x282828, LAYER_OBJ);
    touch.Fill(246, 40, 246, 40, 0x123456, LAYER_OBJ);
    Scene over;
    Gen5Strip::Black2FieldEffects(over, touch.Image(), 0, 2, 1.0f, &kept);
    assert(Find(over, 1, 211, 20, 28, 33) && Find(over, 1, 239, 29, 7, 24) && !Find(over, 1, 246, 29, 5, 24));
    const Element* corner = Find(over, 7, 246, 29, 5, 24);
    assert(corner && corner->keys[0] == 0xFF00FF);
    assert((keptPixels[30 * 256 + 249] & 0xFFFFFF) == 0x204979 && (keptPixels[40 * 256 + 246] & 0xFFFFFF) == 0x123456);
    const Element* end = Find(over, 7, 239, 20, 12, 9);
    assert(end && end->keys[0] == 0xFF00FF && !Find(over, 1, 211, 20, 40, 33));
    // Drawn from that image by both compositors: its white, not the bracket's red.
    Screen top;
    ScreenImage screens[8] = { top.Image(), touch.Image(), {}, {}, {}, {}, {}, { keptPixels.data(), nullptr } };
    Scene shown;
    shown.items = { FillRect(0, 0, 256, 192, 0x000000), *end };
    const MergedView view = MergedMakeView(512, 384);
    std::vector<uint32_t> cpu;
    MergedCompose(shown, screens, 512, 384, cpu, false, nullptr);
    const int x = (int)(view.originX + (end->dx + 6.5f * end->scale) * view.unit), y = (int)(view.originY + (end->dy + 4.5f * end->scale) * view.unit);
    assert((cpu[y * 512 + x] & 0xFFFFFF) == 0xF3F3FB);
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, 512, 384, 32, SDL_PIXELFORMAT_ARGB8888);
    SDL_Renderer* renderer = SDL_CreateSoftwareRenderer(surface);
    assert(surface && renderer);
    {
        GpuCompositor compositor(renderer);
        compositor.Draw(shown, screens, 512, 384, false, nullptr);
        SDL_RenderPresent(renderer);
        const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(surface->pixels) + y * surface->pitch);
        assert((row[x] & 0xFFFFFF) == 0xF3F3FB);
    }
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    // Another word there than the one kept: its end left dark, the bracket not drawn.
    touch.Fill(214, 21, 220, 26, 0x616161, LAYER_OBJ);
    Scene other;
    Gen5Strip::Black2FieldEffects(other, touch.Image(), 0, 2, 1.0f, &kept);
    assert(!Find(other, 7, 239, 20, 12, 9));
    bool dark = false;
    for (const Element& e : other.items) dark |= e.screen == -1 && e.keys[0] == 0x202020;
    assert(dark);
    // Nothing there (Black 2's own command menu): nothing drawn.
    Screen plain;
    plain.Fill(0, 16, 255, 191, 0xA21020, LAYER_BG1);
    Scene empty;
    assert(Gen5Strip::Black2FieldEffects(empty, plain.Image(), 0, 2, 1.0f, &kept) == 0 && empty.items.empty());
}

// The strip's FIGHT! brackets: the right ones turned over from the left ones while a box is under them.
static void FightBrackets()
{
    Screen top, touch;
    touch.Fill(30, 140, 50, 175, 0xFBCB28, LAYER_BG0);
    touch.Fill(118, 150, 136, 185, 0x20A2FB, LAYER_BG0);
    touch.Fill(206, 140, 226, 175, 0x71DB30, LAYER_BG0);
    for (int x : { 2, 253 })
        for (int y : { 22, 138 }) touch.Fill(x, y, x, y, 0xC31028, LAYER_OBJ);
    auto bracketAt = [](const Scene& sc, int sx, bool flipped) {
        for (const Element& e : sc.items)
            if (e.screen == 1 && e.sx == sx && e.sy == 21 && e.sw == 16 && e.sh == 16 && e.flipX == flipped) return true;
        return false;
    };
    ScreenImage plain[2] = { top.Image(), touch.Image() };
    Scene before;
    Gen5Strip::Black2(before, 290, plain, false, {});
    assert(bracketAt(before, 1, false) && bracketAt(before, 239, false));
    touch.Fill(211, 20, 250, 52, 0x204979, LAYER_OBJ);
    ScreenImage withBox[2] = { top.Image(), touch.Image() };
    Scene after;
    Gen5Strip::Black2(after, 290, withBox, false, {});
    assert(bracketAt(after, 1, false) && bracketAt(after, 1, true) && !bracketAt(after, 239, false));
}

// The DexNav's search on the touch screen: a panel in the overworld's upper right corner.
static void DexNavSearch()
{
    Screen touch;
    touch.Fill(0, 0, 255, 15, 0x181818, LAYER_BG0);
    touch.Fill(0, 16, 255, 167, 0x303030, LAYER_BG1);
    touch.Fill(4, 17, 251, 87, 0xCBCBCB, LAYER_BG1);
    touch.Fill(5, 18, 250, 86, 0x202020, LAYER_BG1);
    touch.Fill(0, 168, 255, 191, 0x181818, LAYER_BG0);
    Screen top;
    ScreenImage screens[2] = { top.Image(), touch.Image() };
    assert(DexNavSearchShown(screens[1]));
    Scene sc;
    sc.items = { FullScreen(0) };
    DexNavSearchPieces(sc, true, 300, screens);
    assert(sc.items.size() == 6 && sc.items[1].screen == -1 && sc.items[1].border);
    for (int i = 2; i < 6; i++) assert(sc.items[i].screen == 1 && sc.items[i].sw == 256 && sc.items[i].dx + 256 * sc.items[i].scale <= 300);
    // The C-Gear (or anything else): nothing added.
    Screen gear;
    gear.Fill(0, 0, 255, 191, 0x103850, LAYER_BG0);
    screens[1] = gear.Image();
    assert(!DexNavSearchShown(screens[1]));
    Scene world;
    world.items = { FullScreen(0) };
    DexNavSearchPieces(world, true, 300, screens);
    assert(world.items.size() == 1);
}

static void Put16(Bytes& b, size_t at, uint16_t v) { b[at] = (uint8_t)v; b[at + 1] = (uint8_t)(v >> 8); }
static void Put32(Bytes& b, size_t at, uint32_t v) { Put16(b, at, (uint16_t)v); Put16(b, at + 2, (uint16_t)(v >> 16)); }

// A Black 2 hack's later Pokemon in the Companion: the national order, the party and the Pokedex.
static void LaterPokemon()
{
    assert(std::string(OwnCodeHackBase("IMWE")) == "IREO");
    Profile p = ProfileFor(OwnCodeHackBase("IMWE"), 0);
    assert(p.supported && p.gen5 && p.maxSpecies == 649);
    Metadata m;
    m.gen5 = true;
    for (int n = 1; n <= 649; n++) m.gen5National.push_back(n);
    for (int n = 650; n <= 660; n++) m.gen5National.push_back(709 + (n - 649)); // (710-720)
    m.gen5NationalOf.assign(721, 0);
    for (size_t i = 0; i < m.gen5National.size(); i++) m.gen5NationalOf[m.gen5National[i]] = (int)i + 1;
    m.gen5Max = 720;
    m.gen5First = 710;
    assert(m.DexCount(649) == 660 && m.DexSpecies(650) == 710 && m.DexNumber(713) == 653 && m.DexNumber(25) == 25);
    assert(m.InDex(713, 720) && !m.InDex(650, 720) && !m.InDex(700, 720));
    // (Their icons and Pokedex texts where Black 2's end: none while that is not known.)
    std::vector<uint32_t> icon;
    assert(!m.MonIcon(713, false, icon) && m.Description(713).empty());
    m.descriptions.assign(Metadata::black2Texts + 20, "");
    m.descriptions[Metadata::black2Texts + 3] = "LATER";
    m.descriptions[713] = "NOT THIS ONE";
    m.gen5IconBase = Metadata::black2Icons;
    assert(m.Description(713) == "LATER");

    p.maxSpecies = 720;
    p.dexExtra = 0x02208904;
    p.dexExtraState = 0x022087DC;
    p.dexExtraFirst = 710;
    p.dexExtraBytes = 0x9A;
    Bytes ram(4 * 1024 * 1024);
    const uint32_t base = 0x02100000;
    const size_t at = base - 0x02000000;
    Put32(ram, at + p.party, 6);
    Put32(ram, at + p.party + 4, 1);
    {
        // A Pokemon, species 713, unencrypted (as local_companion_data.cpp makes them).
        Bytes b(220);
        Put16(b, 4, 3);
        Put16(b, 8, 713);
        Put16(b, 10, 4);
        Put32(b, 16, 1000);
        Put16(b, 40, 33);
        for (int i = 0; i < 11; i++) Put16(b, 72 + i * 2, 65535);
        Put32(b, 136, 16);
        b[140] = 12;
        Put16(b, 142, 30);
        Put16(b, 144, 40);
        uint16_t sum = 0;
        for (size_t i = 8; i < 136; i += 2) sum += (uint16_t)(b[i] | b[i + 1] << 8);
        Put16(b, 6, sum);
        std::copy(b.begin(), b.end(), ram.begin() + at + p.party + 8);
    }
    Put32(ram, at + p.dex, 0xBEEFCAFE);
    ram[at + p.dex + 8 + (25 - 1) / 8] |= 1 << ((25 - 1) % 8); // (Pikachu caught: Black 2's Pokedex)
    const size_t flags = p.dexExtra - 0x02000000, state = p.dexExtraState - 0x02000000;
    ram[flags + 713 / 8] |= 1 << (713 % 8);                       // (713 caught)
    ram[flags + 2 * 0x9A + 716 / 8] |= 1 << (716 % 8);            // (716 seen, as a female)
    auto reader = [&](uint32_t a, void* out, size_t n) {
        if (!MainRange(a, n)) return false;
        memcpy(out, ram.data() + a - 0x02000000, n);
        return true;
    };
    // (Not loaded: the later Pokemon's flags not read.)
    Snapshot s = Read(p, reader);
    assert(s.ready && s.party.size() == 1 && s.party[0].species == 713);
    assert(s.dexReady && s.caught[25] && !s.caught[713] && !s.seen[716]);
    Put32(ram, state + 4, 1);
    s = Read(p, reader);
    assert(s.caught[25] && s.caught[713] && s.seen[713] && s.seen[716] && !s.caught[716] && !s.seen[714]);
    Put32(ram, state + 8, 1); // (the hack's own error: not read)
    s = Read(p, reader);
    assert(!s.caught[713] && !s.seen[716]);
}

int main()
{
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    MegaButton();
    MegaNavigation();
    FieldEffects();
    FightBrackets();
    DexNavSearch();
    LaterPokemon();
    std::printf("PASS: Boundless Black 2's mega button, terrain and weather, DexNav search and later Pokemon\n");
    return 0;
}
