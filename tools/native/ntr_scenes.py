#!/usr/bin/env python3
"""ntr_scenes.py -- FullDex's single-screen scenes in libntr's simulator (sim_main.cpp, FULLDEX_WIDE), for the native
DS games built on libntr (Platinum, HeartGold, SoulSilver). Idempotent.

The game tells which screen it is in (tools/native/plat_fixes.py and the HeartGold / SoulSilver fixes bump
g_fdSceneTick[k] from the screen's main function, every frame it runs), and the view shows what FullDex's emulated
games show there (frontend/scene_gen5.h, main.cpp):
  FD_SCENE_BOTH   (1) both screens side by side, the touch screen touchable (Pokedex, Trainer Card, PC boxes)
  FD_SCENE_NAMING (2) the top screen's message box above the touch screen's keyboard (naming), even in a battle
  FD_SCENE_TOUCH  (3) the touch screen alone (screens played only on it)
  FD_SCENE_DEX    (4) the Pokedex: its list beside SEARCH / SWITCH / CHECK (the ball dropped, B QUIT moved into the
                      header) while the touch screen shows those three buttons, both screens side by side on its pages
                      (frontend/scene_gen5.h's ptDexBtns, the buttons told by their colours as PtFuncs::DexListButtons)
Otherwise as before: the top screen, the touch screen in a battle's commands and its Bag and party, and the right
stick click to swap.

    ntr_scenes.py SIM_MAIN_CPP [--check]
"""
import sys

MARK = "FULLDEX_SCENES"

DECL_OLD = "static int s_fdUserBottom = 0, s_fdInBattle = 0; /* FULLDEX_BATTLE */\n"
DECL_NEW = DECL_OLD + """/* FULLDEX_SCENES: the screen the game is in (g_fdSceneTick[k] bumped every frame by it: plat_fixes.py), the view
   for it: 0 the top screen, 1 the touch screen, 2 both side by side, 3 the top's message box above the touch screen */
extern "C" { int g_fdSceneTick[8] = {0}; }
static int s_fdView = 0;
static bool s_fdDexList = false; /* the Pokedex's touch screen shows its list's three buttons (read back after drawing) */
static float s_fdTouchRect[4] = {0, 0, 0, 0}; /* the touch screen's place in the view (x, y, w, h; view units) */
"""

TOGGLE_OLD = "    g_fdShowBottom = s_fdUserBottom || (s_fdInBattle && (ai > 0 || as > 0));\n  }\n"
TOGGLE_NEW = TOGGLE_OLD + """  { /* FULLDEX_SCENES: which of the game's screens ran in the last frames */
    static int last[8], age[8];
    for (int k = 1; k < 8; k++) { age[k] = (g_fdSceneTick[k] != last[k]) ? 6 : (age[k] > 0 ? age[k] - 1 : 0); last[k] = g_fdSceneTick[k]; }
    s_fdView = s_fdUserBottom ? 1 : age[2] ? 3 : g_fdShowBottom ? 1 : age[3] ? 1 : age[4] ? (s_fdDexList ? 4 : 2) : age[1] ? 2 : 0;
    if (s_fdUserBottom && (age[1] || age[2] || age[4])) s_fdView = 0; /* (the swap shows the top screen alone there) */
    g_fdShowBottom = s_fdView == 1;
  }
"""

QUAD_OLD = """static SIM::G3::RenderVertex s_fdQuad[6];
static void FD_BuildQuad() {"""
QUAD_NEW = """static SIM::G3::RenderVertex s_fdQuad[24];
static int s_fdQuadCount = 6;
/* FULLDEX_SCENES: a piece of a screen (0 top, 1 touch; sx, sy, sw, sh in its pixels) at x, y, w, h of the view
   (FD_W3D x 192, y down) */
static void FD_Piece(int at, int screen, float sx, float sy, float sw, float sh, float x, float y, float w, float h) {
  const float W = (float)FD_W3D, H = 192.0f, base = screen ? 0.5f : 1.0f;
  const float x0 = x / W * 2 - 1, x1 = (x + w) / W * 2 - 1, y0 = 1 - (y + h) / H * 2, y1 = 1 - y / H * 2;
  const float s0 = sx / 256.0f, s1 = (sx + sw) / 256.0f, t0 = base - (sy + sh) / 192.0f * 0.5f, t1 = base - sy / 192.0f * 0.5f;
  const float v[6][4] = {{x0, y0, s0, t0}, {x0, y1, s0, t1}, {x1, y0, s1, t0}, {x1, y0, s1, t0}, {x1, y1, s1, t1}, {x0, y1, s0, t1}};
  for (int i = 0; i < 6; i++) {
    s_fdQuad[at + i] = {};
    s_fdQuad[at + i].x = v[i][0]; s_fdQuad[at + i].y = v[i][1]; s_fdQuad[at + i].z = 1.0f;
    s_fdQuad[at + i].s = v[i][2]; s_fdQuad[at + i].t = v[i][3];
  }
}
static void FD_Layout() {
  const float W = (float)FD_W3D, H = 192.0f;
  if (s_fdView == 2) {        /* both screens side by side */
    const float k = W / 512.0f < 1.0f ? W / 512.0f : 1.0f, w = 256 * k, h = 192 * k, x = (W - 2 * w) / 2, y = (H - h) / 2;
    FD_Piece(0, 0, 0, 0, 256, 192, x, y, w, h);
    FD_Piece(6, 1, 0, 0, 256, 192, x + w, y, w, h);
    s_fdQuadCount = 12;
    s_fdTouchRect[0] = x + w; s_fdTouchRect[1] = y; s_fdTouchRect[2] = w; s_fdTouchRect[3] = h;
  } else if (s_fdView == 3) { /* the question above the keyboard */
    const float k = H / 240.0f, w = 256 * k, x = (W - w) / 2;
    FD_Piece(0, 0, 0, 144, 256, 48, x, 0, w, 48 * k);
    FD_Piece(6, 1, 0, 0, 256, 192, x, 48 * k, w, 192 * k);
    s_fdQuadCount = 12;
    s_fdTouchRect[0] = x; s_fdTouchRect[1] = 48 * k; s_fdTouchRect[2] = w; s_fdTouchRect[3] = 192 * k;
  } else if (s_fdView == 4) { /* the Pokedex list beside its buttons (scene_gen5.h: listW 253, btnW 140, B QUIT 114..166) */
    const float k = W / 393.0f < 1.0f ? W / 393.0f : 1.0f, L = W / 2 - 393 * k / 2, dy = 96 - 96 * k, bx = L + 253 * k - k;
    FD_Piece(0, 0, 0, 0, 253, 192, L, dy, 253 * k, 192 * k);          /* the list */
    FD_Piece(6, 0, 251, 0, 2, 16, bx, dy, 141 * k, 16 * k);           /* its header's grey across the buttons' top */
    FD_Piece(12, 1, 0, 16, 140, 176, bx, dy + 16 * k, 140 * k, 176 * k); /* SEARCH, SWITCH, CHECK */
    FD_Piece(18, 1, 114, 0, 52, 16, bx + 10 * k, dy, 52 * k, 16 * k);  /* B QUIT */
    s_fdQuadCount = 24;
    s_fdTouchRect[0] = bx; s_fdTouchRect[1] = dy; s_fdTouchRect[2] = 256 * k; s_fdTouchRect[3] = 192 * k;
  } else {
    s_fdQuadCount = 6;
    s_fdTouchRect[0] = (W - 256) / 2; s_fdTouchRect[1] = 0; s_fdTouchRect[2] = 256; s_fdTouchRect[3] = 192;
  }
}
static void FD_BuildQuad() {
  FD_Layout(); /* FULLDEX_SCENES */
  if (s_fdQuadCount > 6) return;"""

DRAW_OLD = "if (g_fdLayoutWide) { FD_BuildQuad(); quadArray = s_fdQuad; arrayCount = 6; } /* FULLDEX_WIDE */"
DRAW_NEW = "if (g_fdLayoutWide) { FD_BuildQuad(); quadArray = s_fdQuad; arrayCount = s_fdQuadCount; } /* FULLDEX_WIDE */ /* FULLDEX_SCENES */"

TOUCH_OLD = """      if (g_fdShowBottom) {
        const int w = (int)(viewWidth * 256.0f / FD_W3D);"""
TOUCH_NEW = """      if (s_fdView >= 2) { /* FULLDEX_SCENES: the touch screen where the scene put it */
        FD_Layout();
        const float W = (float)FD_W3D;
        s_TouchPanelCoords[0] = viewX + (int)(s_fdTouchRect[0] / W * viewWidth);
        s_TouchPanelCoords[1] = viewY + (int)(s_fdTouchRect[1] / 192.0f * viewHeight);
        s_TouchPanelCoords[2] = viewX + (int)((s_fdTouchRect[0] + s_fdTouchRect[2]) / W * viewWidth);
        s_TouchPanelCoords[3] = viewY + (int)((s_fdTouchRect[1] + s_fdTouchRect[3]) / 192.0f * viewHeight);
      } else if (g_fdShowBottom) {
        const int w = (int)(viewWidth * 256.0f / FD_W3D);"""

DRAWBOTH_OLD = """    const bool fdDrawMain = !g_fdLayoutWide || (fdMainTop == fdWantTop);
    const bool fdDrawSub = !g_fdLayoutWide || (fdMainTop != fdWantTop);"""
DRAWBOTH_NEW = """    const bool fdDrawMain = !g_fdLayoutWide || s_fdView >= 2 || (fdMainTop == fdWantTop); /* FULLDEX_SCENES: both drawn */
    const bool fdDrawSub = !g_fdLayoutWide || s_fdView >= 2 || (fdMainTop != fdWantTop);"""

READ_OLD = """  glBindBuffer(GL_ARRAY_BUFFER, g2vertexBuffer);
  DrawScreenQuad();
"""
READ_NEW = READ_OLD + """  if (g_fdLayoutWide && (s_fdView == 2 || s_fdView == 4)) { /* FULLDEX_SCENES: the Pokedex's touch screen, its buttons' colours */
    GLint vp[4]; glGetIntegerv(GL_VIEWPORT, vp);
    auto at = [&](int x, int y, int *r, int *g, int *b) {
      const float vx = s_fdTouchRect[0] + x / 256.0f * s_fdTouchRect[2], vy = s_fdTouchRect[1] + y / 192.0f * s_fdTouchRect[3];
      unsigned char c[4] = {0, 0, 0, 0};
      glReadPixels(vp[0] + (int)(vx / FD_W3D * vp[2]), vp[1] + (int)((192.0f - vy) / 192.0f * vp[3]), 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, c);
      *r = c[0]; *g = c[1]; *b = c[2];
    };
    int r, g, b; bool list = false;
    at(60, 42, &r, &g, &b);
    if (g > 140 && g > r + 20 && b < 160) { at(60, 88, &r, &g, &b);
      if (b > 140 && g > 140 && r < 140) { at(60, 160, &r, &g, &b); list = g > 140 && g > r + 20 && b < 160; } }
    s_fdDexList = list;
  }
"""

PAIRS = [(DECL_OLD, DECL_NEW), (TOGGLE_OLD, TOGGLE_NEW), (QUAD_OLD, QUAD_NEW), (DRAW_OLD, DRAW_NEW), (TOUCH_OLD, TOUCH_NEW),
         (DRAWBOTH_OLD, DRAWBOTH_NEW), (READ_OLD, READ_NEW)]


def main():
    path = sys.argv[1]
    check = "--check" in sys.argv
    s = open(path, encoding="utf-8", newline="").read()
    todo = [(old, new) for old, new in PAIRS if new not in s]
    if not todo:
        print("%s: scenes already in" % path)
        return 0
    bad = [old.strip().splitlines()[0] for old, _ in todo if s.count(old) != 1]
    if bad:
        sys.exit("%s: not the expected sim_main.cpp (%s)" % (path, "; ".join(bad)))
    if check:
        print("%s: ok (%d to change)" % (path, len(todo)))
        return 0
    for old, new in todo:
        s = s.replace(old, new)
    open(path, "w", encoding="utf-8", newline="").write(s)
    print("%s: scenes (%d changes)" % (path, len(todo)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
