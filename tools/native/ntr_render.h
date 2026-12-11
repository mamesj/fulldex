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
static std::vector<uint8_t> s_flNow[2];
static Target s_extra[4]; /* HeartGold's and SoulSilver's Pokedex: its cover and pages as kept (screens 2 to 5) */
static Target s_shoes; /* HeartGold's and SoulSilver's Running Shoes bar and its label (NtrView::kShoes) */
static unsigned s_shoesMade = 0;
static Target s_wide, s_wideVar, s_wide3d, s_small[2], s_var[2][4], s_sm, s_bars, s_weather[2]; /* s_sm: SUN AND MOON's words */
static uint8_t s_varDrop[2][4];
static int s_varCount[2];
static GLuint s_pbo[2][3]; /* [frame][top, touch, the top's 3D alone] */
static bool s_pboFull[2] = {false, false};
static int s_pboAt = 0;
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
  glGenBuffers(6, &s_pbo[0][0]);
  for (int i = 0; i < 2; i++) for (int s = 0; s < 3; s++) {
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo[i][s]);
    glBufferData(GL_PIXEL_PACK_BUFFER, 256 * 192 * 4, NULL, GL_STREAM_READ);
  }
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  for (int s = 0; s < 2; s++) { s_px[s].assign(256 * 192, 0); s_fl[s].assign(256 * 192, 0x01); s_flNow[s].assign(256 * 192, 0x01); }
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
  glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
  glViewport(0, 0, t.w, t.h);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  glUseProgram(g2shaderProgramID);
  s_fdQuadMode = mode; s_fdDrop = drop;
  DrawEngine(sub);
  s_fdQuadMode = 0; s_fdDrop = 0;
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

static const bool s_fdTimes = getenv("FULLDEX_SCENE_TIMES") != nullptr; /* (FULLDEX_SCENE_TIMES=1: the cost of each part) */
static double s_tAll = 0, s_tPart[5];
static std::chrono::steady_clock::time_point s_tMark;
static void tMark(int k) { const auto n = std::chrono::steady_clock::now(); if (k >= 0) s_tPart[k] += std::chrono::duration<double, std::milli>(n - s_tMark).count(); s_tMark = n; }
static void tAllAdd(double ms) { s_tAll += ms; }
// The view of a layout: false when the layouts are off (the caller draws as before).
static bool FD_ViewFrame(int viewX, int viewY, int viewWidth, int viewHeight, int windowHeight) {
  using namespace FdR;
  if (!g_fdLayoutWide) return false;
  if (!s_fdViewTried) {
    s_fdViewTried = true;
    const char *code = FD_GameCode ? FD_GameCode() : nullptr;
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
  NtrView &V = *s_fdView;
  const float W = (float)FD_W3D;
  s_fdWinH = windowHeight;
  g_fdShowBottom = 0; /* (the layout says which screen shows) */
  s_fdViewRect[0] = viewX; s_fdViewRect[1] = windowHeight - viewY - viewHeight; s_fdViewRect[2] = viewWidth; s_fdViewRect[3] = viewHeight;

  const auto tStart = std::chrono::steady_clock::now();
  // Both screens at 256x192, read back (the last frame's, through the pixel buffers) for the layouts.
  // (The top screen is drawn once, widened, the view's size; its 256x192 is taken from that picture, each DS pixel's
  // own colour: the 2D is drawn with nearest pixels. The touch screen is drawn at 256x192.)
  Make(s_small[0], 256, 192, false);
  Make(s_small[1], 256, 192, false);
  tMark(-1);
  Make(s_wide, viewWidth, viewHeight, true);
  FD_DrawScreenTo(s_wide, 0, 1, 0);
  if (s_fdTimes) glFinish(); tMark(0);
  {
    const float x0 = (W - 256) / 2 / W * viewWidth, x1 = x0 + 256 / W * viewWidth;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s_wide.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_small[0].fbo);
    glBlitFramebuffer((GLint)(x0 + 0.5f), 0, (GLint)(x1 + 0.5f), viewHeight, 0, 0, 256, 192, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
  }
  FD_DrawScreenTo(s_small[1], 1, 3, 0);
  if (s_fdTimes) glFinish(); tMark(1);
  for (int s = 0; s < 2; s++) {
    glBindFramebuffer(GL_FRAMEBUFFER, s_small[s].fbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo[s_pboAt][s]);
    glReadPixels(0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, 0);
  }
  if (V.hgss) { /* (which top pixels are 3D: HeartGold's and SoulSilver's X menu strip is told by it) */
    Make(s_small3d, 256, 192, false);
    FD_DrawScreenTo(s_small3d, 0, 2, 0x80 | LAYER_BG1 | LAYER_BG2 | LAYER_BG3 | LAYER_OBJ | LAYER_BACKDROP);
    glBindFramebuffer(GL_FRAMEBUFFER, s_small3d.fbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo[s_pboAt][2]);
    glReadPixels(0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, 0);
  }
  if (s_fdTimes) glFinish(); tMark(2);
  s_pboFull[s_pboAt] = true;
  const int prev = s_pboAt ^ 1;
  if (s_pboFull[prev]) {
    for (int s = 0; s < 2; s++) {
      glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo[prev][s]);
      const uint8_t *p = (const uint8_t *)glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 256 * 192 * 4, GL_MAP_READ_BIT);
      if (p) {
        // (read bottom row first: turned the right way up, 0xRRGGBB)
        for (int y = 0; y < 192; y++) {
          const uint8_t *row = p + (191 - y) * 256 * 4;
          uint32_t *out = &s_px[s][y * 256];
          for (int x = 0; x < 256; x++) out[x] = (uint32_t)row[x * 4] << 16 | (uint32_t)row[x * 4 + 1] << 8 | row[x * 4 + 2];
        }
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        s_havePx = true;
      }
    }
    // (that frame's flags: its sprites, and the top's 3D where the 3D alone has the colour the screen shows)
    for (int s = 0; s < 2; s++) s_fl[s] = s_flNow[s];
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_pbo[prev][2]);
    if (!V.hgss) ; else if (const uint8_t *p = (const uint8_t *)glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 256 * 192 * 4, GL_MAP_READ_BIT)) {
      for (int y = 0; y < 192; y++) {
        const uint8_t *row = p + (191 - y) * 256 * 4;
        for (int x = 0; x < 256; x++) {
          const uint32_t c = (uint32_t)row[x * 4] << 16 | (uint32_t)row[x * 4 + 1] << 8 | row[x * 4 + 2];
          if (row[x * 4 + 3] > 8 && c == s_px[0][y * 256 + x] && s_fl[0][y * 256 + x] != 0x10) s_fl[0][y * 256 + x] = 0x40;
        }
      }
      glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }
  }
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  s_pboAt ^= 1;
  tMark(3);
  // (Which pixels are sprites: the sprite pictures DrawEngine made on the processor; the rest the first background.)
  for (int s = 0; s < 2; s++) {
    const int mainTop = (int)(s_reg_GX_POWCNT >> 15) ? 1 : 0;
    const bool sub = (s == 0) ? !mainTop : mainTop;
    const int top = (s == 0);
    u8 *buf[4] = { sub ? oam0sTex : oam0Tex, sub ? oam1sTex : oam1Tex, sub ? oam2sTex : oam2Tex, sub ? oam3sTex : oam3Tex };
    const size_t off = top ? 4 * 256 * 192 : 0;
    for (int y = 0; y < 192; y++) {
      const size_t row = (size_t)((top ? 383 - y : 191 - y) - (top ? 192 : 0)) * 256;
      for (int x = 0; x < 256; x++) {
        bool obj = false;
        for (int k = 0; k < 4 && !obj; k++) obj = ((const u32 *)(buf[k] + off))[row + x] != 0;
        s_flNow[s][y * 256 + x] = obj ? 0x10 : 0x01;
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
    static int wasOn = -1;
    if (wasOn < 0) wasOn = s_SIM_config.useTouchCursor ? 1 : 0;
    s_SIM_config.useTouchCursor = (wasOn || V.touchOnlyNow) ? 1 : 0;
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
    fprintf(stderr, "[fdx-scenes] layout %.2f ms, screens read %.2f ms a frame (top %.2f, touch %.2f, 3D and reads %.2f, maps %.2f, flags %.2f)\n", tPick / tN, s_tAll / tN,
      s_tPart[0] / tN, s_tPart[1] / tN, s_tPart[2] / tN, s_tPart[3] / tN, s_tPart[4] / tN);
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
