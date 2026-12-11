// tools/native/ntr_render.h -- the simulator's side of FullDex's single-screen layouts (tools/native/ntr_view.h),
// included by libntr's sim_main.cpp after DrawEngine (tools/native/ntr_scenes.py puts it there).
//
// Each frame of the wide view: the top screen drawn as before (the widened world, its 2D over it) into a picture the
// view's size, both screens drawn again at the DS's own 256x192 and read back for the layouts (a frame late, through
// pixel buffers, so the game never waits for the graphics chip), the layout picked (NtrView::Frame), and its pieces
// drawn into the window: the top screen's from the wide picture, the touch screen's from its own, a screen without
// some of its layers (Element::drop) drawn again without them; plain rectangles with their rounded corners and
// outlines; the colours a piece leaves out (Element::keys) left out. Touches go where the layout put the touch
// screen (MergedTouch). A layout of the top screen alone is drawn as before, straight into the window.
#pragma once
#include "ntr_view.h"
#include "sm_words.h"
#include <chrono>

// (s_fdViewOn, s_fdDrop, s_fdQuadMode, s_fdFrameNo and s_fdSunMoon are declared with FD_BuildQuad: ntr_scenes.py)
static NtrView *s_fdView = nullptr;
static bool s_fdViewTried = false;
static float s_fdViewRect[4];        // the view in the window (x, y from the window's bottom, w, h)
static int s_fdWinH = 0;             // the window's height
extern TPData s_tpData;

extern "C" void FD_Watch(const char *name, int *slot) { FD_WatchImpl(name, slot); }

namespace FdR {
struct Target { GLuint fbo = 0, tex = 0; int w = 0, h = 0; };
static Target s_small3d; /* the top screen's 3D alone (which pixels are 3D) */
static Target s_extra[4]; /* HeartGold's and SoulSilver's Pokedex: its cover and pages as kept (screens 2 to 5) */
static double s_tDraw[3]; /* (FULLDEX_SCENE_TIMES: targets made ready, engines drawn, the 3D read back) */
static Target s_shoes; /* HeartGold's and SoulSilver's Running Shoes bar and its label (NtrView::kShoes) */
static unsigned s_shoesMade = 0;
static Target s_wide, s_wideVar, s_wide3d, s_small[2], s_var[2][4], s_sm, s_bars, s_weather[2]; /* s_sm: SUN AND MOON's words */
static uint8_t s_varDrop[2][4];
static int s_varCount[2];
static GLuint s_pbo3d[3]; /* the 3D alone, read back into a ring of three: the one two frames old is mapped */
static int s_pbo3dAt = 0, s_pbo3dN = 0;
static std::vector<uint32_t> s_px3d; /* (its colours, 0xAABBGGRR, the right way up) */
static std::vector<uint32_t> s_px[2];
static std::vector<uint8_t> s_fl[2];
static bool s_havePx = false;
static std::vector<uint32_t> s_smPx(256 * 192, 0); /* SUN AND MOON's words, 0xRRGGBB (for the reference pictures) */
static GLuint s_prog = 0, s_vao = 0, s_vbo = 0;
static GLint u_mode, u_tex, u_col, u_alpha, u_keys, u_keyN, u_keyTol, u_keyGrey, u_keyRing, u_src, u_size, u_radius, u_flip, u_cut, u_holes, u_holeN;
static GLuint s_fill = 0; /* 1x1 white */

static void Make(Target &t, int w, int h, bool linear) {
  if (t.fbo && t.w == w && t.h == h) return;
  if (!t.fbo) { glGenFramebuffers(1, &t.fbo); glGenTextures(1, &t.tex); }
  t.w = w; t.h = h;
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, t.tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static GLuint Shader(GLenum kind, const std::string &src) {
  GLuint s = glCreateShader(kind);
  const char *p = src.c_str();
  glShaderSource(s, 1, &p, NULL);
  glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char log[1024]; glGetShaderInfoLog(s, sizeof log, NULL, log); fprintf(stderr, "[fdx-scenes] shader: %s\n", log); }
  return s;
}

// (The simulator's own shaders' #version line, so this one is for the same OpenGL: desktop or ES.)
static std::string Version() {
  std::string v = SIM::G2VertexShader ? SIM::G2VertexShader : "";
  size_t at = v.find("#version");
  if (at == std::string::npos) return "#version 330 core\n";
  return v.substr(at, v.find('\n', at) - at) + "\n#ifdef GL_ES\nprecision highp float;\n#endif\n";
}

static bool Init() {
  const std::string ver = Version();
  const std::string vs = ver + R"(
layout (location = 0) in vec2 pos;
layout (location = 1) in vec2 uv;
out vec2 vUv;
out vec2 vLocal;
void main() { vUv = uv; vLocal = pos; gl_Position = vec4(pos, 0.0, 1.0); }
)";
  // mode 0: a picture (src: its rectangle in the texture's pixels; keys left out), 1: a plain rectangle (radius:
  // its corners; size: its size in window pixels), 2: an outline round a rectangle (radius, width in u_cut.x)
  const std::string fs = ver + R"(
in vec2 vUv;
in vec2 vLocal;
out vec4 color;
uniform int mode;
uniform sampler2D tex;
uniform vec3 col;
uniform float alpha;
uniform vec3 keys[4];
uniform int keyN;
uniform float keyTol;
uniform float keyGrey;
uniform float keyRing;
uniform vec4 src;     // the piece's source rectangle (x, y, w, h: texture pixels)
uniform vec4 size;    // mode 1, 2: the rectangle (x, y, w, h: window pixels, y up)
uniform float radius; // window pixels
uniform vec2 flip;
uniform vec2 cut;     // mode 0: texture pixels right of x and below y (y up) are left out; mode 2: the outline's width
uniform vec4 holes[2]; // mode 0: texture pixel rectangles left out (x0, y0, x1, y1; y up)
uniform int holeN;
float box(vec2 p, vec2 h, float r) { vec2 q = abs(p) - h + vec2(r); return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r; }
void main() {
  if (mode == 0) {
    vec2 tsz = vec2(textureSize(tex, 0));
    vec2 sp = vUv * tsz;  // source pixel
    if (sp.x >= cut.x && sp.y <= cut.y) discard;
    for (int i = 0; i < 2; i++) if (i < holeN && sp.x >= holes[i].x && sp.y >= holes[i].y && sp.x < holes[i].z && sp.y < holes[i].w) discard;
    vec4 c = texture(tex, vUv);
    if (c.a < 0.01) discard;
    vec3 rgb = floor(c.rgb * 255.0 + 0.5);
    bool ring = keyRing <= 0.0 || min(min(sp.x - src.x, src.x + src.z - sp.x), min(sp.y - src.y, src.y + src.w - sp.y)) < keyRing;
    if (ring) {
      for (int i = 0; i < 4; i++) if (i < keyN && all(equal(rgb, keys[i]))) discard;
      if (keyTol > 0.0 && keyN > 0 && all(lessThanEqual(abs(rgb - keys[0]), vec3(keyTol)))) discard;
      if (keyGrey > 0.0) { float hi = max(rgb.r, max(rgb.g, rgb.b)), lo = min(rgb.r, min(rgb.g, rgb.b)); if (hi <= keyGrey && hi - lo <= 28.0) discard; }
    }
    color = vec4(c.rgb, alpha);
    return;
  }
  vec2 p = gl_FragCoord.xy - (size.xy + size.zw * 0.5);
  float d = box(p, size.zw * 0.5, radius);
  if (mode == 1) {
    float a = clamp(0.5 - d, 0.0, 1.0);
    if (a <= 0.0) discard;
    color = vec4(col, alpha * a);
  } else {
    float a = clamp(0.5 - (d - cut.x), 0.0, 1.0) * clamp(0.5 + d, 0.0, 1.0);
    if (a <= 0.0) discard;
    color = vec4(col, alpha * a);
  }
}
)";
  s_prog = glCreateProgram();
  GLuint v = Shader(GL_VERTEX_SHADER, vs), f = Shader(GL_FRAGMENT_SHADER, fs);
  glAttachShader(s_prog, v); glAttachShader(s_prog, f);
  glLinkProgram(s_prog);
  GLint ok = 0; glGetProgramiv(s_prog, GL_LINK_STATUS, &ok);
  if (!ok) { fprintf(stderr, "[fdx-scenes] the compositor's shader did not link: layouts off\n"); return false; }
  u_mode = glGetUniformLocation(s_prog, "mode"); u_tex = glGetUniformLocation(s_prog, "tex");
  u_col = glGetUniformLocation(s_prog, "col"); u_alpha = glGetUniformLocation(s_prog, "alpha");
  u_keys = glGetUniformLocation(s_prog, "keys"); u_keyN = glGetUniformLocation(s_prog, "keyN");
  u_keyTol = glGetUniformLocation(s_prog, "keyTol"); u_keyGrey = glGetUniformLocation(s_prog, "keyGrey");
  u_keyRing = glGetUniformLocation(s_prog, "keyRing"); u_src = glGetUniformLocation(s_prog, "src");
  u_size = glGetUniformLocation(s_prog, "size"); u_radius = glGetUniformLocation(s_prog, "radius");
  u_flip = glGetUniformLocation(s_prog, "flip"); u_cut = glGetUniformLocation(s_prog, "cut");
  u_holes = glGetUniformLocation(s_prog, "holes"); u_holeN = glGetUniformLocation(s_prog, "holeN");
  glGenVertexArrays(1, &s_vao); glGenBuffers(1, &s_vbo);
  glGenBuffers(3, s_pbo3d);
  for (int i = 0; i < 3; i++) { glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo3d[i]); glBufferData(GL_PIXEL_PACK_BUFFER, 256 * 192 * 4, NULL, GL_STREAM_READ); }
  s_px3d.assign(256 * 192, 0);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  for (int s = 0; s < 2; s++) { s_px[s].assign(256 * 192, 0); s_fl[s].assign(256 * 192, 0x01); }
  return true;
}

// a quad at window rectangle (x, y, w, h; y down) with texture coordinates (s0, t0) top left to (s1, t1)
static void Quad(float x, float y, float w, float h, float s0, float t0, float s1, float t1) {
  GLint vp[4]; glGetIntegerv(GL_VIEWPORT, vp);
  const float vpTop = (float)(s_fdWinH - vp[1] - vp[3]); /* (the viewport's top, y down) */
  const float x0 = (x - vp[0]) / vp[2] * 2 - 1, x1 = (x + w - vp[0]) / vp[2] * 2 - 1;
  const float y0 = 1 - (y - vpTop) / vp[3] * 2, y1 = 1 - (y + h - vpTop) / vp[3] * 2;
  const float d[24] = { x0, y0, s0, t0, x1, y0, s1, t0, x0, y1, s0, t1, x1, y0, s1, t0, x1, y1, s1, t1, x0, y1, s0, t1 };
  glBindVertexArray(s_vao);
  glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof d, d, GL_STREAM_DRAW);
  glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (void *)0);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (void *)8);
  glDrawArrays(GL_TRIANGLES, 0, 6);
}

// SUN AND MOON's words (sm_words.h, made from sm_buttons_art.h): the picture the buttons' words are cut from
// (SmButtons::kScreen), in the game's language, and their labels.
static void SmWordsMake() {
  const char *lang = getenv("FULLDEX_LANG");
  const SmWords *w = &kSmWords[0];
  for (const SmWords &k : kSmWords) if (lang && !strncmp(lang, k.lang, 2)) w = &k;
  std::vector<uint8_t> cov(256 * 192, 0);
  for (int i = 0, at = 0; i < w->coverLen && at < 256 * 192; i++) {
    if (w->cover[i] == 0 && i + 1 < w->coverLen) { at += w->cover[++i]; continue; }
    cov[at++] = w->cover[i];
  }
  std::vector<uint32_t> px(256 * 192, 0);
  SmButtons::State &st = SmButtons::S();
  for (int b = 0; b < SmButtons::COUNT; b++) {
    const int *l = w->label[b];
    st.label[b].x = l[0]; st.label[b].y = l[1]; st.label[b].w = l[2]; st.label[b].h = l[3];
    st.label[b].capTop = w->cap[b][0]; st.label[b].capH = w->cap[b][1];
    const uint32_t fill = SmButtons::LookOf(b).fill, ink = 0x100E12;
    for (int y = std::max(0, l[1] - 2); y < std::min(192, l[1] + l[3] + 2); y++)
      for (int x = std::max(0, l[0] - 2); x < std::min(256, l[0] + l[2] + 2); x++) {
        const float a = cov[y * 256 + x] / 255.0f;
        uint32_t c = 0;
        for (int sh = 0; sh <= 16; sh += 8) c |= (uint32_t)std::lround(((fill >> sh) & 0xFF) * (1 - a) + ((ink >> sh) & 0xFF) * a) << sh;
        /* (RGBA bytes, the DS's top row last: as the screens' pictures are, t up) */
        px[(191 - y) * 256 + x] = 0xFF000000u | (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF);
        s_smPx[y * 256 + x] = c;
      }
  }
  Make(s_sm, 256, 192, true);
  glBindTexture(GL_TEXTURE_2D, s_sm.tex);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
}
} // namespace FdR

// DrawEngine for one screen (0 top, 1 touch) into target t, drawn with quad mode `mode`, without the layers `drop`.
static void FD_DrawScreenTo(FdR::Target &t, int screen, int mode, uint8_t drop) {
  const int mainTop = (int)(s_reg_GX_POWCNT >> 15) ? 1 : 0;
  const BOOL sub = (screen == 0) ? (mainTop ? FALSE : TRUE) : (mainTop ? TRUE : FALSE);
  const auto t0 = std::chrono::steady_clock::now();
  glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
  glViewport(0, 0, t.w, t.h);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  glUseProgram(g2shaderProgramID);
  const auto t1 = std::chrono::steady_clock::now();
  s_fdQuadMode = mode; s_fdDrop = drop;
  DrawEngine(sub);
  s_fdQuadMode = 0; s_fdDrop = 0;
  const auto t2 = std::chrono::steady_clock::now();
  FdR::s_tDraw[0] += std::chrono::duration<double, std::milli>(t1 - t0).count(); /* (FULLDEX_SCENE_TIMES: the target made ready, the engine drawn) */
  FdR::s_tDraw[1] += std::chrono::duration<double, std::milli>(t2 - t1).count();
}

// The weather beside the top screen (Scene::weatherObj, weatherBg): its sprites, and the dust of a sandstorm's
// background three quarters over the world, repeated one screen to the left and right (merged.h's
// MergedWeatherPixel, MergedWeatherBgPixel).
template <class WX, class WY>
static void FD_ViewWeather(const Scene &sc, WX wx, WY wy, float unit) {
  using namespace FdR;
  for (int k = 0; k < 2; k++) {
    if (!(k ? sc.weatherBg : sc.weatherObj)) continue;
    const uint8_t keep = k ? sc.weatherBg : LAYER_OBJ;
    Make(s_weather[k], 256, 192, false);
    FD_DrawScreenTo(s_weather[k], 0, 2, (uint8_t)((LAYER_BG0 | LAYER_BG1 | LAYER_BG2 | LAYER_BG3 | LAYER_OBJ | LAYER_BACKDROP | LAYER_3D) & ~keep));
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport((GLint)s_fdViewRect[0], (GLint)s_fdViewRect[1], (GLsizei)s_fdViewRect[2], (GLsizei)s_fdViewRect[3]);
    glUseProgram(s_prog);
    glUniform1i(u_mode, 0); glUniform1f(u_alpha, k ? 0.75f : 1.0f); glUniform1i(u_keyN, 0); glUniform1f(u_keyTol, 0);
    glUniform1f(u_keyGrey, 0); glUniform1f(u_keyRing, 0); glUniform1i(u_holeN, 0); glUniform2f(u_cut, 1e9f, -1e9f);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, s_weather[k].tex);
    Quad(wx(-256), wy(0), 256 * unit, 192 * unit, 0, 1, 1, 0);
    Quad(wx(256), wy(0), 256 * unit, 192 * unit, 0, 1, 1, 0);
  }
}

static const bool s_fdTimes = getenv("FULLDEX_SCENE_TIMES") != nullptr && strcmp(getenv("FULLDEX_SCENE_TIMES"), "2") != 0; /* (2: the processor time alone, no glFinish) */ /* (FULLDEX_SCENE_TIMES=1: the cost of each part) */
static double s_tAll = 0, s_tPart[5];
static std::chrono::steady_clock::time_point s_tMark;
static void tMark(int k) { const auto n = std::chrono::steady_clock::now(); if (k >= 0) s_tPart[k] += std::chrono::duration<double, std::milli>(n - s_tMark).count(); s_tMark = n; }
static void tAllAdd(double ms) { s_tAll += ms; }
// The emulator's way (melonDS's SoftRenderer, which hands the layouts each screen and each pixel's layer as it draws):
// a screen's 256x192 picture and its per-pixel layers put together on the processor from the layers DrawEngine made
// this frame, by shaders/g2_fragment.glsl's own rules (layer order, sprite window, blending, master brightness),
// instead of the screen being drawn again and read back from the graphics chip. Only the 3D is the graphics chip's:
// its colours from a small read-back two frames old (px3d, 0xAABBGGRR as the layers are; null: none yet).
static void FD_Compose(int screen, uint32_t *out, uint8_t *fl, const uint32_t *px3d) {
  const int mainTop = (s_reg_GX_POWCNT >> 15) ? 1 : 0;
  const bool sub = screen == 0 ? !mainTop : mainTop;
  const size_t half = screen == 0 ? 192 * 256 : 0; /* (the top screen's rows are the buffers' upper half) */
  const u32 dispcnt = sub ? s_reg_GXS_DB_DISPCNT : s_reg_GX_DISPCNT;
  const bool bg0as3d = (dispcnt >> 3) & 1;
  bool bgOn[4];
  for (int n = 0; n < 4; n++) bgOn[n] = (dispcnt >> (8 + n)) & 1;
  const u16 cnt[4] = { sub ? s_reg_G2S_DB_BG0CNT : s_reg_G2_BG0CNT, sub ? s_reg_G2S_DB_BG1CNT : s_reg_G2_BG1CNT,
                       sub ? s_reg_G2S_DB_BG2CNT : s_reg_G2_BG2CNT, sub ? s_reg_G2S_DB_BG3CNT : s_reg_G2_BG3CNT };
  int pri[4], order[4];
  { int p[4]; for (int n = 0; n < 4; n++) p[n] = pri[n] = cnt[n] & 3;
    for (int i = 0; i < 4; i++) { int best = 0, bp = 0; for (int j = 0; j < 4; j++) { if (p[j] == 0xFF) continue; if (p[j] >= bp) { best = j; bp = p[j]; } } order[i] = best; p[best] = 0xFF; } }
  const int bldcnt = sub ? s_reg_G2S_DB_BLDCNT : s_reg_G2_BLDCNT, bldalpha = sub ? s_reg_G2S_DB_BLDALPHA : s_reg_G2_BLDALPHA;
  const int bldy = sub ? s_reg_G2S_DB_BLDY : s_reg_G2_BLDY, winout = sub ? s_reg_G2S_DB_WINOUT : s_reg_G2_WINOUT;
  const bool winOn = (dispcnt >> 15) & 1;
  const int bmode = (bldcnt >> 6) & 3;
  const int eva = std::min(16, bldalpha & 31), evb = std::min(16, (bldalpha >> 8) & 31), evy = std::min(16, bldy & 31);
  const u32 mb = sub ? s_reg_GXS_DB_MASTER_BRIGHT : s_reg_GX_MASTER_BRIGHT;
  const int mbMode = (mb >> 14) & 3, mbF = std::min(16, (int)(mb & 31));
  u8 br, bgc, bb; SIM_u16ToRGB(sub ? *(u16 *)&s_HW_DB_BG_PLTT[0] : *(u16 *)&s_HW_BG_PLTT[0], &br, &bgc, &bb);
  const u32 backdrop = 0xFF000000u | (u32)bb << 16 | (u32)bgc << 8 | br;
  const u32 *bg[4] = { (const u32 *)(sub ? bg0stex : bg0tex) + half, (const u32 *)(sub ? bg1stex : bg1tex) + half,
                       (const u32 *)(sub ? bg2stex : bg2tex) + half, (const u32 *)(sub ? bg3stex : bg3tex) + half };
  const u32 *obj[4] = { (const u32 *)(sub ? oam0sTex : oam0Tex) + half, (const u32 *)(sub ? oam1sTex : oam1Tex) + half,
                        (const u32 *)(sub ? oam2sTex : oam2Tex) + half, (const u32 *)(sub ? oam3sTex : oam3Tex) + half };
  const u32 *win = (const u32 *)(sub ? objWindowsTex : objWindowTex) + half;
  const bool use3d = bg0as3d && bgOn[0] && px3d && !sub; /* (px3d: given for the main engine's screen alone) */
  auto opaque = [](u32 c) { return (c >> 24) >= 26; }; /* (the shader's alpha > 0.1) */
  auto mix = [](u32 a, int fa, u32 b, int fb) -> u32 { /* a * fa/16 + b * fb/16, each channel at most 255 */
    const int r = std::min(255, (int)((a & 255) * fa + (b & 255) * fb) >> 4), g = std::min(255, (int)(((a >> 8) & 255) * fa + ((b >> 8) & 255) * fb) >> 4);
    const int bl = std::min(255, (int)(((a >> 16) & 255) * fa + ((b >> 16) & 255) * fb) >> 4);
    return 0xFF000000u | (u32)bl << 16 | (u32)g << 8 | (u32)r; };
  // (Row by row: each layer's row copied into a small buffer first, as the full-size layer buffers all line up in the
  // processor's cache and read side by side push one another out of it. Layers that are off are not read at all.)
  static u32 rowsBoth[2][10][256]; /* (one set a screen: the two screens are put together on two threads) */
  u32 (&rows)[10][256] = rowsBoth[screen & 1];
  u32 *L[5] = { rows[0], rows[1], rows[2], rows[3], nullptr }; /* the backgrounds (BG0: the 3D when it is), then the window */
  u32 *O[4] = { rows[5], rows[6], rows[7], rows[8] };
  bool objOn[4]; for (int j = 0; j < 4; j++) objOn[j] = (dispcnt & 0x1000) != 0;
  bool layerOn[4]; for (int n = 0; n < 4; n++) layerOn[n] = bgOn[n] && (n != 0 || !bg0as3d || use3d);
  const bool plain = !winOn && (bmode == 0 || !(bldcnt & 0x1F)) && mbMode == 0; /* (no window, no blending: the topmost wins) */
  // (No window, no blending: the layers from the front, the first solid one wins: sprites of a priority in front of
  // the backgrounds of the same priority, a lower background in front of a higher one of the same priority, as the
  // back-to-front drawing below has them; usually one or two looked at instead of all eight.)
  int front[8], nFront = 0;
  for (int p = 0; p < 4; p++) {
    if (objOn[p]) front[nFront++] = 4 + p;
    for (int n = 0; n < 4; n++) if (layerOn[n] && pri[n] == p) front[nFront++] = n;
  }
  for (int y = 0; y < 192; y++) {
    const size_t row = (size_t)(191 - y) * 256;
    for (int n = 0; n < 4; n++) if (layerOn[n]) memcpy(L[n], (n == 0 && bg0as3d) ? (const void *)(px3d + y * 256) : (const void *)(bg[n] + row), 1024);
    for (int j = 0; j < 4; j++) if (objOn[j]) memcpy(O[j], obj[j] + row, 1024);
    if (winOn) { L[4] = rows[4]; memcpy(L[4], win + row, 1024); }
    uint32_t *po = out + y * 256; uint8_t *pf = fl + y * 256;
    for (int x = 0; x < 256; x++) {
      auto layer = [&](int n) -> u32 { return layerOn[n] ? L[n][x] : 0; };
      u32 color = 0; int cur = 5, oamsDrawn = 0;
      if (plain) {
        for (int i = 0; i < nFront; i++) {
          const int f = front[i];
          const u32 c = f >= 4 ? O[f - 4][x] : L[f][x];
          if (opaque(c)) { color = c; cur = f >= 4 ? 4 : f; break; }
        }
        (void)oamsDrawn; (void)layer;
      } else {
        const bool inWin = winOn && opaque(L[4][x]);
        for (int k = 0; k < 4; k++) {
          const int n = order[k];
          for (int j = 3 - oamsDrawn; j > pri[n]; j--) { if (objOn[j] && opaque(O[j][x])) { color = O[j][x]; cur = 4; } oamsDrawn++; }
          if (winOn && !((winout >> (n + (inWin ? 8 : 0))) & 1)) continue;
          const u32 c = layer(n);
          if (!opaque(c)) continue;
          const bool t1 = (bldcnt >> n) & 1;
          if (bmode == 1 && t1) {
            int fa = eva, fb = evb;
            if (n == 0 && bg0as3d) { fa = (int)((c >> 24) * 16 + 127) / 255; fb = 16 - fa; }
            if (cur < 4 && ((bldcnt >> (8 + cur)) & 1)) { color = mix(c, fa, layer(cur), fb); cur = n; }
            else if (cur == 4 && ((bldcnt >> 12) & 1)) color = mix(c, fa, color, fb);
            else if (cur == 5 && ((bldcnt >> 13) & 1)) color = mix(c, fa, backdrop, fb); /* (the shader leaves it the backdrop's) */
            else { color = c; cur = n; }
          } else if (bmode == 2 && t1) { color = mix(c, 16 - evy, 0xFFFFFFFFu, evy); cur = n; }
          else if (bmode == 3 && t1) { color = mix(c, 16 - evy, 0, 0); cur = n; }
          else { color = c | 0xFF000000u; cur = n; }
        }
        for (int j = 3 - oamsDrawn; j >= 0; j--) if (objOn[j] && opaque(O[j][x])) { color = O[j][x]; cur = 4; }
      }
      if (cur == 5) color = backdrop;
      if (mbMode == 1) color = mix(color, 16 - mbF, 0xFFFFFFFFu, mbF);
      else if (mbMode == 2) color = mix(color, 16 - mbF, 0, 0);
      po[x] = (color & 255) << 16 | (color & 0xFF00) | ((color >> 16) & 255);
      pf[x] = cur == 4 ? LAYER_OBJ : cur == 5 ? LAYER_BACKDROP : (cur == 0 && bg0as3d) ? LAYER_3D : (uint8_t)(1 << cur);
    }
  }
}

// The touch screen put together on a thread of its own while this one does the top screen (SDL's threads: every
// platform the simulator is built for). FULLDEX_COMPOSE_THREAD=0: both on this thread.
// (FULLDEX_COMPOSE_ASYNC=1: both screens put together on the two threads while the frame goes on, and waited for at
// the start of the next frame's work, before anything changes the layers they read; the layouts then pick from the
// screens of the frame before. Off by default: on the Switch it took the 3 ms off this thread but the frame rate stayed
// 40.5 (three cores for the game, this thread and the two workers), not worth a frame late in the layouts.)
namespace FdR {
struct Cw { SDL_Thread *thread = nullptr; SDL_sem *go = nullptr, *done = nullptr; int screen = 1; uint32_t *out = nullptr; uint8_t *fl = nullptr; const uint32_t *px3d = nullptr; bool busy = false; };
static Cw s_cw[2];
static int CwMain(void *p) { Cw &c = *(Cw *)p; for (;;) { SDL_SemWait(c.go); FD_Compose(c.screen, c.out, c.fl, c.px3d); SDL_SemPost(c.done); } return 0; }
static bool CwReady() {
  static int tried = 0;
  if (!tried) {
    tried = 1;
    const char *e = getenv("FULLDEX_COMPOSE_THREAD");
    if (e && !strcmp(e, "0")) return false;
    for (int i = 0; i < 2; i++) {
      s_cw[i].go = SDL_CreateSemaphore(0); s_cw[i].done = SDL_CreateSemaphore(0);
      if (s_cw[i].go && s_cw[i].done) s_cw[i].thread = SDL_CreateThread(CwMain, i ? "fdx-compose1" : "fdx-compose0", &s_cw[i]);
    }
  }
  return s_cw[0].thread && s_cw[1].thread;
}
static void CwStart(int i, int screen, uint32_t *out, uint8_t *fl, const uint32_t *px3d) {
  Cw &c = s_cw[i]; c.screen = screen; c.out = out; c.fl = fl; c.px3d = px3d; c.busy = true; SDL_SemPost(c.go);
}
static void CwWait(int i) { if (s_cw[i].busy) { SDL_SemWait(s_cw[i].done); s_cw[i].busy = false; } }
static std::vector<uint32_t> s_pxNext[2]; static std::vector<uint8_t> s_flNext[2]; static bool s_asyncPending = false;
} // namespace FdR

// The view of a layout: false when the layouts are off (the caller draws as before).
static bool FD_ViewFrame(int viewX, int viewY, int viewWidth, int viewHeight, int windowHeight) {
  using namespace FdR;
  if (!g_fdLayoutWide) return false;
  if (!s_fdViewTried) {
    s_fdViewTried = true;
    const char *code = FD_GameCode();
    if (!code) fprintf(stderr, "[fdx-scenes] the game has no FD_GameCode (built without the fixes): layouts off\n");
    else if (!getenv("FULLDEX_NO_SCENES")) {
      // (BATTLE BUTTONS: FullDex's own setting, ssrecomp.cfg beside the save as eidos reads it, or the ini's)
      bool sunMoon = s_fdSunMoon != 0;
      {
        std::string cfg;
        if (const char *c = getenv("FDX_CONFIG")) cfg = c;
        else if (const char *sv = getenv("FULLDEX_SAVE")) {
          cfg = sv; const size_t sl = cfg.find_last_of("/\\");
          cfg = (sl == std::string::npos ? std::string(".") : cfg.substr(0, sl)) + "/ssrecomp.cfg";
        }
        if (FILE *f = cfg.empty() ? nullptr : fopen(cfg.c_str(), "r")) {
          char line[256];
          while (fgets(line, sizeof line, f)) if (!strncmp(line, "battle_buttons=", 15)) sunMoon = !strncmp(line + 15, "sunmoon", 7);
          fclose(f);
        }
      }
      NtrView *v = new NtrView();
      if (v->Init(code, ".", sunMoon) && FdR::Init()) s_fdView = v; else delete v;
      if (s_fdView && sunMoon) FdR::SmWordsMake();
      if (s_fdView) { /* (the Running Shoes label's key: Y on a pad, else the keyboard's key for Y) */
        std::string k = SDL_NumJoysticks() > 0 ? "Y" : SDL_GetKeyName((SDL_Keycode)s_SIM_config.padSettings.yKey);
        for (char &c : k) c = (char)toupper((unsigned char)c);
        if (k.empty() || k.size() > 10) k = "Y";
        s_fdView->shoesKey = k;
      }
    }
  }
  if (!s_fdView) return false;
  // (FULLDEX_SCENE_BISECT=1, for timing on a device: every 600 frames the next way of making the screens, and the frame
  // rate of each written to fdx-scenes-times.txt. 0 all, 1 no touch screen, 2 no 3D alone, 3 not put together, 4 the
  // wide top alone, 5 the layouts off (as before them), 6 the touch screen and the 3D drawn before the wide top)
  static const bool bisect = getenv("FULLDEX_SCENE_BISECT") != nullptr;
  static int bPhase = 0; static unsigned bN = 0;
  static std::chrono::steady_clock::time_point bT0 = std::chrono::steady_clock::now();
  if (bisect && ++bN == 600) {
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - bT0).count();
    char line[96]; snprintf(line, sizeof line, "[fdx-scenes] bisect way %d: %.1f fps\n", bPhase, 600 / s);
    fputs(line, stderr); if (FILE *tf = fopen("fdx-scenes-times.txt", "a")) { fputs(line, tf); fclose(tf); }
    bPhase = (bPhase + 1) % 7; bN = 0; bT0 = std::chrono::steady_clock::now();
  }
  const bool bNoTouch = bisect && (bPhase == 1 || bPhase == 4), bNo3d = bisect && (bPhase == 2 || bPhase == 4);
  // (bFirst: the touch screen and the 3D alone drawn before the wide top. Both screens' layers share textures (a half
  // each): sending the touch screen's after the big wide top was queued made the Switch's driver wait for that draw.
  // Measured on the Switch with the 3D read a frame later it was slower (35.5 fps against 40.5), so the wide top
  // comes first unless FULLDEX_SCENE_ORDER=1; bisect way 0 is that order too.)
  static const bool wideFirst = !(getenv("FULLDEX_SCENE_ORDER") && !strcmp(getenv("FULLDEX_SCENE_ORDER"), "1")); /* (Switch 11 Dec: 40.5 fps wide first, 35.5 touch first) */
  const bool bNoCompose = bisect && (bPhase == 3 || bPhase == 4), bFirst = bisect ? bPhase == 6 : !wideFirst;
  if (bisect && bPhase == 5) { if (s_asyncPending) { CwWait(0); CwWait(1); s_asyncPending = false; } s_fdViewOn = 0; return false; }
  NtrView &V = *s_fdView;
  const float W = (float)FD_W3D;
  s_fdWinH = windowHeight;
  g_fdShowBottom = 0; /* (the layout says which screen shows) */
  s_fdViewRect[0] = viewX; s_fdViewRect[1] = windowHeight - viewY - viewHeight; s_fdViewRect[2] = viewWidth; s_fdViewRect[3] = viewHeight;

  const auto tStart = std::chrono::steady_clock::now();
  // Both screens for the layouts as the emulator has them: each engine's layers drawn once this frame by DrawEngine
  // (the wide top for the view, the touch screen at 256x192 for its pieces), then each screen and its per-pixel layers
  // put together on the processor (FD_Compose). The 3D alone is drawn small and read back into a ring of pixel buffers,
  // the one from two frames ago mapped, so neither the game nor the graphics chip waits for the other.
  // (FULLDEX_3D_READ, how the 3D alone is read back (1 unless set): 0 into the ring of pixel buffers after it is drawn (the Switch's
  // driver waits there for all the drawing before it), 1 last frame's read at the start of this frame's work, 2 the
  // same only once its fence says the chip is done with it (else last frame's colours kept), 3 not read; "cycle":
  // each in turn for 600 frames, the frame rate and the read's cost written to fdx-scenes-times.txt)
  static const char *rmEnv = getenv("FULLDEX_3D_READ");
  static const bool rmCycle = rmEnv && !strcmp(rmEnv, "cycle");
  static int readMode = rmEnv && !rmCycle ? atoi(rmEnv) : 1; /* (1: on the Switch 26.6 fps with 0, 34.8 with 1, 11 Dec) */
  static unsigned rmN = 0, rmSkip = 0; static double rmRead = 0;
  static std::chrono::steady_clock::time_point rmT0 = std::chrono::steady_clock::now();
  if (rmCycle && ++rmN == 600) {
    const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - rmT0).count();
    char line[160]; snprintf(line, sizeof line, "[fdx-scenes] 3D read %d: %.1f fps, read %.2f ms a frame, %u not ready\n", readMode, 600 / sec, rmRead / 600, rmSkip);
    fputs(line, stderr); if (FILE *tf = fopen("fdx-scenes-times.txt", "a")) { fputs(line, tf); fclose(tf); }
    readMode = (readMode + 1) % 4; rmN = 0; rmSkip = 0; rmRead = 0; rmT0 = std::chrono::steady_clock::now();
  }
  static Target s_small3dAB[2]; static GLsync s_fence3d[2] = {}; static int s_ab = 0; static bool s_abHave[2] = {}, s_px3dFresh = false;
  if (s_asyncPending) { /* (last frame's screens: waited for before anything changes their layers or the 3D read into) */
    CwWait(0); CwWait(1);
    for (int i = 0; i < 2; i++) { s_px[i].swap(s_pxNext[i]); s_fl[i].swap(s_flNext[i]); }
    s_asyncPending = false; s_havePx = true;
  }
  if ((readMode == 1 || readMode == 2) && s_abHave[s_ab ^ 1]) { /* (last frame's 3D alone, before anything new is queued) */
    const int pv = s_ab ^ 1;
    bool ready = true;
    if (readMode == 2 && s_fence3d[pv]) { const GLenum r = glClientWaitSync(s_fence3d[pv], 0, 0); ready = r == GL_ALREADY_SIGNALED || r == GL_CONDITION_SATISFIED; }
    if (ready) {
      static std::vector<uint32_t> rd(256 * 192);
      const auto r0 = std::chrono::steady_clock::now();
      glBindFramebuffer(GL_FRAMEBUFFER, s_small3dAB[pv].fbo);
      glReadPixels(0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, rd.data());
      rmRead += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - r0).count();
      for (int y = 0; y < 192; y++) memcpy(&s_px3d[y * 256], &rd[(191 - y) * 256], 256 * 4);
      s_px3dFresh = true;
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
    } else rmSkip++;
  }
  Make(s_small[1], 256, 192, false);
  tMark(-1);
  Make(s_wide, viewWidth, viewHeight, true);
  if (bFirst) FD_DrawScreenTo(s_small[1], 1, 3, 0);
  if (!bFirst) FD_DrawScreenTo(s_wide, 0, 1, 0);
  if (s_fdTimes) glFinish(); tMark(0);
  if (!bNoTouch && !bFirst) FD_DrawScreenTo(s_small[1], 1, 3, 0);
  if (s_fdTimes) glFinish(); tMark(1);
  // (The 3D is the main engine's, on whichever screen the game shows that engine: the touch screen when it swaps them,
  // as Platinum's title screen does with Giratina. No 3D there: no 3D alone to draw or read back.)
  const int screen3d = (s_reg_GX_POWCNT >> 15) ? 0 : 1;
  const bool top3d = ((s_reg_GX_DISPCNT >> 3) & 1) && ((s_reg_GX_DISPCNT >> 8) & 1);
  if (!bNo3d && top3d && (readMode == 1 || readMode == 2)) { /* (drawn now, read at the start of the next frame) */
    Make(s_small3dAB[s_ab], 256, 192, false);
    FD_DrawScreenTo(s_small3dAB[s_ab], screen3d, screen3d ? 3 : 2, 0x80 | LAYER_BG1 | LAYER_BG2 | LAYER_BG3 | LAYER_OBJ | LAYER_BACKDROP);
    if (s_fence3d[s_ab]) glDeleteSync(s_fence3d[s_ab]);
    s_fence3d[s_ab] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    s_abHave[s_ab] = true; s_ab ^= 1;
  } else if (readMode == 1 || readMode == 2) s_abHave[0] = s_abHave[1] = false;
  if (readMode != 0) s_pbo3dN = 0;
  if (readMode == 3) s_px3dFresh = false;
  if (!bNo3d && top3d && readMode == 0) {
    { const auto r0 = std::chrono::steady_clock::now(); (void)r0; }
    Make(s_small3d, 256, 192, false);
    FD_DrawScreenTo(s_small3d, screen3d, screen3d ? 3 : 2, 0x80 | LAYER_BG1 | LAYER_BG2 | LAYER_BG3 | LAYER_OBJ | LAYER_BACKDROP);
    glBindFramebuffer(GL_FRAMEBUFFER, s_small3d.fbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo3d[s_pbo3dAt]);
    { const auto r0 = std::chrono::steady_clock::now();
      glReadPixels(0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, 0);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - r0).count();
      s_tDraw[2] += ms; rmRead += ms; }
    s_pbo3dAt = (s_pbo3dAt + 1) % 3;
    if (s_pbo3dN < 3) s_pbo3dN++;
  }
  if (s_fdTimes) glFinish(); tMark(2);
  if (bFirst) FD_DrawScreenTo(s_wide, 0, 1, 0);
  if (s_pbo3dN == 3 && !bNo3d && top3d) { /* (the oldest of the three: written two frames ago) */
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo3d[s_pbo3dAt]);
    if (const uint32_t *p = (const uint32_t *)glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 256 * 192 * 4, GL_MAP_READ_BIT)) {
      for (int y = 0; y < 192; y++) memcpy(&s_px3d[y * 256], p + (191 - y) * 256, 256 * 4);
      glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }
  }
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  tMark(3);
  const bool have3d = readMode == 0 ? s_pbo3dN == 3 : (readMode != 3 && s_px3dFresh);
  static const bool asyncOn = getenv("FULLDEX_COMPOSE_ASYNC") && !strcmp(getenv("FULLDEX_COMPOSE_ASYNC"), "1") && !getenv("FULLDEX_COMPOSE_CHECK");
  if (!bNoCompose) {
    const uint32_t *p3[2] = { have3d && screen3d == 0 ? s_px3d.data() : nullptr, have3d && screen3d == 1 ? s_px3d.data() : nullptr };
    if (CwReady() && asyncOn && s_havePx) {
      for (int i = 0; i < 2; i++) {
        if (s_pxNext[i].size() != 256 * 192) { s_pxNext[i].assign(256 * 192, 0); s_flNext[i].assign(256 * 192, 0x01); }
        CwStart(i, i, s_pxNext[i].data(), s_flNext[i].data(), p3[i]);
      }
      s_asyncPending = true;
    } else if (CwReady()) {
      CwStart(1, 1, s_px[1].data(), s_fl[1].data(), p3[1]);
      FD_Compose(0, s_px[0].data(), s_fl[0].data(), p3[0]);
      CwWait(1);
      s_havePx = true;
    } else { for (int s = 0; s < 2; s++) FD_Compose(s, s_px[s].data(), s_fl[s].data(), p3[s]); s_havePx = true; }
  }
  { /* (FULLDEX_COMPOSE_CHECK=1: each screen also read back from the graphics chip, waiting for it, and the pixels where the
     two differ counted, the 3D's aside: the processor's picture held against the graphics chip's) */
    static const bool check = getenv("FULLDEX_COMPOSE_CHECK") != nullptr;
    static long diff[2], seen = 0;
    if (check) {
      Make(s_small[0], 256, 192, false);
      const float x0 = (W - 256) / 2 / W * viewWidth, x1 = x0 + 256 / W * viewWidth;
      glBindFramebuffer(GL_READ_FRAMEBUFFER, s_wide.fbo); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_small[0].fbo);
      glBlitFramebuffer((GLint)(x0 + 0.5f), 0, (GLint)(x1 + 0.5f), viewHeight, 0, 0, 256, 192, GL_COLOR_BUFFER_BIT, GL_NEAREST);
      static std::vector<uint8_t> rb(256 * 192 * 4);
      for (int sc = 0; sc < 2; sc++) {
        glBindFramebuffer(GL_FRAMEBUFFER, s_small[sc].fbo);
        glReadPixels(0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, rb.data());
        long here = 0;
        for (int y = 0; y < 192; y++)
          for (int x = 0; x < 256; x++) {
            const uint8_t *q = &rb[((191 - y) * 256 + x) * 4];
            const uint32_t g = (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2], c = s_px[sc][y * 256 + x];
            if (s_fl[sc][y * 256 + x] == LAYER_3D) continue;
            int d = 0; for (int k = 0; k < 24; k += 8) d = std::max(d, std::abs((int)((g >> k) & 255) - (int)((c >> k) & 255)));
            if (d > 8) { diff[sc]++; here++; }
          }
        // (FULLDEX_COMPOSE_DUMP=1: the first 4 frames with over 500 pixels differing, both pictures as cmp-<frame>-<screen>-{cpu,gpu}.ppm)
        static const bool dump = getenv("FULLDEX_COMPOSE_DUMP") != nullptr;
        static int dumped = 0;
        if (dump && here > 500 && dumped < 4) {
          dumped++;
          for (int w = 0; w < 2; w++) {
            char fn[64]; snprintf(fn, sizeof fn, "cmp-%05u-%d-%s.ppm", s_fdFrameNo, sc, w ? "gpu" : "cpu");
            if (FILE *f = fopen(fn, "wb")) {
              fprintf(f, "P6 256 192 255\n");
              for (int y = 0; y < 192; y++)
                for (int x = 0; x < 256; x++) {
                  const uint8_t *q = &rb[((191 - y) * 256 + x) * 4];
                  const uint32_t c = s_px[sc][y * 256 + x];
                  const unsigned char rgb[3] = { w ? q[0] : (unsigned char)(c >> 16), w ? q[1] : (unsigned char)(c >> 8), w ? q[2] : (unsigned char)c };
                  fwrite(rgb, 1, 3, f);
                }
              fclose(f);
            }
          }
          const u32 dc = sc == 1 ? ((s_reg_GX_POWCNT >> 15) ? s_reg_GXS_DB_DISPCNT : s_reg_GX_DISPCNT) : 0;
          fprintf(stderr, "[fdx-scenes] frame %u: screen %d differs in %ld pixels (dispcnt %08x bldcnt %04x/%04x mb %08x/%08x)\n", s_fdFrameNo, sc, here,
                  (unsigned)dc, s_reg_G2_BLDCNT, s_reg_G2S_DB_BLDCNT, (unsigned)s_reg_GX_MASTER_BRIGHT, (unsigned)s_reg_GXS_DB_MASTER_BRIGHT);
        }
      }
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      if (++seen == 60) {
        char line[160]; snprintf(line, sizeof line, "[fdx-scenes] put together vs drawn: top %ld, touch %ld pixels differ a frame\n", diff[0] / seen, diff[1] / seen);
        fputs(line, stderr); if (FILE *tf = fopen("fdx-scenes-times.txt", "a")) { fputs(line, tf); fclose(tf); }
        diff[0] = diff[1] = 0; seen = 0;
      }
    }
  }
  tMark(4);
  if (getenv("FULLDEX_SCENE_TIMES")) tAllAdd(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count());
  ScreenImage screens[2] = {};
  for (int s = 0; s < 2; s++) { screens[s].pixels = s_px[s].data(); screens[s].flags = s_fl[s].data(); }
  {
    const u32 mb = s_reg_GX_POWCNT >> 15 ? s_reg_GX_MASTER_BRIGHT : s_reg_GXS_DB_MASTER_BRIGHT;
    V.topFaded = ((mb >> 14) & 3) && (mb & 0x1F) >= 16;
  }
  static const bool times = getenv("FULLDEX_SCENE_TIMES") != nullptr; /* (the layouts' cost, every 120 frames) */
  static double tPick = 0, tAll = 0; static int tN = 0;
  const auto t0 = std::chrono::steady_clock::now();
  const Scene &sc = V.Frame(W, screens, (s_reg_GX_POWCNT >> 15) != 0, s_fdUserBottom != 0);
  { // (a screen played only by touch: the simulator's stick touch cursor on, as the emulator's comes on there)
    // (the player's own setting kept: a value other than the one written here is theirs, changed in the menus)
    static int user = -1, wrote = -1;
    if (user < 0 || (s_SIM_config.useTouchCursor ? 1 : 0) != wrote) user = s_SIM_config.useTouchCursor ? 1 : 0;
    wrote = (user || V.touchOnlyNow) ? 1 : 0;
    s_SIM_config.useTouchCursor = wrote;
  }
  if (times) tPick += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  { // (FULLDEX_SCENE_REF=1 with FULLDEX_SHOT: at those frames the emulator's own compositor (merged.h) draws the same
    // layout from the same two screens, ref-<frame>.ppm, to hold the picture drawn here against)
    static unsigned n = 0;
    n++;
    static const char *ref = getenv("FULLDEX_SCENE_REF"), *shots = getenv("FULLDEX_SHOT");
    char key[24]; snprintf(key, sizeof key, ",%u,", n);
    if (ref && shots && strstr((std::string(",") + shots + ",").c_str(), key) && s_havePx) {
      std::vector<uint32_t> out;
      ScreenImage all[NtrView::kShoes + 1] = {};
      all[0] = screens[0]; all[1] = screens[1];
      for (int k = 2; k <= SmButtons::kScreen; k++) all[k].pixels = s_smPx.data();
      all[2].pixels = g_dexCover[0]; all[3].pixels = g_dexCover[1]; all[4].pixels = g_dexPages[0]; all[5].pixels = g_dexPages[1];
      all[NtrView::kShoes].pixels = V.shoesPic.data();
      MergedCompose(sc, all, viewWidth, viewHeight, out);
      char fn[64]; snprintf(fn, sizeof fn, "ref-%05u.ppm", n);
      if (FILE *f = fopen(fn, "wb")) {
        fprintf(f, "P6 %d %d 255\n", viewWidth, viewHeight);
        for (uint32_t c : out) { unsigned char rgb[3] = { (unsigned char)(c >> 16), (unsigned char)(c >> 8), (unsigned char)c }; fwrite(rgb, 1, 3, f); }
        fclose(f);
      }
      fprintf(stderr, "[fdx-scenes] frame %u: %s, the emulator's picture in %s\n", n, sc.name, fn);
    }
  }

  if (times && ++tN == 120) {
    char line[600];
    snprintf(line, sizeof line, "[fdx-scenes] layout %.2f ms, screens read %.2f ms a frame (top %.2f, touch %.2f, 3D %.2f, 3D read %.2f, put together %.2f)\n", tPick / tN, s_tAll / tN,
      s_tPart[0] / tN, s_tPart[1] / tN, s_tPart[2] / tN, s_tPart[3] / tN, s_tPart[4] / tN);
    snprintf(line + strlen(line) - 1, sizeof line - strlen(line) + 1, "; targets %.2f, engines %.2f, 3D readPixels %.2f\n", s_tDraw[0] / tN, s_tDraw[1] / tN, s_tDraw[2] / tN);
    snprintf(line + strlen(line) - 1, sizeof line - strlen(line) + 1, "; DrawEngine: sprites %.2f, backgrounds %.2f, sprites sent %.2f, rest %.2f, draw %.2f\n",
             s_fdDE[0] / tN, s_fdDE[1] / tN, s_fdDE[2] / tN, s_fdDE[3] / tN, s_fdDE[4] / tN);
    for (double &d : s_fdDE) d = 0;
    s_tDraw[0] = s_tDraw[1] = s_tDraw[2] = 0;
    fputs(line, stderr);
    if (FILE *tf = fopen("fdx-scenes-times.txt", "a")) { fputs(line, tf); fclose(tf); } /* (the Switch keeps no stderr) */
    for (double &d : s_tPart) d = 0;
    tPick = tAll = 0; s_tAll = 0; tN = 0;
  }
  // The top screen alone over the widened world (the overworld, a battle): drawn as before. (Otherwise the top
  // screen alone is the DS's picture at full height with bars beside it, as the emulator shows it.)
  const bool whole0 = !sc.items.empty() && sc.items[0].screen == 0 && sc.items[0].sx == 0 && sc.items[0].sw == 256 &&
                      sc.items[0].sy == 0 && sc.items[0].sh == 192 && sc.items[0].dx == 0 && sc.items[0].dy == 0 &&
                      sc.items[0].scale == 1.0f && (sc.wide || sc.edgeFill);
  const bool topOnly = sc.items.size() == 1 && whole0 && !sc.weatherObj && !sc.weatherBg && !sc.items[0].holeCount;
  s_fdViewOn = !topOnly;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(viewX, viewY, viewWidth, viewHeight);
  if (topOnly) { /* (the widened top as drawn above, as the simulator drew it before) */
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s_wide.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, viewWidth, viewHeight, viewX, viewY, viewX + viewWidth, viewY + viewHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glUseProgram(g2shaderProgramID);
    return true;
  }

  // The pictures the pieces come from: the wide top, each screen without the layers a piece leaves out.
  bool wantWide = false;
  s_varCount[0] = s_varCount[1] = 0;
  auto variant = [&](int s, uint8_t drop) -> Target * {
    for (int i = 0; i < s_varCount[s]; i++) if (s_varDrop[s][i] == drop) return &s_var[s][i];
    if (s_varCount[s] >= 4) return &s_small[s];
    const int i = s_varCount[s]++;
    s_varDrop[s][i] = drop;
    Make(s_var[s][i], 256, 192, false);
    FD_DrawScreenTo(s_var[s][i], s, s ? 3 : 2, drop);
    return &s_var[s][i];
  };
  for (const Element &el : sc.items) if (el.screen == 0 && !el.drop) wantWide = true;
  (void)wantWide; /* (s_wide: drawn above) */
  // (a hole in the first piece shows the world through it: the top screen's 3D alone, under it)
  const bool world = wantWide && !sc.items.empty() && sc.items[0].screen == 0 && sc.items[0].holeCount > 0;
  if (world) { Make(s_wide3d, viewWidth, viewHeight, true); FD_DrawScreenTo(s_wide3d, 0, 1, LAYER_BG1 | LAYER_BG2 | LAYER_BG3 | LAYER_OBJ | LAYER_BACKDROP); }
  std::vector<Target *> src(sc.items.size(), nullptr);
  for (size_t i = 0; i < sc.items.size(); i++) {
    const Element &el = sc.items[i];
    if (el.screen == SmButtons::kScreen) { src[i] = s_sm.tex ? &s_sm : nullptr; continue; }
    if (el.screen >= 2 && el.screen <= 5) {
      const int k = el.screen - 2;
      static unsigned made[4];
      if (made[k] != s_fdFrameNo) { /* (once a frame: the picture as main.cpp keeps it) */
        made[k] = s_fdFrameNo;
        const uint32_t *p = k < 2 ? g_dexCover[k] : g_dexPages[k - 2];
        static std::vector<uint32_t> up(256 * 192);
        for (int y = 0; y < 192; y++)
          for (int x = 0; x < 256; x++) {
            const uint32_t c = p[y * 256 + x];
            up[(191 - y) * 256 + x] = 0xFF000000u | (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF);
          }
        Make(s_extra[k], 256, 192, false);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, s_extra[k].tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, up.data());
      }
      src[i] = &s_extra[k];
      continue;
    }
    if (el.screen == NtrView::kShoes) {
      if (s_shoesMade != V.shoesPicSerial || !s_shoes.tex) {
        s_shoesMade = V.shoesPicSerial;
        static std::vector<uint32_t> up(256 * 192);
        for (int y = 0; y < 192; y++)
          for (int x = 0; x < 256; x++) {
            const uint32_t c = V.shoesPic[y * 256 + x];
            up[(191 - y) * 256 + x] = 0xFF000000u | (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF);
          }
        Make(s_shoes, 256, 192, false);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, s_shoes.tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, up.data());
      }
      src[i] = &s_shoes;
      continue;
    }
    if (el.screen < 0 || el.screen > 1) continue;
    const uint8_t drop = el.drop & (LAYER_BG0 | LAYER_BG1 | LAYER_BG2 | LAYER_BG3 | LAYER_OBJ | LAYER_BACKDROP | LAYER_3D);
    if (i == 0 && whole0 && drop) { /* (the widened top without some layers: the save's strip, as in the X menu) */
      Make(s_wideVar, viewWidth, viewHeight, true); FD_DrawScreenTo(s_wideVar, 0, 1, drop); src[i] = &s_wideVar; continue;
    }
    src[i] = drop ? variant(el.screen, drop) : el.screen == 0 ? &s_wide : &s_small[1];
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(viewX, viewY, viewWidth, viewHeight);
  {
    const uint32_t bg = sc.bgScreen >= 0 && s_havePx ? s_px[sc.bgScreen & 1][(sc.bgY & 191) * 256 + (sc.bgX & 255)] : sc.bgColor;
    glClearColor(((bg >> 16) & 0xFF) / 255.0f, ((bg >> 8) & 0xFF) / 255.0f, (bg & 0xFF) / 255.0f, 1);
    glEnable(GL_SCISSOR_TEST);
    glScissor(viewX, viewY, viewWidth, viewHeight);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
  }
  glUseProgram(s_prog);
  glUniform1i(u_tex, 0);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  const float unit = viewHeight / 192.0f, left = 128 - W / 2;
  // a base-pixel rectangle in the window (x, y down from the view's top)
  auto wx = [&](float bx) { return viewX + (bx - left) * unit; };
  const float wTop = (float)(windowHeight - viewY - viewHeight); /* the view's top in window pixels, y down */
  auto wy = [&](float by) { return wTop + by * unit; };
  glUniform1i(u_holeN, 0);
  glUniform2f(u_cut, 1e9f, -1e9f);
  if (world) {
    glUniform1i(u_mode, 0); glUniform1f(u_alpha, 1); glUniform1i(u_keyN, 0); glUniform1f(u_keyTol, 0); glUniform1f(u_keyGrey, 0); glUniform1f(u_keyRing, 0);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, s_wide3d.tex);
    Quad(wx(left), wy(0), W * unit, 192 * unit, 0, 1, 1, 0);
  }
  // (A screen alone at full height: the bars beside it in colours from its edges, MergedNarrowBars.)
  if (sc.softBars && s_havePx && !whole0) {
    static uint32_t bars[192 * 2];
    uint32_t l[192], r[192];
    MergedNarrowBars(screens[sc.items.empty() || sc.items[0].screen != 1 ? 0 : 1], l, r);
    for (int y = 0; y < 192; y++)
      for (int sd = 0; sd < 2; sd++) {
        const uint32_t c = sd ? r[y] : l[y];
        bars[(191 - y) * 2 + sd] = 0xFF000000u | (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF);
      }
    Make(s_bars, 2, 192, false);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, s_bars.tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 2, 192, GL_RGBA, GL_UNSIGNED_BYTE, bars);
    glUniform1i(u_mode, 0); glUniform1f(u_alpha, 1); glUniform1i(u_keyN, 0); glUniform1f(u_keyTol, 0); glUniform1f(u_keyGrey, 0); glUniform1f(u_keyRing, 0);
    Quad(wx(left), wy(0), (0 - left) * unit, 192 * unit, 0.25f, 1, 0.25f, 0);
    Quad(wx(256), wy(0), (left + W - 256) * unit, 192 * unit, 0.75f, 1, 0.75f, 0);
  }
  for (size_t i = 0; i < sc.items.size(); i++) {
    const Element &el = sc.items[i];
    if (i == 1 && whole0 && (sc.weatherObj || sc.weatherBg)) FD_ViewWeather(sc, wx, wy, unit);
    if (el.screen > 5 && el.screen != SmButtons::kScreen && el.screen != NtrView::kShoes) continue;
    const float w = el.sw * el.scale * el.stretchX, h = el.sh * el.scale;
    const float x = wx(el.dx), y = wy(el.dy), pw = w * unit, ph = h * unit;
    const float a = el.alpha / 255.0f;
    const float gy = windowHeight - (y + ph); /* (gl_FragCoord: y up) */
    if (el.border && el.screen >= -1) {
      const float bw = (el.borderWidth ? el.borderWidth : 6) / 8.0f * unit, r = el.borderRadius * unit;
      glUniform1i(u_mode, 2);
      glUniform3f(u_col, ((el.borderColor >> 16) & 0xFF) / 255.0f, ((el.borderColor >> 8) & 0xFF) / 255.0f, (el.borderColor & 0xFF) / 255.0f);
      glUniform1f(u_alpha, a);
      glUniform4f(u_size, x, gy, pw, ph);
      glUniform1f(u_radius, r);
      glUniform2f(u_cut, bw, 0);
      Quad(x - bw - 1, y - bw - 1, pw + 2 * bw + 2, ph + 2 * bw + 2, 0, 0, 0, 0);
    }
    if (el.screen < 0) {
      if (el.alpha == 0) continue;
      const uint32_t c = el.keys[0];
      glUniform1i(u_mode, 1);
      glUniform3f(u_col, ((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f);
      glUniform1f(u_alpha, a);
      glUniform4f(u_size, x, gy, pw, ph);
      glUniform1f(u_radius, el.borderRadius * unit);
      Quad(x, y, pw, ph, 0, 0, 0, 0);
      continue;
    }
    if (el.alpha == 0 || !src[i]) continue; /* (a touch area laid over a button, not drawn) */
    const Target &t = *src[i];
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    float s0, s1, t0, t1, qx = x, qw = pw;
    if (&t == &s_wide || &t == &s_wideVar) {
      // (the wide picture spans the view: base x left..left+W, y 0..192; the first piece of a layout over the top
      // screen at its place shows the whole width)
      const bool whole = i == 0 && whole0;
      float sx0 = el.sx - left, sx1 = el.sx + el.sw - left;
      if (whole) { sx0 = 0; sx1 = W; qx = wx(left); qw = W * unit; }
      s0 = sx0 / W; s1 = sx1 / W;
      t0 = 1 - el.sy / 192.0f; t1 = 1 - (el.sy + el.sh) / 192.0f;
    } else {
      s0 = el.sx / 256.0f; s1 = (el.sx + el.sw) / 256.0f;
      t0 = 1 - el.sy / 192.0f; t1 = 1 - (el.sy + el.sh) / 192.0f;
    }
    if (el.flipX) std::swap(s0, s1);
    if (el.flipY) std::swap(t0, t1);
    glUniform1i(u_mode, 0);
    glUniform1f(u_alpha, a);
    int n = 0;
    float keys[12];
    for (int k = 0; k < 4; k++) if (el.keys[k] != 0xFFFFFFFFu) {
      keys[n * 3] = (float)((el.keys[k] >> 16) & 0xFF); keys[n * 3 + 1] = (float)((el.keys[k] >> 8) & 0xFF); keys[n * 3 + 2] = (float)(el.keys[k] & 0xFF); n++;
    }
    glUniform3fv(u_keys, 4, keys);
    glUniform1i(u_keyN, n);
    glUniform1f(u_keyTol, (float)el.keyTolerance);
    glUniform1f(u_keyGrey, (float)el.keyGrey);
    // (in the texture's pixels: the ring and the cut corner, measured from the piece's source rectangle, y up)
    const float k = (float)t.w / (&t == &s_wide || &t == &s_wideVar ? W : 256.0f);
    glUniform1f(u_keyRing, el.keyRing * k);
    glUniform4f(u_src, std::min(s0, s1) * t.w, std::min(t0, t1) * t.h, std::fabs(s1 - s0) * t.w, std::fabs(t1 - t0) * t.h);
    // (a DS pixel of this screen in the texture's pixels: x across, y up)
    const float ox = &t == &s_wide || &t == &s_wideVar ? -left : 0.0f;
    auto px = [&](float dsx) { return (dsx + ox) * k; };
    auto py = [&](float dsy) { return t.h - dsy * (float)t.h / 192.0f; };
    if (el.cutX < 256 || el.cutY < 192) glUniform2f(u_cut, px((float)el.cutX), py((float)el.cutY));
    else glUniform2f(u_cut, 1e9f, -1e9f);
    float hv[8] = {0};
    const int hn = world && i == 0 ? std::min(el.holeCount, 2) : 0;
    for (int h = 0; h < hn; h++) {
      hv[h * 4] = px((float)el.holes[h][0]); hv[h * 4 + 1] = py((float)el.holes[h][3]);
      hv[h * 4 + 2] = px((float)el.holes[h][2]); hv[h * 4 + 3] = py((float)el.holes[h][1]);
    }
    glUniform4fv(u_holes, 2, hv);
    glUniform1i(u_holeN, hn);
    Quad(qx, y, qw, ph, s0, t0, s1, t1);
  }
  if (sc.items.size() == 1 && whole0 && (sc.weatherObj || sc.weatherBg)) FD_ViewWeather(sc, wx, wy, unit);
  glUseProgram(g2shaderProgramID);
  glBindVertexArray(g2vertexArray);
  return true;
}

// A touch at window pixel (x, y): where the layout put the touch screen; false: not on it.
extern "C" int FD_ViewTouch(int x, int y, int *tx, int *ty) {
  if (!s_fdView) return -1;
  if (!s_fdViewOn) return 0; /* (the top screen alone: nothing to touch) */
  const float W = (float)FD_W3D, unit = s_fdViewRect[3] / 192.0f;
  /* (s_fdViewRect: x, y from the window's bottom; touches: y down) */
  int wh = 0, ww = 0; SDL_GetWindowSize(window, &ww, &wh);
  const float top = wh - s_fdViewRect[1] - s_fdViewRect[3];
  const float bx = 128 - W / 2 + (x - s_fdViewRect[0]) / unit, by = (y - top) / unit;
  int ox = 0, oy = 0;
  if (s_fdView->ShoesHit(bx, by)) { /* (the Running Shoes bar under the X menu: a new press toggles it) */
    static unsigned last = 0;
    if (last + 2 < s_fdView->frame || !last) s_fdView->ShoesStart();
    last = s_fdView->frame;
    return 0;
  }
  if (!MergedTouch(s_fdView->scene, bx, by, ox, oy)) return 0;
  *tx = std::clamp(ox, 0, 255); *ty = std::clamp(oy, 0, 191);
  return 1;
}

// The battle strip's keys (NtrView::Keys): the keys it takes from the game, and its touches.
static void FD_ViewKeys() {
  if (!s_fdView) return;
  const u16 held = (u16)(~s_reg_PAD_KEYINPUT & 0x3FF);
  bool touching = false; int tx = 0, ty = 0;
  static bool was = false;
  const uint32_t hide = s_fdView->Keys(held, FdR::s_havePx ? FdR::s_px[1].data() : nullptr, touching, tx, ty);
  s_reg_PAD_KEYINPUT = (u16)(s_reg_PAD_KEYINPUT | (hide & 0x3FF));
  { /* (HeartGold's and SoulSilver's Running Shoes under the X menu: Y, and the steps that toggle it) */
    vu16 *xy = (vu16 *)HW_BUTTON_XY_BUF;
    bool hideY = false;
    const uint32_t press = s_fdView->ShoesKeys(!(*xy & 0x800), hideY, touching, tx, ty);
    if (hideY) *xy = (u16)(*xy | 0x800);
    /* (the keys pressed for it are let go again after: the simulator's own keys only change on a key's event) */
    static uint32_t pressed = 0;
    if ((pressed & 2) && !(press & 2)) s_reg_PAD_KEYINPUT = (u16)(s_reg_PAD_KEYINPUT | 2);
    if ((pressed & (1u << 10)) && !(press & (1u << 10))) *xy = (u16)(*xy | 0x400);
    if (press & 2) s_reg_PAD_KEYINPUT = (u16)(s_reg_PAD_KEYINPUT & ~2);
    if (press & (1u << 10)) *xy = (u16)(*xy & ~0x400);
    pressed = press;
  }
  if (touching) { s_tpData.x = (u16)tx; s_tpData.y = (u16)ty; s_tpData.touch = 1; s_tpData.validity = 0; }
  else if (was) s_tpData.touch = 0;
  was = touching;
}
