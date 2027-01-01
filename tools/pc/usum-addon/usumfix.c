/* usumfix: a stand-in SDL2.dll for FullDex's 3DS program (omega-nx, "Pokemon ORAS.exe" and
 * "Pokemon ORAS (Vulkan).exe") that gives Pokemon Ultra Sun and Ultra Moon's battles real
 * single-screen buttons in the one-screen layout.
 *
 * Every SDL function goes on to the program's own SDL2 (renamed SDL2_real.dll). On top of that:
 *  - OpenGL: the program's GL calls are watched (wglGetProcAddress / GetProcAddress hooked),
 *  - Vulkan: vkGetInstanceProcAddr is wrapped (the exe's GetProcAddress hooked, as ash loads it),
 * so that each frame we know where the program draws the game's bottom screen ("Battle Buttons:
 * Whole screen" puts it in a box in the corner) and which texture or image holds it. A small copy
 * of the bottom screen is read back each frame to tell which battle menu it shows; while it shows
 * one we know, the box is held back and the menu is drawn instead from the game's own pictures,
 * cut out of the bottom screen and laid out over the battle. Clicks and taps on the new buttons go
 * to the program as clicks on the matching place in the box. With "Menus: Laid out" the field's X
 * menu, which the program shows in pieces of the bottom screen, is drawn anew in the same places.
 * Pokemon X and Y get only their X menu, drawn anew. X Legacy and Y Legacy get their X menu, battle
 * buttons, party screen and Bag popups drawn from the game's own art.
 * Other games' folders may hold it too: for them it only passes SDL through.
 *
 * Linux: usumfix.so, which FullDex starts the program with (LD_PRELOAD, frontend/n3ds.h), as the program has
 * no SDL2.dll to stand in for. It points the program's own imports of dlsym (how the program finds OpenGL ES,
 * EGL and Vulkan) and SDL_PollEvent (and, for X Legacy and Y Legacy, its keyboard and controller reads) at ours,
 * in its global offset table, and exports nothing; the rest is as on Windows. There it works for X, Y and their
 * Legacy hacks only, so far. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#define _GNU_SOURCE
#include <dlfcn.h>
#include <elf.h>
#include <limits.h>
#include <link.h>
#include <sys/mman.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#ifdef _WIN32
#define USUMFIX_EXPORT __declspec(dllexport)
#else
/* (Linux: Windows's names for what we use of it) */
typedef pthread_mutex_t CRITICAL_SECTION;
static void InitializeCriticalSection(CRITICAL_SECTION *c)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(c, &a);
}
#define EnterCriticalSection pthread_mutex_lock
#define LeaveCriticalSection pthread_mutex_unlock
#define MAX_PATH 4096
#endif
static unsigned long cur_tid(void)
{
#ifdef _WIN32
    return GetCurrentThreadId();
#else
    return (unsigned long)pthread_self();
#endif
}

/* ================================================================== common */
static char here[MAX_PATH];          /* the program's folder, with a trailing (back)slash */
static FILE *logf_;
static int debug_on;
static CRITICAL_SECTION log_cs;
static const char *path_here(const char *name)
{
    static char b[4][MAX_PATH + 64];
    static int k;
    char *p = b[k++ & 3];
    snprintf(p, MAX_PATH + 64, "%s%s", here, name);
    return p;
}
static int file_here(const char *name)
{
#ifdef _WIN32
    return GetFileAttributesA(path_here(name)) != INVALID_FILE_ATTRIBUTES;
#else
    return access(path_here(name), F_OK) == 0;
#endif
}
static void lg(const char *fmt, ...)
{
    if (!debug_on) return;
    EnterCriticalSection(&log_cs);
    if (!logf_) logf_ = fopen(path_here("usumfix.log"), "w");
    if (logf_) {
        va_list a; va_start(a, fmt); vfprintf(logf_, fmt, a); va_end(a);
        fputc('\n', logf_); fflush(logf_);
    }
    LeaveCriticalSection(&log_cs);
}
static int game_on;         /* this folder holds a game we work in: 1 Ultra Sun or Ultra Moon, 2 X or Y */
static int game_xy;         /* X or Y (and X Legacy, Y Legacy) */
static int xy_legacy;       /* X Legacy or Y Legacy: the one-screen layout made for them (X and Y keep just their X menu) */
static int fix_off;         /* usumfix_off.txt: leave the program's own battle screen be */
static unsigned frame;      /* frames shown */
static float bot_res = 1;   /* the program's pixels to one of the 3DS's on the bottom screen (the Resolution setting) */

/* ====================================================== the model we draw
 * A quad is drawn over its destination rectangle (window pixels, from the top left) and filled
 * by its kind: the game's bottom screen (src in bottom-screen pixels, 320x240, upright), a solid
 * colour, a glow round a shape, a picture of our own atlas, a panel's body (a gradient of the
 * game's own colours), or a gradient across. A convex polygon (up to 8 points, in src units) cuts it out, rounded by
 * misc.y, with edges smoothed over one window pixel (K_ART with misc.z, the program's pixels to one of the 3DS's:
 * enlarged blending only where two of those pixels meet, as the program shows its own pieces). For our own panels
 * src is the destination
 * itself, so their outlines are in window pixels. K_DISC is one of the game's round buttons as a whole circle: src is
 * measured from its centre (bottom-screen px), [13] that centre, the circle's radius and its face's, [14] the foot and
 * right edge of the bottom screen from the centre (past them the ring runs on round, mirrored), the hue its colours turn
 * to at the foot there, [15] a label on its face moved to the middle and enlarged [16] (x: how much). K_ICON is an item's
 * picture from our own texture (usum_bag.h; src its pixels), bound where the atlas is; tinted by misc[3] as K_ART. The
 * layout of 24 vec4s is the one the shaders read. */
enum { K_ART, K_SOLID, K_GLOW, K_ATLAS, K_COPY, K_BODY, K_ARTBODY, K_GRAD, K_DISC, K_ICON };
typedef struct {
    float dst[4];      /* x, y, w, h: window pixels from the top left */
    float src[4];      /* x0, y0, x1, y1: bottom-screen pixels (K_ART), atlas pixels (K_ATLAS) */
    float info[4];     /* kind, number of polygon points, src units per window pixel, glow width (src units) */
    float col[4];      /* the solid colour, or the tint (K_ART, by misc[3]), straight alpha */
    float col2[4];     /* the glow's colour */
    float poly[4][4];  /* 8 points (x, y) in src units, in order round the shape */
    float misc[4];     /* alpha, rounding (src units), unused, tint amount */
    float win[4];      /* the target's width and height, y flipped (1) or not (0), unused */
    float uvm[2][4];   /* bottom-screen pixel to texture: u = uvm[0].x * x + uvm[0].y * y + uvm[0].z */
    float pad[3][4];   /* K_ART: [0] the mask, or the saved picture (atlas x, y of the bottom-screen point x, y), [1] (turned a quarter
                          left, masked, the picture from our saved copy, its colours' spacing), [2] (where the picture is taken from,
                          moved by x, y; held right of column z if w); K_BODY: [0] the panel (x, y, w, h), [1] (gloss, shade) */
    float ext[8][4];   /* K_BODY: its colour at 7 heights, top to bottom; K_ARTBODY: [0] the art's clean rectangle, [1] the rows left out;
                          K_GRAD: [0] the colour at the far end, [1] where the gradient runs from and to (src x, or
                          src y if [1][2]);
                          K_ART: [2] something covers what is left of column x: there the picture is that right of it mirrored about
                          the line y, or else column x itself (column x, line y, row z, w: in the shades row z has up to w each
                          side of the line, or < 0 as it is);
                          K_ART: [0].y 4: the alpha from the pixel's shade between [1].z (none) and [1].w (all), in col (ink);
                          K_ART, K_SOLID, K_GLOW, K_GRAD: [5] an ellipse-ended shape instead of the polygon (end radius across, the line
                          K_ART mirrors off-screen points about, mirror on, shape on), [6] (the ends' centres x0, x1, their
                          y, the radius up and down); any kind: [7] the shape from our atlas instead (on, atlas x, y of src
                          0, 0, steps a src unit) */
} Quad;                /* 384 bytes, 24 vec4 */
#define NU 24
#define MAXQ 900      /* (the party screen's six cards, their letters) */
typedef char quad_is_384[sizeof(Quad) == 384 ? 1 : -1];
static Quad quads[MAXQ];
static int nquads;
static float bot_uvm[2][4] = { { 0, -1.0f / 240, 1, 0 }, { -1.0f / 320, 0, 1, 0 } };   /* the program's texture holds the 3DS's turned picture */
/* our copies of the bottom screen are upright: top row first in Vulkan, last in OpenGL */
static float art_uvm[2][4] = { { 1.0f / 320, 0, 0, 0 }, { 0, 1.0f / 240, 0, 0 } };
static const float art_uvm_gl[2][4] = { { 1.0f / 320, 0, 0, 0 }, { 0, -1.0f / 240, 1, 0 } };
static const float art_uvm_vk[2][4] = { { 1.0f / 320, 0, 0, 0 }, { 0, 1.0f / 240, 0, 0 } };
#define NSLOT 7              /* copies of the bottom screen, each read back; we draw from the one last read (and
                                behind the party screen's choices from the one of the party, see ps_behind, and while
                                two of the party change places from the one of the screen before, see sw_draw) */
#define CW 1280              /* a copy's size: four times the 3DS's */
#define CH 960
static int art_slot = -1, ps_kept = -1;   /* the copy we draw from; the copy of the party screen held for its choices */
static int ps_held = -1;                   /* and of a later look at it, to take that one's place */
static int sw_ref = -1;                    /* and of the party as it was asked to move one of its own */
static int bag_kept = -1;                  /* and of the Bag's list as it stood, for its popups (see bag_under) */
static unsigned char quad_kept[MAXQ];      /* the quads drawn from a held copy: 1, ps_kept; 2, sw_ref; 3, bag_kept */

/* what the backends saw this frame */
static float win_w = 1280, win_h = 720;   /* the picture's size */
/* the battle is laid out in the frame of the top screen's picture (the window, less any bars the Aspect ratio setting
   leaves): lay_w x lay_h, its top left at lay_off in the window; the quads and presses are moved there afterwards */
static float lay_w = 1280, lay_h = 720, lay_off[2];
static float box[4];                      /* where the program puts the bottom screen: x, y, w, h (window pixels, from the top) */
static int box_on;                        /* the bottom screen is shown in a box this frame */
static int ui_on;                         /* our menu is drawn this frame (and the box is held back) */
static int seen_bottom;                   /* the bottom screen was drawn (in a box or hidden) this frame */
static int box_n;                         /* how many times this frame (more than one: the program's own pieces, "Buttons only") */
static float top_rect[4];                 /* where the top screen went this frame, window pixels from the top */
static int top_seen;
/* the draws of the bottom screen this frame: where each went (window px from the top: x, y, w, h) and the part of
   the bottom screen it shows (x, y, w, h); the program's "Menu layouts" draw its menus in such pieces */
#define MAXPC 24
typedef struct { float dst[4], src[4]; } Pc;
static Pc pc_cur[MAXPC]; static int pc_n;
static int ui_box;                        /* our battle menu was drawn last frame: the box is held back */
static int xm_hold;                       /* our X menu was drawn last frame: its pieces and the program's L/R strip are held back */
static int ui_watch;                      /* (Legacy hacks) our drawing or the program's menu was up: its UI is looked at */
static float xm_zone[4];                  /* where the program's L/R strip is: x0, y0, x1, y1 (window px from the top) */
static float clk[4];                      /* this frame's clock, bottom left: x0, y0, x1, y1 (window px from the top) */
static int ui_menu;                       /* this frame's UI covers the whole window: the program's own menu (Esc) */
static int xb_fought;                     /* a battle's screen has been seen since there was last no box */
static unsigned box_blank;                /* the frame a blank box was last left out: so is the touch's square on it */
static int msg_menu;                      /* last frame had one of our menus with words where the clock goes */
static int hw_at_clock(void);            /* a message box found in the top screen's bottom left corner */
/* a mesh of the program's UI: noted if it lies in the clock's corner. 1 for the clock in a battle, or on Options or
   the party screen's choices, or over a box that reaches that corner, where it lies over the start of the game's words
   ("What will ... do?", a message's second line): it is not to be drawn then */
static int saw_ui(float x0, float y0, float x1, float y1)
{
    if (x0 < 0.02f * win_w && y0 < 0.02f * win_h && x1 > 0.98f * win_w && y1 > 0.98f * win_h) ui_menu = 1;
    if (x1 <= x0 || y1 <= y0 || x0 > 0.06f * win_w || x1 > 0.3f * win_w || y0 < 0.85f * win_h || y1 < 0.92f * win_h) return 0;
    if ((xb_fought || msg_menu) && !fix_off && !ui_menu) return 1;
    if (y0 >= 0.91f * win_h && x1 <= 0.15f * win_w && !ui_menu && hw_at_clock()) return 1;   /* (the clock alone) */
    if (clk[2] <= clk[0]) { clk[0] = x0; clk[1] = y0; clk[2] = x1; clk[3] = y1; return 0; }
    if (x0 < clk[0]) clk[0] = x0;
    if (y0 < clk[1]) clk[1] = y0;
    if (x1 > clk[2]) clk[2] = x1;
    if (y1 > clk[3]) clk[3] = y1;
    return 0;
}
static int xm_piece_of(const float *src);
/* a draw of the bottom screen: where it went, and whether it is a whole box (not one of the program's cut pieces) */
static void saw_bottom(float x, float ytop, float w, float h, int cut, const float *src)
{
    seen_bottom = 1;
    int vis = w > 2 && h > 2 && ytop < win_h && x < win_w;
    if (!vis) return;
    if (pc_n < MAXPC) {
        Pc *p = &pc_cur[pc_n++];
        p->dst[0] = x; p->dst[1] = ytop; p->dst[2] = w; p->dst[3] = h;
        if (src) memcpy(p->src, src, sizeof p->src);
        else { p->src[0] = 0; p->src[1] = 0; p->src[2] = 320; p->src[3] = 240; }
    }
    box_n++;
    if (cut || box_n > 1) { box_on = 0; return; }
    box_on = 1;
    box[0] = x; box[1] = ytop; box[2] = w; box[3] = h;
}
/* (the frame's largest draw of it: as the X menu's cursor moves, the program also draws thin strips with it) */
static void saw_top(float x, float ytop, float w, float h)
{
    if (xy_legacy && top_seen && w * h < top_rect[2] * top_rect[3]) return;
    top_seen = 1; top_rect[0] = x; top_rect[1] = ytop; top_rect[2] = w; top_rect[3] = h;
}
/* the top screen is the big one: across or down the window, or nearly (Aspect ratio "Integer scale" scales it by
   whole pixels, leaving bars: at 1920x1080 it is 1600x960) */
static int top_big(void) { return top_seen && (top_rect[2] >= 0.72f * win_w || top_rect[3] >= 0.72f * win_h); }
/* the one-screen layout: the top screen fills the window and the bottom screen is a box on it */
static int one_screen(void)
{
    if (!box_on || !top_big()) return 0;
    float cx = box[0] + box[2] / 2, cy = box[1] + box[3] / 2;
    return cx >= top_rect[0] && cx <= top_rect[0] + top_rect[2] && cy >= top_rect[1] && cy <= top_rect[1] + top_rect[3]
        && fabsf(box[2] / box[3] - 4.0f / 3.0f) < 0.05f && box[2] < 0.7f * win_w;
}

/* the bottom screen as last read back: 320x240, upright, top row first, RGBA */
static unsigned char rb[240][320][4];
static unsigned rb_frame;                 /* the frame it shows */
static int rb_ok;
static int rb_slot = -1;                  /* the copy it was read from */
static unsigned copy_frame[NSLOT];        /* the frame each copy holds */

static int art_redrawn;                 /* the program redraws its art (a texture pack, Texture Upscaling): left as it comes */
static void q_reset(void) { nquads = 0; }
static Quad *q_add(int kind, float x, float y, float w, float h)
{
    if (nquads >= MAXQ) return NULL;
    quad_kept[nquads] = 0;
    Quad *q = &quads[nquads++];
    memset(q, 0, sizeof *q);
    q->dst[0] = x; q->dst[1] = y; q->dst[2] = w; q->dst[3] = h;
    q->info[0] = (float)kind;
    q->misc[0] = 1;
    q->col[0] = q->col[1] = q->col[2] = q->col[3] = 1;
    q->win[3] = (float)art_redrawn;
    return q;
}
static void q_src(Quad *q, float x0, float y0, float x1, float y1)
{
    q->src[0] = x0; q->src[1] = y0; q->src[2] = x1; q->src[3] = y1;
    q->info[2] = (x1 - x0) / (q->dst[2] > 0 ? q->dst[2] : 1);
}
static void q_poly(Quad *q, int n, const float *pts)
{
    if (n > 8) n = 8;
    q->info[1] = (float)n;
    for (int i = 0; i < n; i++) q->poly[i / 2][(i & 1) * 2] = pts[2 * i], q->poly[i / 2][(i & 1) * 2 + 1] = pts[2 * i + 1];
}
static void q_col(Quad *q, float r, float g, float b, float a) { q->col[0] = r; q->col[1] = g; q->col[2] = b; q->col[3] = a; }

/* ============================================================= the shaders
 * One vertex shader (a strip of 4, grown by the glow) and one fragment shader, written once for
 * OpenGL ES 3.0 here; the Vulkan build of the same (vk_shaders.h) is made from usumfix.vert and
 * usumfix.frag by glslangValidator. */
/* In the shader: cubq gives Catmull-Rom's weights (the two middle ones taken as one sample, where they meet).
   crisp enlarges the game's flat art with its edges kept sharp: a smoother curve through the 3DS's own pixels, pushed
   to the colour of one side or the other. Where there is finer detail than those pixels (the HD textures), or nothing
   but a gentle shade, the art is left as it is. The plain art takes several samples where our copy is finer than the
   window, and crisp where it is enlarged. A menu badge (U[16].w) has its face plain out at the rim, a ring of its own
   navy round it, and a sharp edge between them. (No comments inside GLSL_BODY: mkglsl.py reads its strings.) */
#define GLSL_BODY \
    "vec2 P(int i){ vec4 v = U[5 + i / 2]; return (i % 2) == 0 ? v.xy : v.zw; }\n" \
    "float poly_d(vec2 p, int n){\n" \
    " float ar = 0.0; for (int i = 0; i < 8; i++) { if (i >= n) break; vec2 a = P(i), b = P((i + 1) % n); ar += a.x * b.y - b.x * a.y; }\n" \
    " float sg = ar >= 0.0 ? 1.0 : -1.0; float dh = -1e9, ds = 1e9;\n" \
    " for (int i = 0; i < 8; i++) { if (i >= n) break; vec2 a = P(i), b = P((i + 1) % n); vec2 e = b - a; float l2 = dot(e, e);\n" \
    "  if (l2 < 1e-8) continue;\n" \
    "  dh = max(dh, dot(p - a, vec2(e.y, -e.x)) * sg * inversesqrt(l2));\n" \
    "  ds = min(ds, length(p - a - e * clamp(dot(p - a, e) / l2, 0.0, 1.0))); }\n" \
    " return dh > 0.0 ? ds : dh; }\n" \
    "vec3 bsc(float x, float y){ return texture(u_bot, vec2(dot(U[11].xyz, vec3(x, y, 1.0)), dot(U[12].xyz, vec3(x, y, 1.0)))).rgb; }\n" \
    "float lum(vec3 b){ return dot(b, vec3(0.299, 0.587, 0.114)); }\n" \
    "vec3 tone(float x){ vec3 t = vec3(0.0); for (int i = 0; i < 4; i++)\n" \
    "  t += bsc(clamp(x + 1.17 * (float(i) - 1.5), U[18].y - U[18].w, U[18].y + U[18].w), U[18].z);\n" \
    " return 0.25 * t; }\n" \
    "vec3 dsc(vec2 p, float w){ vec2 o2 = vec2(0.25 * w, -0.25 * w);\n" \
    " return 0.25 * (bsc(p.x + o2.x, p.y + o2.x) + bsc(p.x + o2.y, p.y + o2.x) + bsc(p.x + o2.x, p.y + o2.y) + bsc(p.x + o2.y, p.y + o2.y)); }\n" \
    "vec3 hrot(vec3 c, float a){ vec3 k = vec3(0.57735); return c * cos(a) + cross(k, c) * sin(a) + k * dot(k, c) * (1.0 - cos(a)); }\n" \
    "vec3 cubq(float t){ float t2 = t * t, t3 = t2 * t; float w1 = 1.5 * t3 - 2.5 * t2 + 1.0, w2 = -1.5 * t3 + 2.0 * t2 + 0.5 * t;\n" \
    " return vec3(-0.5 * t3 + t2 - 0.5 * t, w1 + w2, w2 / (w1 + w2)); }\n" \
    "vec3 crisp(vec2 p, vec3 plain, float mag){\n" \
    " vec2 g = floor(p - 0.5) + 0.5, f = p - g;\n" \
    " vec3 a = bsc(g.x, g.y), b = bsc(g.x + 1.0, g.y), c = bsc(g.x, g.y + 1.0), d = bsc(g.x + 1.0, g.y + 1.0);\n" \
    " vec3 h = bsc(p.x, p.y), rg = max(max(a, b), max(c, d)) - min(min(a, b), min(c, d));\n" \
    " vec3 dv = abs(h - mix(mix(a, b, f.x), mix(c, d, f.x), f.y));\n" \
    " if (max(dv.r, max(dv.g, dv.b)) > 0.03 + 0.15 * max(rg.r, max(rg.g, rg.b))) return plain;\n" \
    " vec3 mn = h, mx = h;\n" \
    " for (int i = 0; i < 8; i++) { float k = float(i) * 0.7854; vec3 t = bsc(p.x + 0.7 * cos(k), p.y + 0.7 * sin(k)); mn = min(mn, t); mx = max(mx, t); }\n" \
    " float con = dot(mx - mn, vec3(0.3333));\n" \
    " if (con < 0.08) return plain;\n" \
    " vec3 wx = cubq(f.x), wy = cubq(f.y);\n" \
    " vec3 xs = vec3(g.x - 1.0, g.x + wx.z, g.x + 2.0), ys = vec3(g.y - 1.0, g.y + wy.z, g.y + 2.0);\n" \
    " vec3 wa = vec3(wx.x, wx.y, 1.0 - wx.x - wx.y), wb = vec3(wy.x, wy.y, 1.0 - wy.x - wy.y), acc = vec3(0.0);\n" \
    " for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) acc += wa[i] * wb[j] * bsc(xs[i], ys[j]);\n" \
    " float gain = 1.0 + (clamp(mag / 1.6, 1.0, 4.5) - 1.0) * clamp((con - 0.08) / 0.15, 0.0, 1.0);\n" \
    " vec3 mid = 0.5 * (mn + mx);\n" \
    " return clamp(mid + (acc - mid) * gain, mn, mx); }\n" \
    "bool navy(vec3 b){ return b.b >= b.r + 0.117 && b.b < 0.55 && b.r < 0.235; }\n" \
    "bool grey(vec3 b){ float l = lum(b); return l > 0.627 && l < 0.922 && abs(b.r - b.b) < 0.157; }\n" \
    "bool dark(vec3 b){ return max(max(b.r, b.g), b.b) < 0.34; }\n" \
    "bool red(vec3 b){ return b.r > 0.27 && b.g < 0.3 && b.b < 0.27 && b.r > 2.0 * b.g; }\n" \
    "bool edge(float x, float y){ return dark(bsc(x, y - 2.5)) || dark(bsc(x, y - 0.5)) || dark(bsc(x, y + 1.5)) || dark(bsc(x, y + 3.0)); }\n" \
    "bool green(vec3 b){ return b.g > 0.47 && b.g - b.r > 0.19 && b.g - b.b > 0.155; }\n" \
    "bool shown(int what){\n" \
    " if (what == 10) { vec3 a = bsc(3.5, 30.5), b = bsc(4.5, 12.5), c = bsc(145.5, 45.5), m = bsc(4.5, 222.5);\n" \
    "  return (green(a) || a.r - a.g > 0.23) && (green(b) || b.r - b.g > 0.23) && (green(c) || c.r - c.g > 0.23)\n" \
    "   && m.r > 0.31 && m.r < 0.67 && m.g > 0.155 && m.g < 0.47 && m.b < 0.28 && m.r - m.b > 0.155; }\n" \
    " if (what == 11) { vec3 t = bsc(160.5, 10.5);\n" \
    "  return t.r < 0.28 && t.g < 0.24 && t.b < 0.24 && green(bsc(20.5, 115.5)) && green(bsc(300.5, 115.5))\n" \
    "   && green(bsc(15.5, 210.5)) && green(bsc(240.5, 210.5)); }\n" \
    " if (what == 12 || what == 13) { vec3 t = bsc(160.5, 10.5), a = bsc(35.5, 196.5);\n" \
    "  return t.r < 0.28 && t.g < 0.24 && t.b < 0.24 && a.g > 0.39 && a.g - a.r > 0.078 && a.b - a.r > -0.04\n" \
    "   && green(bsc(140.5, 210.5)) && green(bsc(240.5, 210.5)) && (green(bsc(30.5, 55.5)) || green(bsc(120.5, 55.5))) == (what == 13); }\n" \
    " if (what == 14) { vec3 t = bsc(160.5, 10.5);\n" \
    "  return t.r < 0.28 && t.g < 0.24 && t.b < 0.24 && green(bsc(120.5, 200.5)) && green(bsc(170.5, 200.5))\n" \
    "   && green(bsc(120.5, 218.5)) && green(bsc(200.5, 218.5)) && !green(bsc(15.5, 210.5)) && !green(bsc(140.5, 210.5)); }\n" \
    " if (what == 15) { vec3 t = bsc(160.5, 10.5);\n" \
    "  return t.r < 0.28 && t.g < 0.24 && t.b < 0.24 && green(bsc(15.5, 175.5)) && green(bsc(240.5, 175.5))\n" \
    "   && green(bsc(15.5, 210.5)) && green(bsc(240.5, 210.5)) && !green(bsc(20.5, 115.5)); }\n" \
    " if (what == 1) { vec3 a = bsc(100.5, 100.5), b = bsc(20.5, 230.5), c = bsc(188.5, 231.5), e = bsc(305.5, 231.5);\n" \
    "  return a.r > 0.55 && a.r - a.g > 0.35 && b.r > 0.35 && b.g > 0.23 && b.r - b.b > 0.19 && c.b > 0.65 && c.r < 0.45 && e.g > 0.49 && e.r < 0.39; }\n" \
    " if (what == 2 || what == 3) { vec3 f = bsc(298.5, 205.5), h = bsc(272.5, 222.5);\n" \
    "  if (!((f.b > 0.7 && f.r < 0.35) || (h.b > 0.7 && h.r < 0.35))) return false;\n" \
    "  if (what == 3) return red(bsc(23.5, 84.5)) || red(bsc(52.5, 84.5)) || red(bsc(133.5, 84.5)) || red(bsc(212.5, 84.5)) || red(bsc(243.5, 84.5));\n" \
    "  return edge(40.5, 42.0) && edge(100.5, 42.0) && edge(40.5, 98.0) && edge(100.5, 98.0); }\n" \
    " if (what == 4) return lum(bsc(16.5, 28.5)) < 0.235 && lum(bsc(100.5, 28.5)) < 0.235 && lum(bsc(200.5, 28.5)) < 0.235\n" \
    "  && lum(bsc(306.5, 20.5)) < 0.235 && lum(bsc(306.5, 40.5)) < 0.235;\n" \
    " if (what == 5) { vec3 a = bsc(14.5, 24.5), b = bsc(174.5, 24.5), c = bsc(14.5, 110.5), e = bsc(174.5, 110.5);\n" \
    "  return a.b > 0.55 && a.r < 0.3 && b.r > 0.62 && b.g < 0.38 && c.g > 0.47 && c.r < 0.34 && e.b > 0.59 && e.r > 0.37 && e.r < 0.85; }\n" \
    " if (what == 6) { vec3 g = bsc(130.5, 192.5);\n" \
    "  if (max(max(g.r, g.g), g.b) - min(min(g.r, g.g), g.b) > 0.07 || g.r < 0.14 || g.r > 0.34) return false;\n" \
    "  for (int i = 0; i < 6; i++) { vec3 q = bsc(i % 2 == 1 ? 168.5 : 8.5, 29.5 + 60.0 * float(i / 2));\n" \
    "   if (q.r > 0.9 && q.g > 0.63 && q.b < 0.42) return true; }\n" \
    "  return false; }\n" \
    " if (what == 7) { vec3 a = bsc(24.5, 215.5), b = bsc(220.5, 215.5), c = bsc(10.5, 60.5), e = bsc(310.5, 60.5);\n" \
    "  return a.r > 0.83 && a.g > 0.63 && a.b < 0.46 && b.r > 0.83 && b.g > 0.63 && b.b < 0.46\n" \
    "   && abs(c.r - c.b) < 0.06 && c.r > 0.29 && c.r < 0.52 && abs(e.r - e.b) < 0.06 && e.r > 0.29 && e.r < 0.52; }\n" \
    " if (what == 8) { vec3 a = bsc(40.5, 108.5), b = bsc(240.5, 108.5), c = bsc(40.5, 178.5), e = bsc(240.5, 178.5);\n" \
    "  return a.g > 0.6 && a.g - a.r > 0.2 && b.g > 0.6 && b.g - b.r > 0.2 && c.b > 0.65 && c.b - c.r > 0.25 && e.b > 0.65 && e.b - e.r > 0.25; }\n" \
    " if (what == 9) { vec3 g = bsc(160.5, 50.5), h = bsc(160.5, 215.5);\n" \
    "  return lum(bsc(40.5, 101.5)) > 0.78 && lum(bsc(280.5, 101.5)) > 0.78 && lum(bsc(40.5, 161.5)) > 0.78\n" \
    "   && lum(bsc(280.5, 161.5)) > 0.78 && lum(g) > 0.7 && lum(g) < 0.86 && lum(h) > 0.5 && lum(h) < 0.68; }\n" \
    " return navy(bsc(40.5, 8.5)) && navy(bsc(280.5, 8.5)) && grey(bsc(160.5, 95.5)) && grey(bsc(160.5, 150.5)); }\n" \
    "void shade(vec2 px){\n" \
    " vec4 dst = U[0], src = U[1], info = U[2], col = U[3], col2 = U[4], misc = U[9];\n" \
    " int kind = int(info.x + 0.5), n = int(info.y + 0.5); float aa = max(info.z, 1e-4);\n" \
    " vec2 t = (px - dst.xy) / dst.zw;\n" \
    " if (kind == 0 && U[14].x > 0.5) t = vec2(1.0 - t.y, t.x);\n" \
    " vec2 s = mix(src.xy, src.zw, t);\n" \
    " if (kind == 4) { vec2 uv = vec2(dot(U[11].xyz, vec3(s, 1.0)), dot(U[12].xyz, vec3(s, 1.0))); o = vec4(texture(u_bot, uv).rgb, 1.0); return; }\n" \
    " if (((col2.a > 0.5 && kind != 2) && !shown(int(col2.r + 0.5))) || (kind == 2 && misc.z > 0.5 && !shown(int(misc.z + 0.5) - 1))) { o = vec4(0.0); return; }\n" \
    " float d;\n" \
    " if (U[23].x > 0.5) d = (texture(u_atlas, (U[23].yz + s) / vec2(textureSize(u_atlas, 0))).r * 255.0 - 128.0) / U[23].w - misc.y;\n" \
    " else if ((kind < 3 || kind == 7) && U[21].w > 0.5) { vec2 r = vec2(U[21].x, U[22].w), p = vec2(max(max(U[22].x - s.x, s.x - U[22].y), 0.0), abs(s.y - U[22].z));\n" \
    "  float k0 = length(p / r), k1 = length(p / (r * r)); d = (k1 < 1e-5 ? -min(r.x, r.y) : k0 * (k0 - 1.0) / k1) - misc.y; }\n" \
    " else if (n >= 3) d = poly_d(s, n) - misc.y;\n" \
    " else { vec2 q = max(src.xy - s, s - src.zw); d = max(q.x, q.y); }\n" \
    " float cover = clamp(0.5 - d / aa, 0.0, 1.0);\n" \
    " if (kind == 0) {\n" \
    "  vec2 s0 = s;\n" \
    "  if (misc.z > 0.5 && info.z * misc.z < 1.0) { float w = info.z * misc.z; vec2 a = s * misc.z - 0.5 * w;\n" \
    "   s = (floor(a) + 0.5 + clamp((a + w - floor(a) - 1.0) / w, 0.0, 1.0)) / misc.z; }\n" \
    "  vec2 sa = s + U[15].xy;\n" \
    "  if (U[16].z > 0.0) { sa.x = U[16].z; if (U[17].y > U[17].x) sa.y = clamp(sa.y, U[17].x, U[17].y); }\n" \
    "  float mw = 0.0, mx = 0.0;\n" \
    "  if (U[21].z > 0.5) { mw = (sa.x < U[20].x || sa.x > U[20].y) ? 1.0 : 0.0; mx = 2.0 * U[21].y - sa.x;\n" \
    "   if (U[20].w > 0.0 && d > -13.0) mw = max(mw, clamp(max(U[20].x + U[20].w - sa.x, sa.x - U[20].y + U[20].w) / U[20].w, 0.0, 1.0));\n" \
    "   if (mx > U[19].x && mx < U[19].z && sa.y > U[19].y && sa.y < U[19].w && d < -6.0) mx = U[20].z; }\n" \
    "  if (U[15].w > 0.5) sa.x = max(sa.x, U[15].z);\n" \
    "  vec2 uv = vec2(dot(U[11].xyz, vec3(sa, 1.0)), dot(U[12].xyz, vec3(sa, 1.0)));\n" \
    "  vec3 c = texture(u_bot, uv).rgb;\n" \
    "  if (mw == 0.0 && U[18].w == 0.0 && U[14].z <= 0.5 && U[16].z <= 0.0) {\n" \
    "   vec2 p = s0 + U[15].xy; if (U[15].w > 0.5) p.x = max(p.x, U[15].z);\n" \
    "   if (aa * float(textureSize(u_bot, 0).x) > 400.0) c = dsc(p, aa);\n" \
    "   if (aa < 0.667 && U[10].w < 0.5) c = crisp(p, c, 1.0 / aa);\n" \
    "   if (U[16].w > 0.5 && U[10].w < 0.5) {\n" \
    "    vec2 o0 = vec2(U[22].x, U[22].z), q = p - o0; float r = length(q);\n" \
    "    vec3 face = mix(bsc(o0.x, o0.y - 10.0), bsc(o0.x, o0.y + 10.0), clamp((q.y + 10.0) / 20.0, 0.0, 1.0));\n" \
    "    c = mix(c, face, clamp(r - 9.6, 0.0, 1.0));\n" \
    "    vec3 ring = mix(bsc(o0.x, o0.y - 12.4), bsc(o0.x, o0.y + 12.4), clamp((q.y + 12.4) / 24.8, 0.0, 1.0));\n" \
    "    c = mix(ring, c, clamp(0.5 - (r - 11.45) / aa, 0.0, 1.0));\n" \
    "   }\n" \
    "  }\n" \
    "  if (mw > 0.0) c = mix(c, bsc(mx, sa.y), mw);\n" \
    "  if (U[18].w != 0.0) { float x = s.x, f = x >= U[18].x ? x : max(2.0 * U[18].y - x, U[18].x);\n" \
    "   c = bsc(f, sa.y); if (U[18].w > 0.0) c += tone(x) - tone(f); }\n" \
    "  if (U[14].z > 0.5) { vec2 ts = vec2(textureSize(u_atlas, 0)), p = U[13].xy + sa - U[13].zw;\n" \
    "   c = vec3(texture(u_atlas, p / ts).r, texture(u_atlas, (p + vec2(U[14].w, 0.0)) / ts).r, texture(u_atlas, (p + vec2(2.0 * U[14].w, 0.0)) / ts).r); }\n" \
    "  c = mix(c, col.rgb, misc.w);\n" \
    "  float a = cover * misc.x * col.a;\n" \
    "  if (U[14].y > 0.5) a *= texture(u_atlas, (U[13].xy + s - U[13].zw) / vec2(textureSize(u_atlas, 0))).r;\n" \
    "  if (U[16].x > 2.5) a *= smoothstep(0.35, 0.55, c.r - max(c.g, c.b));\n" \
    "  else if (U[16].x > 1.5) a *= smoothstep(0.38, 0.55, c.r - c.g);\n" \
    "  else if (U[16].x > 0.5) a *= smoothstep(0.12, 0.35, c.r - c.g);\n" \
    "  if (U[16].y > 4.5) { float g = lum(c); for (int i = 0; i < 8; i++) { float k = float(i) * 0.7854;\n" \
    "    g = min(g, lum(bsc(sa.x + 2.0 * cos(k), sa.y + 2.0 * sin(k)))); }\n" \
    "   a *= clamp(((lum(c) - g) / max(0.92 - g, 0.2) - U[17].z) / (U[17].w - U[17].z), 0.0, 1.0); c = col.rgb; }\n" \
    "  else if (U[16].y > 3.5) { a *= clamp((lum(c) - U[17].z) / (U[17].w - U[17].z), 0.0, 1.0); c = col.rgb; }\n" \
    "  else if (U[16].y > 2.5) { a *= clamp((0.62 - lum(c)) / 0.45, 0.0, 1.0); c = col.rgb; }\n" \
    "  else if (U[16].y > 1.5) { a *= smoothstep(0.27, 0.78, lum(c)); c = col.rgb; }\n" \
    "  else if (U[16].y > 0.5) { a *= smoothstep(0.3, 0.8, lum(c)); c = col.rgb; }\n" \
    "  o = vec4(c, a);\n" \
    " } else if (kind == 1) {\n" \
    "  o = vec4(col.rgb, col.a * cover * misc.x);\n" \
    " } else if (kind == 2) {\n" \
    "  float g = d > 0.0 ? 1.0 - smoothstep(0.0, info.w, d) : clamp(1.0 + d / (aa * 2.0), 0.0, 1.0);\n" \
    "  o = vec4(col2.rgb, col2.a * g * g * misc.x);\n" \
    " } else if (kind == 7) {\n" \
    "  float v = clamp(((U[17].z > 0.5 ? s.y : s.x) - U[17].x) / max(U[17].y - U[17].x, 1e-3), 0.0, 1.0);\n" \
    "  vec4 g = mix(col, U[16], v);\n" \
    "  o = vec4(g.rgb, g.a * cover * misc.x);\n" \
    " } else if (kind == 6) {\n" \
    "  vec4 P = U[13], Q = U[14], R = U[15], rc = U[16], bd = U[17];\n" \
    "  float v = clamp((px.y - P.y) / P.w, 0.0, 1.0), ay;\n" \
    "  if (R.y > -0.5) { ay = (R.y + (px.y - P.y - P.w * 0.5) * R.z - rc.y) / (rc.w - rc.y); ay = rc.y + (1.0 - abs(mod(ay, 2.0) - 1.0)) * (rc.w - rc.y); }\n" \
    "  else { float top = bd.y > bd.x ? bd.x - rc.y : rc.w - rc.y, bot = bd.y > bd.x ? rc.w - bd.y : 0.0, tt = v * (top + bot);\n" \
    "   ay = tt < top ? rc.y + tt : bd.y + (tt - top); }\n" \
    "  float dx = px.x - P.x - P.z * 0.5;\n" \
    "  float ax = abs(Q.z) > 0.5 ? R.x + Q.z * abs(dx) * Q.w : R.x + dx * Q.w;\n" \
    "  ax = (ax - rc.x) / (rc.z - rc.x); ax = rc.x + (1.0 - abs(mod(ax, 2.0) - 1.0)) * (rc.z - rc.x);\n" \
    "  vec2 uv = vec2(dot(U[11].xyz, vec3(ax, ay, 1.0)), dot(U[12].xyz, vec3(ax, ay, 1.0)));\n" \
    "  vec3 c = texture(u_bot, uv).rgb;\n" \
    "  c += (1.0 - c) * Q.x * clamp(1.0 - v / 0.42, 0.0, 1.0);\n" \
    "  c *= 1.0 - Q.y * clamp((v - 0.55) / 0.45, 0.0, 1.0);\n" \
    "  o = vec4(c, cover * misc.x * col.a);\n" \
    " } else if (kind == 8) {\n" \
    "  vec4 D = U[13], L = U[14], B = U[15];\n" \
    "  float r = length(s), over = 0.0, th0 = 0.0, lim = 3.14159; vec2 q = s;\n" \
    "  if (L.w > 0.5 && r < D.w) {\n" \
    "   float z = U[16].x, rin = D.w, hy = 0.5 * (B.w - B.y) * z;\n" \
    "   q.x = 0.5 * (B.x + B.z) + s.x / z;\n" \
    "   if (s.y < -hy) q.y = mix(B.y, -rin, clamp((-hy - s.y) / max(rin - hy, 1e-3), 0.0, 1.0));\n" \
    "   else if (s.y > hy) q.y = mix(B.w, L.x, clamp((s.y - hy) / max(rin - hy, 1e-3), 0.0, 1.0));\n" \
    "   else q.y = 0.5 * (B.y + B.w) + s.y / z;\n" \
    "   float qr = length(q); if (qr > rin - 0.8) q *= (rin - 0.8) / qr;\n" \
    "   if (q.x > L.y) q.x = -q.x;\n" \
    "  } else {\n" \
    "   float th = atan(s.x, -s.y);\n" \
    "   lim = acos(clamp(-L.x / max(r, 1e-3), -1.0, 1.0));\n" \
    "   th0 = th; over = max(abs(th) - lim, 0.0); th = clamp(th, -lim, lim);\n" \
    "   if (r * sin(th) > L.y) th = -th;\n" \
    "   q = r * vec2(sin(th), -cos(th));\n" \
    "  }\n" \
    "  q.y = min(q.y, L.x);\n" \
    "  vec3 c = dsc(D.xy + q, aa);\n" \
    "  if (aa < 0.667 && U[10].w < 0.5) c = crisp(D.xy + q, c, 1.0 / aa);\n" \
    "  if (L.z > 0.0 && over > 0.0 && r > D.w - 6.0) {\n" \
    "   float w = 0.5 * clamp((abs(th0) - 2.69) / 0.45, 0.0, 1.0), f = clamp((abs(th0) - 1.66) / 1.48, 0.0, 1.0);\n" \
    "   float tr = th0 < 0.0 ? -1.66 : 1.66;\n" \
    "   vec2 a = r * vec2(sin(tr), -cos(tr));\n" \
    "   vec3 p = dsc(D.xy + a, aa), m = dsc(D.xy + vec2(-a.x, a.y), aa);\n" \
    "   float hp = atan(1.732 * (p.g - p.b), 2.0 * p.r - p.g - p.b), hm = atan(1.732 * (m.g - m.b), 2.0 * m.r - m.g - m.b);\n" \
    "   float sat = clamp((max(max(p.r, p.g), p.b) - min(min(p.r, p.g), p.b) - 0.235) / 0.2, 0.0, 1.0);\n" \
    "   vec3 tp = clamp(hrot(p, f * (mod(L.z - hp + 1.047, 6.28318) - 1.047)), 0.0, 1.0);\n" \
    "   vec3 tm = clamp(hrot(m, f * (mod(L.z - hm + 1.047, 6.28318) - 1.047)), 0.0, 1.0);\n" \
    "   vec3 rim = mix(p, m, w); rim = mix(rim, vec3(lum(rim)), f);\n" \
    "   c = mix(c, mix(rim, mix(tp, tm, w), sat), clamp(over / 0.2, 0.0, 1.0));\n" \
    "  }\n" \
    "  o = vec4(c, clamp(0.5 - (r - D.z) / aa, 0.0, 1.0) * misc.x);\n" \
    " } else if (kind == 5) {\n" \
    "  float v = clamp((px.y - U[13].y) / U[13].w, 0.0, 1.0);\n" \
    "  float k = v * 6.0; int i = int(min(floor(k), 5.0)); float f = k - float(i); f = f * f * (3.0 - 2.0 * f);\n" \
    "  vec3 c = mix(U[16 + i].rgb, U[17 + i].rgb, f);\n" \
    "  c += (1.0 - c) * U[14].x * clamp(1.0 - v / 0.42, 0.0, 1.0);\n" \
    "  c *= 1.0 - U[14].y * clamp((v - 0.55) / 0.45, 0.0, 1.0);\n" \
    "  o = vec4(c, cover * misc.x * col.a);\n" \
    " } else if (kind == 9) {\n" \
    "  vec4 c = texture(u_atlas, s / vec2(textureSize(u_atlas, 0)));\n" \
    "  o = vec4(mix(c.rgb, col.rgb, misc.w), c.a * col.a * cover * misc.x);\n" \
    " } else {\n" \
    "  vec4 c = texture(u_atlas, s / vec2(textureSize(u_atlas, 0)));\n" \
    "  o = vec4(col.rgb, col.a * c.r * cover * misc.x);\n" \
    " }\n" \
    "}\n"

static const char *gl_vs =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform vec4 U[24];\n"
    "out vec2 v_px;\n"
    "void main(){\n"
    " vec4 dst = U[0], src = U[1], info = U[2], win = U[10];\n"
    " float k = dst.z / max(abs(src.z - src.x), 1e-3);\n"
    " float m = int(info.x + 0.5) == 2 ? info.w * k + 2.0 : 1.0;\n"
    " vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
    " vec2 px = dst.xy - m + c * (dst.zw + 2.0 * m);\n"
    " v_px = px;\n"
    " gl_Position = vec4(px.x / win.x * 2.0 - 1.0, 1.0 - px.y / win.y * 2.0, 0.0, 1.0);\n"
    "}\n";
static const char *gl_fs =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform vec4 U[24];\n"
    "uniform sampler2D u_bot; uniform sampler2D u_atlas;\n"
    "in vec2 v_px; out vec4 o;\n"
    GLSL_BODY
    "void main(){ shade(v_px); }\n";

/* ============================================================ our atlas
 * One channel of coverage: the masks of the game's own lettering and symbols (usum_masks.h, made
 * once from pictures of the bottom screen), so they can be cut cleanly out of the live picture, and
 * below them the Pokemon's icons as cut out of the arena while the commands are up. */
#include "usum_masks.h"
#define ATLAS_W 512
#define ATLAS_H 1600
#define MASK_W 256              /* the lettering's masks: the top left */
#define ICON_AY 136             /* the icons' masks: four boxes of ICON_W x ICON_H side by side */
#define ICON_W 46
#define ICON_H 40
/* the panel of a move's details (and of a Z-move's, its top raised): its shape as the distance from its edge
   (bottom-screen px; 8 steps a px, 128 on the edge, less inside), one below the other from row 256 */
#define MI_E 6.0f               /* its left end moved out a little (its rows carried on from column 1, where no text reaches) */
#define MI_M 16                 /* room round it */
typedef struct {
    float raise;                /* its top this much higher than a move's */
    int ay;                     /* its first row in the atlas */
    int sx0, sy0, w, h;         /* the bottom-screen point at the corner of its first texel; its size */
    float ymin, ymax;           /* its top and bottom */
} MiShape;
static MiShape mi_shape[2];
/* the back button as last seen on the moves screen (where the game has it lit): its red, green and blue side by side */
#define BACK_AX 256
#define BACK_SX 0
#define BACK_SY 204
#define BACK_W 44
#define BACK_H 36
#define BACK_STEP 48
static int back_saved;
static unsigned char atlas_px[ATLAS_H][ATLAS_W];
static int atlas_dy0, atlas_dy1;  /* the rows changed since it was last sent to the graphics card */
static void atlas_mark(int y0, int y1)
{
    if (atlas_dy1 <= atlas_dy0) { atlas_dy0 = y0; atlas_dy1 = y1; return; }
    if (y0 < atlas_dy0) atlas_dy0 = y0;
    if (y1 > atlas_dy1) atlas_dy1 = y1;
}
static float mi_edge(const float *e, float x, float shift)
{
    float c = x - 0.5f;
    if (c <= 0) return e[0] - shift;
    if (c >= 319) return e[319] - shift;
    int i = (int)c;
    return e[i] + (e[i + 1] - e[i]) * (c - i) - shift;
}
static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float ex = bx - ax, ey = by - ay, l2 = ex * ex + ey * ey;
    float t = l2 > 0 ? ((px - ax) * ex + (py - ay) * ey) / l2 : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float dx = px - ax - t * ex, dy = py - ay - t * ey;
    return sqrtf(dx * dx + dy * dy);
}
static int mi_make(MiShape *m, float raise, int ay)
{
    m->raise = raise; m->ay = ay;
    m->ymin = 1e9f; m->ymax = -1e9f;
    for (int i = 0; i < 320; i++) {
        if (MI_TOP[i] - raise < m->ymin) m->ymin = MI_TOP[i] - raise;
        if (MI_BOT[i] > m->ymax) m->ymax = MI_BOT[i];
    }
    m->sx0 = -(int)MI_E - MI_M; m->sy0 = (int)floorf(m->ymin) - MI_M;
    m->w = 320 + MI_M - m->sx0; m->h = (int)ceilf(m->ymax) + MI_M - m->sy0;
    if (m->w > ATLAS_W || ay + m->h > ATLAS_H) { lg("move details: no room in the atlas"); m->h = 0; return ay; }
    /* round it: the top from the left end to the right, the right end, the bottom back, the left end */
    static float ex[650], ey[650];
    int n = 0;
    ex[n] = -MI_E; ey[n++] = MI_TOP[0] - raise;
    for (int i = 0; i < 320; i++) { ex[n] = i + 0.5f; ey[n++] = MI_TOP[i] - raise; }
    ex[n] = 320; ey[n++] = MI_TOP[319] - raise;
    ex[n] = 320; ey[n++] = MI_BOT[319];
    for (int i = 319; i >= 0; i--) { ex[n] = i + 0.5f; ey[n++] = MI_BOT[i]; }
    ex[n] = -MI_E; ey[n++] = MI_BOT[0];
    for (int j = 0; j < m->h; j++) for (int i = 0; i < m->w; i++) {
        float px = m->sx0 + i + 0.5f, py = m->sy0 + j + 0.5f, best = 1e9f;
        for (int a = 0; a < n; a++) {
            int b = a + 1 < n ? a + 1 : 0;
            float lo = ex[a] < ex[b] ? ex[a] : ex[b], hi = ex[a] < ex[b] ? ex[b] : ex[a];
            if (px < lo - 18 || px > hi + 18) continue;
            float d = seg_dist(px, py, ex[a], ey[a], ex[b], ey[b]);
            if (d < best) best = d;
        }
        int in = px >= -MI_E && px <= 320 && py >= mi_edge(MI_TOP, px, raise) && py <= mi_edge(MI_BOT, px, 0);
        int v = (int)lrintf(128 + (in ? -best : best) * 8);
        atlas_px[ay + j][i] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    return ay + m->h + 2;
}
#include "usum_glyphs.h"
#include "usum_labels.h"
#define LB_AX 0
#define LB_AY 1024             /* (the corner battle buttons' words, from this atlas row) */
#define XM_AY 690               /* (the X menu's masks, from this atlas row: see there) */
#define XM_CH 92
#define XM_GM 8                 /* the letters' margin of "far outside": wider than a window pixel and the filtering reach */
#define XM_GY (XM_AY + 2 * XM_CH + 2 + XM_GM)
/* Mega Evolution's orbits, the loops past its circle: the left one's middle and half width, bottom-screen px from the
   circle's centre (160, 224.9), as the game draws them; the right one is its mirror. Each in the atlas as a distance field */
static const float ANT[14][3] = {
    { -52.1f, -24.6f, 2.0f }, { -55.8f, -29.7f, 2.75f }, { -60.5f, -37.7f, 2.4f }, { -63.3f, -43.4f, 2.35f },
    { -66.2f, -50.3f, 2.75f }, { -67.2f, -57.4f, 3.7f }, { -65.4f, -62.9f, 4.2f }, { -62.5f, -65.6f, 4.2f },
    { -58.4f, -66.2f, 3.6f }, { -52.9f, -65.4f, 2.85f }, { -47.0f, -63.3f, 2.25f }, { -40.5f, -60.1f, 1.95f },
    { -33.6f, -56.0f, 2.25f }, { -25.9f, -50.3f, 2.45f } };
#define ANT_AX 260             /* (a free patch of the atlas right of the lettering's masks) */
#define ANT_AY 40
#define ANT_W 54
#define ANT_H 56
#define ANT_OX(side) ((side) ? 178.0f : 88.0f)     /* each box's corner on the bottom screen */
#define ANT_OY 153.0f
static void ant_make(void)
{
    for (int y = ANT_AY - 2; y < ANT_AY + ANT_H + 2; y++) memset(&atlas_px[y][ANT_AX - 2], 255, 2 * ANT_W + 6);
    for (int side = 0; side < 2; side++)
        for (int j = 0; j < ANT_H; j++) for (int i = 0; i < ANT_W; i++) {
            float px = ANT_OX(side) + i + 0.5f - 160.0f, py = ANT_OY + j + 0.5f - 224.9f, best = 16.0f;
            if (side) px = -px;
            for (int a = 0; a + 1 < 14; a++) {
                float ex = ANT[a + 1][0] - ANT[a][0], ey = ANT[a + 1][1] - ANT[a][1];
                float t = ((px - ANT[a][0]) * ex + (py - ANT[a][1]) * ey) / (ex * ex + ey * ey);
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                float d = hypotf(px - ANT[a][0] - t * ex, py - ANT[a][1] - t * ey)
                          - (ANT[a][2] + t * (ANT[a + 1][2] - ANT[a][2])) + 0.3f;     /* (inside its soft edge) */
                if (d < best) best = d;
            }
            int v = (int)lrintf(128 + best * 8);
            atlas_px[ANT_AY + j][ANT_AX + side * (ANT_W + 2) + i] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
}
static void atlas_make(void)
{
    memset(atlas_px, 0, sizeof atlas_px);
    ant_make();
    for (int y = 0; y < MASK_ROWS; y++) for (int x = 0; x < MASK_W; x++)
        atlas_px[y][x] = (mask_bits[y][x >> 3] >> (x & 7)) & 1 ? 255 : 0;
    int ay = mi_make(&mi_shape[0], 0, 256);
    ay = mi_make(&mi_shape[1], MZ_RAISE, ay);
    if (ay > XM_AY) lg("atlas: the move details reach row %d, past the X menu's (%d)", ay, XM_AY);
    /* the letters L and R, each in a wide margin of "far outside" (a distance field read past its edge must not read
       the atlas's zeros, which would mean "deep inside") */
    for (int y = XM_GY - XM_GM; y < XM_GY + GLYPH_H + XM_GM; y++) for (int x = 0; x < 2 * (GLYPH_W + 2 * XM_GM); x++) {
        int g = x / (GLYPH_W + 2 * XM_GM), sx = x - g * (GLYPH_W + 2 * XM_GM) - XM_GM, sy = y - XM_GY;
        atlas_px[y][x] = sx < 0 || sy < 0 || sx >= GLYPH_W || sy >= GLYPH_H ? 255 : g ? GLYPH_R[sy][sx] : GLYPH_L[sy][sx];
    }
    /* the corner battle buttons' words (rows of the atlas end to end: the sheet is as wide as the atlas) */
    typedef char lb_fits[LB_W == ATLAS_W && LB_AY + LB_H + 2 <= ATLAS_H && XM_GY + GLYPH_H + XM_GM <= LB_AY - 2 ? 1 : -1];
    (void)sizeof(lb_fits);
    memset(&atlas_px[LB_AY - 2][0], 255, (LB_H + 4) * ATLAS_W);     /* ("far outside" above and below the sheet too) */
    unsigned char *out = &atlas_px[LB_AY][0];
    int v = 255, at = 0;
    for (int i = 0; i + 1 < (int)sizeof LB_RLE; i += 2)
        for (int k = 0; k < LB_RLE[i] && at < LB_W * LB_H; k++) out[at++] = (unsigned char)(v = (v + LB_RLE[i + 1]) & 255);
}
/* the back button's picture, while the game has it lit */
static void back_save(void)
{
    int changed = 0;
    for (int y = 0; y < BACK_H; y++) for (int x = 0; x < BACK_W; x++) for (int c = 0; c < 3; c++) {
        unsigned char v = rb[BACK_SY + y][BACK_SX + x][c], *a = &atlas_px[y][BACK_AX + c * BACK_STEP + x];
        if (*a != v) { *a = v; changed = 1; }
    }
    if (changed) atlas_mark(0, BACK_H);
    back_saved = 1;
}

/* ============================================== the menu: read and laid out */
static void dump_rb(const char *why)
{
    char fn[96];
#ifdef _WIN32
    CreateDirectoryA(path_here("usumfix_dumps"), NULL);
#else
    mkdir(path_here("usumfix_dumps"), 0755);
#endif
    snprintf(fn, sizeof fn, "usumfix_dumps/bottom_%06u.ppm", rb_frame);
    FILE *f = fopen(path_here(fn), "wb");
    if (!f) return;
    fprintf(f, "P6\n320 240\n255\n");
    for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) fwrite(rb[y][x], 1, 3, f);
    fclose(f);
    lg("frame %u: bottom screen of frame %u written (%s)", frame, rb_frame, why);
}
static unsigned long long rb_sig_last;
static void rb_arrived(void)
{
    if (!debug_on) return;
    /* while collecting: each picture that differs enough from the last one written */
    static unsigned char last_dumped[30][40][3];
    if (file_here("usumfix_collect.txt")) {
        int diff = 0;
        for (int y = 0; y < 30; y++) for (int x = 0; x < 40; x++) for (int c = 0; c < 3; c++)
            if (abs(rb[y * 8 + 4][x * 8 + 4][c] - last_dumped[y][x][c]) > 48) { diff++; break; }
        if (diff > 60) {
            for (int y = 0; y < 30; y++) for (int x = 0; x < 40; x++) memcpy(last_dumped[y][x], rb[y * 8 + 4][x * 8 + 4], 3);
            dump_rb("new picture");
        }
    }
    if (file_here("usumfix_dump_now")) { remove(path_here("usumfix_dump_now")); dump_rb("asked"); }
}

/* ---- telling the menus apart: pixels of the game's own pictures, as they are at 320x240 */
typedef struct { short x, y; unsigned char r, g, b; } Pt;
#define NPT(a) ((int)(sizeof a / sizeof a[0]))
static const Pt PT_ARENA[] = {      /* the battle arena's frame in the corners, lit (commands, between turns) */
    { 37, 1, 8, 109, 149 }, { 33, 9, 49, 193, 221 }, { 25, 2, 34, 190, 222 }, { 38, 13, 16, 157, 197 },
    { 286, 9, 49, 193, 221 }, { 280, 0, 8, 106, 149 }, { 293, 3, 65, 205, 230 }, { 281, 23, 126, 219, 255 } };
static const Pt PT_ARENA_DIM[] = {  /* the same, darkened (moves, targets, Z-moves, the yes/no question) */
    { 38, 0, 2, 31, 44 }, { 4, 10, 29, 46, 75 }, { 12, 2, 32, 45, 72 }, { 12, 10, 30, 47, 71 },
    { 289, 3, 2, 33, 44 }, { 280, 3, 2, 32, 46 }, { 296, 3, 63, 75, 75 }, { 317, 20, 75, 74, 75 } };
static const Pt PT_WAIT[] = {       /* the arena drawn back while a turn plays out */
    { 59, 0, 160, 168, 250 }, { 53, 1, 163, 154, 253 }, { 275, 1, 158, 158, 255 }, { 260, 2, 173, 189, 255 },
    { 56, 238, 134, 150, 241 }, { 50, 238, 124, 132, 239 }, { 277, 239, 123, 164, 247 }, { 268, 239, 140, 165, 255 },
    { 131, 135, 222, 246, 197 }, { 186, 101, 231, 239, 222 } };
static const Pt PT_RUN[] = {        /* RUN's tab (its cyan footprints and rim) */
    { 128, 221, 79, 236, 236 }, { 194, 212, 72, 236, 236 }, { 133, 221, 71, 233, 236 }, { 125, 224, 71, 232, 230 },
    { 137, 223, 71, 232, 230 }, { 121, 222, 79, 236, 229 }, { 198, 213, 79, 242, 229 }, { 130, 225, 71, 229, 230 } };
static const Pt PT_BACK[] = {       /* the back button, bottom left */
    { 11, 222, 255, 255, 255 }, { 4, 221, 107, 190, 255 }, { 17, 222, 189, 227, 255 }, { 23, 222, 107, 190, 255 },
    { 32, 221, 254, 247, 240 }, { 35, 230, 255, 255, 255 }, { 15, 231, 231, 247, 255 }, { 0, 231, 74, 182, 255 } };
static const Pt PT_ICIRC[] = {      /* a move's "i" button (the second move's; the others are 50 apart) */
    { 159, 77, 34, 153, 255 }, { 147, 82, 85, 187, 255 }, { 153, 82, 85, 187, 255 }, { 161, 83, 85, 187, 255 } };
static const Pt PT_HEX[4][5] = {    /* the target buttons' edges */
    { { 68, 42, 255, 255, 255 }, { 74, 42, 255, 255, 255 }, { 106, 43, 255, 255, 255 }, { 46, 42, 255, 255, 255 }, { 84, 43, 255, 255, 255 } },
    { { 233, 42, 255, 255, 255 }, { 239, 42, 255, 255, 255 }, { 252, 43, 255, 255, 255 }, { 218, 43, 255, 255, 255 }, { 246, 42, 255, 255, 255 } },
    { { 84, 128, 25, 127, 93 }, { 124, 128, 25, 127, 93 }, { 118, 128, 25, 127, 93 }, { 76, 128, 25, 127, 93 }, { 99, 128, 25, 127, 93 } },
    { { 274, 130, 13, 115, 81 }, { 268, 130, 13, 115, 81 }, { 209, 130, 15, 117, 83 }, { 186, 130, 15, 117, 83 }, { 180, 130, 15, 114, 81 } } };
static const Pt PT_YESNO[] = {
    { 230, 98, 0, 76, 164 }, { 257, 98, 0, 76, 164 }, { 302, 82, 0, 255, 162 }, { 212, 98, 0, 76, 164 }, { 218, 98, 0, 76, 164 },
    { 74, 165, 120, 232, 255 }, { 182, 165, 120, 232, 255 }, { 165, 165, 120, 232, 255 }, { 80, 165, 120, 232, 255 }, { 148, 165, 120, 232, 255 } };
static float pts_frac(const Pt *p, int n, int dx, int dy, int tol)
{
    int ok = 0;
    for (int i = 0; i < n; i++) {
        int x = p[i].x + dx, y = p[i].y + dy;
        if (x < 0 || y < 0 || x >= 320 || y >= 240) continue;
        const unsigned char *c = rb[y][x];
        if (abs(c[0] - p[i].r) <= tol && abs(c[1] - p[i].g) <= tol && abs(c[2] - p[i].b) <= tol) ok++;
    }
    return n ? (float)ok / n : 0;
}
enum { C_FIGHT, C_FIGHT2, C_GOLD, C_BAG, C_BRIGHT, C_RED, C_RUN, C_TABBLUE, C_PURPLE, C_ORANGE, C_ORANGE2 };
static int px_is(int kind, const unsigned char *c)
{
    int R = c[0], G = c[1], B = c[2];
    switch (kind) {
    case C_FIGHT: return R > 150 && G < R - 60;
    case C_FIGHT2: return R > 150 && G < R - 40;
    case C_GOLD: return R > 200 && G > 160 && B < 120;
    case C_BAG: return R > 220 && G > 120 && G < 235 && B < 100;
    case C_ORANGE: return R > 230 && G > 120 && G < 190 && B < 90;
    case C_ORANGE2: return R > 220 && G > 60 && G < 160 && B < 100;
    case C_BRIGHT: return R + G + B > 450;
    case C_RED: return R > 190 && G < 90 && B < 90;
    case C_RUN: return B > 180 && R < 130 && B > G;
    case C_TABBLUE: return B > 150 && R < 60 && G < 150;
    case C_PURPLE: return R > 110 && B > 140 && G < 100 && R > G + 40;
    }
    return 0;
}
static float region_frac(int x0, int y0, int x1, int y1, int kind)
{
    int n = 0, ok = 0;
    for (int y = y0; y < y1; y += 2) for (int x = x0; x < x1; x += 2) { n++; ok += px_is(kind, rb[y][x]); }
    return n ? (float)ok / n : 0;
}
/* the game's red cursor arrow in a box (it bobs a few pixels) */
static int red_in(int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (x >= 0 && y >= 0 && x < 320 && y < 240) n += px_is(C_RED, rb[y][x]);
    return n >= 8;
}

typedef struct { int n; float p[8][2]; } Poly;
static Poly poly_hex(int i);
static int poly_has(const Poly *p, float x, float y, float g);
enum { S_NONE, S_IDLE, S_CMD, S_MOVES, S_ZMOVE, S_TARGETS, S_YESNO, S_MOVEINFO };
/* the arena's info buttons (the orange "+" by each Pokemon): the foes' and ours, left and right as in a double battle;
   in a single battle the foe's is where the right-hand one is, ours where the left-hand one is */
static const float INFO_AT[4][2] = { { 130.5f, 52.5f }, { 182.5f, 60.5f }, { 98.5f, 122.5f }, { 150.5f, 130.5f } };
static const char *state_name[] = { "none", "between turns", "commands", "moves", "Z-move", "targets", "yes/no", "move info" };
typedef struct {
    int state;
    int bag;           /* commands: BAG is there, under POKEMON (not in the Battle Tree) */
    int ball;          /* commands: the quick Poke Ball button is there (wild battles) */
    int weather;       /* commands: the weather tab is there (in BAG's place) */
    int run;           /* commands: RUN is there */
    int back;          /* commands: the back button is there (a second Pokemon's turn) */
    int info[4];       /* commands: the arena's info buttons, for the foe on the left and right, our left and right */
    int bars[4];       /* moves: which of the four are there */
    int big;           /* moves: the Z-Power / Mega Evolution / Ultra Burst button is there */
    int big_on;        /* moves: Mega Evolution switched on (its purple aura) */
    int sel;           /* the game's cursor: move 0-3, 4 the big button (moves); target 0-3 */
    int zinfo;         /* move details: a Z-move's */
} Scene;
static Scene read_scene(void)
{
    Scene s; memset(&s, 0, sizeof s); s.sel = -1;
    {
        /* a move's details: the white of its labels (Category, Power, Accuracy, PP); a Z-move's (Category, Power, PP) */
        int ok = 0, n = (int)(sizeof MI_PT / sizeof MI_PT[0]);
        for (int i = 0; i < n; i++) { const unsigned char *c = rb[MI_PT[i][1]][MI_PT[i][0]]; ok += c[0] >= 200 && c[1] >= 200 && c[2] >= 200; }
        if (ok * 8 >= n * 7) { s.state = S_MOVEINFO; return s; }
        ok = 0; n = (int)(sizeof MZ_PT / sizeof MZ_PT[0]);
        for (int i = 0; i < n; i++) { const unsigned char *c = rb[MZ_PT[i][1]][MZ_PT[i][0]]; ok += c[0] >= 200 && c[1] >= 200 && c[2] >= 200; }
        if (ok * 16 >= n * 15) { s.state = S_MOVEINFO; s.zinfo = 1; return s; }
    }
    float lit = pts_frac(PT_ARENA, NPT(PT_ARENA), 0, 0, 36);
    float dim = pts_frac(PT_ARENA_DIM, NPT(PT_ARENA_DIM), 0, 0, 36);
    float back = pts_frac(PT_BACK, NPT(PT_BACK), 0, 0, 36);
    if (dim >= 0.75f && back >= 0.75f) {
        int nb = 0;
        for (int b = 0; b < 4; b++) { s.bars[b] = pts_frac(PT_ICIRC, NPT(PT_ICIRC), 0, 50 * (b - 1), 36) >= 0.75f; nb += s.bars[b]; }
        int hexes = 0;
        for (int i = 0; i < 4; i++) hexes += pts_frac(PT_HEX[i], 5, 0, 0, 36) >= 0.6f;
        if (hexes && !nb) {
            s.state = S_TARGETS;
            /* the arrow left of a target's tip: its red outside the hexagons (inside, the foes' own red would count) */
            int best = 0;
            for (int i = 0; i < 4; i++) {
                float tx = (i & 1) ? 165.0f : 13.0f, ty = i < 2 ? 78.5f : 162.5f;
                int n = 0;
                for (int y = (int)ty - 14; y <= (int)ty + 14; y++) for (int x = (int)tx - 14; x <= (int)tx + 10; x++) {
                    if (x < 0 || y < 0 || x >= 320 || y >= 240 || !px_is(C_RED, rb[y][x])) continue;
                    int in = 0;
                    for (int j = 0; j < 4 && !in; j++) { Poly h = poly_hex(j); in = poly_has(&h, x + 0.5f, y + 0.5f, 0.5f); }
                    if (!in) n++;
                }
                if (n > best) { best = n; s.sel = i; }
            }
        } else if (s.bars[0]) {
            s.state = S_MOVES;
            s.big = region_frac(10, 60, 90, 170, C_BRIGHT) > 0.3f;
            s.big_on = s.big && region_frac(84, 20, 140, 60, C_PURPLE) + region_frac(126, 60, 142, 180, C_PURPLE) + region_frac(84, 180, 140, 215, C_PURPLE) > 0.12f;
            for (int b = 0; b < 4; b++) if (s.bars[b] && red_in(142, 38 + 50 * b, 160, 56 + 50 * b)) s.sel = b;
            if (s.big && red_in(8, 92, 30, 112)) s.sel = 4;
        } else if (region_frac(100, 182, 300, 214, C_GOLD) > 0.5f) {
            s.state = S_ZMOVE;
            for (int b = 0; b < 4; b++) s.bars[b] = 1;   /* darkened behind the Z-move */
        }
        if (s.state == S_NONE) {
            static unsigned told;
            if (rb_frame - told > 60) { told = rb_frame; lg("frame %u: dark arena and back button but no menu: bars %d, targets %d, gold %.2f", rb_frame, nb, hexes, region_frac(100, 182, 300, 214, C_GOLD)); }
        }
    } else if (dim >= 0.75f) {
        if (pts_frac(PT_YESNO, NPT(PT_YESNO), 0, 0, 36) >= 0.8f) s.state = S_YESNO;
        else {
            /* the commands, darkened: on the way in or out (FIGHT's lettering still there, darkened; not so while
               a move's details open over the moves) */
            const MaskInfo *mi = &MASKS[M_FIGHT];
            float d = 0, l = 0;
            for (int i = 0; i < mi->np; i++) { const unsigned char *c = rb[mi->plate[i][1]][mi->plate[i][0]]; d += (0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]) / 255; }
            for (int i = 0; i < mi->nf; i++) { const unsigned char *c = rb[mi->fill[i][1]][mi->fill[i][0]]; l += (0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]) / 255; }
            if (mi->np && mi->nf && l / mi->nf - d / mi->np >= 0.12f) s.state = S_CMD;
        }
    } else if (pts_frac(PT_WAIT, NPT(PT_WAIT), 0, 0, 30) >= 0.8f) {
        s.state = S_IDLE;
    } else if (lit >= 0.75f) {
        if (region_frac(262, 36, 316, 76, C_FIGHT) >= 0.2f && region_frac(262, 160, 316, 200, C_FIGHT2) >= 0.2f) s.state = S_CMD;
        else s.state = S_IDLE;
    }
    if (s.state == S_NONE) {
        /* the battle's opening, from the encounter to the first commands (about 10 s): the program's bottom
           screen black during the swirl, then the arena dimmed and empty (dim about 0.6, nothing lit, no back
           button, dark overall). Held back as between turns, with nothing drawn, so its box does not show in the
           corner; the bag, the party and the summaries look nothing like it and keep the program's own box */
        float lum = 0;
        for (int y = 4; y < 240; y += 8) for (int x = 4; x < 320; x += 8) { const unsigned char *c = rb[y][x]; lum += (0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]) / 255; }
        lum /= 30 * 40;
        if (lum < 0.02f || (dim >= 0.5f && lit < 0.2f && back < 0.2f && lum < 0.35f)) s.state = S_IDLE;
    }
    if (s.state == S_CMD) {
        s.bag = region_frac(5, 135, 55, 175, C_BAG) >= 0.5f;
        s.ball = region_frac(27, 19, 38, 30, C_ORANGE) >= 0.3f;
        s.weather = region_frac(128, 8, 191, 18, C_TABBLUE) >= 0.5f;
        s.run = pts_frac(PT_RUN, NPT(PT_RUN), 0, 0, 36) >= 0.5f;
        s.back = pts_frac(PT_BACK, NPT(PT_BACK), 0, 0, 36) >= 0.75f;
        for (int i = 0; i < 4; i++) {
            int cx = (int)INFO_AT[i][0], cy = (int)INFO_AT[i][1];
            const unsigned char *c = rb[cy][cx];
            s.info[i] = region_frac(cx - 7, cy - 7, cx + 8, cy + 8, C_ORANGE2) >= 0.3f && c[0] > 200 && c[1] > 200 && c[2] > 200;
        }
    }
    return s;
}

/* ---- the pieces we cut out of the bottom screen (bottom-screen pixels), round each shape */
static const Poly POLY_MON = { 5, { { -1, 84 }, { 68, 84 }, { 81, 120 }, { 68, 156 }, { -1, 156 } } };
static const Poly POLY_FIGHT = { 5, { { 321, 84 }, { 251, 84 }, { 239, 120 }, { 251, 156 }, { 321, 156 } } };
static const Poly POLY_RUN = { 4, { { 85, 241 }, { 105, 197 }, { 215, 197 }, { 235, 241 } } };
/* with BAG (wild and other trainers' battles) POKEMON and BAG share the left side, and wild battles add the ball button */
static const Poly POLY_MON_W = { 5, { { -1, 62 }, { 56, 62 }, { 66, 72 }, { 77, 114 }, { -1, 114 } } };
static const Poly POLY_BAG_W = { 5, { { -1, 128 }, { 79, 128 }, { 71, 166 }, { 59, 179 }, { -1, 212 } } };
static const Poly POLY_FIGHT_T = { 7, { { 321, 60 }, { 263, 60 }, { 256, 66 }, { 242, 120 }, { 256, 172 }, { 278, 190 }, { 321, 190 } } };
static const Poly POLY_BALL = { 4, { { -1, -1 }, { 34, -1 }, { 34, 30 }, { -1, 30 } } };
static const Poly POLY_YBADGE = { 8, { { 40, 24.5f }, { 37.8f, 29.8f }, { 32.5f, 32 }, { 27.2f, 29.8f }, { 25, 24.5f }, { 27.2f, 19.2f }, { 32.5f, 17 }, { 37.8f, 19.2f } } };
static const Poly POLY_WEATHER = { 6, { { 121, -1 }, { 199, -1 }, { 196, 21 }, { 185, 33 }, { 135, 33 }, { 124, 21 } } };
static const Poly POLY_BIG = { 5, { { -1, 16 }, { 80, 50 }, { 126, 120 }, { 80, 190 }, { -1, 212 } } };
static const Poly POLY_BACK = { 4, { { -1, 211.5f }, { 35.5f, 211.5f }, { 35.5f, 241 }, { -1, 241 } } };
static const Poly POLY_BADGE = { 8, { { 41.6f, 218 }, { 39.2f, 223.7f }, { 33.5f, 226.1f }, { 27.8f, 223.7f }, { 25.4f, 218 }, { 27.8f, 212.3f }, { 33.5f, 209.9f }, { 39.2f, 212.3f } } };
/* the effectiveness tag under a move, a pill reaching past the move's own bottom edge */
static Poly poly_tag(int b)
{
    float T = 22.0f + 50 * b;
    Poly p = { 4, { { 246, T + 47 }, { 321, T + 47 }, { 321, T + 48 }, { 246, T + 48 } } };
    return p;
}
static const Poly POLY_ZBAR = { 5, { { 53, 173 }, { 321, 173 }, { 321, 226 }, { 68, 226 }, { 53, 204 } } };
static const Poly POLY_YES = { 4, { { 8, 73 }, { 306, 73 }, { 306, 104 }, { 8, 104 } } };
static const Poly POLY_NO = { 4, { { 10, 139 }, { 304, 139 }, { 304, 169 }, { 10, 169 } } };
static Poly poly_bar(int b)
{
    float T = 22.0f + 50 * b;
    Poly p = { 5, { { 144, T }, { 321, T }, { 321, T + 50 }, { 161, T + 50 }, { 145, T + 28 } } };
    return p;
}
/* a target's plate, round the outside of its white rim (measured: tips at x0 and x0 + 142, top and bottom edges
   from x0 + 16 to x0 + 126, 72 tall; the effectiveness pill sits inside its bottom edge) */
static Poly poly_hex(int i)
{
    float x0 = (i & 1) ? 165.0f : 12.0f, y0 = i < 2 ? 42.0f : 126.0f;
    Poly p = { 6, { { x0, y0 + 36 }, { x0 + 16, y0 }, { x0 + 126, y0 }, { x0 + 142, y0 + 36 }, { x0 + 126, y0 + 72 }, { x0 + 16, y0 + 72 } } };
    return p;
}
static void poly_box(const Poly *p, float *b)   /* its bounds, kept inside the bottom screen */
{
    b[0] = b[1] = 1e9f; b[2] = b[3] = -1e9f;
    for (int i = 0; i < p->n; i++) {
        if (p->p[i][0] < b[0]) b[0] = p->p[i][0];
        if (p->p[i][1] < b[1]) b[1] = p->p[i][1];
        if (p->p[i][0] > b[2]) b[2] = p->p[i][0];
        if (p->p[i][1] > b[3]) b[3] = p->p[i][1];
    }
    if (b[0] < 0) b[0] = 0;
    if (b[1] < 0) b[1] = 0;
    if (b[2] > 320) b[2] = 320;
    if (b[3] > 240) b[3] = 240;
}

/* ------------------------------------------------------------- input map */
typedef struct { float dst[4], src[4]; Poly poly; float grow; float fx, fy; int act; } Hit;   /* a piece on screen and the bottom-screen part it shows; fx >= 0: always press there */
/* what a press on a hit does: goes to the bottom screen's point under it (or fx, fy); to the window's point fx, fy
   (one of the program's own pieces); presses B; or nothing */
enum { HIT_PIECE, HIT_WIN, HIT_BACK, HIT_DROP };
#define MAXHIT 40
static struct {
    int active;
    float dw, dh;          /* the picture's size the rectangles are in */
    float box[4];
    int nhit; Hit hit[MAXHIT];
} lay_pub;
static CRITICAL_SECTION lay_cs;
static int nhit_new; static Hit hit_new[MAXHIT];
static float info_box[4], info_box_new[4];   /* where the info column is (picture px), for the wheel: as published, and this frame's */
static void publish(int active)
{
    EnterCriticalSection(&lay_cs);
    memcpy(info_box, info_box_new, sizeof info_box);
    if (!active) info_box[2] = info_box[3] = 0;
    lay_pub.active = active;
    lay_pub.dw = win_w; lay_pub.dh = win_h;
    if (box_on || !xy_legacy) memcpy(lay_pub.box, box, sizeof box);
    else memset(lay_pub.box, 0, sizeof lay_pub.box);   /* (no box: no press is taken for one on it) */
    lay_pub.nhit = active ? nhit_new : 0;
    memcpy(lay_pub.hit, hit_new, sizeof hit_new);
    LeaveCriticalSection(&lay_cs);
}
/* inside a convex polygon grown by g (bottom-screen pixels) */
static int poly_has(const Poly *p, float x, float y, float g)
{
    float ar = 0;
    for (int i = 0; i < p->n; i++) { const float *a = p->p[i], *b = p->p[(i + 1) % p->n]; ar += a[0] * b[1] - b[0] * a[1]; }
    float sg = ar >= 0 ? 1.0f : -1.0f;
    for (int i = 0; i < p->n; i++) {
        const float *a = p->p[i], *b = p->p[(i + 1) % p->n];
        float ex = b[0] - a[0], ey = b[1] - a[1], l = sqrtf(ex * ex + ey * ey);
        if (l < 1e-6f) continue;
        float nx = ey / l * sg, ny = -ex / l * sg;
        if ((x - a[0]) * nx + (y - a[1]) * ny > g) return 0;
    }
    return 1;
}

/* ---- drawing a piece: where it goes (window pixels, its bounds' top left) and how big (window px per bottom-screen px) */
static const float DARK[4] = { 0.05f, 0.07f, 0.15f, 1 };
static const float LIGHT[4] = { 0.95f, 0.98f, 1.0f, 1 };
static const float GOLD[4] = { 1.0f, 0.84f, 0.32f, 1 };
enum { F_NONE = 0, F_DARK = 1, F_LIGHT = 2 };
typedef struct { Poly poly; float x, y, k; int frame; int lit; int on; int hit; float alpha, round; float fx, fy; int flat; float adx, ady; } Piece;
#define MAXPIECE 28
static Piece pieces[MAXPIECE];
static int npieces;
static Piece *piece(const Poly *p, float x, float y, float k, int frame, int hit)
{
    if (npieces >= MAXPIECE) return NULL;
    Piece *c = &pieces[npieces++];
    c->poly = *p; c->x = x; c->y = y; c->k = k; c->frame = frame; c->hit = hit; c->lit = 0; c->on = 0; c->alpha = 1; c->round = 0; c->fx = c->fy = -1;
    c->flat = 0; c->adx = c->ady = 0;
    return c;
}
/* a piece that keeps its place beside another, as on the bottom screen */
static Piece *piece_with(const Poly *p, const Piece *by, int frame, int hit)
{
    if (!by) return NULL;
    float a[4], b[4]; poly_box(&by->poly, a); poly_box(p, b);
    return piece(p, by->x + (b[0] - a[0]) * by->k, by->y + (b[1] - a[1]) * by->k, by->k, frame, hit);
}
static void piece_size(const Poly *p, float k, float *w, float *h) { float b[4]; poly_box(p, b); *w = (b[2] - b[0]) * k; *h = (b[3] - b[1]) * k; }
static Quad *piece_quad(const Piece *c, int kind, float grow, float dx, float dy)
{
    float b[4]; poly_box(&c->poly, b);
    float g = grow + c->round + 2;      /* room round the shape for its frame and glow */
    Quad *q = q_add(kind, c->x - g * c->k + dx, c->y - g * c->k + dy, (b[2] - b[0] + 2 * g) * c->k, (b[3] - b[1] + 2 * g) * c->k);
    if (!q) return NULL;
    q_src(q, b[0] - g, b[1] - g, b[2] + g, b[3] + g);
    float pts[16];
    for (int i = 0; i < c->poly.n; i++) { pts[2 * i] = c->poly.p[i][0]; pts[2 * i + 1] = c->poly.p[i][1]; }
    q_poly(q, c->poly.n, pts);
    q->misc[0] = c->alpha;
    return q;
}
static void pieces_draw(void)
{
    /* shadows under everything, then the glow of the chosen one, then each piece in its frame */
    for (int i = 0; i < npieces; i++) {
        Piece *c = &pieces[i];
        if (c->flat) continue;
        Quad *q = piece_quad(c, K_GLOW, 6, 2.0f * c->k, 3.0f * c->k);
        if (q) { q->info[3] = 5; q->col2[0] = q->col2[1] = q->col2[2] = 0; q->col2[3] = 0.5f; q->misc[1] = c->round + (c->frame ? 2.2f : 0.8f); }
    }
    /* switched on (Mega Evolution): the game's purple aura, drawn round the piece, breathing slowly */
    static const float MAGENTA[4] = { 0.86f, 0.25f, 1.0f, 1 };
    float breath = 0.8f + 0.2f * sinf(frame * 0.12f);
    for (int i = 0; i < npieces; i++) if (pieces[i].on) {
        Piece *c = &pieces[i];
        for (int pass = 0; pass < 2; pass++) {
            Quad *q = piece_quad(c, K_GLOW, pass ? 8 : 16, 0, 0);
            if (q) { q->info[3] = pass ? 7 : 15; memcpy(q->col2, MAGENTA, sizeof MAGENTA); q->col2[3] = breath; q->misc[1] = c->round + (c->frame ? 2.4f : 1.2f); }
        }
    }
    for (int i = 0; i < npieces; i++) if (pieces[i].lit && !pieces[i].on) {
        Piece *c = &pieces[i];
        Quad *q = piece_quad(c, K_GLOW, 9, 0, 0);
        if (q) { q->info[3] = 7; memcpy(q->col2, GOLD, sizeof GOLD); q->misc[1] = c->round + (c->frame ? 2.4f : 1.2f); }
    }
    for (int i = 0; i < npieces; i++) {
        Piece *c = &pieces[i];
        Quad *q;
        if (c->frame & F_DARK) { q = piece_quad(c, K_SOLID, 3, 0, 0); if (q) { memcpy(q->col, DARK, sizeof DARK); q->misc[1] = c->round + ((c->frame & F_LIGHT) ? 2.4f : 1.3f); } }
        if (c->frame & F_LIGHT) { q = piece_quad(c, K_SOLID, 3, 0, 0); if (q) { memcpy(q->col, LIGHT, sizeof LIGHT); q->misc[1] = c->round + 1.1f; } }
        q = piece_quad(c, K_ART, 0, 0, 0);
        if (q) { q->misc[1] = c->round; q->pad[2][0] = c->adx; q->pad[2][1] = c->ady; }
        if (c->hit && nhit_new < MAXHIT) {
            float b[4]; poly_box(&c->poly, b);
            Hit *h = &hit_new[nhit_new++];
            h->dst[0] = c->x; h->dst[1] = c->y; h->dst[2] = (b[2] - b[0]) * c->k; h->dst[3] = (b[3] - b[1]) * c->k;
            memcpy(h->src, b, sizeof b);
            h->poly = c->poly;
            h->grow = (c->frame ? 2.5f : 1.0f);
            h->fx = c->fx; h->fy = c->fy;
            h->act = HIT_PIECE;
        }
    }
}

/* ---- the layouts. u: window pixels per pixel of a 1280x720 window */
static void lay_bottom_row(const Scene *s, float k, float gap, float mid, float bottom, float wr, float hr)
{
    if (s->run || !s->back) piece(&POLY_RUN, mid - wr / 2, bottom - hr, k, F_DARK | F_LIGHT, 1);
    else {
        /* a second Pokemon's turn: the back button in RUN's place */
        float kb = 1.35f * k, wk, hk; piece_size(&POLY_BACK, kb, &wk, &hk);
        Piece *bk = piece(&POLY_BACK, mid - wk / 2, bottom - hk, kb, F_DARK | F_LIGHT, 1);
        if (bk) bk->round = 2;
        Piece *bd = piece_with(&POLY_BADGE, bk, F_DARK, 1);
        if (bd) { bd->fx = 16; bd->fy = 226; }
    }
    (void)gap;
}
static void lay_weather(const Scene *s, float k, float mid, float top)
{
    if (!s->weather) return;
    float kw = 0.8f * k, ww, hw; piece_size(&POLY_WEATHER, kw, &ww, &hw);
    Piece *w = piece(&POLY_WEATHER, mid - ww / 2, top - hw, kw, F_DARK | F_LIGHT, 1);
    if (w) w->round = 1;
}
/* the arena's info buttons, each with its Pokemon: a column of chips left of the commands, the foes over ours as in the arena */
static void lay_info(const Scene *s, float k, float right, float bottom)
{
    float gap = 4 * k, y = bottom;
    for (int i = 3; i >= 0; i--) {
        if (!s->info[i]) continue;
        float cx = INFO_AT[i][0], cy = INFO_AT[i][1];
        Poly chip = { 6, { { cx - 9, cy - 3 }, { cx - 3, cy - 9 }, { cx + 36, cy - 9 }, { cx + 40, cy - 5 }, { cx + 40, cy + 36 }, { cx - 9, cy + 36 } } };
        float w, h; piece_size(&chip, k, &w, &h);
        Piece *c = piece(&chip, right - w, y - h, k, F_DARK | F_LIGHT, 1);
        if (c) { c->round = 2; c->fx = cx; c->fy = cy; }
        y -= h + gap;
        if (i == 2 && (s->info[0] || s->info[1])) y -= 2 * gap;   /* a little apart: ours, then the foes */
    }
}
static void lay_commands_old(const Scene *s, float u)
{
    float right = lay_w - 22 * u, bottom = lay_h - 16 * u;
    float wr, hr;
    if (!s->bag) {
        /* the Battle Tree: POKEMON and FIGHT side by side, RUN (or back) under them */
        float k = 1.5f * u, gap = 6 * k;
        float wm, hm, wf, hf;
        piece_size(&POLY_MON, k, &wm, &hm); piece_size(&POLY_FIGHT, k, &wf, &hf); piece_size(&POLY_RUN, k, &wr, &hr);
        float rowy = bottom - hr - gap - hf;
        float mid = right - wf - gap / 2;
        piece(&POLY_MON, right - wf - gap - wm, rowy, k, F_DARK | F_LIGHT, 1);
        piece(&POLY_FIGHT, right - wf, rowy, k, F_DARK | F_LIGHT, 1);
        lay_bottom_row(s, k, gap, mid, bottom, wr, hr);
        lay_weather(s, k, mid, rowy - gap);
        lay_info(s, 0.9f * u, right - wf - gap - wm - 2 * gap, bottom);
        return;
    }
    /* with BAG: POKEMON over BAG as in the game, FIGHT beside them, RUN (or back) under, the ball button by RUN */
    float k = 1.3f * u, gap = 5 * k;
    float wm, hm, wb, hb, wf, hf;
    piece_size(&POLY_MON_W, k, &wm, &hm); piece_size(&POLY_BAG_W, k, &wb, &hb);
    piece_size(&POLY_FIGHT_T, k, &wf, &hf); piece_size(&POLY_RUN, k, &wr, &hr);
    float lh = hm + gap + hb, colh = lh > hf ? lh : hf;
    float top = bottom - hr - gap - colh;
    float lw = wm > wb ? wm : wb;
    float lx = right - wf - gap - lw;
    piece(&POLY_MON_W, lx, top + (colh - lh) / 2, k, F_DARK | F_LIGHT, 1);
    piece(&POLY_BAG_W, lx, top + (colh - lh) / 2 + hm + gap, k, F_DARK | F_LIGHT, 1);
    piece(&POLY_FIGHT_T, right - wf, top + (colh - hf) / 2, k, F_DARK | F_LIGHT, 1);
    float mid = (lx + right) / 2;
    lay_bottom_row(s, k, gap, mid, bottom, wr, hr);
    if (s->ball) {
        float kb = 1.2f * k, wl, hl; piece_size(&POLY_BALL, kb, &wl, &hl);
        Piece *bl = piece(&POLY_BALL, mid - wr / 2 - gap * 2 - wl, bottom - hl, kb, F_DARK | F_LIGHT, 1);
        if (bl) bl->round = 2;
        Piece *yb = piece_with(&POLY_YBADGE, bl, F_DARK, 1);
        if (yb) { yb->fx = 16; yb->fy = 14; }
    }
    lay_weather(s, k, mid, top - gap);
    float left = lx;
    if (s->ball) { float wl, hl; piece_size(&POLY_BALL, 1.2f * k, &wl, &hl); if (mid - wr / 2 - gap * 2 - wl < left) left = mid - wr / 2 - gap * 2 - wl; }
    lay_info(s, 0.9f * u, left - 2 * gap, bottom);
}
/* ================================================ our own panels (window pixels)
 * The new look: clean panels of our own, each filled with its button's own colours (a gradient taken
 * from the live bottom screen) and carrying the game's own lettering, cut out by its mask and centred
 * on a pill of its own plate's colour. Small buttons (back, the quick ball, the weather) show a clean
 * square of their tab. */
static float ptr_x = -1e9f, ptr_y = -1e9f;   /* the pointer (picture px), from the program's mouse events */
static int ptr_in(float x, float y, float w, float h)
{
    float px = ptr_x - lay_off[0], py = ptr_y - lay_off[1];
    return px >= x && py >= y && px < x + w && py < y + h;
}
typedef struct { float x, y, w, h, c; int round; } Pan;   /* where, and its corners: cut by c, or rounded by c */
enum { PF_LIGHT = 1, PF_LIT = 2, PF_ON = 4, PF_HOVER = 8 };
/* its outline grown by g: the polygon (window px) and the rounding */
static int pan_poly(const Pan *p, float g, float *pts, float *rnd)
{
    float x = p->x, y = p->y, w = p->w, h = p->h;
    if (p->round) {
        float r = p->c;
        if (r > w / 2 - 0.25f) r = w / 2 - 0.25f;
        if (r > h / 2 - 0.25f) r = h / 2 - 0.25f;
        if (r < 0) r = 0;
        float q[8] = { x + r, y + r, x + w - r, y + r, x + w - r, y + h - r, x + r, y + h - r };
        memcpy(pts, q, sizeof q); *rnd = r + g;
        return 4;
    }
    float c = p->c + g * 0.4142f;
    x -= g; y -= g; w += 2 * g; h += 2 * g;
    float q[16] = { x + c, y, x + w - c, y, x + w, y + c, x + w, y + h - c, x + w - c, y + h, x + c, y + h, x, y + h - c, x, y + c };
    memcpy(pts, q, sizeof q); *rnd = 0;
    return 8;
}
/* a quad over the panel, its outline grown by g, with room m round it (src = the window itself) */
static Quad *pan_quad(int kind, const Pan *p, float g, float m)
{
    float pts[16], rnd; int n = pan_poly(p, g, pts, &rnd);
    float e = g + m + 1.5f;
    Quad *q = q_add(kind, p->x - e, p->y - e, p->w + 2 * e, p->h + 2 * e);
    if (!q) return NULL;
    q_src(q, p->x - e, p->y - e, p->x + p->w + e, p->y + p->h + e);
    q_poly(q, n, pts);
    q->misc[1] = rnd;
    return q;
}
static void pan_shadow(const Pan *p, float u)
{
    Quad *q = pan_quad(K_GLOW, p, 0, 0);
    if (!q) return;
    q->dst[0] += 2 * u; q->dst[1] += 3 * u;
    q->info[3] = 8 * u; q->col2[0] = q->col2[1] = q->col2[2] = 0; q->col2[3] = 0.45f;
}
static const float MAGENTA[4] = { 0.86f, 0.25f, 1.0f, 1 };
static const float *frame_dark = NULL, *frame_light = NULL;   /* (other frame colours for the next frame drawn) */
static void pan_frame(const Pan *p, int f, float u)
{
    Quad *q;
    if (f & PF_ON) {
        float breath = 0.8f + 0.2f * sinf(frame * 0.12f);
        for (int pass = 0; pass < 2; pass++)
            if ((q = pan_quad(K_GLOW, p, 2.5f * u, 0))) { q->info[3] = (pass ? 8 : 16) * u; memcpy(q->col2, MAGENTA, sizeof MAGENTA); q->col2[3] = breath; }
    } else if (f & PF_LIT) {
        if ((q = pan_quad(K_GLOW, p, 2.5f * u, 0))) { q->info[3] = 10 * u; memcpy(q->col2, GOLD, sizeof GOLD); }
    } else if (f & PF_HOVER) {
        if ((q = pan_quad(K_GLOW, p, 2.5f * u, 0))) { q->info[3] = 7 * u; q->col2[0] = q->col2[1] = q->col2[2] = 1; q->col2[3] = 0.55f; }
    }
    if ((q = pan_quad(K_SOLID, p, 2.5f * u, 0))) memcpy(q->col, frame_dark ? frame_dark : DARK, sizeof DARK);
    if ((f & PF_LIGHT) && (q = pan_quad(K_SOLID, p, 1.0f * u, 0))) memcpy(q->col, frame_light ? frame_light : LIGHT, sizeof LIGHT);
    frame_dark = frame_light = NULL;
}
/* the body: a gradient of the button's own colours, top to bottom */
static void pan_body(const Pan *p, float st[7][4], float gloss, float shade)
{
    Quad *q = pan_quad(K_BODY, p, 0, 0);
    if (!q) return;
    q->pad[0][0] = p->x; q->pad[0][1] = p->y; q->pad[0][2] = p->w; q->pad[0][3] = p->h;
    q->pad[1][0] = gloss; q->pad[1][1] = shade;
    for (int i = 0; i < 7; i++) memcpy(q->ext[i], st[i], sizeof st[i]);
}
/* how a button's own picture is refitted to a panel: its clean rectangle (x0, y0)-(x1, y1), folded back at its
   edges; across, sx art px a 1280x720 px from art column acx at the panel's middle (mirror -1 / +1: both halves
   going left / right from there); down, either the rectangle's rows less b0-b1 spread over the panel's height,
   or (acy >= 0) sy art px a 1280x720 px from art row acy at the middle */
typedef struct { float x0, y0, x1, y1, b0, b1, acx, sx, acy, sy; int mirror; } Fit;
static void pan_artbody(const Pan *p, const Fit *f, float u, float gloss, float shade)
{
    Quad *q = pan_quad(K_ARTBODY, p, 0, 0);
    if (!q) return;
    q->pad[0][0] = p->x; q->pad[0][1] = p->y; q->pad[0][2] = p->w; q->pad[0][3] = p->h;
    q->pad[1][0] = gloss; q->pad[1][1] = shade; q->pad[1][2] = (float)f->mirror; q->pad[1][3] = f->sx / u;
    q->pad[2][0] = f->acx; q->pad[2][1] = f->acy; q->pad[2][2] = f->sy / u;
    q->ext[0][0] = f->x0; q->ext[0][1] = f->y0; q->ext[0][2] = f->x1; q->ext[0][3] = f->y1;
    q->ext[1][0] = f->b0; q->ext[1][1] = f->b1;
}
static void pan_solid(const Pan *p, const float *c, float a)
{
    Quad *q = pan_quad(K_SOLID, p, 0, 0);
    if (q) { q_col(q, c[0], c[1], c[2], a); }
}
/* a rectangle (x, y, w, h) showing the bottom screen's (sx0, sy0)-(sx1, sy1), with room m round it */
static int art_planes;      /* (art_quad: the picture from our saved copy of the back button, not the live screen) */
static Quad *art_quad(float x, float y, float w, float h, float sx0, float sy0, float sx1, float sy1, float m)
{
    float kx = (sx1 - sx0) / w, ky = (sy1 - sy0) / h;
    Quad *q = q_add(K_ART, x - m, y - m, w + 2 * m, h + 2 * m);
    if (q) q_src(q, sx0 - m * kx, sy0 - m * ky, sx1 + m * kx, sy1 + m * ky);
    if (q && art_planes) {
        q->pad[0][0] = BACK_AX; q->pad[0][1] = 0; q->pad[0][2] = BACK_SX; q->pad[0][3] = BACK_SY;
        q->pad[1][2] = 1; q->pad[1][3] = BACK_STEP;
    }
    return q;
}
/* the panel's face is that rectangle of the bottom screen, cut to the panel's outline */
static void pan_face(const Pan *p, const float *src)
{
    Quad *q = art_quad(p->x, p->y, p->w, p->h, src[0], src[1], src[2], src[3], 1.5f);
    if (!q) return;
    float kx = (src[2] - src[0]) / p->w, ky = (src[3] - src[1]) / p->h;
    float pts[16], rnd; int n = pan_poly(p, 0, pts, &rnd);
    for (int i = 0; i < n; i++) { pts[2 * i] = src[0] + (pts[2 * i] - p->x) * kx; pts[2 * i + 1] = src[1] + (pts[2 * i + 1] - p->y) * ky; }
    q_poly(q, n, pts);
    q->misc[1] = rnd * kx;
}
static void hit_add(float x, float y, float w, float h, const float *pts, int n, float grow, float fx, float fy)
{
    if (nhit_new >= MAXHIT) return;
    Hit *t = &hit_new[nhit_new++];
    t->dst[0] = x; t->dst[1] = y; t->dst[2] = w; t->dst[3] = h;
    t->src[0] = x; t->src[1] = y; t->src[2] = x + w; t->src[3] = y + h;
    t->poly.n = n;
    for (int i = 0; i < n; i++) { t->poly.p[i][0] = pts[2 * i]; t->poly.p[i][1] = pts[2 * i + 1]; }
    t->grow = grow; t->fx = fx; t->fy = fy;
    t->act = HIT_PIECE;
}
/* a press on the panel is a press on (fx, fy) of the bottom screen */
static void hit_pan(const Pan *p, float fx, float fy)
{
    float pts[16], rnd; int n = pan_poly(p, 0, pts, &rnd);
    hit_add(p->x, p->y, p->w, p->h, pts, n, rnd + 1, fx, fy);
}

/* ---- from the live bottom screen (the read-back that matches the picture we draw from) */
static float rbf(int x, int y, int c) { if (x < 0) x = 0; if (y < 0) y = 0; if (x > 319) x = 319; if (y > 239) y = 239; return rb[y][x][c] / 255.0f; }
static float rb_lum(int x, int y) { return 0.299f * rbf(x, y, 0) + 0.587f * rbf(x, y, 1) + 0.114f * rbf(x, y, 2); }
/* where a button's colours are: art columns x0-x1, rows y0-y1, less the rows b0-b1 (its lettering) */
typedef struct { float x0, x1, y0, y1, b0, b1; } Grad;
static const Grad G_FIGHT = { 256, 318, 60, 182, 103, 136 };
static const Grad G_MON_T = { 2, 56, 58, 182, 109, 132 };
static const Grad G_MON_W = { 2, 50, 64, 92, 0, 0 };
static const Grad G_BAG = { 2, 56, 132, 176, 0, 0 };
static const Grad G_RUN = { 140, 180, 199, 216, 0, 0 };
static const Grad G_BACK = { 1, 5, 212, 239, 0, 0 };
static const Grad G_ZCOL = { 3, 40, 42, 198, 79, 178 };
static const Grad G_MCOL = { 2, 7, 28, 140, 0, 0 };      /* the pale strip left of the symbol, clear of the cursor arrow */
/* the command buttons' own pictures, refitted: FIGHT's flames and POKEMON's and BAG's swirls mirrored about the
   panel's middle (where the burst's centre is); RUN's footprints at the lettering's own size, so the game's own
   RUN stays under our pill */
static const Fit F_FIGHT = { 256, 72, 319.5f, 170, 103, 136, 319.5f, 0.37f, -1, 0, -1 };
static const Fit F_MON_T = { 0.5f, 70, 50, 150, 108, 134, 0.5f, 0.456f, -1, 0, 1 };   /* (the Battle Tree's: half the row) */
static const Fit F_MON_W = { 0.5f, 64, 52, 92, 0, 0, 0.5f, 0.36f, -1, 0, 1 };
static const Fit F_BAG = { 0.5f, 132, 62, 176, 0, 0, 0.5f, 0.45f, -1, 0, 1 };
static const Fit F_RUN = { 112, 205, 208, 240, 0, 0, 159, 1 / 1.45f, 226.5f, 1 / 1.45f, 0 };
/* RUN as half the row (the Battle Tree): the footprints and circles left of the lettering, mirrored to both sides */
static const Fit F_RUN_WIDE = { 113, 205, 206, 240, 0, 0, 159, 1 / 1.45f, 226.5f, 1 / 1.45f, -1 };
static void grad_stops(const Grad *g, float st[7][4])
{
    float top = g->b1 > g->b0 ? g->b0 - g->y0 : g->y1 - g->y0, bot = g->b1 > g->b0 ? g->y1 - g->b1 : 0;
    for (int i = 0; i < 7; i++) {
        float t = i / 6.0f * (top + bot);
        float ay = t < top ? g->y0 + t : g->b1 + (t - top);
        float acc[3] = { 0, 0, 0 }; int n = 0;
        for (int y = (int)ay - 2; y <= (int)ay + 2; y++) {
            if (y < g->y0 || y >= g->y1 || (g->b1 > g->b0 && y >= g->b0 && y < g->b1)) continue;
            for (int x = (int)g->x0; x < (int)g->x1; x++) { for (int c = 0; c < 3; c++) acc[c] += rbf(x, y, c); n++; }
        }
        if (!n) { int y = (int)ay; for (int x = (int)g->x0; x < (int)g->x1; x++) { for (int c = 0; c < 3; c++) acc[c] += rbf(x, y, c); n++; } }
        for (int c = 0; c < 3; c++) st[i][c] = n ? acc[c] / n : 0;
        st[i][3] = 1;
    }
}
static void grad_two(float st[7][4], const float *a, const float *b)
{
    for (int i = 0; i < 7; i++) { float t = i / 6.0f; for (int c = 0; c < 3; c++) st[i][c] = a[c] + (b[c] - a[c]) * t; st[i][3] = 1; }
}
/* ---- the command buttons' lettering, cut out of the live bottom screen: no traced lettering is kept (it is the
   game's own artwork), so the game's white letters and the dark edge round them are found in each button's
   lettering band as it is drawn, in any language, and that is the mask the strip's labels are cut out by */
#define LIVE_AY 180             /* the masks: side by side from this atlas row (clear of the icons and the move details) */
typedef struct { int m, x0, y0, x1, y1; } LiveBand;
static const LiveBand LIVE_BANDS[] = {
    { M_FIGHT, 240, 106, 320, 136 }, { M_MON_T, 0, 106, 82, 134 }, { M_MON_W, 0, 89, 80, 113 },
    { M_BAG, 0, 174, 62, 197 }, { M_RUN, 110, 214, 208, 238 } };
#define LIVE_N ((int)(sizeof LIVE_BANDS / sizeof LIVE_BANDS[0]))
static MaskInfo live_mi[M_N];
static int live_have[M_N];
static int live_age[M_N];         /* read-backs since the label's last good cut */
static int live_nf[M_N];          /* the letters' pixels in that cut */
static float live_plate[M_N][3];
static void live_read(void)
{
    /* the letters are ringed by a dark edge (their fill runs from white to the button's own colour): what a flood from
       the band's border cannot reach through the dark is a letter (or a hole in one), and the dark next to it its edge */
    static unsigned char dark[32][100], reach[32][100], fill[32][100], cut[32][100];
    static int q[32 * 100];
    int ax = 1;
    for (int i = 0; i < LIVE_N; i++) {
        const LiveBand *b = &LIVE_BANDS[i];
        int W = b->x1 - b->x0, H = b->y1 - b->y0, m = b->m, qh = 0, qt = 0;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            const unsigned char *c = rb[b->y0 + y][b->x0 + x];
            dark[y][x] = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2] < 0.30f * 255;
            reach[y][x] = 0;
            if (!x && !b->x0) dark[y][x] = 1;   /* (lettering that reaches the screen's own edge: closed there, as the flood would leak in) */
        }
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            if ((y && y < H - 1 && x && x < W - 1) || dark[y][x]) continue;
            reach[y][x] = 1; q[qt++] = y * W + x;
        }
        while (qh < qt) {
            int k = q[qh++], y = k / W, x = k % W;
            static const int D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int d = 0; d < 4; d++) {
                int xx = x + D[d][0], yy = y + D[d][1];
                if (xx < 0 || yy < 0 || xx >= W || yy >= H || reach[yy][xx] || dark[yy][xx]) continue;
                reach[yy][xx] = 1; q[qt++] = yy * W + xx;
            }
        }
        int nf = 0;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { fill[y][x] = !reach[y][x] && !dark[y][x]; nf += fill[y][x]; }
        int bx0 = W, by0 = H, bx1 = -1, by1 = -1, pn = 0;
        float pc[3] = { 0, 0, 0 };
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            int v = fill[y][x];
            if (!v && dark[y][x])
                for (int dy = -2; dy <= 2 && !v; dy++) for (int dx = -2; dx <= 2; dx++) {
                    int xx = x + dx, yy = y + dy;
                    if (xx >= 0 && yy >= 0 && xx < W && yy < H && fill[yy][xx]) { v = 1; break; }
                }
            cut[y][x] = v ? 255 : 0;
            if (v) { if (x < bx0) bx0 = x; if (x > bx1) bx1 = x; if (y < by0) by0 = y; if (y > by1) by1 = y; }
            if (v && dark[y][x]) { const unsigned char *c = rb[b->y0 + y][b->x0 + x]; for (int k = 0; k < 3; k++) pc[k] += c[k] / 255.0f; pn++; }
        }
        /* (and not much less of the lettering than the last good cut found: the shine breaking its dark edge) */
        const int good = nf > 25 && nf < W * H * 2 / 5 && bx1 >= bx0 && (!live_have[m] || live_age[m] > 90 || nf * 10 >= live_nf[m] * 7);
        /* a cut that fails for a moment (FIGHT's shine running over its lettering) keeps the last good one,
           as it was, for up to 90 read-backs: the label blinked out a frame or more every second or so */
        if (!good) {
            if (live_have[m] && ++live_age[m] <= 90) { ax += W + 4; continue; }
            live_have[m] = 0;
            ax += W + 4;
            continue;
        }
        live_have[m] = 1;
        live_age[m] = 0;
        live_nf[m] = nf;
        for (int y = 0; y < H; y++) memcpy(&atlas_px[LIVE_AY + y][ax], cut[y], W);
        {
            MaskInfo *mi = &live_mi[m];
            mi->sx = (float)(b->x0 + bx0); mi->sy = (float)(b->y0 + by0);
            mi->w = (float)(bx1 - bx0 + 1); mi->h = (float)(by1 - by0 + 1);
            mi->ax = (float)(ax + bx0); mi->ay = (float)(LIVE_AY + by0);
            for (int k = 0; k < 3; k++) live_plate[m][k] = pn ? pc[k] / pn : DARK[k];
        }
        ax += W + 4;
    }
    atlas_mark(LIVE_AY, LIVE_AY + 32);
}
/* the game's lettering is where we expect it: its dark plate darker than its light letters, in the live picture */
static int mask_ok(int m)
{
#ifdef USUM_NO_LETTERING
    return m >= 0 && m < M_N && live_have[m];
#endif
    const MaskInfo *mi = &MASKS[m];
    float d = 0, l = 0;
    for (int i = 0; i < mi->np; i++) d += rb_lum(mi->plate[i][0], mi->plate[i][1]);
    for (int i = 0; i < mi->nf; i++) l += rb_lum(mi->fill[i][0], mi->fill[i][1]);
    return mi->np && mi->nf && l / mi->nf - d / mi->np > 0.2f;
}
static void plate_col(int m, float *c)
{
#ifdef USUM_NO_LETTERING
    for (int k = 0; k < 3; k++) c[k] = live_plate[m][k];
    return;
#endif
    const MaskInfo *mi = &MASKS[m];
    c[0] = c[1] = c[2] = 0;
    for (int i = 0; i < mi->np; i++) for (int k = 0; k < 3; k++) c[k] += rbf(mi->plate[i][0], mi->plate[i][1], k) / mi->np;
}
/* the game's lettering m, centred on (cx, cy) at ks window px a bottom-screen px; turned: reading upwards;
   pill: on a pill of its plate's colour, reaching padx, pady (bottom-screen px) past it */
static void label(int m, float cx, float cy, float ks, int turned, int pill, float padx, float pady)
{
#ifdef USUM_NO_LETTERING
    const MaskInfo *mi = &live_mi[m];
#else
    const MaskInfo *mi = &MASKS[m];
#endif
    if (!mask_ok(m)) return;      /* (a moment while the screen changes: no lettering rather than the wrong pixels) */
    float w = (turned ? mi->h : mi->w) * ks, h = (turned ? mi->w : mi->h) * ks;
    float x = cx - w / 2, y = cy - h / 2;
    if (pill) {
        float c[3]; plate_col(m, c);
        float px = (turned ? pady : padx) * ks, py = (turned ? padx : pady) * ks;
        Pan pp = { x - px, y - py, w + 2 * px, h + 2 * py, 1e9f, 1 };
        pan_solid(&pp, c, 1);
    }
    float mg = 1.5f;
    Quad *q = q_add(K_ART, x - mg, y - mg, w + 2 * mg, h + 2 * mg);
    if (!q) return;
    q_src(q, mi->sx - mg / ks, mi->sy - mg / ks, mi->sx + mi->w + mg / ks, mi->sy + mi->h + mg / ks);
    q->info[2] = 1.0f / ks;
    q->pad[0][0] = mi->ax; q->pad[0][1] = mi->ay; q->pad[0][2] = mi->sx; q->pad[0][3] = mi->sy;
    q->pad[1][0] = (float)turned; q->pad[1][1] = 1;
}
/* a disc of the bottom screen (centre ax, ay, radius ar) shown at (cx, cy), radius r, in a dark ring */
static void disc(float ax, float ay, float ar, float cx, float cy, float r, float u)
{
    Pan ring = { cx - r - 1.8f * u, cy - r - 1.8f * u, 2 * (r + 1.8f * u), 2 * (r + 1.8f * u), 1e9f, 1 };
    pan_solid(&ring, DARK, 1);
    Quad *q = art_quad(cx - r, cy - r, 2 * r, 2 * r, ax - ar, ay - ar, ax + ar, ay + ar, 1.5f);
    if (!q) return;
    float e = 0.01f, pts[8] = { ax - e, ay - e, ax + e, ay - e, ax + e, ay + e, ax - e, ay + e };
    q_poly(q, 4, pts);
    q->misc[1] = ar;
}

/* ---- the Pokemon's icons in the arena, cut out by their dark outlines (the commands' info column) */
static int icon_have[4];          /* a Pokemon stands there (foes left, right; ours left, right) */
static float icon_c[4][2];        /* the middle of its icon (bottom-screen px): where a press opens its info */
static unsigned char icon_m[4][ICON_H][ICON_W];
static unsigned char icon_try_m[ICON_H][ICON_W];
static int icon_try_box[4];
/* one try at the icon in its box, with outline pixels darker than ratio times their brightest neighbour: its size */
static int icon_try(int slot, float ratio)
{
    float cx = INFO_AT[slot][0], cy = INFO_AT[slot][1];
    int x0 = (int)cx - 2, y0 = (int)cy - 2;
    static float L[ICON_H][ICON_W];
    static unsigned char dark[ICON_H][ICON_W], wall[ICON_H][ICON_W], reach[ICON_H][ICON_W], disc_[ICON_H][ICON_W];
    unsigned char (*m)[ICON_W] = icon_try_m;
    for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++) {
        L[y][x] = rb_lum(x0 + x, y0 + y);
        float dx = x0 + x + 0.5f - cx, dy = y0 + y + 0.5f - cy;
        disc_[y][x] = dx * dx + dy * dy < 11.5f * 11.5f;      /* the info button, not the icon */
    }
    /* the outline: clearly darker than the brightest pixel next to it */
    for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++) {
        float nb = 0;
        for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
            if (!i && !j) continue;
            int yy = y + j < 0 ? 0 : y + j >= ICON_H ? ICON_H - 1 : y + j, xx = x + i < 0 ? 0 : x + i >= ICON_W ? ICON_W - 1 : x + i;
            if (L[yy][xx] > nb) nb = L[yy][xx];
        }
        dark[y][x] = L[y][x] < ratio * nb && L[y][x] < 150 / 255.0f && !disc_[y][x];
    }
    /* walls a pixel thicker, so a faded outline with gaps still holds; then everything outside them, from the edges */
    for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++)
        wall[y][x] = dark[y][x] || (y > 0 && dark[y - 1][x]) || (y < ICON_H - 1 && dark[y + 1][x]) || (x > 0 && dark[y][x - 1]) || (x < ICON_W - 1 && dark[y][x + 1]);
    static short st[ICON_W * ICON_H][2];
    int sp = 0;
    memset(reach, 0, sizeof reach);
    for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++)
        if ((x == 0 || y == 0 || x == ICON_W - 1 || y == ICON_H - 1 || disc_[y][x]) && !wall[y][x]) { reach[y][x] = 1; st[sp][0] = (short)x; st[sp][1] = (short)y; sp++; }
    while (sp) {
        sp--; int x = st[sp][0], y = st[sp][1];
        static const int d4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int k = 0; k < 4; k++) {
            int xx = x + d4[k][0], yy = y + d4[k][1];
            if (xx < 0 || yy < 0 || xx >= ICON_W || yy >= ICON_H || reach[yy][xx] || wall[yy][xx]) continue;
            reach[yy][xx] = 1; st[sp][0] = (short)xx; st[sp][1] = (short)yy; sp++;
        }
    }
    /* what is left, less the walls' extra pixel on the outside, less the info button */
    for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++) {
        int in = !reach[y][x];
        if (in) in = (y == 0 || !reach[y - 1][x]) && (y == ICON_H - 1 || !reach[y + 1][x]) && (x == 0 || !reach[y][x - 1]) && (x == ICON_W - 1 || !reach[y][x + 1]);
        m[y][x] = in && !disc_[y][x];
    }
    /* thin bits (an arena line running into the icon): cut back from their free ends */
    for (int it = 0; it < 40; it++) {
        int any = 0;
        static unsigned char drop[ICON_H][ICON_W];
        for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++) {
            drop[y][x] = 0;
            if (!m[y][x]) continue;
            int nb = 0;
            for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
                if (!i && !j) continue;
                int yy = y + j, xx = x + i;
                if (yy >= 0 && xx >= 0 && yy < ICON_H && xx < ICON_W) nb += m[yy][xx];
            }
            if (nb <= 1) { drop[y][x] = 1; any = 1; }
        }
        if (!any) break;
        for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++) if (drop[y][x]) m[y][x] = 0;
    }
    /* small specks: only pieces of 20 pixels, and a fifth of the biggest, or more */
    static unsigned char seen[ICON_H][ICON_W];
    static short lab[ICON_H][ICON_W];
    static int csize[ICON_W * ICON_H];
    memset(seen, 0, sizeof seen);
    int ncomp = 0, big = 0;
    for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++) {
        if (!m[y][x] || seen[y][x]) continue;
        int nc = 0; sp = 0;
        seen[y][x] = 1; st[sp][0] = (short)x; st[sp][1] = (short)y; sp++;
        while (sp) {
            sp--; int cx_ = st[sp][0], cy_ = st[sp][1];
            lab[cy_][cx_] = (short)ncomp; nc++;
            for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
                int xx = cx_ + i, yy = cy_ + j;
                if (xx < 0 || yy < 0 || xx >= ICON_W || yy >= ICON_H || seen[yy][xx] || !m[yy][xx]) continue;
                seen[yy][xx] = 1; st[sp][0] = (short)xx; st[sp][1] = (short)yy; sp++;
            }
        }
        csize[ncomp++] = nc;
        if (nc > big) big = nc;
    }
    int keep_min = big / 5 > 20 ? big / 5 : 20;
    int total = 0; int bx0 = ICON_W, by0 = ICON_H, bx1 = -1, by1 = -1;
    for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++) {
        if (!m[y][x]) continue;
        if (csize[lab[y][x]] < keep_min) { m[y][x] = 0; continue; }
        total++;
        if (x < bx0) bx0 = x;
        if (x > bx1) bx1 = x;
        if (y < by0) by0 = y;
        if (y > by1) by1 = y;
    }
    icon_try_box[0] = bx0; icon_try_box[1] = by0; icon_try_box[2] = bx1; icon_try_box[3] = by1;
    return total;
}
static void icon_read(int slot)
{
    float cx = INFO_AT[slot][0], cy = INFO_AT[slot][1];
    int x0 = (int)cx - 2, y0 = (int)cy - 2;
    static const float ratios[3] = { 0.6f, 0.66f, 0.72f };   /* a faded icon (its turn done) has a fainter outline */
    int total = 0;
    for (int r = 0; r < 3 && total < 120; r++) total = icon_try(slot, ratios[r]);
    unsigned char (*m)[ICON_W] = icon_try_m;
    int bx0 = icon_try_box[0], by0 = icon_try_box[1], bx1 = icon_try_box[2], by1 = icon_try_box[3];
    icon_have[slot] = total >= 40;
    if (icon_have[slot]) { icon_c[slot][0] = x0 + (bx0 + bx1 + 1) * 0.5f; icon_c[slot][1] = y0 + (by0 + by1 + 1) * 0.5f; }
    else { icon_c[slot][0] = cx + 18; icon_c[slot][1] = cy + 17; }
    int changed = 0;
    for (int y = 0; y < ICON_H; y++) for (int x = 0; x < ICON_W; x++) {
        unsigned char v = (icon_have[slot] && m[y][x]) ? 255 : 0;
        if (icon_m[slot][y][x] != v) { icon_m[slot][y][x] = v; changed = 1; }
    }
    if (changed) {
        for (int y = 0; y < ICON_H; y++) memcpy(&atlas_px[ICON_AY + y][slot * (ICON_W + 2) + 1], icon_m[slot][y], ICON_W);
        atlas_mark(ICON_AY, ICON_AY + ICON_H);
    }
}

/* ---- the info column: the Pokemon on the field, foes over ours, to scroll through and pick one */
static float info_off, info_to;        /* the scroll (px of a 1280x720 window): shown now, and where it is going */
static float info_step = 62;           /* one cell and its gap (px of a 1280x720 window) */
static void lay_info_column(const Scene *s, float x, float bottom, float u)
{
    int slots[4], n = 0;
    for (int i = 0; i < 4; i++) if (icon_have[i]) slots[n++] = i;
    if (!n) return;
    float cell = 58 * u, gap = 4 * u, pad = 5 * u, w = 66 * u;
    int vis = n < 3 ? n : 3;
    float vh = vis * cell + (vis - 1) * gap + 2 * pad + (n > vis ? 18 * u : 0);
    Pan col = { x, bottom - vh, w, vh, 10 * u, 1 };
    float content = n * cell + (n - 1) * gap, view = vh - 2 * pad;
    float maxo = (content > view ? content - view : 0) / u;
    if (info_to > maxo) info_to = maxo;
    if (info_to < 0) info_to = 0;
    info_off += (info_to - info_off) * 0.3f;
    if (fabsf(info_to - info_off) < 0.3f) info_off = info_to;
    float off = info_off * u;
    info_box_new[0] = col.x; info_box_new[1] = col.y; info_box_new[2] = col.w; info_box_new[3] = col.h;
    info_step = (cell + gap) / u;
    pan_shadow(&col, u);
    pan_frame(&col, PF_LIGHT, u);
    static const float NAVY[3] = { 0.07f, 0.11f, 0.21f };
    pan_solid(&col, NAVY, 0.94f);
    float top = col.y + pad, bot = col.y + vh - pad;
    for (int k = 0; k < n; k++) {
        int slot = slots[k], foe = slot < 2;
        float cy = top - off + k * (cell + gap);
        float vt = cy > top ? cy : top, vb = cy + cell < bot ? cy + cell : bot;
        if (vb - vt < 1) continue;
        Pan c = { x + pad, vt, w - 2 * pad, vb - vt, 7 * u, 1 };
        static const float FOE0[3] = { 0.86f, 0.27f, 0.38f }, FOE1[3] = { 0.45f, 0.10f, 0.20f };
        static const float OUR0[3] = { 0.22f, 0.52f, 0.96f }, OUR1[3] = { 0.10f, 0.22f, 0.55f };
        float st[7][4]; grad_two(st, foe ? FOE0 : OUR0, foe ? FOE1 : OUR1);
        /* the gradient follows the whole cell, also while part of it is scrolled out of sight */
        Quad *q = pan_quad(K_BODY, &c, 0, 0);
        if (q) {
            q->pad[0][0] = c.x; q->pad[0][1] = cy; q->pad[0][2] = c.w; q->pad[0][3] = cell;
            q->pad[1][0] = 0.12f; q->pad[1][1] = 0.0f;
            for (int i = 0; i < 7; i++) memcpy(q->ext[i], st[i], sizeof st[i]);
        }
        int hov = ptr_in(c.x, c.y, c.w, c.h);
        if (hov && (q = pan_quad(K_GLOW, &c, 0, 0))) { q->info[3] = 6 * u; memcpy(q->col2, GOLD, sizeof GOLD); }
        /* the icon, cut out, centred on the cell, kept inside what shows of it */
        float ks = 1.45f * u;
        float bx = INFO_AT[slot][0], by = INFO_AT[slot][1];
        float ix0 = (float)((int)bx - 2), iy0 = (float)((int)by - 2);
        float icx = x + w / 2, icy = cy + cell / 2;
        float dx0 = icx - (icon_c[slot][0] - ix0) * ks, dy0 = icy - (icon_c[slot][1] - iy0) * ks;
        Quad *iq = art_quad(dx0, dy0, ICON_W * ks, ICON_H * ks, ix0, iy0, ix0 + ICON_W, iy0 + ICON_H, 1.5f);
        if (iq) {
            iq->pad[0][0] = (float)(slot * (ICON_W + 2) + 1); iq->pad[0][1] = (float)ICON_AY; iq->pad[0][2] = ix0; iq->pad[0][3] = iy0;
            iq->pad[1][1] = 1;
            float ty0 = iy0 + (vt - dy0) / ks, ty1 = iy0 + (vb - dy0) / ks;
            float pts[8] = { ix0 - 2, ty0, ix0 + ICON_W + 2, ty0, ix0 + ICON_W + 2, ty1, ix0 - 2, ty1 };
            q_poly(iq, 4, pts);
        }
        /* the game's own mark that there is more to see (stat changes, effects) */
        if (s->info[slot] && vt <= cy + 2 * u && vb >= cy + 20 * u)
            disc(INFO_AT[slot][0], INFO_AT[slot][1], 8.5f, c.x + 9 * u, cy + 9 * u, 8 * u, u);
        float pts[16], rnd; int pn = pan_poly(&c, 0, pts, &rnd);
        hit_add(c.x, c.y, c.w, c.h, pts, pn, rnd + gap / 2, icon_c[slot][0], icon_c[slot][1]);
    }
    if (n > vis) {
        /* more below or above: a hint at the edge that is not at its end */
        float a = maxo > 0 ? info_off / maxo : 0;
        Pan bar = { col.x + col.w - 5 * u, top + (bot - top - 26 * u) * a, 3 * u, 26 * u, 2 * u, 1 };
        pan_solid(&bar, LIGHT, 0.55f);
    }
}

/* ---- the small square buttons */
static const float BACK_CROP[4] = { 4, 215.5f, 23, 234.5f };   /* the back tab's arrow, on its own blue */
static const float BALL_CROP[4] = { 3.5f, 3.5f, 23.5f, 23.5f };  /* the quick ball tab's ball */
static const float WEATHER_CROP[4] = { 136, 1, 188, 31 };      /* the weather tab's picture */
static void back_button(float x, float y, float sz, float u)
{
    Pan p = { x, y, sz, sz, 9 * u, 1 };
    pan_shadow(&p, u);
    pan_frame(&p, PF_LIGHT | (ptr_in(x, y, sz, sz) ? PF_HOVER : 0), u);
    pan_face(&p, BACK_CROP);
    disc(31.75f, 217.25f, 6.8f, x + sz - 4 * u, y + 4 * u, 12 * u, u);
    hit_pan(&p, 13.5f, 224.5f);
    float r = 14 * u;
    float pts[8] = { x + sz - 4 * u, y + 4 * u, x + sz - 4 * u + 0.01f, y + 4 * u, x + sz - 4 * u + 0.01f, y + 4 * u + 0.01f, x + sz - 4 * u, y + 4 * u + 0.01f };
    hit_add(x + sz - 4 * u - r, y + 4 * u - r, 2 * r, 2 * r, pts, 4, r, 13.5f, 224.5f);
}

/* ---- the commands, laid out like the ORAS and Black/White menus: FIGHT across the top, the rest under it */
static int cmd_labels_ok(const Scene *s)
{
    if (!mask_ok(M_FIGHT)) return 0;
    if (s->bag && (!mask_ok(M_BAG) || !mask_ok(M_MON_W))) return 0;
    if (!s->bag && !mask_ok(M_MON_T)) return 0;
    if (s->run && !mask_ok(M_RUN)) return 0;
    return 1;
}
static void lay_commands_old(const Scene *s, float u);
static void lay_commands(const Scene *s, float u)
{
    static unsigned icons_of;
    if (icons_of != rb_frame) { icons_of = rb_frame; for (int i = 0; i < 4; i++) icon_read(i); live_read(); }
    static int bad;
    bad = cmd_labels_ok(s) ? 0 : bad + 1;
    if (bad > 40) { lay_commands_old(s, u); return; }
    float R = lay_w - 20 * u, B = lay_h - 16 * u;
    float W = 412 * u, FH = 84 * u, RH = 60 * u, G = 8 * u;
    Pan fight = { R - W, B - RH - G - FH, W, FH, 12 * u, 0 };
    /* the row: BAG (wild battles and other trainers'), RUN (or back, for a second Pokemon), POKEMON */
    enum { B_BAG, B_RUN, B_BACK, B_MON };
    int kind[3], nr = 0;
    if (s->bag) kind[nr++] = B_BAG;
    kind[nr++] = (s->run || !s->back) ? B_RUN : B_BACK;
    kind[nr++] = B_MON;
    Pan row[3];
    float rw = (W - (nr - 1) * G) / nr;     /* the row lined up with FIGHT's edges: three in wild battles, two in the Battle Tree */
    for (int i = 0; i < nr; i++) { Pan p = { fight.x + i * (rw + G), B - RH, rw, RH, 9 * u, 0 }; row[i] = p; }
    Pan ball = { fight.x - 10 * u - 60 * u, B - 60 * u, 60 * u, 60 * u, 9 * u, 1 };
    Pan wthr = { 20 * u, 20 * u, 83 * u, 48 * u, 10 * u, 1 };
    pan_shadow(&fight, u);
    for (int i = 0; i < nr; i++) pan_shadow(&row[i], u);
    if (s->ball) pan_shadow(&ball, u);
    if (s->weather) pan_shadow(&wthr, u);
    float st[7][4];
    /* FIGHT */
    pan_frame(&fight, PF_LIGHT | (ptr_in(fight.x, fight.y, fight.w, fight.h) ? PF_HOVER : 0), u);
    pan_artbody(&fight, &F_FIGHT, u, 0.12f, 0.08f);
    label(M_FIGHT, fight.x + fight.w / 2, fight.y + fight.h / 2, 1.75f * u, 0, 1, 3, 1.5f);
    hit_pan(&fight, 282, 150);
    for (int i = 0; i < nr; i++) {
        Pan *p = &row[i];
        pan_frame(p, PF_LIGHT | (ptr_in(p->x, p->y, p->w, p->h) ? PF_HOVER : 0), u);
        float cx = p->x + p->w / 2, cy = p->y + p->h / 2;
        switch (kind[i]) {
        case B_BAG:
            pan_artbody(p, &F_BAG, u, 0.12f, 0.08f);
            label(M_BAG, cx, cy, 1.45f * u, 0, 1, 3, 1.5f);
            hit_pan(p, 30, 150);
            break;
        case B_RUN:
            pan_artbody(p, nr == 2 ? &F_RUN_WIDE : &F_RUN, u, 0.12f, 0.08f);
            label(M_RUN, cx, cy, 1.45f * u, 0, 1, 3, 1.5f);
            hit_pan(p, 160, 226);
            break;
        case B_BACK: {
            grad_stops(&G_BACK, st); pan_body(p, st, 0.10f, 0.0f);
            float a = p->h * 0.8f;
            Pan ar = { cx - a / 2, cy - a / 2, a, a, 5 * u, 1 };
            pan_face(&ar, BACK_CROP);
            disc(31.75f, 217.25f, 6.8f, ar.x + ar.w + 3 * u, ar.y + 3 * u, 11 * u, u);
            hit_pan(p, 13.5f, 224.5f);
            break; }
        case B_MON:
            if (s->bag) { pan_artbody(p, &F_MON_W, u, 0.12f, 0.08f); label(M_MON_W, cx, cy, 1.45f * u, 0, 1, 3, 1.5f); hit_pan(p, 30, 75); }
            else { pan_artbody(p, &F_MON_T, u, 0.12f, 0.08f); label(M_MON_T, cx, cy, 1.45f * u, 0, 1, 3, 1.5f); hit_pan(p, 30, 150); }
            break;
        }
    }
    if (s->ball) {
        /* the quick ball (Y): the last ball used */
        pan_frame(&ball, PF_LIGHT | (ptr_in(ball.x, ball.y, ball.w, ball.h) ? PF_HOVER : 0), u);
        pan_face(&ball, BALL_CROP);
        disc(31.75f, 22.5f, 6.8f, ball.x + ball.w - 4 * u, ball.y + 4 * u, 12 * u, u);
        hit_pan(&ball, 13.5f, 13.5f);
    }
    if (s->weather) {
        /* the weather, in the corner of the screen */
        pan_frame(&wthr, PF_LIGHT | (ptr_in(wthr.x, wthr.y, wthr.w, wthr.h) ? PF_HOVER : 0), u);
        pan_face(&wthr, WEATHER_CROP);
        hit_pan(&wthr, 160, 16);
    }
    lay_info_column(s, R - 66 * u, fight.y - 12 * u, u);
}

/* ---- the moves: the game's four bars, the Z-Power / Mega Evolution button as a column beside them, back */
static void lay_moves(const Scene *s, float u)
{
    float k = 1.25f * u, gap = 3 * k;
    float bottom = lay_h - 14 * u;
    float wbar, hbar; Poly bp = poly_bar(0); piece_size(&bp, k, &wbar, &hbar);
    int n = 0; for (int b = 0; b < 4; b++) n += s->bars[b];
    float top = bottom - n * hbar - (n - 1) * gap;
    float stack_left = lay_w - wbar, y = top, left_edge = stack_left;
    for (int b = 0; b < 4; b++) {
        if (!s->bars[b]) continue;
        Poly p = poly_bar(b), t = poly_tag(b);
        int zb = s->state == S_ZMOVE;           /* behind the Z-move: the moves greyed by the game, and faded here too */
        if (zb && b == 3) {
            /* the Z-move in the last move's place */
            float wz, hz; piece_size(&POLY_ZBAR, k, &wz, &hz);
            Piece *zp = piece(&POLY_ZBAR, lay_w - wz, y + (173 - (22 + 150)) * k, k, F_DARK, 1);
            if (zp) zp->lit = 1;
            left_edge = lay_w - wz;
            y += hbar + gap;
            continue;
        }
        Piece *c = piece(&p, lay_w - wbar, y, k, F_DARK, !zb);
        if (c && s->sel == b) c->lit = 1;
        if (c && zb) c->alpha = 0.55f;
        Piece *tag = piece_with(&t, c, F_NONE, !zb);
        if (tag) { tag->round = 5.5f; if (zb) tag->alpha = 0.55f; tag->fx = 240; tag->fy = 22.0f + 50 * b + 25; }   /* presses the move */
        y += hbar + gap;
    }
    if (s->big && s->state == S_MOVES) {
        /* a column the moves' height, as a move bar stood on end, wide enough for the lettering to read across */
        float cw = 108 * u;
        Pan c = { stack_left - 12 * u - cw, top, cw, bottom - top, 12 * u, 0 };
        static int kind; static unsigned kind_at;
        int k2 = mask_ok(M_ZEMB) && mask_ok(M_ZPOW) ? 1 : mask_ok(M_MSYM) && mask_ok(M_MEGA2) ? 2 : 0;
        if (k2) { kind = k2; kind_at = rb_frame; }
        else if (rb_frame - kind_at > 30) kind = 0;
        int f = PF_LIGHT | (s->big_on ? PF_ON : s->sel == 4 ? PF_LIT : ptr_in(c.x, c.y, c.w, c.h) ? PF_HOVER : 0);
        pan_shadow(&c, u);
        pan_frame(&c, f, u);
        float st[7][4];
        if (kind == 1) {
            grad_stops(&G_ZCOL, st); pan_body(&c, st, 0.12f, 0.08f);
            float ks = (cw - 14 * u) / MASKS[M_ZEMB].w;
            label(M_ZEMB, c.x + cw / 2, c.y + c.h * 0.36f, ks, 0, 0, 0, 0);
            label(M_ZPOW, c.x + cw / 2, c.y + c.h * 0.76f, (cw - 22 * u) / MASKS[M_ZPOW].w, 0, 1, 3, 1.5f);
        } else if (kind == 2) {
            /* Mega Evolution in the rainbow it is known for (the same whether on or off; on, it also gets the
               aura's glowing outline), its symbol, and MEGA over EVOLUTION, each line centred on its own pill */
            static const float RAINBOW[7][4] = {
                { 1.00f, 0.52f, 0.60f, 1 }, { 1.00f, 0.71f, 0.45f, 1 }, { 1.00f, 0.90f, 0.47f, 1 }, { 0.64f, 0.93f, 0.52f, 1 },
                { 0.44f, 0.86f, 0.95f, 1 }, { 0.50f, 0.63f, 1.00f, 1 }, { 0.75f, 0.52f, 1.00f, 1 } };
            memcpy(st, RAINBOW, sizeof st);
            pan_body(&c, st, 0.18f, 0.0f);
            float ks = (cw * 0.62f) / MASKS[M_MSYM].w;
            label(M_MSYM, c.x + cw / 2, c.y + c.h * 0.33f, ks, 0, 0, 0, 0);
            float kl = (cw - 26 * u) / MASKS[M_MEGA2].w;
            float h1 = MASKS[M_MEGA1].h * kl, h2 = MASKS[M_MEGA2].h * kl, g = 3 * kl + 3 * u;
            float top1 = c.y + c.h * 0.78f - (h1 + g + h2) / 2;
            label(M_MEGA1, c.x + cw / 2, top1 + h1 / 2, kl, 0, 1, 3, 1.5f);
            label(M_MEGA2, c.x + cw / 2, top1 + h1 + g + h2 / 2, kl, 0, 1, 3, 1.5f);
        } else {
            /* another big button (Ultra Burst): its own colours, and its middle */
            grad_stops(&G_ZCOL, st); pan_body(&c, st, 0.12f, 0.08f);
            float a = cw - 8 * u;
            Pan m = { c.x + 4 * u, c.y + (c.h - a) / 2, a, a, 6 * u, 1 };
            static const float MID[4] = { 14, 70, 104, 160 };
            pan_face(&m, MID);
        }
        hit_pan(&c, 50, 110);
        left_edge = c.x;
    }
    float sz = 60 * u;
    back_button(left_edge - 12 * u - sz, bottom - sz, sz, u);
}
/* ---- the targets: the game's four plates, whole and on their own */
static void lay_targets(const Scene *s, float u)
{
    float k = 1.1f * u, gx = 10 * u, gy = 8 * u;
    float right = lay_w - 20 * u, bottom = lay_h - 16 * u;
    Poly h0 = poly_hex(0); float wh, hh; piece_size(&h0, k, &wh, &hh);
    float gl = right - 2 * wh - gx, gt = bottom - 2 * hh - gy;
    Piece *sel = NULL;
    for (int i = 0; i < 4; i++) {
        Poly p = poly_hex(i);
        Piece *c = piece(&p, gl + (i & 1) * (wh + gx), gt + (i >> 1) * (hh + gy), k, F_DARK, 1);
        if (c) { c->round = 0.6f; if (s->sel == i) { c->lit = 1; sel = c; } }
    }
    if (sel && s->sel >= 0) {
        /* the game's arrow lies on the chosen plate's tip: that tip again, from the plate beside it */
        int i = s->sel;
        float x0 = (i & 1) ? 165.0f : 12.0f, y0 = i < 2 ? 42.0f : 126.0f;
        Poly tip = { 5, { { x0, y0 + 36 }, { x0 + 16, y0 }, { x0 + 19, y0 }, { x0 + 19, y0 + 72 }, { x0 + 16, y0 + 72 } } };
        Piece *pt = piece_with(&tip, sel, F_NONE, 0);
        if (pt) { pt->flat = 1; pt->adx = (i & 1) ? -153.0f : 153.0f; pt->round = 0.6f; }
    }
    float sz = 60 * u;
    back_button(gl - 14 * u - sz, bottom - sz, sz, u);
}
/* ---- a move's details: the game's wavy panel on its own (its colours are the move's type), and back as everywhere else */
static Quad *mi_quad(const MiShape *m_, int kind, float x0, float y0, float k, float m)
{
    float sx0 = -MI_E - m, sy0 = m_->ymin - m, sx1 = 320 + m, sy1 = m_->ymax + m;
    Quad *q = q_add(kind, x0 + sx0 * k, y0 + (sy0 - m_->ymin) * k, (sx1 - sx0) * k, (sy1 - sy0) * k);
    if (!q) return NULL;
    q_src(q, sx0, sy0, sx1, sy1);
    q->ext[7][0] = 1; q->ext[7][1] = (float)-m_->sx0; q->ext[7][2] = (float)(m_->ay - m_->sy0); q->ext[7][3] = 8;
    return q;
}
static void lay_moveinfo(const Scene *s, float u)
{
    const MiShape *m = &mi_shape[s->zinfo ? 1 : 0];
    if (m->h <= 0) return;
    float k = 1.25f * u, g = 2.2f;                                   /* its size; the dark line round it (bottom-screen px) */
    float x0 = lay_w - 320 * k;                                       /* where bottom-screen x 0 is: its right end at the window's edge */
    float y0 = lay_h - 14 * u - (m->ymax + g - m->ymin) * k;          /* where its top is */
    Quad *q;
    /* its shadow; the dark line round it (as its own along the waves); the panel, its left end carried on from column 1 */
    if ((q = mi_quad(m, K_GLOW, x0, y0, k, 4))) {
        q->dst[0] += 2 * u; q->dst[1] += 3 * u;
        q->misc[1] = g; q->info[3] = 8 * u / k;
        q->col2[0] = q->col2[1] = q->col2[2] = 0; q->col2[3] = 0.45f;
    }
    if ((q = mi_quad(m, K_SOLID, x0, y0, k, 4))) { q->misc[1] = g; memcpy(q->col, DARK, sizeof DARK); }
    if ((q = mi_quad(m, K_ART, x0, y0, k, 2))) { q->pad[2][2] = 1.5f; q->pad[2][3] = 1; }
    /* back: lit, as on the moves screen (the game darkens it behind the panel) */
    float sz = 60 * u;
    art_planes = back_saved;
    back_button(x0 - (MI_E + g) * k - 14 * u - sz, lay_h - 14 * u - sz, sz, u);
    art_planes = 0;
}
static void lay_yesno(float u)
{
    /* above the message box, at the right, like a choice box */
    float k = 1.0f * u, gap = 8 * u;
    float right = lay_w - 22 * u, bottom = lay_h - 142 * u;
    float wy, hy, wn, hn; piece_size(&POLY_YES, k, &wy, &hy); piece_size(&POLY_NO, k, &wn, &hn);
    piece(&POLY_NO, right - wn, bottom - hn, k, F_NONE, 1);
    piece(&POLY_YES, right - wy, bottom - hn - gap - hy, k, F_NONE, 1);
}


/* ======================================================== the X menu
 * With the program's "Menu layouts" on, the one-screen layout shows the field's X menu as pieces of the bottom screen
 * at the right of the window: the six options, back, SAVE and the page dots, with the program's own L and R keys
 * drawn over the dots. We draw the menu anew at the same places: each option's pill and icon cut out of the yellow
 * background (a flood from the background that stops at the pills' dark outlines), its label in white with a dark
 * edge, back and SAVE as clean panels, and L and R side by side over the middle of the six. The dots are left out
 * (two pages; the lit one is the page shown): the green "!" a dot carries when the other page has news moves onto the
 * key that goes there. Presses go to the program as they are, as everything is where its piece is. */
/* the options' masks: cells of XM_CW x XM_CH, three a row, from atlas row XM_AY; below them the letters L and R
   (distance fields, usum_glyphs.h) side by side from row XM_GY, each in a border of "far outside" */
#define XM_CW 148
#define XM_LAB 46               /* in a cell: the pill and its icon from row 1, the label from row XM_LAB + 1, its edge from XM_EDGE + 1 */
#define XM_EDGE 68
static const float XM_SRC[9][4] = {    /* the program's pieces: the part of the bottom screen each shows (x, y, w, h) */
    { 27, 28, 121, 60 }, { 176, 28, 116, 60 }, { 27, 90, 121, 58 }, { 176, 90, 116, 58 }, { 27, 150, 121, 58 }, { 176, 150, 116, 58 },
    { 136, 7, 62, 19 }, { 0, 208, 36, 32 }, { 183, 208, 137, 32 } };
enum { XM_DOTS = 6, XM_BACK = 7, XM_SAVE = 8 };
static const int XM_ROWS[3][4] = { { 27, 69, 69, 88 }, { 88, 131, 131, 148 }, { 148, 191, 191, 206 } };   /* each row's pills (y0, y1) and labels */
static const int XM_COLS[2][2] = { { 14, 159 }, { 161, 306 } };
static const float SAVE_CROP[4] = { 196, 210, 320, 240 };       /* SAVE and its notebook, right of the Y badge */
static int xm_piece_of(const float *src)
{
    for (int i = 0; i < 9; i++)
        if (fabsf(src[0] - XM_SRC[i][0]) < 0.6f && fabsf(src[1] - XM_SRC[i][1]) < 0.6f && fabsf(src[2] - XM_SRC[i][2]) < 0.6f && fabsf(src[3] - XM_SRC[i][3]) < 0.6f)
            return i;
    return -1;
}
static float xm_dst[9][4];              /* where the program puts each piece this frame (window px from the top) */
static int xm_slot_ok[6], xm_lab_ok[6]; /* each option's pill and label, as cut out of the last read-back */
static int xm_page;                     /* the page shown: 0 or 1 */
static int xm_news;                     /* the other page's dot carries the "!" */
static float xm_news_c[2];              /* where (bottom-screen px) */
static unsigned xm_since;               /* the frame the pieces came (0: not up) */
static unsigned xm_good_frame;          /* the last frame a read-back showed the menu */
static unsigned xm_read_of;             /* the read-back the masks are from */
static int xm_good;
/* the program's X menu pieces this frame, in the one-screen layout */
static int xm_find(void)
{
    int have = 0;
    for (int i = 0; i < pc_n; i++) {
        int k = xm_piece_of(pc_cur[i].src);
        if (k >= 0) { memcpy(xm_dst[k], pc_cur[i].dst, sizeof xm_dst[k]); have |= 1 << k; }
    }
    if (have != 0x1FF) return 0;
    if (!top_big()) return 0;
    /* (on the top screen: the options' middle inside it) */
    float cx = xm_dst[0][0] + xm_dst[0][2], cy = xm_dst[2][1] + xm_dst[2][3] / 2;
    return cx >= top_rect[0] && cx <= top_rect[0] + top_rect[2] && cy >= top_rect[1] && cy <= top_rect[1] + top_rect[3];
}
static float xm_lum(int x, int y) { const unsigned char *c = rb[y][x]; return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }
/* the menu's yellow background */
static int xm_bg(int x, int y) { const unsigned char *c = rb[y][x]; return c[0] >= 200 && c[1] >= 160 && c[0] - c[2] >= 25; }
/* an option's pill and icon in the band (x0, y0)-(x1, y1): everything a flood from the bright, coloured background on the
   band's top and bottom rows cannot reach through bright pixels (the pills are ringed by dark outlines; no pill reaches
   those rows, while on a change of page the pills slide through the band's ends); its mask to the atlas at ax, ay */
static int xm_pill(int x0, int y0, int x1, int y1, int ax, int ay)
{
    static unsigned char pass[48][148], reach[48][148];
    static int q[48 * 148];
    int W = x1 - x0, H = y1 - y0, qh = 0, qt = 0;
    if (W > 148 || H > 48) return 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { pass[y][x] = xm_lum(x0 + x, y0 + y) > 110; reach[y][x] = 0; }
    for (int y = 0; y < H; y += H - 1) for (int x = 0; x < W; x++) {
        if (!pass[y][x]) continue;
        const unsigned char *c = rb[y0 + y][x0 + x];
        int mx = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
        int mn = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]);
        if (mx > 1 && (float)(mx - mn) / mx > 0.25f) { reach[y][x] = 1; q[qt++] = y * W + x; }
    }
    while (qh < qt) {
        int i = q[qh++], y = i / W, x = i % W;
        static const int D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int k = 0; k < 4; k++) {
            int xx = x + D[k][0], yy = y + D[k][1];
            if (xx < 0 || yy < 0 || xx >= W || yy >= H || reach[yy][xx] || !pass[yy][xx]) continue;
            reach[yy][xx] = 1; q[qt++] = yy * W + xx;
        }
    }
    int n = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { int m = !reach[y][x]; atlas_px[ay + y][ax + x] = m ? 255 : 0; n += m; }
    return n > W * H / 30 && n < W * H * 85 / 100;
}
/* an option's label: its dark letters as coverage, and that grown by 1.25 px for a dark edge round them */
static int xm_label(int x0, int y0, int x1, int y1, int ax, int ay, int ey)
{
    static float a[24][148];
    int W = x1 - x0, H = y1 - y0;
    if (W > 148 || H > 24) return 0;
    float ink = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        float v = (125.0f - xm_lum(x0 + x, y0 + y)) / 65.0f;
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        a[y][x] = v; ink += v;
        atlas_px[ay + y][ax + x] = (unsigned char)(v * 255 + 0.5f);
    }
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        float e = 0;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
            int xx = x + dx, yy = y + dy;
            if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
            float w = dx && dy ? 0.336f : dx || dy ? 0.75f : 1.0f, v = a[yy][xx] * w;
            if (v > e) e = v;
        }
        atlas_px[ey + y][ax + x] = (unsigned char)(e * 255 + 0.5f);
    }
    return ink > 15 && ink < W * H * 0.6f;
}
/* from the last read-back: is the menu up (its yellow at the top and bottom, where nothing moves), and its options' masks */
static int xm_read(void)
{
    static const int BG[10][2] = { { 60, 12 }, { 100, 12 }, { 220, 12 }, { 250, 12 }, { 100, 22 }, { 250, 22 }, { 80, 225 }, { 150, 225 }, { 60, 232 }, { 120, 212 } };
    int n = 0;
    for (int i = 0; i < 10; i++) n += xm_bg(BG[i][0], BG[i][1]);
    if (n < 9) return 0;
    for (int s = 0; s < 6; s++) {
        int r = s / 2, c = s % 2, ax = (s % 3) * XM_CW + 1, ay = XM_AY + (s / 3) * XM_CH + 1;
        xm_slot_ok[s] = xm_pill(XM_COLS[c][0], XM_ROWS[r][0], XM_COLS[c][1], XM_ROWS[r][1], ax, ay);
        xm_lab_ok[s] = xm_label(XM_COLS[c][0], XM_ROWS[r][2], XM_COLS[c][1], XM_ROWS[r][3], ax, ay + XM_LAB, ay + XM_EDGE);
    }
    atlas_mark(XM_AY, XM_AY + 2 * XM_CH);
    /* the page shown: its dot is lit (white); the other's olive, with a green "!" at its right when that page has news */
    xm_page = xm_lum(144, 15) > xm_lum(172, 15) ? 0 : 1;
    int oc = xm_page ? 144 : 172, g = 0;
    float sx = 0, sy = 0;
    for (int y = 5; y < 23; y++) for (int x = oc + 4; x <= oc + 18; x++) {
        const unsigned char *p = rb[y][x];
        if (p[1] > 120 && p[0] < 90 && p[2] < 120) { sx += x + 0.5f; sy += y + 0.5f; g++; }
    }
    xm_news = g >= 6;
    if (xm_news) { xm_news_c[0] = sx / g; xm_news_c[1] = sy / g; }
    return 1;
}
/* a key as the program draws its own (at 720: 40 x 34 px, a grey edge 3 px wide and 6 at the bottom, a light grey
   cap, the letter 16 px high), its letter 0: L, 1: R */
static void xm_key(int which, float x, float y, float w, float h, float u)
{
    static const float EDGE_C[4] = { 104 / 255.0f, 106 / 255.0f, 108 / 255.0f, 1 }, CAP[4] = { 213 / 255.0f, 217 / 255.0f, 220 / 255.0f, 1 };
    Pan p = { x, y, w, h, 5 * u, 1 };
    Quad *q = pan_quad(K_GLOW, &p, 0, 0);
    if (q) { q->dst[0] += 1 * u; q->dst[1] += 2 * u; q->info[3] = 4 * u; q->col2[0] = q->col2[1] = q->col2[2] = 0; q->col2[3] = 0.3f; }
    pan_solid(&p, EDGE_C, 1);
    Pan f = { x + 3 * u, y + 3 * u, w - 6 * u, h - 9 * u, 3.5f * u, 1 };
    pan_solid(&f, CAP, 1);
    float sc = 16.0f * u / 19.0f;                 /* window px a texel (the letters' capitals are 19 texels high) */
    float gw = GLYPH_W * sc, gh = GLYPH_H * sc, cx = f.x + f.w / 2, cy = f.y + f.h / 2;
    if ((q = q_add(K_SOLID, cx - gw / 2, cy - gh / 2, gw, gh))) {
        q_src(q, 0, 0, GLYPH_W, GLYPH_H);
        q_col(q, 40 / 255.0f, 42 / 255.0f, 47 / 255.0f, 1);
        q->ext[7][0] = 1; q->ext[7][1] = (float)(which * (GLYPH_W + 2 * XM_GM) + XM_GM); q->ext[7][2] = XM_GY; q->ext[7][3] = 8;
    }
}
static void xm_draw(float u)
{
    /* the options: the pills' shadows, the pills, then the labels' shadows, edges and letters */
    for (int pass = 0; pass < 5; pass++)
        for (int s = 0; s < 6; s++) {
            int r = s / 2, c = s % 2;
            const float *d = xm_dst[s], *src = XM_SRC[s];
            float kx = d[2] / src[2], ky = d[3] / src[3];
            int x0 = XM_COLS[c][0], x1 = XM_COLS[c][1], py0 = XM_ROWS[r][0], py1 = XM_ROWS[r][1], ly0 = XM_ROWS[r][2], ly1 = XM_ROWS[r][3];
            float ax = (float)((s % 3) * XM_CW + 1), ay = (float)(XM_AY + (s / 3) * XM_CH + 1);
            float px = d[0] + (x0 - src[0]) * kx, py = d[1] + (py0 - src[1]) * ky, pw = (x1 - x0) * kx, ph = (py1 - py0) * ky;
            float ly = d[1] + (ly0 - src[1]) * ky, lh = (ly1 - ly0) * ky;
            Quad *q;
            if (pass < 2 && !xm_slot_ok[s]) continue;
            if (pass >= 2 && !xm_lab_ok[s]) continue;
            switch (pass) {
            case 0:
                if ((q = q_add(K_ATLAS, px + 2 * u, py + 3 * u, pw, ph))) { q_src(q, ax, ay, ax + (x1 - x0), ay + (py1 - py0)); q_col(q, 0, 0, 0, 0.35f); }
                break;
            case 1: {
                int hover = ptr_in(d[0], d[1], d[2], d[3]);
                /* under the pointer: a white rim (its mask a little larger) and the pill a little lighter */
                float g = 2.5f * u;
                if (hover && (q = q_add(K_ATLAS, px - g, py - g, pw + 2 * g, ph + 2 * g))) {
                    q_src(q, ax, ay, ax + (x1 - x0), ay + (py1 - py0)); q_col(q, 1, 1, 1, 0.8f);
                }
                if ((q = q_add(K_ART, px, py, pw, ph))) {
                    q_src(q, (float)x0, (float)py0, (float)x1, (float)py1);
                    q->pad[0][0] = ax; q->pad[0][1] = ay; q->pad[0][2] = (float)x0; q->pad[0][3] = (float)py0; q->pad[1][1] = 1;
                    if (hover) { q_col(q, 1, 1, 1, 1); q->misc[3] = 0.12f; }
                }
                break;
            }
            case 2: case 3: case 4: {
                float e = pass == 2 ? 1.0f : 0.0f, my = ay + (pass == 4 ? XM_LAB : XM_EDGE);
                if ((q = q_add(K_ATLAS, px + 1.2f * u * e, ly + 1.8f * u * e, pw, lh))) {
                    q_src(q, ax, my, ax + (x1 - x0), my + (ly1 - ly0));
                    if (pass == 2) q_col(q, 0, 0, 0, 0.45f);
                    else if (pass == 3) q_col(q, DARK[0], DARK[1], DARK[2], 1);
                    else q_col(q, 1, 1, 1, 1);
                }
                break;
            }
            }
        }
    /* L and R over the middle of the six, at the dots' height; the "!" of news on the key to that page */
    float gx0 = xm_dst[0][0], gx1 = xm_dst[1][0] + xm_dst[1][2], mid = (gx0 + gx1) / 2;
    float kw = 40 * u, kh = 34 * u, gap = 40 * u;
    float ky = xm_dst[XM_DOTS][1] + (xm_dst[XM_DOTS][3] - kh) / 2;
    float lx = mid - gap / 2 - kw, rx = mid + gap / 2;
    xm_key(0, lx, ky, kw, kh, u);
    xm_key(1, rx, ky, kw, kh, u);
    if (xm_news) disc(xm_news_c[0], xm_news_c[1], 4.6f, (xm_page ? lx : rx) + kw - 3 * u, ky + 3 * u, 8 * u, u);
    /* back: the clean square of its tab, as in battle, at the left of its piece (its B clear of SAVE's Y) */
    const float *bd = xm_dst[XM_BACK];
    Pan b = { bd[0], bd[1], bd[3], bd[3], 8 * u, 1 };
    pan_shadow(&b, u);
    pan_frame(&b, PF_LIGHT | (ptr_in(bd[0], bd[1], bd[2], bd[3]) ? PF_HOVER : 0), u);
    pan_face(&b, BACK_CROP);
    disc(31.75f, 217.25f, 6.8f, b.x + b.w - 4 * u, b.y + 4 * u, 11 * u, u);
    /* SAVE: a clean panel of its own picture, its Y at the top left */
    const float *sd = xm_dst[XM_SAVE];
    Pan v = { sd[0] + 8 * u, sd[1], sd[2] - 8 * u, sd[3], 9 * u, 1 };
    pan_shadow(&v, u);
    pan_frame(&v, PF_LIGHT | (ptr_in(sd[0], sd[1], sd[2], sd[3]) ? PF_HOVER : 0), u);
    pan_face(&v, SAVE_CROP);
    disc(185.5f, 217.0f, 6.8f, v.x + 4 * u, v.y + 4 * u, 11 * u, u);
}
/* the frame's X menu: 1 if the program's pieces are held back (drawn by us, or for a moment nothing while the
   read-back catches up) */
static int xm_layout(void)
{
    if (!xm_find()) {
        if (xm_since) lg("frame %u: X menu pieces gone", frame);
        xm_since = 0; xm_good = 0;
        return 0;
    }
    if (!xm_since) { xm_since = frame ? frame : 1; xm_read_of = 0; lg("frame %u: X menu pieces", frame); }
    if (rb_ok && xm_read_of != rb_frame) {
        xm_read_of = rb_frame;
        int g = xm_read();
        if (g != xm_good) lg("frame %u: X menu %s", frame, g ? "drawn by us" : "not in the read-back");
        xm_good = g;
        if (g) xm_good_frame = frame;
    }
    float u = xm_dst[0][3] / XM_SRC[0][3] / 1.3f;
    xm_zone[0] = xm_dst[0][0] - 50 * u; xm_zone[2] = xm_dst[1][0] + xm_dst[1][2] + 50 * u;
    xm_zone[1] = xm_dst[XM_DOTS][1] - 12 * u; xm_zone[3] = xm_dst[XM_DOTS][1] + xm_dst[XM_DOTS][3] + 12 * u;
    if (!xm_good || art_slot < 0)
        /* just opened (the read-back a few frames behind), or the picture not as expected: wait a moment, then leave
           the program's own pieces be */
        return frame - xm_since < 12 || (xm_good_frame && frame - xm_good_frame < 12 && xm_good_frame >= xm_since);
    xm_draw(u);
    return 1;
}

/* ======================================================== X and Y's X menu
 * X and Y show the X menu on the bottom screen: up to six options, two a row, each a pill (its icon and its name) in a
 * grey surround. With the program's "Menu layouts" on, the one-screen layout shows them as a column at the right of the
 * window, each option in two pieces of the bottom screen: the pill in its grey rectangle, and over it the same a little
 * larger, where the game's red cursor shows. We draw each option anew in the larger piece's place: the pill and the
 * cursor cut out of the grey (a flood from the piece's edges through the light pixels, stopped by the pill's dark outline
 * and the cursor's red), with a soft shadow, and a white rim under the pointer. Presses go to the program as they are, as
 * everything is where its piece is. (X and Y only: X Legacy and Y Legacy have a layout of their own, below.) The pill's outline is dark
 * blue, its lighter blue edge included (bright enough to pass on its own where the ends round off), and the cursor is red:
 * the flood stops at both, and goes corner to corner too, so it reaches the grey left between the cursor and the pill. */
#define XY_MAX 6
#define XY_CW 160                       /* its masks: cells of XY_CW x XY_CH, three a row from atlas row XM_AY (Ultra Sun's X */
#define XY_CH 48                        /* menu cells: the two games never run together) */
static int xy_n;                        /* the options shown (as the program last drew them) */
static float xy_src[XY_MAX][4];         /* each option's larger piece: the part of the bottom screen (x, y, w, h) */
static float xy_dst[XY_MAX][4];         /* where the program puts it (window px from the top) */
static int xy_mask_ok[XY_MAX];
static unsigned xy_drawn_frame;         /* the last frame the program drew the pieces (it leaves them out of a frame now and then) */
static unsigned xy_since, xy_good_frame, xy_read_of;
static int xy_good;
/* a piece of the program's: 0 an option's pill in its grey (148 or 150 x 36), 1 the larger piece over it (156 or 158 x 44) */
static int xy_piece_of(const float *src)
{
    if (fabsf(src[3] - 36) < 0.6f && (fabsf(src[2] - 148) < 0.6f || fabsf(src[2] - 150) < 0.6f)) return 0;
    if (fabsf(src[3] - 44) < 0.6f && (fabsf(src[2] - 156) < 0.6f || fabsf(src[2] - 158) < 0.6f)) return 1;
    return -1;
}
/* the game's X menu pieces, whichever game: the ones the program's draws of them are held back by */
static int menu_piece_of(const float *src) { return game_xy ? xy_piece_of(src) : xm_piece_of(src); }
/* this frame's options, from the program's pieces (an option drawn without its larger piece gets it from its pill's) */
static int xy_find(void)
{
    int n = 0;
    float src[XY_MAX][4], dst[XY_MAX][4];
    for (int pass = 1; pass >= 0; pass--)
        for (int i = 0; i < pc_n; i++) {
            const float *ps = pc_cur[i].src, *pd = pc_cur[i].dst;
            if (xy_piece_of(ps) != pass) continue;
            float s4[4], d4[4];
            memcpy(s4, ps, sizeof s4); memcpy(d4, pd, sizeof d4);
            if (pass == 0) {    /* a pill alone: its larger piece is 4 px round it */
                float k = pd[2] / ps[2];
                s4[0] -= 4; s4[1] -= 4; s4[2] += 8; s4[3] += 8;
                d4[0] -= 4 * k; d4[1] -= 4 * k; d4[2] += 8 * k; d4[3] += 8 * k;
            }
            int dup = 0;
            for (int k = 0; k < n; k++)
                dup |= fabsf(src[k][0] + src[k][2] / 2 - (s4[0] + s4[2] / 2)) < 2 && fabsf(src[k][1] + src[k][3] / 2 - (s4[1] + s4[3] / 2)) < 2;
            if (dup || n == XY_MAX) continue;
            memcpy(src[n], s4, sizeof s4); memcpy(dst[n], d4, sizeof d4); n++;
        }
    if (n) {
        /* (on the top screen: the options' middle inside it) */
        if (!top_big()) return 0;
        float cx = dst[0][0] + dst[0][2] / 2, cy = dst[0][1] + dst[0][3] / 2;
        if (cx < top_rect[0] || cx > top_rect[0] + top_rect[2] || cy < top_rect[1] || cy > top_rect[1] + top_rect[3]) return 0;
        /* top to bottom, as they stand */
        for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++)
            if (dst[b][1] < dst[a][1]) {
                float t[4];
                memcpy(t, src[a], sizeof t); memcpy(src[a], src[b], sizeof t); memcpy(src[b], t, sizeof t);
                memcpy(t, dst[a], sizeof t); memcpy(dst[a], dst[b], sizeof t); memcpy(dst[b], t, sizeof t);
            }
        memcpy(xy_src, src, sizeof src); memcpy(xy_dst, dst, sizeof dst);
        xy_n = n; xy_drawn_frame = frame;
        return n;
    }
    /* none this frame: the program leaves them out of a frame now and then; a few frames on they are gone */
    if (xy_n && frame - xy_drawn_frame <= 4) return xy_n;
    xy_n = 0;
    return 0;
}
static float xy_lum(int x, int y) { const unsigned char *c = rb[y][x]; return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }
/* the menu's dark blue bands at the top and bottom of the bottom screen, and its light grey between them */
static int xy_navy(int x, int y) { const unsigned char *c = rb[y][x]; return c[2] >= c[0] + 30 && c[2] < 140 && c[0] < 60; }
static int xy_grey(int x, int y) { const unsigned char *c = rb[y][x]; float l = xy_lum(x, y); return l > 160 && l < 235 && abs(c[0] - c[2]) < 40; }
/* the grey and the white, and not the pill's blue outline or the cursor's red: what the flood goes through */
static int xy_light(int x, int y)
{
    const unsigned char *c = rb[y][x];
    return xy_lum(x, y) > 110 && c[2] < c[0] + 25 && c[0] < c[1] + 40;
}
/* an option's mask (its larger piece, (x0, y0) w x h): what a flood from the piece's edges through light pixels cannot reach */
static int xy_mask(int x0, int y0, int w, int h, int ax, int ay)
{
    static unsigned char pass[XY_CH][XY_CW], reach[XY_CH][XY_CW];
    static int q[XY_CH * XY_CW];
    int qh = 0, qt = 0;
    if (w > XY_CW - 2 || h > XY_CH - 2 || x0 < 0 || y0 < 0 || x0 + w > 320 || y0 + h > 240) return 0;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { pass[y][x] = xy_light(x0 + x, y0 + y); reach[y][x] = 0; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        if ((y && y < h - 1 && x && x < w - 1) || !pass[y][x]) continue;
        reach[y][x] = 1; q[qt++] = y * w + x;
    }
    while (qh < qt) {
        int i = q[qh++], y = i / w, x = i % w;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int xx = x + dx, yy = y + dy;
                if (xx < 0 || yy < 0 || xx >= w || yy >= h || reach[yy][xx] || !pass[yy][xx]) continue;
                reach[yy][xx] = 1; q[qt++] = yy * w + xx;
            }
    }
    int n = 0;
    for (int y = 0; y < XY_CH - 2; y++) for (int x = 0; x < XY_CW - 2; x++) {
        int m = y < h && x < w && !reach[y][x];
        atlas_px[ay + y][ax + x] = m ? 255 : 0;
        n += m;
    }
    /* (a pill is most of its piece, and the flood never gets into its middle: else it got through the outline somewhere) */
    for (int k = 4; k <= 7; k++)
        if (reach[h / 2][w * k / 10]) return 0;
    return n > w * h / 2 && n < w * h * 95 / 100;
}
/* from the last read-back: is the menu up (its bands and its grey), and each option's mask */
static int xy_read(void)
{
    static const int NAVY[6][2] = { { 40, 8 }, { 160, 8 }, { 280, 8 }, { 40, 230 }, { 160, 232 }, { 250, 230 } };
    static const int GREY[4][2] = { { 160, 38 }, { 160, 95 }, { 160, 150 }, { 160, 200 } };   /* (between the two columns) */
    int nv = 0, ng = 0;
    for (int i = 0; i < 6; i++) nv += xy_navy(NAVY[i][0], NAVY[i][1]);
    for (int i = 0; i < 4; i++) ng += xy_grey(GREY[i][0], GREY[i][1]);
    if (nv < 5 || ng < 3) return 0;
    int ok = 0;
    for (int i = 0; i < xy_n; i++) {
        int ax = (i % 3) * XY_CW + 1, ay = XM_AY + (i / 3) * XY_CH + 1;
        xy_mask_ok[i] = xy_mask((int)(xy_src[i][0] + 0.5f), (int)(xy_src[i][1] + 0.5f), (int)(xy_src[i][2] + 0.5f), (int)(xy_src[i][3] + 0.5f), ax, ay);
        ok += xy_mask_ok[i];
    }
    atlas_mark(XM_AY, XM_AY + 2 * XY_CH);
    return ok == xy_n;
}
static void xy_draw(float u)
{
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < xy_n; i++) {
            const float *d = xy_dst[i], *src = xy_src[i];
            float ax = (float)((i % 3) * XY_CW + 1), ay = (float)(XM_AY + (i / 3) * XY_CH + 1);
            Quad *q;
            if (!xy_mask_ok[i]) continue;
            if (pass == 0) {   /* a soft shadow under the pill */
                if ((q = q_add(K_ATLAS, d[0] + 2 * u, d[1] + 3 * u, d[2], d[3]))) { q_src(q, ax, ay, ax + src[2], ay + src[3]); q_col(q, 0, 0, 0, 0.35f); }
                continue;
            }
            int hover = ptr_in(d[0], d[1], d[2], d[3]);
            float g = 2.5f * u;
            if (hover && (q = q_add(K_ATLAS, d[0] - g, d[1] - g, d[2] + 2 * g, d[3] + 2 * g))) {
                q_src(q, ax, ay, ax + src[2], ay + src[3]); q_col(q, 1, 1, 1, 0.8f);
            }
            if ((q = q_add(K_ART, d[0], d[1], d[2], d[3]))) {
                q_src(q, src[0], src[1], src[0] + src[2], src[1] + src[3]);
                q->pad[0][0] = ax; q->pad[0][1] = ay; q->pad[0][2] = src[0]; q->pad[0][3] = src[1]; q->pad[1][1] = 1;
                if (hover) { q_col(q, 1, 1, 1, 1); q->misc[3] = 0.12f; }
            }
        }
}
/* the frame's X menu (X and Y): 1 if the program's pieces are held back (drawn by us, or for a moment nothing while the
   read-back catches up) */
static int xy_layout(void)
{
    if (!xy_find()) {
        if (xy_since) lg("frame %u: X menu pieces gone", frame);
        xy_since = 0; xy_good = 0;
        return 0;
    }
    if (!xy_since) { xy_since = frame ? frame : 1; xy_read_of = 0; lg("frame %u: X menu pieces, %d options", frame, xy_n); }
    if (rb_ok && xy_read_of != rb_frame) {
        xy_read_of = rb_frame;
        int g = xy_read();
        if (g != xy_good) lg("frame %u: X menu %s", frame, g ? "drawn by us" : "not in the read-back");
        xy_good = g;
        if (g) xy_good_frame = frame;
    }
    memset(xm_zone, 0, sizeof xm_zone);   /* (no strip of the program's own to hold back, as Ultra Sun's L and R) */
    if (!xy_good || art_slot < 0)
        return frame - xy_since < 12 || (xy_good_frame && frame - xy_good_frame < 12 && xy_good_frame >= xy_since);
    xy_draw(xy_dst[0][2] / xy_src[0][2] / 2.0f);
    return 1;
}

/* ======================================================== X Legacy and Y Legacy: the X menu
 * The two ROM hacks show X and Y's X menu (see above for what is on the bottom screen), and get a layout of their own
 * for one screen: the program's cut pieces are held back and we draw our own menu (xn_draw below), a dock along the foot
 * of the picture made of the game's: its badges, names, red corners and close button cut from the live bottom screen.
 * Their battle buttons, party screen and Bag popups are further down. */
static unsigned xn_since, xn_read_of;
static int bar_on, bar_seen;
static struct { int ok, area[4], screen[4]; float window[4]; unsigned at; } bar_lo;
static int xn_good, xy_ever;            /* the last read-back shows the menu; one since the pieces came has */
static unsigned char xy_snap[240][320][4];  /* the X menu as last read back */
static int xy_snapped, xy_held;         /* there is one; the screen under a dock that has gone still shows it */
static unsigned xy_closed;              /* the frame the dock went */
static unsigned xy_press;               /* the last press while the dock was up */
/* just after a press the game's menu moves its pressed option about, and the dock's art is cut from fixed places:
   the art from before the press is kept */
static int xy_frozen(void) { return xy_press && xn_since && frame - xy_press < 60; }
/* from the last read-back: is the menu up (its bands and its grey) */
static int xn_read(void)
{
    static const int NAVY[6][2] = { { 40, 8 }, { 160, 8 }, { 280, 8 }, { 40, 230 }, { 160, 232 }, { 250, 230 } };
    static const int GREY[4][2] = { { 160, 38 }, { 160, 95 }, { 160, 150 }, { 160, 200 } };   /* (between the two columns) */
    int nv = 0, ng = 0;
    for (int i = 0; i < 6; i++) nv += xy_navy(NAVY[i][0], NAVY[i][1]);
    for (int i = 0; i < 4; i++) ng += xy_grey(GREY[i][0], GREY[i][1]);
    return nv >= 5 && ng >= 3;
}

/* a shape with elliptical ends in a quad of its own: the ends' centres cx0 and cx1 at height cy, their radii rx
   across and ry up and down, grown by grow; the point (x, y) of its src is drawn at (ox + x * k, oy + y * k).
   soft: its edge spread over that many src units (0: one window pixel) */
static Quad *q_capsule_xy(int kind, float ox, float oy, float kx, float ky, float cx0, float cx1, float cy, float rx, float ry,
                          float grow, float soft)
{
    float m = grow + soft / 2 + 2;
    float x0 = cx0 - rx - m, y0 = cy - ry - m, x1 = cx1 + rx + m, y1 = cy + ry + m;
    Quad *q = q_add(kind, ox + x0 * kx, oy + y0 * ky, (x1 - x0) * kx, (y1 - y0) * ky);
    if (!q) return NULL;
    q_src(q, x0, y0, x1, y1);
    if (soft > 0) q->info[2] = soft;
    q->ext[4][0] = 0.5f; q->ext[4][1] = 319.5f;     /* (past the screen's sides: nothing there, see ext[5][2]) */
    q->ext[5][0] = rx; q->ext[5][1] = (cx0 + cx1) / 2; q->ext[5][3] = 1;
    q->ext[6][0] = cx0; q->ext[6][1] = cx1; q->ext[6][2] = cy; q->ext[6][3] = ry;
    q->misc[1] = grow;
    return q;
}
static Quad *q_capsule(int kind, float ox, float oy, float k, float cx0, float cx1, float cy, float rx, float ry, float grow, float soft)
{
    return q_capsule_xy(kind, ox, oy, k, k, cx0, cx1, cy, rx, ry, grow, soft);
}
/* whether the pointer is on such a shape */
static int in_capsule(float ox, float oy, float k, float cx0, float cx1, float cy, float rx, float ry)
{
    float x = (ptr_x - ox) / k, y = (ptr_y - oy) / k;
    float dx = x < cx0 ? cx0 - x : x > cx1 ? x - cx1 : 0, dy = fabsf(y - cy);
    return dx * dx / (rx * rx) + dy * dy / (ry * ry) <= 1;
}

/* which of the menu's six places the option whose piece shows src is in (its row and column: row * 2 + column) */
static int xp_cell(const float *src)
{
    int row = (int)floorf((src[1] + src[3] / 2 - 60) / 60 + 0.5f);
    return row < 0 || row > 2 ? -1 : row * 2 + (src[0] + src[2] / 2 > 160);
}
/* a rectangle of the window that does something of its own when pressed */
static void xp_hit(float x, float y, float w, float h, int act, float fx, float fy)
{
    float pts[8] = { x, y, x + w, y, x + w, y + h, x, y + h };
    int n = nhit_new;
    hit_add(x, y, w, h, pts, 4, 0, fx, fy);
    if (nhit_new > n) hit_new[n].act = act;
}
/* ---- our menu: a dock along the foot of the picture, its top the curve of the game's footer, holding the game's six
   badges, each with its button's name under it (all cut from the live bottom screen), in the order the game's grid
   reads: POKeMON, POKeDEX, BAG, the trainer, SAVE, OPTIONS. The one the game's cursor is on rises out of the dock,
   wearing the game's red corners (drawn live from round that button, so they beat as they do there). Left and Right go
   one along the dock (see dock_event); Up and Down leave it. A press on a badge or its name goes
   to the program's own piece for that button, one on the X presses B. */
#define XN_R 16.85f                     /* a button's end radius (bottom px) */
#define XN_BADGE 13.3f                  /* a badge's, with its ring */
static const float XN_NAVY0[4] = { 10 / 255.0f, 25 / 255.0f, 60 / 255.0f, 1 }, XN_NAVY1[4] = { 16 / 255.0f, 40 / 255.0f, 94 / 255.0f, 1 };
static const float XN_STRIPE[4] = { 228 / 255.0f, 130 / 255.0f, 128 / 255.0f, 1 }, XN_GREY[4] = { 214 / 255.0f, 209 / 255.0f, 203 / 255.0f, 1 };
static int xy_cur = -1;                 /* the button the game's cursor is on (its place, 0-5), from the read-back */
static int xy_sel = -1;                 /* the dock's: follows the game's cursor when that moves, and the D-pad (see
                                           dock_event) */
static int left_cur = -1, left_sel = -1;    /* both, as the menu was last left: it opens there again */
static int xy_grab;                     /* this frame the dock is up: the D-pad and A are its own */
static struct { int on, n, cell[6]; float x[6], y[6]; } dock_pub;   /* (under lay_cs: the buttons along the dock and
                                                                        where a press on each goes) */
static int ab_swapped, no_arrows;       /* (read_controls) */
static void read_controls(void);
static float xy_pop[6];                 /* each badge risen, 0 to 1 */
static float xy_text[6][2];             /* each button's name: its left and right edge on the bottom screen */
static float xy_badge[6][2];            /* each badge's middle on the bottom screen (0: not yet measured) */
static double xy_t0, xy_tlast;          /* when the menu came in (0: not yet), and the last frame's time, ms */

static double now_ms(void)
{
#ifdef _WIN32
    LARGE_INTEGER f, t;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t);
    return 1000.0 * (double)t.QuadPart / (double)f.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return 1000.0 * (double)t.tv_sec + (double)t.tv_nsec / 1e6;
#endif
}
/* the places with a button, in the dock's order, and the program's piece for each: how many */
static int xn_list(int *cell, int *piece)
{
    int n = 0;
    for (int c = 0; c < 6; c++)
        for (int i = 0; i < xy_n; i++)
            if (xp_cell(xy_src[i]) == c) { cell[n] = c; piece[n] = i; n++; break; }
    return n;
}
static int xn_red(float x, float y)
{
    int ix = (int)x, iy = (int)y;
    if (ix < 0 || ix > 319 || iy < 0 || iy > 239) return 0;
    const unsigned char *c = rb[iy][ix];
    return c[0] > 150 && c[0] - c[1] > 100 && c[0] - c[2] > 100;
}
/* the button the game's red corners are round: the one with most red off the diagonals of its ends (the corners
   beat, so a few distances out) */
static int xn_find_cursor(const int *cell, int n)
{
    int best = -1, most = 3;
    for (int i = 0; i < n; i++) {
        float y = 60.15f + 60 * (cell[i] >> 1), x0 = 22.85f + 159.9f * (cell[i] & 1), x1 = 136.45f + 159.9f * (cell[i] & 1);
        int red = 0;
        for (int k = 0; k < 4; k++) {
            float d = (17.5f + k) * 0.7071f;
            red += xn_red(x0 - d, y - d) + xn_red(x0 - d, y + d) + xn_red(x1 + d, y - d) + xn_red(x1 + d, y + d);
        }
        if (red > most) most = red, best = cell[i];
    }
    return best;
}
/* the read-back's brightness at a point of the bottom screen, between its pixels */
static float xy_lum_at(float x, float y)
{
    x -= 0.5f; y -= 0.5f;
    int ix = (int)floorf(x), iy = (int)floorf(y);
    if (ix < 0 || ix > 318 || iy < 0 || iy > 238) return 0;
    float fx = x - ix, fy = y - iy;
    return (xy_lum(ix, iy) * (1 - fx) + xy_lum(ix + 1, iy) * fx) * (1 - fy) + (xy_lum(ix, iy + 1) * (1 - fx) + xy_lum(ix + 1, iy + 1) * fx) * fy;
}
/* each badge's middle, from the read-back: where its white disc's edge is sharpest, bright inside and the dark ring
   outside. (The game does not set them all alike: OPTIONS' stands 2 px right of the others.) */
static void xn_badges(const int *cell, int n)
{
    static float ring[32][2];
    if (ring[0][0] == 0)
        for (int a = 0; a < 32; a++) ring[a][0] = (float)cos(a * 6.2831853 / 32), ring[a][1] = (float)sin(a * 6.2831853 / 32);
    for (int i = 0; i < n; i++) {
        int c = cell[i];
        float nx = 22.55f + 159.9f * (c & 1), ny = 60 + 60 * (c >> 1), best = 40, bx = nx, by = ny;
        for (int j = -2; j <= 2; j++)
            for (int k = -6; k <= 6; k++) {
                float x = nx + 0.5f * k, y = ny + 0.5f * j, sum = 0;
                for (int a = 0; a < 32; a++)
                    sum += xy_lum_at(x + 10.8f * ring[a][0], y + 10.8f * ring[a][1]) - xy_lum_at(x + 12.8f * ring[a][0], y + 12.8f * ring[a][1]);
                if (sum / 32 > best) best = sum / 32, bx = x, by = y;
            }
        xy_badge[c][0] = bx; xy_badge[c][1] = by;
    }
}
/* each button's name's edges: the dark in its white label, from the read-back */
static void xn_names(const int *cell, int n)
{
    for (int i = 0; i < n; i++) {
        int c = cell[i], bx = (int)(22.55f + 159.9f * (c & 1)), by = 60 + 60 * (c >> 1), x0 = 999, x1 = -1;
        for (int x = bx + 20; x < bx + 114 && x < 320; x++)
            for (int y = by - 8; y <= by + 7; y++)
                if (xy_lum(x, y) < 128) { if (x < x0) x0 = x; x1 = x; break; }
        if (x1 >= x0) xy_text[c][0] = (float)x0, xy_text[c][1] = (float)x1 + 1;
    }
}

/* every quad of ours here is drawn only over the game's menu (the shader looks at the picture) */
static void xn_gate(Quad *q) { if (q) { if ((int)(q->info[0] + 0.5f) == K_GLOW) q->misc[2] = 1; else q->col2[3] = 1; } }
/* a circle in window px (src the same as dst), its radius r */
static Quad *xn_disc(int kind, float x, float y, float r)
{
    Quad *q = q_capsule(kind, 0, 0, 1, x, x, y, r, r, 0, 0);
    xn_gate(q);
    return q;
}
static void xn_glow(Quad *q, float wide, float a)
{
    q->info[3] = wide; q->col2[0] = q->col2[1] = q->col2[2] = 0; q->col2[3] = a;
}
/* a layer of the dock: all below a circle (its centre at x, cy, its radius rad) grown by grow, within (x0, y0)-(x1, y1) */
static Quad *xn_layer(int kind, float x0, float y0, float x1, float y1, float x, float cy, float rad, float grow, const float *col)
{
    Quad *q = q_add(kind, x0, y0, x1 - x0, y1 - y0);
    if (!q) return NULL;
    q_src(q, x0, y0, x1, y1);
    q->ext[5][0] = rad; q->ext[5][1] = x; q->ext[5][3] = 1;
    q->ext[6][0] = x; q->ext[6][1] = x; q->ext[6][2] = cy; q->ext[6][3] = rad;
    q->misc[1] = grow;
    if (col) memcpy(q->col, col, sizeof q->col);
    xn_gate(q);
    return q;
}
/* the name of the button of place c (its dark letters, in col), its middle at (x, y), k window px to a bottom px */
static void xn_name(int c, float x, float y, float k, const float *col, float a)
{
    float bx = 22.55f + 159.9f * (c & 1), by = 60 + 60 * (c >> 1), tl = xy_text[c][0], tr = xy_text[c][1];
    if (tr <= tl) return;
    float ox = x - (tl + tr) / 2 * k, oy = y - by * k;
    Quad *q = q_capsule(K_ART, ox, oy, k, bx + 28, bx + 116.3f, by, 8.6f, 8.6f, 0, 0);
    if (!q) return;
    q->misc[2] = bot_res;
    q->ext[0][1] = 3;            /* (the dark: the letters) */
    q_col(q, col[0], col[1], col[2], a);
    xn_gate(q);
}
/* the game's red corners (round the button of place from, now) at the corners of the box (x0, y0)-(x1, y1) */
static void xn_corners(int from, float x0, float y0, float x1, float y1, float kc, float alpha)
{
    float a0 = 22.85f + 159.9f * (from & 1), a1 = 136.45f + 159.9f * (from & 1), ay = 60.15f + 60 * (from >> 1), S = 14;
    const float sx[2] = { a0 - XN_R - 2.5f, a1 + XN_R + 2.5f - S }, sy[2] = { ay - XN_R - 2, ay + XN_R + 2 - S };
    const float dx[2] = { x0 - 1.7f * kc, x1 + 1.7f * kc - S * kc }, dy[2] = { y0 - 1.2f * kc, y1 + 1.2f * kc - S * kc };
    for (int i = 0; i < 4; i++) {
        float cx = sx[i & 1], cy = sy[i >> 1];
        Quad *q = q_add(K_ART, dx[i & 1], dy[i >> 1], S * kc, S * kc);
        if (!q) return;
        q_src(q, cx, cy, cx + S, cy + S);
        q->misc[2] = bot_res;
        q->ext[0][0] = 3;            /* (kept only where it is the corners' red) */
        q->misc[0] = alpha;
        xn_gate(q);
    }
}
/* the dock, along the foot of the part of the window the top screen covers; live: presses on it go to the game */
static void xn_draw(int live)
{
    int cell[6], piece[6], n = xn_list(cell, piece);
    float L = top_rect[0] > 0 ? top_rect[0] : 0, T = top_rect[1] > 0 ? top_rect[1] : 0;
    float R = top_rect[0] + top_rect[2], B = top_rect[1] + top_rect[3];
    if (R > win_w) R = win_w;
    if (B > win_h) B = win_h;
    float W = R - L, u = (B - T) / 720;
    if (u > W / 1080) u = W / 1080;
    /* it rises from below once the picture shows the menu, and the chosen badge rises out of it */
    double now = now_ms();
    float dt = xy_tlast ? (float)(now - xy_tlast) : 16;
    xy_tlast = now;
    if (xn_good && !xy_t0) xy_t0 = now;
    float t = xy_t0 ? (float)(now - xy_t0) / 180 : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float slide = (1 - t) * (1 - t) * (1 - t) * 180 * u;
    int show = xy_sel;
    float ease = 1 - expf(-(dt > 100 ? 100 : dt) / 40);
    for (int c = 0; c < 6; c++) xy_pop[c] += ((c == show) - xy_pop[c]) * ease;
    /* the game's footer turned into a dock: grey, the salmon stripe, grey, navy; its top an arc 20 px higher (at 720)
       in the middle than at the sides */
    float mid = (L + R) / 2, top = B - 112 * u + slide, rise = 20 * u, rad = W * W / 4 / (2 * rise), cy = top - rise + rad;
    float y0 = top - rise - 40 * u;
    Quad *q;
    if ((q = xn_layer(K_GLOW, L, y0, R, B, mid, cy, rad, 14 * u, NULL))) xn_glow(q, 22 * u, 0.45f);
    xn_layer(K_SOLID, L, y0, R, B, mid, cy, rad, 13 * u, XN_GREY);
    xn_layer(K_SOLID, L, y0, R, B, mid, cy, rad, 9 * u, XN_STRIPE);
    xn_layer(K_SOLID, L, y0, R, B, mid, cy, rad, 5 * u, XN_GREY);
    if ((q = xn_layer(K_GRAD, L, y0, R, B, mid, cy, rad, 0, XN_NAVY1))) {
        memcpy(q->ext[0], XN_NAVY0, sizeof XN_NAVY0);
        q->ext[1][0] = top - rise; q->ext[1][1] = B; q->ext[1][2] = 1;   /* (down, not across) */
    }
    /* the badges along it and the names under them; spaced 196 px (at 720), less where that runs into the X */
    float step = 196 * u;
    if (n > 1 && step > (W / 2 - 130 * u) * 2 / (n - 1)) step = (W / 2 - 130 * u) * 2 / (n - 1);
    float bx0 = 0, by0 = 0, br = 0;
    for (int i = 0; i < n; i++) {
        int c = cell[i];
        float x = mid + (i - (n - 1) / 2.0f) * step, off = (x - mid) / (W / 2), arc = rise * (1 - off * off);
        int hover = live && ptr_x >= x - step / 2 && ptr_x < x + step / 2 && ptr_y >= top - 90 * u && ptr_y < B;
        float pop = xy_pop[c], lift = hover && pop < 0.35f ? 0.35f : pop;
        float kk = (2.75f + 0.85f * pop) * u, r = XN_BADGE * kk, y = top - arc + (16 - 26 * lift) * u;
        if ((q = xn_disc(K_GLOW, x, y + 6 * u, r))) xn_glow(q, 16 * u, 0.55f);
        if ((q = xn_disc(K_SOLID, x, y, r + (2 + 2 * pop) * u))) {
            float w = hover && pop < 1 ? 1 : pop;
            q_col(q, XN_GREY[0] + (1 - XN_GREY[0]) * w, XN_GREY[1] + (1 - XN_GREY[1]) * w, XN_GREY[2] + (1 - XN_GREY[2]) * w, 1);
        }
        float ax = xy_badge[c][0], ay = xy_badge[c][1];
        if (!ax) ax = 22.55f + 159.9f * (c & 1), ay = 60 + 60 * (c >> 1);
        if ((q = q_capsule(K_ART, x - ax * kk, y - ay * kk, kk, ax, ax, ay, XN_BADGE, XN_BADGE, -0.1f, 0))) {
            q->misc[2] = bot_res;
            q->ext[0][3] = 1;        /* (a badge: see the shader) */
            xn_gate(q);
        }
        if (c == show) bx0 = x, by0 = y, br = r;
        static const float SHADE[3] = { 0, 0, 0 }, WHITE[3] = { 1, 1, 1 }, PALE[3] = { 201 / 255.0f, 212 / 255.0f, 242 / 255.0f };
        float name[3], ny = B - 40 * u + slide;
        for (int j = 0; j < 3; j++) name[j] = PALE[j] + (WHITE[j] - PALE[j]) * pop;
        xn_name(c, x, ny + 2.5f * u, 2.05f * u, SHADE, 0.55f);
        xn_name(c, x, ny, 2.05f * u, name, 1);
    }
    if (show >= 0 && xy_cur >= 0 && br > 0)
        xn_corners(xy_cur, bx0 - br - 12 * u, by0 - br - 12 * u, bx0 + br + 12 * u, by0 + br + 12 * u, 2.4f * u, xy_pop[show]);
    /* the game's close button (its footer's X at 298.5, 226.5), white */
    float xc = R - 40 * u, yc = B - 40 * u + slide, kx = 2.6f * u;
    if (live && in_capsule(0, 0, 1, xc, xc, yc, 24 * u, 24 * u) && (q = xn_disc(K_SOLID, xc, yc, 22 * u))) q_col(q, 1, 1, 1, 0.16f);
    if ((q = q_add(K_ART, xc - 10 * kx, yc - 10 * kx, 20 * kx, 20 * kx))) {
        q_src(q, 289, 216.5f, 309, 236.5f);
        q->misc[2] = bot_res;
        q->ext[0][1] = 2;            /* (its white, in this colour) */
        q_col(q, 239 / 255.0f, 238 / 255.0f, 232 / 255.0f, 1);
        xn_gate(q);
    }
    /* presses: nothing through the dock or the program's hidden pieces, but on a badge, its name or the X */
    xp_hit(L, y0, W, B - y0, HIT_DROP, 0, 0);
    for (int i = 0; i < xy_n; i++) xp_hit(xy_dst[i][0], xy_dst[i][1], xy_dst[i][2], xy_dst[i][3], HIT_DROP, 0, 0);
    if (!live) return;
    for (int i = 0; i < n; i++) {
        const float *d = xy_dst[piece[i]];
        float x = mid + (i - (n - 1) / 2.0f) * step;
        xp_hit(x - step / 2, top - 90 * u, step, B - top + 90 * u, HIT_WIN, d[0] + d[2] / 2, d[1] + d[3] / 2);
    }
    xp_hit(xc - 32 * u, yc - 32 * u, 64 * u, 64 * u, HIT_BACK, 0, 0);
}
/* the menu has gone: nothing of it carries over to the next time */
static void xn_reset(void)
{
    if (xy_sel >= 0) left_cur = xy_cur, left_sel = xy_sel;
    xy_cur = xy_sel = -1; xy_t0 = 0; xy_tlast = 0; xy_press = 0;
    memset(xy_pop, 0, sizeof xy_pop);
}
/* does the read-back still show the X menu as it last did, or that picture dimmed? (black does not count) */
static int xy_same(void)
{
    double ab = 0, bb = 0;
    for (int y = 1; y < 240; y += 4)
        for (int x = 1; x < 320; x += 4)
            for (int c = 0; c < 3; c++) {
                ab += (double)rb[y][x][c] * xy_snap[y][x][c];
                bb += (double)xy_snap[y][x][c] * xy_snap[y][x][c];
            }
    float k = bb > 0 ? (float)(ab / bb) : 0;
    if (k < 0.15f || k > 1.1f) return 0;
    int off = 0, n = 0;
    for (int y = 1; y < 240; y += 4)
        for (int x = 1; x < 320; x += 4, n++) {
            int d = 0;
            for (int c = 0; c < 3; c++) d += abs((int)rb[y][x][c] - (int)(k * xy_snap[y][x][c]));
            off += d > 60;
        }
    return off * 8 < n;     /* (under 1 in 8 differ: the cursor's corners, or the pressed option, are fewer) */
}
/* The dock has gone, but the screen under it can show the X menu a moment longer, while the next one loads: the
 * program would then draw that in its box, or cut up as the next menu's layout. Held back until the picture changes. */
static int xy_stale(void)
{
    static unsigned judged;
    if (!xy_held) return 0;
    if (!xy_legacy || fix_off || ui_menu || frame - xy_closed > 150) xy_held = 0;
    else if (rb_ok && rb_frame != judged) { judged = rb_frame; xy_held = xy_same(); }
    return xy_held;
}
/* While the dock is up the program can show the whole screen under it in its box (as Save opens): the X menu again,
   in its tan, until the next screen is drawn. Held back while the read-back shows that menu. */
static int xy_doubled(void)
{
    static unsigned judged;
    static int same;
    if (!xy_legacy || fix_off || ui_menu || !xm_hold || !xn_since || !xy_snapped || !rb_ok) return 0;
    if (judged != rb_frame) { judged = rb_frame; same = xy_same(); }
    return same;
}
/* a next screen laid out in pieces of the whole bottom screen (the Bag's) lies on a backing of the program's own,
   which would show where a held piece is not drawn: black there instead, as the fade itself is */
static const float XY_BLACK[3] = { 0, 0, 0 };
static int xy_whole(const float *part) { return !part || (part[2] >= 319 && part[3] >= 239); }
static int xy_stale_fill(const float *part) { return !xy_whole(part) && (part[1] < 1 || part[1] + part[3] > 239); }
/* the frame's X menu (X Legacy and Y Legacy): 1 if the program's pieces are held back (our dock is drawn instead) */
static int xy_left;   /* the pieces are left to the program (the menu never showed in the read-back) */
static int xn_layout(void)
{
    if (!xy_find()) {
        int seen = 0;
        for (int i = 0; i < pc_n; i++) seen |= xy_piece_of(pc_cur[i].src) >= 0;
        xy_left = seen;
        if (xn_since) lg("frame %u: X menu pieces gone", frame);
        if (!seen && xy_snapped) xy_closed = frame ? frame : 1, xy_held = 1;
        xy_snapped = 0;
        xn_since = 0; xn_good = 0; xy_ever = 0;
        xn_reset();
        return 0;
    }
    static int shown_n;
    xy_closed = 0; xy_held = 0;
    if (!xn_since || shown_n != xy_n) {
        if (!xn_since) { xn_since = frame ? frame : 1; xn_read_of = 0; read_controls(); }
        shown_n = xy_n;
        lg("frame %u: X menu pieces, %d options", frame, xy_n);
        for (int i = 0; i < xy_n; i++)
            lg("  option %d: the screen's %.0f,%.0f %.0fx%.0f, at %.0f,%.0f %.0fx%.0f", i, xy_src[i][0], xy_src[i][1], xy_src[i][2], xy_src[i][3],
               xy_dst[i][0], xy_dst[i][1], xy_dst[i][2], xy_dst[i][3]);
    }
    if (rb_ok && xn_read_of != rb_frame) {
        xn_read_of = rb_frame;
        int g = xn_read();
        if (g != xn_good) lg("frame %u: X menu %s", frame, g ? "shown as our dock" : "not in the read-back");
        xn_good = g; xy_ever |= g;
        if (g && !xy_frozen()) {   /* (a press: the art is kept, and so is where its corners are) */
            memcpy(xy_snap, rb, sizeof xy_snap); xy_snapped = 1;
            int cell[6], piece[6], n = xn_list(cell, piece);
            xn_names(cell, n);
            xn_badges(cell, n);
            /* (the dock's selection goes where the game's cursor goes: a touch, or the game itself) */
            int c = xn_find_cursor(cell, n);
            if (c >= 0 && xy_sel < 0 && c == left_cur) {
                for (int i = 0; i < n; i++) if (cell[i] == left_sel) xy_cur = c, xy_sel = left_sel;
            }
            if (c >= 0 && (c != xy_cur || xy_sel < 0)) xy_sel = c;
            if (c >= 0) xy_cur = c;
        }
    }
    memset(xm_zone, 0, sizeof xm_zone);   /* (no strip of the program's own to hold back, as Ultra Sun's L and R) */
    xy_left = 0;
    if (xn_good && !no_arrows && art_slot >= 0) {   /* (the dock is up: the D-pad and A are its own, see dock_event) */
        int cell[6], piece[6], n = xn_list(cell, piece);
        EnterCriticalSection(&lay_cs);
        dock_pub.n = n;
        for (int i = 0; i < n; i++) {
            const float *d = xy_dst[piece[i]];
            dock_pub.cell[i] = cell[i]; dock_pub.x[i] = d[0] + d[2] / 2; dock_pub.y[i] = d[1] + d[3] / 2;
        }
        LeaveCriticalSection(&lay_cs);
        xy_grab = 1;
    }
    if (art_slot < 0) return 0;
    /* the read-back can be a few frames behind (the menu opening): the dock is drawn at once, and the shader shows it
       only once the picture it draws from is the menu. If that never comes, the program's pieces are left as they are,
       so there are always options. */
    if (!xy_ever && frame - xn_since >= 12) { xy_left = 1; return 0; }
    /* (as screens change the program can lay a frame out as two screens side by side: no dock in that one) */
    if (top_big()) xn_draw(xn_good);
    return 1;
}
/* before the first layout of a menu, its pieces wait too */
static int xy_early(const float *part)
{
    return xy_legacy && !fix_off && !ui_menu && art_slot >= 0 && !xy_left && xy_piece_of(part) >= 0;
}
/* as its cursor moves, the program also draws a red frame round the piece it is on, in thin strips (a plain colour of
   the top screen, stretched). With our dock in place of the pieces, they would float over the picture: left out */
static int xy_strip(float x, float ytop, float w, float h)
{
    float m = 0.04f * win_h;
    if (!xy_legacy || fix_off || ui_menu || art_slot < 0 || xy_left || (w > m && h > m)) return 0;
    float cx = x + w / 2, cy = ytop + h / 2;
    for (int i = 0; i < (xn_since ? xy_n : 0); i++) {
        const float *d = xy_dst[i];
        if (cx > d[0] - m && cx < d[0] + d[2] + m && cy > d[1] - m && cy < d[1] + d[3] + m) return 1;
    }
    for (int i = 0; i < pc_n; i++) {
        const float *d = pc_cur[i].dst;
        if (xy_piece_of(pc_cur[i].src) >= 0 && cx > d[0] - m && cx < d[0] + d[2] + m && cy > d[1] - m && cy < d[1] + d[3] + m) return 1;
    }
    return 0;
}

/* ==================================================== X Legacy and Y Legacy's battle buttons
 * With Battle Buttons on Whole screen (the add-on sets it) the program shows the battle's bottom screen in a box. We
 * hold the box back and draw FullDex's corner buttons in its place: the design the program draws for X and Y with
 * Battle Buttons on (a wide FIGHT over the Bag, Run and Pokemon; the moves as cards with the back button left of them),
 * drawn here with the game's own pictures and lettering on them (HD textures show), and with what that design has no
 * button for: Mega Evolution, a Triple Battle's SHIFT and a Rotation Battle's two turns (above the moves), Back where
 * a second or third Pokemon has it in place of Run, and cards for the targets of Double, Triple, Multi and Horde
 * Battles. The Bag's pockets, its lists and an item's screen are drawn the same way (usum_bag_ui.h), and a Yes or No
 * question as two buttons of its own. Only what the game's arrow is on lights up. Between turns (the commands dimmed)
 * nothing is drawn; on any other screen of a battle (the party, the keyboard) the program's own box is shown. */
enum { XB_NONE, XB_CMD, XB_MOVES, XB_TARGETS, XB_DIM, XB_YESNO, XB_ASK, XB_POCKETS, XB_LIST, XB_USE,
       XB_PARTY, XB_PICK, XB_SUMMARY, XB_PMOVES, XB_MOVEINFO, XB_RESTORE };     /* (the last six: usum_party.h) */
enum { YN_YES = 130, YN_NO };              /* a question's answers (usum_bag_ui.h has the Bag's) */
static const char *const XB_NAME[16] = { "the program's box", "the commands", "the moves", "the targets", "between turns",
    "a question", "a question with two answers", "the Bag's pockets", "a Bag pocket", "an item", "the party", "a Pokemon's choices", "a summary",
    "its moves", "a move's details", "Restore" };
/* what can be chosen: the arrow's tip there, and where a press on it goes (bottom-screen px) */
enum { XI_FIGHT, XI_BAG, XI_RUN, XI_MON, XI_MOVE, XI_BACK = XI_MOVE + 4, XI_MEGA, XI_SHIFT, XI_CCW, XI_CW, XI_TARGET,
       XI_N = XI_TARGET + 6 };
static const float XI_TIP[XI_TARGET][2] = { { 199.9f, 106.3f }, { 33.2f, 188.5f }, { 160.5f, 200.0f }, { 289.1f, 187.3f },
    { 65.75f, 51.2f }, { 256.1f, 51.4f }, { 65.75f, 111.2f }, { 256.1f, 111.2f }, { 301.0f, 203.3f }, { 191.1f, 218.4f },
    { 61.7f, 218.1f }, { 36.8f, 203.5f }, { 86.8f, 203.5f } };
static const float XI_AT[XI_TARGET][2] = { { 160, 103 }, { 30, 222 }, { 160, 224 }, { 290, 222 }, { 70, 70 }, { 248, 70 },
    { 70, 130 }, { 248, 130 }, { 298, 222 }, { 160, 215 }, { 40, 228 }, { 25, 215 }, { 75, 215 } };
static const float XB_ARROW[3][2] = { { 0.3f, -18.2f }, { 2.8f, -13.8f }, { 11.3f, -14.1f } };  /* from its tip: top, notch, right */
static int xb_state, xb_slots, xb_sel = -1;     /* the screen last read; the moves' places filled; what the arrow is on */
static int xb_extras;                           /* the moves screen's further buttons: 1 Mega, 2 SHIFT, 4 and 8 the turns */
static int xb_mega, xb_mega_on, xb_mega_quiet;  /* Mega Evolution's button is there; it is turned on; reads without red */
static int xb_blurred;                          /* the screen read is the commands blurred (XB_DIM) */
static int xb_back2, xb_bagdim;                 /* the commands: Back where Run is (a second Pokemon); the Bag greyed */
/* the cursor on the screens about one Pokemon (its choices, summary, moves, a move's details, Restore) is ours once the
   D-pad or A is used there, till a touch, as our buttons do not stand where the game's cursor goes (see pick_press).
   pk_grab: this frame they are drawn; pk_pad_on: as published. pk_mem: where it is on each of the five (as xb_sel).
   The Bag's pockets and an item's screen have the same, for the same reason (see usum_bag_ui.h). bag_mem: where it
   is on those two */
static int pk_grab, pk_pad_on;
static volatile int pk_keys, pk_mem[5] = { -1, -1, -1, -1, -1 };
static volatile int bag_mem[2] = { -1, -1 };
static int xb_cols, xb_cards, xb_ringed;        /* the targets: columns (2 or 3), the places with a card, those ringed */
static float xb_pic[4];                         /* the commands: the Pokemon's picture in FIGHT, its bounds (x1 0: none) */
static unsigned xb_read_of, xb_known;           /* the read-back last read; the last one that showed a screen we draw */
static int xb_kept = -1;                        /* the copy of the screen kept through the burst of light of Mega Evolution */

/* the mean of the read-back's three pixels at (x - 1 .. x + 1, y) */
static void xb_at(int x, int y, int *c)
{
    for (int k = 0; k < 3; k++) c[k] = (rb[y][x - 1][k] + rb[y][x][k] + rb[y][x + 1][k]) / 3;
}
static int xb_dark(int x, int y) { int c[3]; xb_at(x, y, c); return c[0] < 80 && c[1] < 80 && c[2] < 80; }
/* the bottom screen all but black (as screens fade): the last read-back */
static int rb_black(void)
{
    int a[3], lit = 0;
    for (int y = 12; y < 240; y += 24)
        for (int x = 16; x < 320; x += 32) { xb_at(x, y, a); lit += a[0] > 40 || a[1] > 40 || a[2] > 40; }
    return lit <= 2;
}
/* the bottom screen blank: nothing but its plain grey backing, as behind an evolution (also while that fades towards
   black or white). Drawn in the program's box it was a grey block over the scene. bars: but for where a question's two
   long buttons stand */
static int rb_backing(int bars)
{
    /* the backing's colour at the top of the screen, and what it loses a row */
    static const float top[3] = { 224.1f, 216.1f, 208.1f }, down[3] = { 0.2933f, 0.3148f, 0.2554f };
    float seen = 0, full = 0, k = 1, w = 0;
    int a[3], n = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 2; y < 240; y += 4)
            for (int x = 2; x < 320; x += 4) {
                if (bars && x >= 10 && x <= 310 && ((y >= 90 && y < 132) || (y >= 150 && y < 192))) continue;
                xb_at(x, y, a);
                for (int c = 0; c < 3; c++) {
                    float g = top[c] - down[c] * y;
                    if (!pass) seen += a[c], full += g, n++;
                    else if (fabsf(a[c] - (k * g + w * (255 - g))) > 14) return 0;
                }
            }
        if (pass) break;
        seen /= n, full /= n;
        if (seen < full) k = seen / full;
        else w = (seen - full) / (255 - full);
    }
    return 1;
}
#include "usum_bag.h"
#include "usum_party.h"
/* the targets: the columns' middles, and the two rows' */
static float xt_cx(int cols, int i) { return cols == 3 ? (i % 3 == 0 ? 51.5f : i % 3 == 1 ? 161.0f : 271.0f) : i % 2 ? 240.0f : 80.0f; }
static float xt_cy(int cols, int i) { return i < cols ? 75.0f : 150.0f; }
/* a target's oval at (cx, cy): 1 red (a foe's), 2 green (the player's side), 0 none */
static int xt_oval(float cx, float cy)
{
    int c[3];
    xb_at((int)(cx - 28), (int)(cy + 9), c);
    if (c[0] > 70 && c[1] < 75 && c[2] < 65 && c[0] > 2 * c[1]) return 1;
    if (c[1] > 70 && c[0] < 70 && c[2] < 110 && 2 * c[1] > 3 * c[0]) return 2;
    return 0;
}
/* the pale green ring round a target that the move can reach (it pulses: bright, then duller) */
static int xt_ring(float cx, float cy)
{
    int c[3];
    xb_at((int)(cx - 39), (int)cy, c);
    return c[1] > 125 && c[1] - c[2] > 30;          /* (none round one it cannot reach: green and blue alike) */
}
static int xb_dark_near(int x, int y)
{
    for (int d = -3; d <= 3; d++) if (xb_dark(x, y + d)) return 1;
    return 0;
}
/* the moves: the first one's outline (a move pressed shifts a couple of rows), the back button lit, and Mega Evolution's
   button or the screen's foot as ever */
static int xb_moves(void)
{
    static const struct { short x, y; unsigned char c[3]; } REST[8] = {
        { 100, 185, { 145, 145, 145 } }, { 160, 185, { 137, 139, 142 } }, { 220, 185, { 146, 146, 146 } },
        { 130, 215, { 123, 151, 188 } }, { 190, 215, { 140, 152, 180 } }, { 160, 225, { 110, 148, 190 } },
        { 120, 170, { 142, 132, 132 } }, { 200, 170, { 140, 132, 132 } } };
    int a[3], b[3], c[3], d[3];
    if (!(xb_dark_near(40, 42) && xb_dark_near(100, 42) && xb_dark_near(40, 98) && xb_dark_near(100, 98))) return 0;
    /* Mega Evolution's button: its ring's green, orange, magenta and red, the same as it pulses, off and on (three of
       the four: its arrow covers one as it swings) */
    xb_at(113, 225, a); xb_at(207, 225, b); xb_at(190, 188, c); xb_at(202, 205, d);
    if ((a[1] > 120 && a[1] - a[0] > 80) + (b[0] > 120 && b[1] > 120 && b[1] - b[2] > 80) + (c[0] - c[1] > 70 && c[2] - c[1] > 70)
        + (d[0] - d[1] > 70) >= 3) { xb_mega = 1; return 1; }
    int same = 0;
    for (int i = 0; i < 8; i++) {
        xb_at(REST[i].x, REST[i].y, a);
        same += abs(a[0] - REST[i].c[0]) < 28 && abs(a[1] - REST[i].c[1]) < 28 && abs(a[2] - REST[i].c[2]) < 28;
    }
    return same >= 7;
}
/* whether FIGHT's word is there: while a turn plays, the game shows the commands blurred, with no words */
static int xb_worded(void)
{
    int n = 0;
    for (int y = 88; y < 112; y++)
        for (int x = 124; x < 196; x++) {
            int a = 2 * rb[y][x][0] + 5 * rb[y][x][1] + rb[y][x][2];
            int b = 2 * rb[y][x + 1][0] + 5 * rb[y][x + 1][1] + rb[y][x + 1][2];
            n += abs(a - b) > 320;                      /* a step of 40 in grey */
        }
    return n > 50;
}
/* a battle's question, Yes or No (a nickname for the one just caught?): the game's green bar over its blue one across
   a dimmed band. It comes and goes whole, with no half-faded frame, and a bar pressed only grows */
static int xb_yesno(void)
{
    int c[3];
    for (int x = 40; x <= 240; x += 200) {
        xb_at(x, 108, c);
        if (!(c[1] > 170 && c[1] - c[0] > 60 && c[1] - c[2] > 60)) return 0;
        xb_at(x, 178, c);
        if (!(c[2] > 180 && c[2] - c[0] > 80 && c[1] > 130 && c[1] < 230)) return 0;
    }
    for (int x = 10; x <= 310; x += 300) {
        xb_at(x, 150, c);
        if (c[0] > 125 || c[1] > 125 || c[2] > 125) return 0;
    }
    return 1;
}
/* whether its words read YES and NO, so ours can stand for them: dark where their strokes are, light between */
static int yn_reads(void)
{
    static const unsigned char DARK[19][2] = {
        { 149, 104 }, { 154, 104 }, { 151, 112 }, { 157, 111 }, { 159, 103 }, { 159, 108 }, { 159, 114 }, { 167, 103 },
        { 167, 114 }, { 169, 111 }, { 152, 175 }, { 152, 182 }, { 157, 175 }, { 157, 182 }, { 154, 178 }, { 161, 179 },
        { 167, 179 }, { 163, 173 }, { 163, 184 } };
    static const unsigned char LIGHT[12][2] = {
        { 151, 104 }, { 147, 108 }, { 155, 112 }, { 161, 111 }, { 165, 111 }, { 172, 108 }, { 155, 174 }, { 148, 178 },
        { 153, 182 }, { 164, 178 }, { 159, 178 }, { 170, 178 } };
    int miss = 0;
    for (int i = 0; i < 19; i++) {
        const unsigned char *c = rb[DARK[i][1]][DARK[i][0]];
        miss += (2 * c[0] + 5 * c[1] + c[2]) / 8 > 100;
    }
    for (int i = 0; i < 12; i++) {
        const unsigned char *c = rb[LIGHT[i][1]][LIGHT[i][0]];
        miss += (2 * c[0] + 5 * c[1] + c[2]) / 8 < 115;
    }
    return miss <= 3;
}
/* a question with two long answers on the blank backing (FORGET or KEEP OLD MOVES! as a Pokemon evolves, giving up on
   a move): two light bars, the backing all round them */
static int xb_ask(void)
{
    int c[3];
    for (int i = 0; i < 2; i++)
        for (int x = 40; x <= 280; x += 12) {     /* (their rounded ends shade off) */
            xb_at(x, 101 + 60 * i, c);
            if (c[0] < 195 || c[1] < 195 || c[2] < 195) return 0;
        }
    return rb_backing(1);
}
/* which screen of a battle the read-back shows */
static int xb_screen(void)
{
    int a[3], b[3], c[3], d[3];
    xb_mega = xb_blurred = 0;
    /* black but for a speck (as a battle starts and ends): nothing to show, so not the program's box of it either */
    int lit = 0;
    for (int y = 12; y < 240; y += 24)
        for (int x = 16; x < 320; x += 32) { xb_at(x, y, a); lit += a[0] > 24 || a[1] > 24 || a[2] > 24; }
    if (lit <= 2) return XB_DIM;
    if (xb_ask()) return XB_ASK;
    /* the commands: FIGHT's red, Run's (or Back's) blue, the party's green and the Bag's orange (greyed where items
       cannot be used) */
    xb_at(100, 100, a); xb_at(20, 230, b); xb_at(188, 231, c); xb_at(305, 231, d);
    int bag = b[0] > 190 && b[1] > 100 && b[2] < 100;
    int grey = !bag && b[0] > 90 && b[1] > 60 && b[0] - b[2] > 50 && b[1] - b[2] > 20;
    if (a[0] > 140 && a[0] - a[1] > 90 && (bag || grey) && c[2] > 165 && c[0] < 115 && d[1] > 125 && d[0] < 100) {
        if (!xb_worded()) return XB_DIM;                /* (a turn playing) */
        int e[3], f[3];
        xb_at(158, 227, e); xb_at(158, 210, f);
        xb_back2 = e[0] < 45 && e[1] < 95 && f[1] > 190;
        xb_bagdim = grey;
        return XB_CMD;
    }
    /* the same dimmed: between turns */
    if (a[0] >= 15 && a[0] < 90 && a[0] > 3 * a[1] && a[0] > 3 * a[2] && b[0] >= 20 && b[0] < 110 && b[0] > b[1] && b[1] > b[2]
        && c[2] >= 20 && c[2] < 100 && c[2] > c[1] && c[1] > c[0] && d[1] >= 15 && d[1] < 100 && d[1] > d[0] && d[1] > d[2])
        return XB_DIM;
    /* the commands blurred and without their words (as the Bag or the party opens or closes over them, and as a run
       gets away): shown, it was the program's own screen flashing by */
    if (a[0] >= 90 && a[0] > 3 * a[1] && a[0] > 3 * a[2] && b[0] > b[1] && b[1] > b[2] && b[0] - b[2] > 40
        && c[2] > c[1] && c[1] > c[0] && d[1] > d[0] && d[1] > d[2] && !xb_worded()) { xb_blurred = 1; return XB_DIM; }
    if (xb_yesno()) return XB_YESNO;
    /* (the party's screens: the battle's, not the one outside) */
    if (xb_fought) {
        int party = pk_screen();
        if (party) return party;
    }
    /* (the moves and the targets have the back button lit: at two points, as the arrow on it covers one) */
    xb_at(298, 205, a); xb_at(272, 222, b);
    if (!(a[2] > 180 && a[1] > 150 && a[0] < 90) && !(b[2] > 180 && b[1] > 130 && b[0] < 90)) return XB_NONE;
    /* (the Bag's screens have it too: the battle's, not the one outside) */
    if (xb_fought && bag_is_pockets()) return XB_POCKETS;
    if (xb_fought && bag_list_pills()) return XB_LIST;
    if (xb_fought && bag_is_use()) return XB_USE;
    /* the targets: foes' ovals in the top row and the player's side's in the bottom one */
    int cols = xt_oval(161, 75) || xt_oval(161, 150) ? 3 : 2, cards = 0, ringed = 0, foe = 0, own = 0;
    for (int i = 0; i < 2 * cols; i++) {
        float cx = xt_cx(cols, i), cy = xt_cy(cols, i);
        int o = xt_oval(cx, cy);
        if (!o) continue;
        cards |= 1 << i;
        if (xt_ring(cx, cy)) ringed |= 1 << i;
        if (i < cols && o == 1) foe = 1;
        if (i >= cols && o == 2) own = 1;
    }
    if (foe && own) { xb_cols = cols; xb_cards = cards; xb_ringed = ringed; return XB_TARGETS; }
    return xb_moves() ? XB_MOVES : XB_NONE;
}
/* the moves screen's further buttons (and whether Mega Evolution is turned on: its words are red until it is) */
static int xb_more(void)
{
    int a[3], m = xb_mega ? 1 : 0;
    /* (the turn buttons at their upper rim, a little low: a pressed one shrinks and must still count) */
    xb_at(25, 200, a); if (a[2] > 160 && a[0] < 70) m |= 4;
    xb_at(75, 200, a); if (a[2] > 160 && a[0] < 70) m |= 8;
    xb_at(40, 206, a); if (!(m & 12) && a[2] > 200 && a[0] < 60) m |= 2;
    if (xb_mega) {
        int red = 0;
        for (int y = 207; y < 235; y++) for (int x = 144; x < 182; x++)
            red += rb[y][x][0] > 150 && rb[y][x][1] < 60 && rb[y][x][2] < 60;
        /* (a few reads running: as the screen fades in, the words are not red yet either) */
        xb_mega_quiet = red < 25 ? xb_mega_quiet + 1 : 0;
        xb_mega_on = xb_mega_quiet >= 4;
    }
    return m;
}
/* the moves' places with a move: their outlines dark (an empty one's are faint) */
static int xb_filled(void)
{
    static const short AT[4][3] = { { 40, 100, 42 }, { 220, 290, 42 }, { 40, 100, 102 }, { 220, 290, 102 } };
    int m = 0;
    for (int i = 0; i < 4; i++)
        if (xb_dark(AT[i][0], AT[i][2]) && xb_dark(AT[i][1], AT[i][2])) m |= 1 << i;
    return m;
}
/* the smallest of the read-back's channels at (x, y), between its pixels: white only where all three are */
static float xb_white(float x, float y)
{
    x -= 0.5f; y -= 0.5f;
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    if (x0 < 0 || y0 < 0 || x0 >= 319 || y0 >= 239) return 0;
    float fx = x - x0, fy = y - y0, v = 255;
    for (int k = 0; k < 3; k++) {
        float c = (rb[y0][x0][k] * (1 - fx) + rb[y0][x0 + 1][k] * fx) * (1 - fy)
                + (rb[y0 + 1][x0][k] * (1 - fx) + rb[y0 + 1][x0 + 1][k] * fx) * fy;
        if (c < v) v = c;
    }
    return v;
}
/* is the arrow at (tx0, ty0): its two long edges looked for a few degrees at a time, their points white and whiter
   than just outside them */
static int xb_find_arrow(float tx0, float ty0)
{
    static float pts[28][3][2];
    static int made;
    if (!made) {
        for (int e = 0, n = 0; e < 2; e++) {
            const float *v = XB_ARROW[e ? 2 : 0];
            float l = sqrtf(v[0] * v[0] + v[1] * v[1]), ux = v[0] / l, uy = v[1] / l, in = e ? -1.0f : 1.0f;
            float nx = -uy * in, ny = ux * in;
            for (int d = 3; d <= 16; d++, n++) {
                static const float OFF[3] = { 0.3f, 0.9f, -1.4f };
                for (int o = 0; o < 3; o++) { pts[n][o][0] = ux * d + nx * OFF[o]; pts[n][o][1] = uy * d + ny * OFF[o]; }
            }
        }
        made = 1;
    }
    for (int a = -10; a <= 22; a += 2) {
        float t = a * 3.14159265f / 180, cs = cosf(t), sn = sinf(t);
        for (int oy = -1; oy <= 1; oy++) for (int ox = -1; ox <= 1; ox++) {
            float tx = tx0 + 0.7f * ox, ty = ty0 + 0.7f * oy;
            int got = 0;
            for (int n = 0; n < 28 && got + 28 - n >= 23; n++) {
                float w[3];
                for (int o = 0; o < 3; o++)
                    w[o] = xb_white(tx + pts[n][o][0] * cs - pts[n][o][1] * sn, ty + pts[n][o][0] * sn + pts[n][o][1] * cs);
                float in = w[0] > w[1] ? w[0] : w[1];
                got += (in > 190 && in - w[2] > 22) || (in > 140 && in - w[2] > 80);
            }
            if (got >= 23) return 1;
        }
    }
    return 0;
}
/* what the arrow is on, of what this screen has */
static int xb_selected(int state)
{
    if (state == XB_CMD) {
        for (int i = XI_FIGHT; i <= XI_MON; i++) if (xb_find_arrow(XI_TIP[i][0], XI_TIP[i][1])) return i;
    } else if (state == XB_MOVES) {
        static const int MORE[4] = { XI_MEGA, XI_SHIFT, XI_CCW, XI_CW };
        for (int i = XI_MOVE; i <= XI_BACK; i++) if (xb_find_arrow(XI_TIP[i][0], XI_TIP[i][1])) return i;
        for (int i = 0; i < 4; i++) if ((xb_extras >> i & 1) && xb_find_arrow(XI_TIP[MORE[i]][0], XI_TIP[MORE[i]][1])) return MORE[i];
    } else if (state == XB_TARGETS) {
        for (int i = 0; i < 2 * xb_cols; i++)
            if ((xb_cards >> i & 1) && xb_find_arrow(xt_cx(xb_cols, i) + (xb_cols == 3 ? 10 : 11.7f), xt_cy(xb_cols, i) - 1.8f))
                return XI_TARGET + i;
        if (xb_find_arrow(XI_TIP[XI_BACK][0], XI_TIP[XI_BACK][1])) return XI_BACK;
    } else if (state == XB_YESNO) {
        for (int i = 0; i < 2; i++) if (xb_find_arrow(162.3f, 97.0f + 70 * i)) return YN_YES + i;
    } else if (state == XB_ASK) {     /* (the game puts red brackets round the one it is on) */
        for (int i = 0; i < 2; i++) {
            int red = 0;
            for (int y = 92 + 60 * i; y < 101 + 60 * i; y++)
                for (int x = 15; x < 26; x++) red += rb[y][x][0] > 180 && rb[y][x][1] < 90 && rb[y][x][2] < 90;
            if (red > 6) return YN_YES + i;
        }
    }
    return -1;
}
/* a row of FIGHT's red behind the pictures: the middle value of its middle */
static unsigned xb_rowbg(int y)
{
    unsigned col = 0;
    for (int k = 0; k < 3; k++) {
        unsigned char v[128];
        for (int x = 0; x < 128; x++) {
            int c = rb[y][96 + x][k], i = x;
            while (i > 0 && v[i - 1] > c) { v[i] = v[i - 1]; i--; }
            v[i] = (unsigned char)c;
        }
        col = col << 8 | v[64];
    }
    return col;
}
/* the Pokemon whose turn it is: its picture is the one in full colour in FIGHT (the others' are faded into the red).
   The columns inside FIGHT's oval with the most of what is not strongly red are its; it is on one of the game's 40x30
   places, and its bounds are what there differs from the red behind */
static void xb_icon(float *pic)
{
    static int w[320];
    static const short PLACE[5] = { 120, 135, 160, 185, 200 };
    memset(pic, 0, 4 * sizeof *pic);
    memset(w, 0, sizeof w);
    for (int y = 119; y < 150; y++)
        for (int x = 100; x < 220; x++) {
            int g = rb[y][x][1] > rb[y][x][2] ? rb[y][x][1] : rb[y][x][2];
            w[x] += rb[y][x][0] - g < 70;
        }
    int best = 0;
    float at = 0;
    for (int x = 100; x < 220; ) {
        if (!w[x]) { x++; continue; }
        int sum = 0, n = 0, end = x;
        float mx = 0;
        for (int i = x, gap = 0; i < 220 && gap < 3; i++) {
            if (w[i]) { sum += w[i]; mx += (float)w[i] * i; n++; gap = 0; end = i; } else gap++;
        }
        if (sum > best && n >= 4) { best = sum; at = mx / sum + 0.5f; }
        x = end + 1;
    }
    if (best < 24) return;
    int c = PLACE[0];
    for (int i = 1; i < 5; i++) if (fabsf(PLACE[i] - at) < fabsf(c - at)) c = PLACE[i];
    if (fabsf(c - at) > 7) c = (int)lrintf(at);
    int x0 = 999, x1 = -1, y0 = 999, y1 = -1;
    for (int y = 119; y < 150; y++) {
        unsigned bg = xb_rowbg(y);
        for (int x = c - 20; x < c + 20; x++)
            if (abs(rb[y][x][0] - (int)(bg >> 16 & 255)) + abs(rb[y][x][1] - (int)(bg >> 8 & 255))
                + abs(rb[y][x][2] - (int)(bg & 255)) > 48) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    }
    /* (all of the place differing is the screen still coming in, not a picture) */
    if (x1 < 0 || (x1 - x0 >= 38 && y1 - y0 >= 29)) return;
    pic[0] = x0; pic[1] = y0; pic[2] = x1 + 1; pic[3] = y1 + 1;
}

/* ---- drawing, in the corner design's pixels: FullDex draws it at 1280x720 with its box 404 wide, the cluster's right
   edge 9 px in from the box's and its foot 5 px below the box's. Battle Button Size grows it from its foot and the
   picture's right edge (design x 1280) */
static float ui_scale;
static float da_x, da_y, da_s;
static int da_what;                             /* the screen these quads are of (they go when it has gone) */
static float DX(float v) { return da_x + v * da_s; }
static float DY(float v) { return da_y + v * da_s; }
static void da_hex(Quad *q, unsigned rgb, float a)
{
    q_col(q, (rgb >> 16 & 255) / 255.0f, (rgb >> 8 & 255) / 255.0f, (rgb & 255) / 255.0f, a);
}
static unsigned da_mix(unsigned a, unsigned b, float t)
{
    unsigned r = 0;
    for (int s = 0; s <= 16; s += 8) r |= (unsigned)((a >> s & 255) * (1 - t) + (b >> s & 255) * t + 0.5f) << s;
    return r;
}
/* a quad round a polygon (window px), its src the window's pixels */
static Quad *da_shape(int kind, const float *pts, int n, float round, float room)
{
    float x0 = pts[0], y0 = pts[1], x1 = pts[0], y1 = pts[1];
    for (int i = 1; i < n; i++) {
        if (pts[2 * i] < x0) x0 = pts[2 * i];
        if (pts[2 * i] > x1) x1 = pts[2 * i];
        if (pts[2 * i + 1] < y0) y0 = pts[2 * i + 1];
        if (pts[2 * i + 1] > y1) y1 = pts[2 * i + 1];
    }
    float m = round + room + 1;
    Quad *q = q_add(kind, x0 - m, y0 - m, x1 - x0 + 2 * m, y1 - y0 + 2 * m);
    if (!q) return NULL;
    q_src(q, x0 - m, y0 - m, x1 + m, y1 + m);
    q_poly(q, n, pts);
    q->misc[1] = round;
    if (kind == K_GLOW) q->misc[2] = da_what + 1.0f;        /* (a glow's gate: see the shader) */
    else { q->col2[0] = (float)da_what; q->col2[3] = 1; }
    return q;
}
static void da_glow(const float *pts, int n, float round)
{
    Quad *q = da_shape(K_GLOW, pts, n, round, 9 * da_s);
    if (!q) return;
    q->info[3] = 8 * da_s;
    q->col2[0] = 0xe8 / 255.0f; q->col2[1] = 0xc8 / 255.0f; q->col2[2] = 0x3c / 255.0f; q->col2[3] = 1;
}
static void da_solid(const float *pts, int n, float round, unsigned rgb, float a)
{
    Quad *q = da_shape(K_SOLID, pts, n, round, 0);
    if (q) da_hex(q, rgb, a);
}
/* from top (at design row ya) to bottom (at yb) */
static void da_grad(const float *pts, int n, float round, unsigned top, unsigned bottom, float a, float ya, float yb)
{
    Quad *q = da_shape(K_GRAD, pts, n, round, 0);
    if (!q) return;
    da_hex(q, top, a);
    q->ext[0][0] = (bottom >> 16 & 255) / 255.0f; q->ext[0][1] = (bottom >> 8 & 255) / 255.0f;
    q->ext[0][2] = (bottom & 255) / 255.0f; q->ext[0][3] = a;
    q->ext[1][0] = DY(ya); q->ext[1][1] = DY(yb); q->ext[1][2] = 1;
}
/* a trapezoid of the design: its top x0t..x1t at y0, its foot x0b..x1b at y1 */
typedef struct { float x0t, x1t, x0b, x1b, y0, y1; } Trap;
/* the part of it between design rows ya and yb, its sides drawn in by in, as window points */
static void trap_pts(const Trap *t, float in, float ya, float yb, float *pts)
{
    float f0 = (ya - t->y0) / (t->y1 - t->y0), f1 = (yb - t->y0) / (t->y1 - t->y0);
    float a0 = t->x0t + (t->x0b - t->x0t) * f0 + in, a1 = t->x1t + (t->x1b - t->x1t) * f0 - in;
    float b0 = t->x0t + (t->x0b - t->x0t) * f1 + in, b1 = t->x1t + (t->x1b - t->x1t) * f1 - in;
    float p[8] = { DX(a0), DY(ya), DX(a1), DY(ya), DX(b1), DY(yb), DX(b0), DY(yb) };
    memcpy(pts, p, sizeof p);
}
static void rect_pts(float x0, float y0, float x1, float y1, float r, float *pts)
{
    float p[8] = { DX(x0 + r), DY(y0 + r), DX(x1 - r), DY(y0 + r), DX(x1 - r), DY(y1 - r), DX(x0 + r), DY(y1 - r) };
    memcpy(pts, p, sizeof p);
}
/* whether the pointer is on a trapezoid */
static int da_over(const Trap *t)
{
    float y = (ptr_y - da_y) / da_s, x = (ptr_x - da_x) / da_s;
    if (y < t->y0 || y > t->y1) return 0;
    float f = (y - t->y0) / (t->y1 - t->y0);
    return x >= t->x0t + (t->x0b - t->x0t) * f && x <= t->x1t + (t->x1b - t->x1t) * f;
}
/* a press on a trapezoid is one on (fx, fy) of the bottom screen */
static void da_hit(const Trap *t, int item)
{
    float pts[8];
    trap_pts(t, 0, t->y0, t->y1, pts);
    float fx, fy;
    if (item >= XI_TARGET) { fx = xt_cx(xb_cols, item - XI_TARGET); fy = xt_cy(xb_cols, item - XI_TARGET); }
    else { fx = XI_AT[item][0]; fy = XI_AT[item][1]; }
    float x0 = DX(t->x0b < t->x0t ? t->x0b : t->x0t), x1 = DX(t->x1b > t->x1t ? t->x1b : t->x1t);
    hit_add(x0, DY(t->y0), x1 - x0, (t->y1 - t->y0) * da_s, pts, 4, 1, fx, fy);
}
/* a word or an arrow of ours (usum_labels.h), its capitals cap high (design px), centred at (x, y): its edge, then itself */
static void da_word(int w, float x, float y, float cap, unsigned fill, unsigned line, float edge, float a)
{
    float k = cap * da_s / LB_CAP;              /* window px a texel */
    for (int pass = edge > 0 ? 0 : 1; pass < 2; pass++) {
        Quad *q = q_add(K_SOLID, DX(x) - LB[w].w * k / 2, DY(y) - LB[w].mid * k, LB[w].w * k, LB[w].h * k);
        if (!q) return;
        q_src(q, 0, 0, LB[w].w, LB[w].h);
        q->ext[7][0] = 1; q->ext[7][1] = (float)(LB_AX + LB[w].x); q->ext[7][2] = (float)(LB_AY + LB[w].y); q->ext[7][3] = LB_STEPS;
        q->misc[1] = pass ? 0 : edge * da_s / k;
        da_hex(q, pass ? fill : line, pass ? a : a * 0.7f);
        if (da_what) { q->col2[0] = (float)da_what; q->col2[3] = 1; }
    }
}
/* the bottom screen's rectangle (sx0, sy0)-(sx1, sy1) over the design rectangle (x0, y0)-(x1, y1), rounded by r */
static Quad *da_art(float x0, float y0, float x1, float y1, float sx0, float sy0, float sx1, float sy1, float r)
{
    Quad *q = q_add(K_ART, DX(x0), DY(y0), (x1 - x0) * da_s, (y1 - y0) * da_s);
    if (!q) return NULL;
    q_src(q, sx0, sy0, sx1, sy1);
    if (r > 0) {
        float rs = r * (sx1 - sx0) / (x1 - x0);
        float p[8] = { sx0 + rs, sy0 + rs, sx1 - rs, sy0 + rs, sx1 - rs, sy1 - rs, sx0 + rs, sy1 - rs };
        q_poly(q, 4, p);
        q->misc[1] = rs;
    }
    q->col2[0] = (float)da_what; q->col2[3] = 1;
    q->misc[2] = bot_res;                                   /* (sharp when magnified) */
    return q;
}
/* the bottom screen's pixels over a part of a trapezoid, mapped by scale k (design px a bottom px) with the bottom
   point (sx, sy) at design (x, y); column > 0: that column of the screen stretched across, its rows held in lo..hi */
static void da_window(const Trap *t, float in, float ya, float yb, float x, float y, float sx, float sy, float k,
                      float column, float lo, float hi)
{
    float pts[8], src[8];
    trap_pts(t, in, ya, yb, pts);
    Quad *q = da_shape(K_ART, pts, 4, 0, 0);
    if (!q) return;
    /* the polygon and the src rectangle in bottom-screen px */
    for (int i = 0; i < 4; i++) {
        src[2 * i] = sx + ((pts[2 * i] - da_x) / da_s - x) / k;
        src[2 * i + 1] = sy + ((pts[2 * i + 1] - da_y) / da_s - y) / k;
    }
    float ax = sx + ((q->dst[0] - da_x) / da_s - x) / k, ay = sy + ((q->dst[1] - da_y) / da_s - y) / k;
    q_src(q, ax, ay, ax + q->dst[2] / da_s / k, ay + q->dst[3] / da_s / k);
    q_poly(q, 4, src);
    q->misc[2] = bot_res;
    if (column > 0) { q->ext[0][2] = column; q->ext[1][0] = lo; q->ext[1][1] = hi; }
}

/* ---- the buttons */
typedef struct { Trap t; unsigned line, top, mid, flat, foot, word, halo; float gloss, band; } DaBtn;
static const DaBtn DA_FIGHT = { { 912, 1251, 904, 1259, 474, 530 }, 0x801a16, 0xf38e86, 0xe76862, 0xde3a32, 0xc7342d,
                                0x5e1212, 0xffe0e0, 497.5f, 520.5f };
static const DaBtn DA_ROW[3] = {
    { { 911, 1012, 904, 1019, 539, 587 }, 0x965a16, 0xf8ce86, 0xf1b767, 0xeca03a, 0xd49034, 0x5a340c, 0xffedcf, 562.5f, 578.5f },
    { { 1033, 1133, 1026, 1140, 539, 587 }, 0x163482, 0x84aff1, 0x5f90e1, 0x306cd6, 0x2b61c0, 0x12265c, 0xdce8ff, 562.5f, 578.5f },
    { { 1154, 1255, 1147, 1262, 539, 587 }, 0x1e6424, 0x95d696, 0x71c175, 0x46ac4c, 0x3f9a44, 0x14461e, 0xe0ffe0, 562.5f, 578.5f },
};
/* a glossy trapezoid as the design's buttons: its edge, a white line, the colour with a lighter top and a darker foot */
static void da_button(const DaBtn *b, int lit, float dim)
{
    const Trap *t = &b->t;
    float pts[8];
    trap_pts(t, 0, t->y0, t->y1, pts);
    if (lit) da_glow(pts, 4, 0);
    else {
        float under[8];
        for (int i = 0; i < 4; i++) { under[2 * i] = pts[2 * i] - 1.0f * da_s; under[2 * i + 1] = pts[2 * i + 1] + 1.3f * da_s; }
        da_solid(under, 4, 0, 0x0a0a10, 0.5f);
    }
    da_solid(pts, 4, 0, da_mix(b->line, 0x26262c, dim), 1);
    trap_pts(t, 3, t->y0 + 3, t->y1 - 3, pts);
    da_solid(pts, 4, 0, da_mix(0xfafafa, 0x7c7c84, dim), 1);
    trap_pts(t, 4, t->y0 + 4, t->y1 - 4, pts);
    da_solid(pts, 4, 0, da_mix(b->flat, 0x4a4a52, dim), 1);
    trap_pts(t, 4, t->y0 + 4, b->gloss, pts);
    da_grad(pts, 4, 0, da_mix(b->top, 0x5c5c64, dim), da_mix(b->mid, 0x505058, dim), 1, t->y0 + 4, b->gloss);
    trap_pts(t, 4, b->band, t->y1 - 4, pts);
    da_solid(pts, 4, 0, da_mix(b->foot, 0x3c3c44, dim), 1);
    if (da_over(t)) { trap_pts(t, 0, t->y0, t->y1, pts); da_solid(pts, 4, 0, 0xffffff, 0.14f); }
}
/* ---- the game's round buttons, each a whole circle: its ring and face from the live screen. Where the circle runs off
   the screen's foot or side, the ring runs on round (Mega's rainbow turning on) and the face is stretched to fill, its
   label brought to the middle */
typedef struct {
    float cx, cy, r, rin;           /* on the bottom screen: the centre, the radius, the face's */
    float lx0, ly0, lx1, ly1, zoom; /* a label on the face to bring to the middle, enlarged (none: zoom 0) */
    float hue;                      /* past the screen's foot the ring's colours turn on to this hue at its foot (radians) */
} RoundBtn;
static const RoundBtn RB_MEGA = { 160.0f, 224.9f, 56.4f, 45.0f, 0, 0, 0, 0, 0, 4.97f },
                      RB_SHIFT = { 39.5f, 239.4f, 36.5f, 26.0f, 18.0f, 221.5f, 61.0f, 235.5f, 1.15f, 0 },
                      RB_BACK = { 299.1f, 239.4f, 44.0f, 33.0f, 286.0f, 211.0f, 314.0f, 232.0f, 1.2f, 0 },
                      RB_CCW = { 24.4f, 214.4f, 24.1f, 0, 0, 0, 0, 0, 0, 0 },
                      RB_CW = { 74.6f, 214.4f, 24.1f, 0, 0, 0, 0, 0, 0, 0 };
static void circle_pts(float x, float y, float r, float *pts)
{
    for (int i = 0; i < 8; i++) {
        float t = (i + 0.5f) * 3.14159265f / 4;
        pts[2 * i] = DX(x) + r * da_s * 1.0824f * cosf(t); pts[2 * i + 1] = DY(y) + r * da_s * 1.0824f * sinf(t);
    }
}
static int da_over_circle(float x, float y, float r)
{
    float dx = (ptr_x - DX(x)) / da_s, dy = (ptr_y - DY(y)) / da_s;
    return dx * dx + dy * dy <= r * r;
}
/* a circle (design px) of a shape kind: a solid, a glow round it */
static Quad *da_circle(int kind, float x, float y, float r, float room)
{
    float pts[4] = { DX(x - r), DY(y - r), DX(x + r), DY(y + r) };
    Quad *q = da_shape(kind, pts, 2, 0, room);
    if (!q) return NULL;
    q->info[1] = 0;
    q->ext[5][0] = r * da_s; q->ext[5][3] = 1;
    q->ext[6][0] = q->ext[6][1] = DX(x); q->ext[6][2] = DY(y); q->ext[6][3] = r * da_s;
    return q;
}
static void da_disc(float x, float y, float r, const RoundBtn *b)
{
    float R = b->r * (r + 1.5f) / r;                        /* (a little room for the edge's smoothing) */
    Quad *q = q_add(K_DISC, DX(x) - (r + 1.5f) * da_s, DY(y) - (r + 1.5f) * da_s, 2 * (r + 1.5f) * da_s, 2 * (r + 1.5f) * da_s);
    if (!q) return;
    q_src(q, -R, -R, R, R);
    q->pad[0][0] = b->cx; q->pad[0][1] = b->cy; q->pad[0][2] = b->r; q->pad[0][3] = b->rin;
    q->pad[1][0] = 239.2f - b->cy; q->pad[1][1] = 318.8f - b->cx; q->pad[1][2] = b->hue; q->pad[1][3] = b->zoom > 0;
    q->pad[2][0] = b->lx0 - b->cx; q->pad[2][1] = b->ly0 - b->cy; q->pad[2][2] = b->lx1 - b->cx; q->pad[2][3] = b->ly1 - b->cy;
    q->ext[0][0] = b->zoom;
    q->col2[0] = (float)da_what; q->col2[3] = 1;
}
/* a round button: its shadow, the glow when the arrow is on it, the game's circle, a press on it */
static void da_round(float x, float y, float r, const RoundBtn *b, int item, int lit)
{
    Quad *q;
    if (lit) { if ((q = da_circle(K_GLOW, x, y, r, 9 * da_s))) { q->info[3] = 8 * da_s; da_hex(q, 0xe8c83c, 1);
                                                               q->col2[0] = 0xe8 / 255.0f; q->col2[1] = 0xc8 / 255.0f; q->col2[2] = 0x3c / 255.0f; q->col2[3] = 1; } }
    else if ((q = da_circle(K_SOLID, x + 0.5f, y + 1.5f, r + 0.8f, 0))) da_hex(q, 0x0a0a10, 0.45f);
    da_disc(x, y, r, b);
    if (da_over_circle(x, y, r) && (q = da_circle(K_SOLID, x, y, r, 0))) da_hex(q, 0xffffff, 0.14f);
    float pts[16];
    circle_pts(x, y, r, pts);
    hit_add(DX(x - r), DY(y - r), 2 * r * da_s, 2 * r * da_s, pts, 8, 1, XI_AT[item][0], XI_AT[item][1]);
}
/* the commands */
static void xb_draw_cmd(void)
{
    da_button(&DA_FIGHT, xb_sel == XI_FIGHT, 0);
    da_hit(&DA_FIGHT.t, XI_FIGHT);
    /* the Pokemon's picture, the whole of it, in a box at FIGHT's left */
    float pts[8];
    rect_pts(918, 477, 972, 527, 10, pts);
    da_solid(pts, 4, 10 * da_s, 0xfafafa, 1);
    rect_pts(920.3f, 479.3f, 969.7f, 524.7f, 8.5f, pts);
    da_solid(pts, 4, 8.5f * da_s, 0x2a0606, 1);
    rect_pts(922, 481, 968, 523, 7.5f, pts);
    da_solid(pts, 4, 7.5f * da_s, 0xef7a70, 1);
    rect_pts(923, 482, 967, 522, 7, pts);
    da_solid(pts, 4, 7 * da_s, 0xd9231b, 1);
    if (xb_pic[2] > 0) {
        /* (a px clear round it, at most 1.3 design px to one of its own; not below the game's oval) */
        float w = xb_pic[2] - xb_pic[0] + 2, h = xb_pic[3] - xb_pic[1] + 2;
        float k = fminf(fminf(42.0f / w, 38.0f / h), 1.3f), sw = 44 / k, sh = 40 / k;
        float cx = (xb_pic[0] + xb_pic[2]) / 2, cy = (xb_pic[1] + xb_pic[3]) / 2;
        if (cy + sh / 2 > 150) cy = 150 - sh / 2;
        da_grad(pts, 4, 7 * da_s, xb_rowbg((int)(cy - sh / 2 + 1)), xb_rowbg((int)(cy + sh / 2 - 1)), 1, 482, 522);
        da_art(923, 482, 967, 522, cx - sw / 2, cy - sh / 2, cx + sw / 2, cy + sh / 2, 7);
    }
    da_word(LB_FIGHT, 1096, 502.5f, 23.5f, DA_FIGHT.word, DA_FIGHT.halo, 1.7f, 1);
    for (int i = 0; i < 3; i++) {
        float dim = i == 0 && xb_bagdim ? 0.62f : 0;
        float cx = i == 0 ? 961.5f : i == 1 ? 1083.0f : 1204.5f;
        da_button(&DA_ROW[i], xb_sel == XI_BAG + i, dim);
        da_hit(&DA_ROW[i].t, XI_BAG + i);
        if (i == 1 && xb_back2)
            da_word(LB_BACK, cx, 563, 22, DA_ROW[i].word, DA_ROW[i].halo, 1.7f, 1);
        else
            da_word(i == 0 ? LB_BAG : i == 1 ? LB_RUN : LB_POKEMON, cx, 563.5f, i == 2 ? 14.0f : 17.0f,
                    dim > 0 ? da_mix(DA_ROW[i].word, 0x222228, 0.5f) : DA_ROW[i].word,
                    dim > 0 ? da_mix(DA_ROW[i].halo, 0x6a6a72, 0.6f) : DA_ROW[i].halo, 1.5f, 1);
    }
}
/* the back button, the game's, round (x0: 22 design px left of its middle) */
static void xb_draw_back(float x0)
{
    da_round(x0 + 22.5f, 561, 26, &RB_BACK, XI_BACK, xb_sel == XI_BACK);
}
/* the moves' cards: the design's places */
static const Trap DA_CARD[4] = {
    { 897, 1061, 890, 1068, 473, 525 }, { 1088, 1251, 1081, 1258, 473, 525 },
    { 897, 1061, 890, 1068, 534, 587 }, { 1088, 1251, 1081, 1258, 534, 587 },
};
/* a move: its outline and frame, then the game's own button through them: its name over its type and PP */
static void xb_draw_move(int i, int lit)
{
    const Trap *t = &DA_CARD[i];
    float pts[8], mid = (t->x0b + t->x1b) / 2, h = t->y1 - t->y0;
    float nx = i & 1 ? 246.5f : 70.7f, down = i < 2 ? 0 : 60;
    int left = i & 1;
    /* the move's colour, from the strip of its button beside its name */
    int c[3];
    xb_at(left ? 193 : 8, (int)(60 + down), c);
    unsigned col = (unsigned)c[0] << 16 | (unsigned)c[1] << 8 | (unsigned)c[2];
    trap_pts(t, 0, t->y0, t->y1, pts);
    if (lit) da_glow(pts, 4, 0);
    da_solid(pts, 4, 0, 0x0d0a0a, 1);
    trap_pts(t, 1, t->y0 + 1, t->y1 - 1, pts);
    da_solid(pts, 4, 0, lit ? 0xfcd140 : da_mix(col, 0x000000, 0.5f), 1);
    /* the name's band (the upper part) and the type's and PP's (the lower), the game's rows at 1.16 */
    float split = t->y0 + 24.5f * h / 52, k = 1.16f;
    float ny = (t->y0 + 3 + split) / 2, py = (split + t->y1 - 3) / 2;
    da_window(t, 3, t->y0 + 3, split + 0.1f, mid, ny, nx, 59.7f + down, k, left ? 193.0f : 8.0f, 49.5f + down, 69.2f + down);
    {
        Trap in = { mid - 66, mid + 66, mid - 66, mid + 66, t->y0, t->y1 };
        da_window(&in, 0, t->y0 + 3.5f, split - 0.5f, mid, ny, nx, 59.7f + down, k, 0, 0, 0);
    }
    da_window(t, 3, split - 0.1f, t->y1 - 3, mid, py, nx, 80.5f + down, k, left ? 234.0f : 57.0f, 72.0f + down, 91.0f + down);
    {
        Trap in = { mid - 82, mid + 82, mid - 82, mid + 82, t->y0, t->y1 };
        da_window(&in, 0, split + 0.5f, t->y1 - 5.5f, mid, py, nx, 80.5f + down, k, 0, 0, 0);    /* (above the game's button's inner rim) */
    }
    if (da_over(t)) { trap_pts(t, 0, t->y0, t->y1, pts); da_solid(pts, 4, 0, 0xffffff, 0.14f); }
}
/* the game's further buttons, round as it has them: Mega Evolution's large at the moves' left, SHIFT and the turns in
   a row with Back */
/* Mega Evolution stands next to the moves, its foot on theirs; the blue buttons move left of it */
#define MEGA_X 838.0f
#define MEGA_Y 543.0f
#define MEGA_R 44.0f
static float xb_room(void) { return xb_extras & 1 ? 97.0f : 0.0f; }
static void mega_orbits(void)
{
    float k = MEGA_R / RB_MEGA.r;
    for (int side = 0; side < 2; side++) {
        float ox = ANT_OX(side), oy = ANT_OY;
        Quad *q = da_art(MEGA_X + (ox - RB_MEGA.cx) * k, MEGA_Y + (oy - RB_MEGA.cy) * k,
                         MEGA_X + (ox + ANT_W - RB_MEGA.cx) * k, MEGA_Y + (oy + ANT_H - RB_MEGA.cy) * k,
                         ox, oy, ox + ANT_W, oy + ANT_H, 0);
        if (!q) continue;
        q->ext[7][0] = 1; q->ext[7][1] = ANT_AX + side * (ANT_W + 2) - ox; q->ext[7][2] = ANT_AY - oy; q->ext[7][3] = 8;
    }
}
static void xb_draw_extras(void)
{
    if (xb_extras & 1) {
        mega_orbits();
        if (xb_mega_on) {
            Quad *q = da_circle(K_GLOW, MEGA_X, MEGA_Y, MEGA_R, 12 * da_s);
            if (q) { q->info[3] = 11 * da_s; q->col2[0] = 0.96f; q->col2[1] = 0.45f; q->col2[2] = 0.88f; q->col2[3] = 1; }
        }
        da_round(MEGA_X, MEGA_Y, MEGA_R, &RB_MEGA, XI_MEGA, xb_sel == XI_MEGA);
    }
    float x = -xb_room();
    if (xb_extras & 2) da_round(x + 801, 561, 26.5f, &RB_SHIFT, XI_SHIFT, xb_sel == XI_SHIFT);
    if (xb_extras & 4) da_round(x + 752, 561, 23.5f, &RB_CCW, XI_CCW, xb_sel == XI_CCW);
    if (xb_extras & 8) da_round(x + 803, 561, 23.5f, &RB_CW, XI_CW, xb_sel == XI_CW);
}
/* the targets: the game's own picture of each Pokemon on its target screen (its oval, ringed when the move reaches
   it, its icon and gender, and its name on its plate), cut out of the bottom screen by their shapes, in the game's rows
   and columns. A slot is measured from its column's middle (cx) and row (cy) there; its oval's middle is 1.5 right and
   0.5 below. The oval is 38 x 21.8 each way with ends 22 across, the ring round it 41.5 x 25 with ends 25 across, and
   the name's plate runs from 50 left to 50 right of cx, 34 to 11 above cy */
typedef struct { float half, rx, ry; } TgOval;
static const TgOval TG_RING = { 16.5f, 25.0f, 25.0f }, TG_BARE = { 16.0f, 22.0f, 21.8f };
static void tg_oval_shape(Quad *q, float x0, float x1, float y, float rx, float ry)
{
    if (!q) return;
    q->info[1] = 0;
    q->ext[5][0] = rx; q->ext[5][3] = 1;
    q->ext[6][0] = x0; q->ext[6][1] = x1; q->ext[6][2] = y; q->ext[6][3] = ry;
}
/* a slot's shapes (design px, its oval's middle at (X, Y), k design px a bottom px), grown by g, of a kind */
static void tg_shapes(int kind, float X, float Y, float k, const TgOval *o, float g, float room, unsigned rgb, float a)
{
    float ex = (o->half + o->rx) * k + g, ey = o->ry * k + g;
    float bb[4] = { DX(X - ex), DY(Y - ey), DX(X + ex), DY(Y + ey) };
    Quad *q = da_shape(kind, bb, 2, 0, room);
    tg_oval_shape(q, DX(X - o->half * k), DX(X + o->half * k), DY(Y), (o->rx * k + g) * da_s, (o->ry * k + g) * da_s);
    if (q) {
        if (kind == K_GLOW) { q->info[3] = 8 * da_s; da_hex(q, rgb, a); memcpy(q->col2, q->col, sizeof q->col2); }
        else da_hex(q, rgb, a);
    }
    float pts[8];
    float px = X - 1.5f * k, py0 = Y - 34.5f * k, py1 = Y - 11.5f * k;
    rect_pts(px - 50 * k - g, py0 - g, px + 50 * k + g, py1 + g, 6 * k + g, pts);
    q = da_shape(kind, pts, 4, (6 * k + g) * da_s, room);
    if (q) {
        if (kind == K_GLOW) { q->info[3] = 8 * da_s; da_hex(q, rgb, a); memcpy(q->col2, q->col, sizeof q->col2); }
        else da_hex(q, rgb, a);
    }
}
static void tg_slot(float X, float Y, float k, int i, int ringed, int lit)
{
    float cx = xt_cx(xb_cols, i), cy = xt_cy(xb_cols, i), ox = cx + 1.5f, oy = cy + 0.5f, dim = ringed ? 0 : 0.5f;
    const TgOval *o = ringed ? &TG_RING : &TG_BARE;
    Trap t = { X - 1.5f * k - 50 * k, X - 1.5f * k + 50 * k, X - 1.5f * k - 50 * k, X - 1.5f * k + 50 * k,
               Y - 34.5f * k, Y + 25.5f * k };
    if (lit) tg_shapes(K_GLOW, X, Y, k, o, 0, 9 * da_s, 0xe8c83c, 1);
    else tg_shapes(K_SOLID, X + 1, Y + 2.5f, k, o, 0.8f, 0, 0x0a0a10, 0.35f);
    /* the oval, then the plate over it, as the game has them */
    float ex = o->half + o->rx + 1, ey = o->ry + 1;
    Quad *q = da_art(X - ex * k, Y - ey * k, X + ex * k, Y + ey * k, ox - ex, oy - ey, ox + ex, oy + ey, 0);
    tg_oval_shape(q, ox - o->half, ox + o->half, oy, o->rx, o->ry);
    if (q && dim > 0) { q->col[0] = q->col[1] = 0.2f; q->col[2] = 0.22f; q->misc[3] = dim; }
    q = da_art(X - 51.5f * k, Y - 34.5f * k, X + 48.5f * k, Y - 11.5f * k, cx - 50, cy - 34, cx + 50, cy - 11, 6 * k);
    if (q && dim > 0) { q->col[0] = q->col[1] = 0.2f; q->col[2] = 0.22f; q->misc[3] = dim; }
    if (ringed && da_over(&t)) tg_shapes(K_SOLID, X, Y, k, o, 0, 0, 0xffffff, 0.13f);
    da_hit(&t, XI_TARGET + i);
}
static void xb_draw_targets(void)
{
    float k = xb_cols == 3 ? 1.42f : 1.68f, pitch = 104 * k;
    /* the right column's plate ends at the cluster's right edge; the player's row's ring at its foot */
    float yal = 588 - 25.5f * k, yfo = yal - 64 * k;
    for (int i = 0; i < 2 * xb_cols; i++) {
        if (!(xb_cards >> i & 1)) continue;
        float X = 1258 - 48.5f * k - (xb_cols - 1 - i % xb_cols) * pitch;
        tg_slot(X, i < xb_cols ? yfo : yal, k, i, xb_ringed >> i & 1, xb_sel == XI_TARGET + i);
    }
    /* Back where the moves screen has it, unless the slots reach that far */
    float left = 1258 - 100 * k - (xb_cols - 1) * pitch;
    float bx = left - 34 < 857 ? left - 34 : 857;
    xb_draw_back(bx - 22.5f);
}
#include "usum_bag_ui.h"
#include "usum_party_ui.h"
/* a battle's question, Yes or No (a nickname for the one just caught?): the two answers as the battle buttons are, with
   nothing behind them. Their words are ours where the screen's read YES and NO (held while the question stays), else
   the screen's own, cut out */
static int yn_ours;
static float yn_box[2][4];      /* the screen's words' places */
static float ask_box[2][4];     /* and those of a question with two answers (XB_ASK) */
static const DaBtn YN_B[2] = {
    { { 874, 1264, 866, 1272, 416, 474 }, 0x1c5a1e, 0xa4f0a4, 0x78de78, 0x58d258, 0x47ad47, 0x0c3a0c, 0xe6ffe6, 440, 464 },
    { { 874, 1264, 866, 1272, 484, 542 }, 0x143c6e, 0xa8def8, 0x7ccaf2, 0x5ab2ea, 0x4e9cda, 0x0a2a4c, 0xe2f4ff, 508, 532 },
};
/* an answer's words cut from the screen (rows y0 to y1 of it) in the button's lettering, their edge first, four ways round */
static void yn_words(const float *box, float y0, float y1, float y, const DaBtn *b, float lo, float hi)
{
    float k = bag_fit(box, 1.9f, 360);
    for (int o = 0; o < 5; o++)
        bag_cut(box, y0, y1, 1069 + (o == 4 ? 0 : o & 1 ? 1.5f : -1.5f), y + (o == 4 ? 0 : o & 2 ? 1.5f : -1.5f), k, 0,
                o == 4 ? b->word : b->halo, lo, hi);
}
static void xb_draw_yesno(void)
{
    for (int i = 0; i < 2; i++) {
        const DaBtn *b = &YN_B[i];
        float y = (b->t.y0 + b->t.y1) / 2 + 0.5f;
        da_button(b, xb_sel == YN_YES + i, 0);
        bag_hit(&b->t, 160, 108 + 70 * i);
        if (yn_ours) { da_word(i ? LB_NO : LB_YES, 1069, y, 23, b->word, b->halo, 1.7f, 1); continue; }
        yn_words(yn_box[i], yn_box[i][1] - 0.75f, yn_box[i][3] + 0.75f, y, b, 0.5f, 0.3f);
    }
}
/* the same for a question with two answers: nothing of the screen but the two, in place of its grey block */
static void xb_draw_ask(void)
{
    for (int i = 0; i < 2; i++) {
        const DaBtn *b = &YN_B[i];
        da_button(b, xb_sel == YN_YES + i, 0);
        bag_hit(&b->t, 160, 109 + 60 * i);
        /* (thin strokes on light bars: taken a shade lighter; the bar's own shading at these rows is lighter still) */
        yn_words(ask_box[i], 101.5f + 60 * i, 118.0f + 60 * i, (b->t.y0 + b->t.y1) / 2 + 0.5f, b, 0.58f, 0.4f);
    }
}
/* the frame's battle screen: 1 if the program's box is held back */
#define XB_HOLD 16      /* frames one screen takes to turn into the next */
static int xb_layout(void)
{
    if (!box_on || !rb_ok || !one_screen()) { xb_state = XB_NONE; xb_known = xb_fought = 0; return 0; }
    if (xb_read_of != rb_frame) {
        xb_read_of = rb_frame;
        int s = xb_screen();
        /* Mega Evolution turned on or off: a burst of light crosses the screen for a moment. The moves stay as they were
           just before it: that copy of the screen is kept, and drawn from till it has passed */
        static unsigned burst_till;
        static int clean;           /* the last read was of the moves with the button, and its copy is kept */
        if (s == XB_NONE && clean && !burst_till) {
            int c[3];
            /* (the back button still lit, at its foot, which the burst hardly reaches: not another screen) */
            xb_at(310, 230, c);
            if (c[0] < 140 && c[1] > 150 && c[2] > 180) burst_till = rb_frame + 45;
        }
        /* (till a screen is made out again: the button held down and the burst take longer on a loaded machine) */
        if (burst_till && (rb_frame >= burst_till || s != XB_NONE)) burst_till = 0;
        clean = 0;
        if (burst_till) {
            art_slot = xb_kept;
            xb_known = rb_frame;
        } else {
            /* a move or SHIFT pressed is drawn differently for a moment: a place seen filled stays so while the moves
               are up, and SHIFT too (the rotate buttons are not held: turning takes one away) */
            static int held, shift;
            if (s == XB_CMD || s == XB_DIM || s == XB_TARGETS || rb_frame - xb_known >= XB_HOLD) held = shift = 0;
            if (s != XB_MOVES) xb_mega_quiet = 0;
            int slots = s == XB_MOVES ? (held |= xb_filled()) : 0;
            int extras = s == XB_MOVES ? xb_more() : 0;
            if (s == XB_MOVES) { if (extras & 12) shift = 0; else extras |= shift |= extras & 2; }
            xb_extras = extras;
            /* (the rings pulse, dull at times: once seen, a ring counts while the targets are up) */
            static int rings;
            if (s != XB_TARGETS) rings = 0;
            else xb_ringed = rings |= xb_ringed;
            /* the Pokemon's picture in FIGHT: taken once two reads running agree on it (it is not clear while the screen
               comes in), and while its sides only move a pixel or two it keeps the widest bounds seen, so it holds still.
               A different one is taken only once it has stayed a while (FIGHT moves as it is pressed) */
            static float was[4];
            static int ran;                 /* the reads running that agree */
            float pic[4] = { 0 };
            if (s == XB_CMD) {
                float now[4];
                xb_icon(now);
                int steady = now[2] > 0;
                for (int i = 0; i < 4; i++) steady &= fabsf(now[i] - was[i]) <= 2;
                ran = steady ? ran + 1 : 0;
                memcpy(was, now, sizeof was);
                memcpy(pic, xb_pic, sizeof pic);
                /* back from another screen: a read like the last picture is taken at once, or FIGHT showed empty */
                static float last[4];
                if (pic[2] <= 0) {
                    int alike = last[2] > 0;
                    for (int i = 0; i < 4; i++) alike &= fabsf(now[i] - last[i]) <= 3;
                    if (alike) memcpy(pic, now, sizeof pic);
                }
                if (ran) {
                    int alike = pic[2] > 0;
                    for (int i = 0; i < 4; i++) alike &= fabsf(now[i] - pic[i]) <= 3;
                    if (alike) {
                        pic[0] = fminf(pic[0], now[0]); pic[1] = fminf(pic[1], now[1]);
                        pic[2] = fmaxf(pic[2], now[2]); pic[3] = fmaxf(pic[3], now[3]);
                    } else if (pic[2] <= 0 || ran >= 8)
                        memcpy(pic, now, sizeof pic);
                }
                if (pic[2] > 0) memcpy(last, pic, sizeof last);
            } else {
                memset(was, 0, sizeof was);
                ran = 0;
            }
            if (s >= XB_POCKETS && s <= XB_USE) bag_look(s);
            else if (s == XB_PARTY) pk_look_list();
            else if (s == XB_PICK) pk_look_pick();
            else if (s > XB_PICK) pk_look_sub(s);
            if (s == XB_ASK) for (int i = 0; i < 2; i++) bag_ink(30, 100 + 60 * i, 290, 119 + 60 * i, 0, 130, ask_box[i]);
            if (s != XB_YESNO) yn_ours = 0;
            else if (!(yn_ours |= yn_reads()))
                for (int i = 0; i < 2; i++) bag_ink(60, 98 + 70 * i, 260, 119 + 70 * i, 0, 100, yn_box[i]);
            int sel = s >= XB_PARTY ? pk_selected(s) : s >= XB_POCKETS ? bag_selected(s) : xb_selected(s);
            /* (the game's cursor till ours is moved; ours is kept for each screen while they are up) */
            if (s >= XB_PICK) {
                if (!pk_keys) pk_mem[s - XB_PICK] = sel;
                else sel = pk_mem[s - XB_PICK] >= 0 ? pk_mem[s - XB_PICK] : pk_first(s);
            } else if (s != XB_NONE)
                for (int i = 0; i < 5; i++) pk_mem[i] = -1;
            /* (the Bag's two: ours too, once moved. The pockets' is kept while the Bag is open, as the game keeps its
               own, and takes the game's where ours has none yet; an item's screen starts on USE) */
            if ((s == XB_POCKETS || s == XB_USE) && !no_arrows) {
                volatile int *m = &bag_mem[s == XB_USE];
                if (!pk_keys || (*m < 0 && sel >= 0)) *m = sel;
                if (*m == BS_LAST && !bag_ui.has_last) *m = BS_POCKET;
                sel = *m >= 0 ? *m : pk_keys ? pk_first(s) : -1;
            }
            if (s == XB_CMD) bag_mem[0] = -1;
            if (s != XB_USE && s != XB_NONE) bag_mem[1] = -1;
            if (s == XB_MOVES && xb_mega) { xb_kept = art_slot; clean = 1; }
            static int ringed_said;
            if (s != xb_state || slots != xb_slots || sel != xb_sel || (s == XB_TARGETS && xb_ringed != ringed_said) || memcmp(pic, xb_pic, sizeof pic))
                lg("frame %u: battle: %s, moves %d%d%d%d, more %x, targets %d %02x/%02x, back %d, bag greyed %d, picture %.0f-%.0f %.0f-%.0f, the arrow on %d",
                   rb_frame, XB_NAME[s], slots & 1, slots >> 1 & 1, slots >> 2 & 1, slots >> 3 & 1, extras,
                   s == XB_TARGETS ? xb_cols : 0, s == XB_TARGETS ? xb_cards : 0, s == XB_TARGETS ? xb_ringed : 0,
                   s == XB_CMD && xb_back2, s == XB_CMD && xb_bagdim, pic[0], pic[2], pic[1], pic[3], sel);
            static unsigned bag_said;
            unsigned bag_now = s < XB_POCKETS || s > XB_USE ? 0 : 1u + bag_ui.pocket + 4 * bag_ui.pills + 256u * (bag_ui.item + 1024 * bag_ui.items[0]);
            if (bag_now != bag_said && bag_now)
                lg("frame %u: Bag: pocket %d, places %02x, items %d %d %d %d %d %d, item %d", rb_frame, bag_ui.pocket, bag_ui.pills,
                   bag_ui.items[0], bag_ui.items[1], bag_ui.items[2], bag_ui.items[3], bag_ui.items[4], bag_ui.items[5], bag_ui.item);
            bag_said = bag_now;
            if (s >= XB_PARTY) pk_say(s);
            xb_state = s; xb_slots = slots; xb_sel = sel; memcpy(xb_pic, pic, sizeof pic); ringed_said = xb_ringed;
            if (s == XB_CMD || s == XB_MOVES || s == XB_TARGETS) xb_fought = 1;
            /* (not for the black between the X menu and Save or the Bag: the next screen shows as soon as it is lit) */
            /* (nor for the commands blurred: what follows them, the Bag or the party, shows no later for it) */
            if (s != XB_NONE && !xb_blurred && !(xy_closed && frame - xy_closed < 150 && rb_black())) xb_known = rb_frame;
        }
    }
    if (art_slot < 0) return 0;
    if (xb_state == XB_NONE) {
        /* (changing from one of these screens to another, the box stays back a moment) */
        if (xb_known && rb_frame - xb_known < XB_HOLD) return 1;
        if (xb_fought && rb_backing(0)) { box_blank = frame; return 1; }   /* (blank, as behind an evolution: nothing) */
        /* the Bag or the party in a battle: the program's box, drawn by us from the copy that was read. Left to the
           program it was a frame or two ahead of what had been read, and the commands blurred flashed by in it */
        Quad *q = xb_fought ? q_add(K_ART, box[0], box[1], box[2], box[3]) : NULL;
        if (!q) return 0;
        q_src(q, 0, 0, 320, 240);
        q->misc[2] = bot_res;
        return 1;
    }
    if (xb_state == XB_DIM) return 1;
    {
        const float s0 = box[2] / 404.0f, right = box[0] + box[2] + 12 * s0, foot = box[1] + box[3] + 5 * s0;
        da_s = s0 * ui_scale;
        da_x = right - 1280 * da_s;
        da_y = foot - 587 * da_s;
        /* (a question sits over the text box asking it, wherever the program has put its own box) */
        if (xb_state == XB_YESNO || xb_state == XB_ASK) da_y = top_rect[1] + 0.752f * top_rect[3] - 542 * da_s;
        static float at[3];         /* (the program moves its box up and down with the battle) */
        if (fabsf(da_x - at[0]) + fabsf(da_y - at[1]) + 100 * fabsf(da_s - at[2]) > 1) {
            lg("frame %u: battle buttons at %.0f,%.0f x%.3f", rb_frame, da_x, da_y, da_s);
            at[0] = da_x; at[1] = da_y; at[2] = da_s;
        }
    }
    da_what = xb_state == XB_CMD ? 1 : xb_state == XB_MOVES ? 2 : xb_state == XB_TARGETS ? 3
            : xb_state == XB_POCKETS ? 5 : xb_state == XB_LIST ? 6 : xb_state == XB_USE ? 7
            : xb_state >= XB_PARTY ? 10 + xb_state - XB_PARTY : xb_state == XB_ASK ? 9 : 8;
    if (xb_state == XB_CMD) xb_draw_cmd();
    else if (xb_state == XB_POCKETS) { bag_draw_pockets(); pk_grab = !no_arrows; }
    else if (xb_state == XB_LIST) bag_draw_list();
    else if (xb_state == XB_USE) { bag_draw_use(); pk_grab = !no_arrows; }
    else if (xb_state == XB_YESNO) xb_draw_yesno();
    else if (xb_state == XB_ASK) xb_draw_ask();
    else if (xb_state == XB_PARTY) pk_draw_list();
    else if (xb_state >= XB_PICK) { pk_draw_sub(xb_state); pk_grab = 1; }
    else if (xb_state == XB_MOVES) {
        for (int i = 0; i < 4; i++) {
            if (xb_slots >> i & 1) { xb_draw_move(i, xb_sel == XI_MOVE + i); da_hit(&DA_CARD[i], XI_MOVE + i); }
            else { float pts[8]; trap_pts(&DA_CARD[i], 0, DA_CARD[i].y0, DA_CARD[i].y1, pts); da_solid(pts, 4, 0, 0x101014, 0.4f); }
        }
        xb_draw_extras();
        xb_draw_back(834 - xb_room());
    } else
        xb_draw_targets();
    da_what = 0;
    return 1;
}

/* X Legacy and Y Legacy, their X menu up: every so often the program draws the top screen without the menu's layout for a few
   frames: the whole picture, with the game's own bar along the bottom (which the layout cuts off) and none of the
   menu's pieces. Shown like that, the picture jumps and the bar blinks. So while the game's picture still has the
   bar (a few of its points are read back each frame), those frames are drawn as the laid-out ones are, and the
   options stay up. The bar gone from the picture (the menu closed) ends it. */
#define BAR_N 7

static unsigned bar_since;                  /* when armed */
static unsigned bar_drawn;                  /* the last frame the top screen was drawn over as laid out */
static void bar_laid(const int *area, const int *screen, const float *window)
{
    /* (only the picture itself: not the thin strips drawn with it) */
    if (screen[0] <= 0 || screen[1] <= 0 || window[2] < screen[0] / 2.0f || window[3] < screen[1] / 2.0f) return;
    memcpy(bar_lo.area, area, sizeof bar_lo.area);
    memcpy(bar_lo.screen, screen, sizeof bar_lo.screen);
    memcpy(bar_lo.window, window, sizeof bar_lo.window);
    bar_lo.ok = 1; bar_lo.at = frame;
    if (!bar_on && xy_n && frame - xy_drawn_frame <= 4) { bar_on = 1; bar_seen = 0; bar_since = frame; }
}
/* a draw of the top screen without the layout: 1 if it is to be drawn as the laid-out ones are, into out[] (its
   area, counted from the picture's bottom; the screen and the part of it shown are counted from the top) */
static int bar_raw(const int *area, const int *screen, int *out)
{
    static unsigned told;
    /* the menu only just opened, laid out a moment ago: still sliding in, so the bar may not be read yet */
    int opening = xn_since && xy_n && frame - xn_since < 45 && frame - bar_lo.at <= 6;
    if (fix_off || !bar_lo.ok || (!opening && !(bar_on && bar_seen))) return 0;
    if (memcmp(area, bar_lo.area, sizeof bar_lo.area) || memcmp(screen, bar_lo.screen, sizeof bar_lo.screen)) return 0;
    const float *w = bar_lo.window;
    out[2] = (int)lrintf((float)area[2] * screen[0] / w[2]);
    out[3] = (int)lrintf((float)area[3] * screen[1] / w[3]);
    out[0] = (int)lrintf(area[0] - w[0] / screen[0] * out[2]);
    out[1] = (int)lrintf(area[1] + area[3] + w[1] / screen[1] * out[3] - out[3]);
    if (frame - told > 60) { told = frame; lg("frame %u: the top screen without the menu's layout, drawn as laid out", frame); }
    xy_drawn_frame = frame;    /* the options stay up too */
    bar_drawn = frame;
    return 1;
}
/* the points read: six in the bar's dark blue along the bottom, then one in its white arrow (parts of the screen) */
static void bar_quads(Quad *q, const int *screen, int upright)
{
    static const float at[BAR_N][2] = { { 0.05f, 0.983f }, { 0.21f, 0.983f }, { 0.35f, 0.983f }, { 0.65f, 0.983f },
                                        { 0.79f, 0.983f }, { 0.95f, 0.983f }, { 0.5f, 0.95f } };
    float sw = (float)screen[0], sh = (float)screen[1], z = (float)screen[2], off = (float)screen[3];
    for (int i = 0; i < BAR_N; i++) {
        memset(&q[i], 0, sizeof q[i]);
        float x = floorf(at[i][0] * sw) + 0.5f, y = floorf(at[i][1] * sh) + 0.5f;
        q[i].info[0] = K_COPY; q[i].info[2] = 1;
        q[i].dst[0] = (float)i; q[i].dst[2] = 1; q[i].dst[3] = 1;
        q[i].src[0] = q[i].src[2] = x; q[i].src[1] = q[i].src[3] = y;
        q[i].win[0] = BAR_N; q[i].win[1] = 1;
        if (upright) { q[i].uvm[0][0] = 1 / sw; q[i].uvm[1][1] = 1 / sh; }
        else {   /* the program's texture holds the 3DS's turned picture */
            q[i].uvm[0][1] = -1 / sh; q[i].uvm[0][2] = 1;
            q[i].uvm[1][0] = -1 / z; q[i].uvm[1][2] = (z - off) / z;
        }
    }
}
/* what was read (BAR_N pixels, RGBA) at frame `at` */
static void bar_read(const unsigned char *px, unsigned at)
{
    if (!bar_on || at < bar_since) return;
    int navy = 0;
    for (int i = 0; i < BAR_N - 1; i++) {
        const unsigned char *c = px + 4 * i;
        navy += c[2] > 40 && c[2] > c[0] + 25 && c[0] < 70 && c[1] < 90;
    }
    const unsigned char *a = px + 4 * (BAR_N - 1);
    if (navy >= 5 && a[0] > 170 && a[1] > 170 && a[2] > 170) { bar_seen = 1; return; }
    if (!bar_seen && frame - bar_since <= 45) return;   /* still sliding in */
    if (bar_seen) lg("frame %u: the game's menu bar is gone", frame);
    bar_on = bar_seen = 0;
}

/* ============================================================= the in-between frames' text
 * With frame interpolation on, the program shows between two of the game's pictures one made by drawing the last
 * one's shapes again, moved. The letters of a line typing out are not the same shapes from one picture to the next, so
 * in such a frame they land in the wrong places. So there, parts of the newest picture, which the program has just
 * saved away (to work its next in-between frame from) and shows next, are drawn over it: whatever stands still, so
 * that any box's words come from it, and a message box even when the picture moves about it. The rest stays the
 * in-between one. Both are told from the saved picture a look behind, without making the program wait: a grid over
 * the whole of it against the look before for what stands still; rows one colour from side to side for the talk box
 * and the signs' (as msg_fs); and for the battle's, the thin bright arc along its top. */
#define HW_COLS 12                       /* seven about the middle (the talk and signs' boxes keep the 3DS's width), five across */
#define HW_R0 174                        /* the first row read for the boxes, of the 3DS's 240, and how many */
#define HW_ROWS 57
#define HW_BOXW (3 * HW_COLS)            /* (the picture read: the boxes' columns, one of ours in the middle of every three */
#define HW_GW 8                          /*  and to their right the grid: the screen's tiles across and down, ... */
#define HW_GH 12
#define HW_GSX 6                         /*  ... and the points across and down each) */
#define HW_GSY 4
#define HW_SX (HW_BOXW + HW_GW * HW_GSX)  /*  and to their right the whole screen again, finer down, for boxes anywhere: */
#define HW_SW 24                         /*  points across, and down (every 2 rows of the 3DS's) */
#define HW_SH 120
#define HW_W (HW_SX + HW_SW)
#define HW_H HW_SH                       /* (its height: the tallest part's) */
#define HW_QUADS (HW_COLS + 2)
#define HW_TILES (HW_GW * HW_GH)
#define HW_STILL (HW_GSX * HW_GSY / 3)   /* a tile stands still when no more of its points than this changed: typing changes few */
#define HW_TOP 7                         /* the first row of tiles drawn over (text comes low down; above, small movers stay smooth) */
#define HW_RUN 9                         /* a row of a box found anywhere: one colour over this many of HW_SW points */
#define HW_ROWS_MIN 8                    /*  ... of at least this many such rows, */
#define HW_FULL 6                        /*  this many of them from one side of it to the other, */
#define HW_FEW 3                         /*  or only this many when three in four have its colour at both ends */
#define HW_BOXES 4
#define HW_PARTS (2 + HW_BOXES + HW_TILES / 2)   /* what is drawn over, at most: the boxes' parts, and the still tiles joined up */
#define HW_HOLD 3                        /* a box seen stays drawn over for this many looks that miss it */
static int hw_talk, hw_sign, hw_band, hw_band_top = 240;
static unsigned char hw_still[HW_TILES];    /* each tile: whether it stands still and is drawn over */
static int hw_box[HW_BOXES][4], hw_nbox, hw_box_hold;   /* boxes found anywhere: x0, y0, x1, y1 in HW_SW by HW_SH */
static unsigned hw_seen;                                 /* the frame the boxes were last looked for */
static unsigned hw_boxed;                                /* the frame the touch screen was last in a box on the top one */
static void hw_quads(Quad *q, const int *screen, int upright)
{
    static const float across[5] = { 0.08f, 0.29f, 0.5f, 0.71f, 0.92f };
    float sw = (float)screen[0], sh = (float)screen[1], z = (float)screen[2], off = (float)screen[3], k = sh / 240;
    memset(q, 0, HW_QUADS * sizeof *q);
    for (int c = 0; c < HW_COLS; c++) {
        float x = floorf(c < 7 ? sw / 2 + (float)(c - 3) * 50 * k : across[c - 7] * sw) + 0.5f;
        q[c].dst[0] = (float)(3 * c + 1); q[c].dst[2] = 1; q[c].dst[3] = HW_ROWS;
        q[c].src[0] = q[c].src[2] = x; q[c].src[1] = HW_R0 * k; q[c].src[3] = (HW_R0 + HW_ROWS) * k;
    }
    Quad *g = &q[HW_COLS];      /* the grid: the whole screen, a point from each piece */
    g->dst[0] = HW_BOXW; g->dst[2] = HW_GW * HW_GSX; g->dst[3] = HW_GH * HW_GSY;
    g->src[2] = sw; g->src[3] = sh;
    Quad *f = &q[HW_COLS + 1];  /* and again, finer */
    *f = *g;
    f->dst[0] = HW_SX; f->dst[2] = HW_SW; f->dst[3] = HW_SH;
    for (int c = 0; c < HW_QUADS; c++) {
        q[c].info[0] = K_COPY; q[c].info[2] = 1;
        q[c].win[0] = HW_W; q[c].win[1] = HW_H;
        if (upright) { q[c].uvm[0][0] = 1 / sw; q[c].uvm[1][1] = 1 / sh; }
        else {
            q[c].uvm[0][1] = -1 / sh; q[c].uvm[0][2] = 1;
            q[c].uvm[1][0] = -1 / z; q[c].uvm[1][2] = (z - off) / z;
        }
    }
}
static float hw_lum(const unsigned char *p) { return (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255; }
/* the grid against the look before: a tile where few points changed stands still and is drawn over. Walking and the
   camera change a little of nearly everything: when more than a quarter of the tiles have changes the in-between
   picture is left as it is, to stay smooth and in one piece, and only the known boxes are drawn over */
static void hw_stills(const unsigned char *px)
{
    static float was[HW_GH * HW_GSY][HW_GW * HW_GSX];
    int moved[HW_TILES] = { 0 }, touched = 0;
    for (int y = 0; y < HW_GH * HW_GSY; y++)
        for (int x = 0; x < HW_GW * HW_GSX; x++) {
            float v = hw_lum(px + 4 * (y * HW_W + HW_BOXW + x));
            moved[y / HW_GSY * HW_GW + x / HW_GSX] += fabsf(v - was[y][x]) > 0.06f;
            was[y][x] = v;
        }
    for (int t = 0; t < HW_TILES; t++) touched += moved[t] >= 2;
    for (int t = 0; t < HW_TILES; t++) hw_still[t] = touched <= HW_TILES / 4 && moved[t] <= HW_STILL;
}
static int hw_near(const unsigned char *a, const unsigned char *b, int d) { return abs(a[0] - b[0]) <= d && abs(a[1] - b[1]) <= d && abs(a[2] - b[2]) <= d; }
/* the same box: one colour, or the same shaded (a box's edge is its fill darkened) */
static int hw_shade(const unsigned char *a, const unsigned char *b)
{
    int ma = a[0] > a[1] ? a[0] : a[1], mb = b[0] > b[1] ? b[0] : b[1];
    ma = ma > a[2] ? ma : a[2]; mb = mb > b[2] ? mb : b[2];
    for (int i = 0; i < 3; i++) if (abs(a[i] * mb - b[i] * ma) * 10 > ma * mb) return 0;
    return 1;
}
/* boxes anywhere on the screen (a friend's coloured balloon at the top, an NPC's at either end), which the camera may
   move under: rows one colour, not near black, over a long stretch, close together and close in colour, stacked as
   tall as a message box. A box's rows above and below its words run from side to side of it. A floor or a battle's
   ground that happens to be flat does not end in the same places row after row; taken for a box it would tear when
   drawn over. A box with thin margins has few rows from side to side, but its words still leave both ends of a row in
   its colour. (Where they do not, as on a short second line in a narrow margin, the rows from side to side decide) */
static void hw_boxes(const unsigned char *px)
{
    int box[HW_BOXES][4], n = 0, x0 = 0, x1 = 0, y0 = -1, y1 = 0;
    int ys[HW_SH], from[HW_SH], to[HW_SH], nr = 0;  /* the box so far: its rows, and where their stretches start and end */
    const unsigned char *rgb = NULL;
    for (int y = 0; y <= HW_SH; y++) {
        const unsigned char *row = y < HW_SH ? px + 4 * (y * HW_W + HW_SX) : NULL;
        int run = 0, at = 0;
        for (int i = 0, j; row && i < HW_SW; i = j) {
            for (j = i + 1; j < HW_SW && hw_near(row + 4 * j, row + 4 * i, 3); j++) ;
            if (j - i > run) run = j - i, at = i;
        }
        int is = run >= HW_RUN && hw_lum(row + 4 * at) > 0.12f;
        /* the box so far ends after 44 rows of the 3DS without one (two lines of words lie between its rows), or at a
           row of another colour or another place */
        if (y0 >= 0 && (y == HW_SH || y - y1 > 22 || (is && (!hw_shade(row + 4 * at, rgb) || at >= x1 || at + run <= x0)))) {
            int full = 0, ends = 0;
            for (int r = 0; r < nr; r++) {
                const unsigned char *line = px + 4 * (ys[r] * HW_W + HW_SX), *c = line + 4 * from[r];
                full += from[r] <= x0 + 1 && to[r] >= x1 - 1;
                ends += (hw_near(line + 4 * x0, c, 3) || hw_near(line + 4 * (x0 + 1), c, 3)) &&
                        (hw_near(line + 4 * (x1 - 1), c, 3) || hw_near(line + 4 * (x1 - 2), c, 3));
            }
            if (y1 - y0 >= 12 && y1 - y0 <= 45 && nr >= HW_ROWS_MIN && (full >= HW_FULL || (full >= HW_FEW && ends * 4 >= nr * 3)) && n < HW_BOXES) {
                box[n][0] = x0; box[n][1] = y0; box[n][2] = x1; box[n][3] = y1; n++;
            }
            y0 = -1;
        }
        if (!is) continue;
        if (y0 < 0) { y0 = y; x0 = at; x1 = at + run; nr = 0; }
        ys[nr] = y; from[nr] = at; to[nr] = at + run; nr++;
        if (at < x0) x0 = at;
        if (at + run > x1) x1 = at + run;
        y1 = y + 1; rgb = row + 4 * at;
    }
    if (n) { memcpy(hw_box, box, sizeof box); hw_nbox = n; hw_box_hold = HW_HOLD; }
    else if (hw_box_hold && !--hw_box_hold) hw_nbox = 0;
}
/* what was read (HW_W x HW_H pixels, RGBA, row 0 the topmost): what stands still, and which boxes are up */
static void hw_decide(const unsigned char *px)
{
    hw_stills(px);
    /* (no boxes anywhere in a battle, where the touch screen is in a box on the top one: its words all come in the band,
       and its flat ground passes for a box as the camera moves. Nor for a few frames after, as the box may skip one) */
    if (hw_boxed && frame - hw_boxed < 8) hw_nbox = hw_box_hold = 0;
    else hw_boxes(px);
    hw_seen = frame;
    float l[HW_COLS][HW_ROWS], mean[HW_ROWS];
    int flat[HW_ROWS];
    for (int c = 0; c < HW_COLS; c++)
        for (int r = 0; r < HW_ROWS; r++) {
            l[c][r] = hw_lum(px + 4 * (r * HW_W + 3 * c + 1));
        }
    for (int r = 0; r < HW_ROWS; r++) {
        float lo = 1, hi = 0, sum = 0;
        for (int c = 0; c < 7; c++) { lo = fminf(lo, l[c][r]); hi = fmaxf(hi, l[c][r]); sum += l[c][r]; }
        mean[r] = sum / 7; flat[r] = hi - lo <= 0.07f;
    }
#define AT(row) ((row) - HW_R0)
    int talk = flat[AT(178)] && flat[AT(182)] && flat[AT(223)] && flat[AT(227)] && mean[AT(182)] > 0.6f && mean[AT(223)] > 0.6f
        && mean[AT(182)] - mean[AT(178)] > 0.08f && mean[AT(223)] - mean[AT(227)] > 0.08f;
    static const int up[4][3] = { { 183, 186, 189 }, { 188, 191, 194 }, { 198, 201, 204 }, { 208, 211, 214 } };
    int sign = 0;
    for (int i = 0; i < 4; i++) {
        int a = AT(up[i][0]), b = AT(up[i][1]), d = AT(up[i][2]);
        sign |= flat[a] && flat[b] && flat[d] && mean[b] > 0.6f && mean[d] > 0.6f && mean[b] - mean[a] > 0.06f;
    }
    /* the battle's: a thin bright line across, an arc lowest in the middle. Its words go below, from row 200. The scene
       shows through under it, so one of the five points may have something bright behind it. The band with the commands'
       question sits lower, at row 210 in the middle where a message's is at 193: looked for in a battle only */
    static const int arc[5] = { -5, -2, 0, -2, -5 };   /* each point's row against the middle's */
    int band = 0, top = 240;   /* (four of them, at least, on one arc: a level line is not) */
    for (int low = 0; low < 2 && !band; low++) {
        if (low && !(hw_boxed && frame - hw_boxed < 8)) break;
        int mid[5], n = 0;
        top = 240;
        for (int i = 0; i < 5; i++) {
            const float *col = l[7 + i];
            int lo = AT(low ? 200 : 183), at = lo;
            for (int r = lo; r <= lo + 14; r++) if (col[r] > col[at]) at = r;
            if (col[at] > 0.7f && col[at] - col[at - 3] > 0.15f && col[at] - col[at + 3] > 0.2f) {
                int m = at + HW_R0 - arc[i], k = n++;
                for (; k && mid[k - 1] > m; k--) mid[k] = mid[k - 1];
                mid[k] = m;
                if (at + HW_R0 < top) top = at + HW_R0;
            }
        }
        for (int k = 0; k + 3 < n; k++) band |= mid[k + 3] - mid[k] <= 2;
    }
#undef AT
    if (talk) hw_talk = HW_HOLD; else if (hw_talk) hw_talk--;
    if (sign) hw_sign = HW_HOLD; else if (hw_sign) hw_sign--;
    if (band) { hw_band = HW_HOLD; hw_band_top = top; } else if (hw_band) hw_band--;
}
static int hw_at_clock(void)
{
    if (!xy_legacy || fix_off || frame - hw_seen > 30) return 0;
    for (int i = 0; i < hw_nbox; i++) if (hw_box[i][0] <= 1 && hw_box[i][3] >= HW_SH - 3) return 1;
    return 0;
}
/* the parts of the top screen to draw again, in its own pixels (x0, y0, x1, y1; screen: its width and height) */
static int hw_parts(const int *screen, float part[HW_PARTS][4])
{
    float sw = (float)screen[0], sh = (float)screen[1], k = sh / 240;
    int n = 0;
#define PART(x0, y0, x1, y1) (part[n][0] = (x0), part[n][1] = (y0), part[n][2] = (x1), part[n][3] = (y1), n++)
    if (hw_talk || hw_sign) PART(0, (hw_talk ? 168 : 174) * k, sw, sh);   /* (side to side: some boxes' ends reach further) */
    if (hw_band) PART(0, (float)(hw_band_top - 4) * k, sw, sh);
    for (int i = 0; i < hw_nbox; i++)   /* (a little past the fill found, for the box's shaded and outlined edges) */
        PART(fmaxf(hw_box[i][0] * sw / HW_SW - 24 * k, 0), fmaxf(hw_box[i][1] * sh / HW_SH - 6 * k, 0),
             fminf(hw_box[i][2] * sw / HW_SW + 24 * k, sw), fminf(hw_box[i][3] * sh / HW_SH + 6 * k, sh));
    /* the still tiles: each run across a row, joined to the same run of the row above */
    int first = n;
    for (int j = HW_TOP; j < HW_GH; j++)
        for (int i = 0; i < HW_GW; i++) {
            if (!hw_still[j * HW_GW + i]) continue;
            int end = i;
            while (end < HW_GW && hw_still[j * HW_GW + end]) end++;
            float x0 = i * sw / HW_GW, x1 = end * sw / HW_GW, y0 = j * sh / HW_GH, y1 = (j + 1) * sh / HW_GH;
            int m = first;
            while (m < n && !(part[m][0] == x0 && part[m][2] == x1 && part[m][3] == y0)) m++;
            if (m < n) part[m][3] = y1; else PART(x0, y0, x1, y1);
            i = end - 1;
        }
#undef PART
    return n;
}
/* such a part where the screen's draw puts it: area (x, y, w, h, from the bottom) shows the screen, or the part of it
   given by window; 0 if none of the part is shown */
static int hw_place(const float *part, const int *area, const float *window, const int *screen, int *out)
{
    float ox = 0, oy = 0, sx = (float)screen[0], sy = (float)screen[1];
    if (window && window[2] > 0.5f) { ox = window[0]; oy = window[1]; sx = window[2]; sy = window[3]; }
    if (sx < 1 || sy < 1) return 0;
    float x0 = area[0] + (part[0] - ox) * area[2] / sx, x1 = area[0] + (part[2] - ox) * area[2] / sx;
    float y0 = area[1] + area[3] - (part[3] - oy) * area[3] / sy, y1 = area[1] + area[3] - (part[1] - oy) * area[3] / sy;
    x0 = fmaxf(x0, (float)area[0]); x1 = fminf(x1, (float)(area[0] + area[2]));
    y0 = fmaxf(y0, (float)area[1]); y1 = fminf(y1, (float)(area[1] + area[3]));
    out[0] = (int)floorf(x0); out[1] = (int)floorf(y0);
    out[2] = (int)ceilf(x1) - out[0]; out[3] = (int)ceilf(y1) - out[1];
    return x1 > x0 && y1 > y0;
}
static int hw_told;
static void hw_tell(const char *api)
{
    if (!hw_told++) lg("frame %u: %s: parts of the next picture drawn over an in-between frame", frame, api);
}

/* ==================================================== X Legacy and Y Legacy's party screen, with the program's "Menu layouts" on
 * The program lays the party screen out in pieces of the bottom screen: the six slots and three buttons, or, once a
 * Pokemon is picked, its choices (SUMMARY, USE A MOVE, RESTORE, ITEM, SWITCH, BACK) at the right and the question at the
 * bottom left. From the read-back we put right what goes wrong there:
 *  - USE A MOVE opens a list of field moves that none of the pieces show, so Fly could not be seen: drawn beside the
 *    choices, at their size. No piece covers it, so a press on a move cannot reach the game as a touch: the game's cursor
 *    is taken to it and A pressed, with the keyboard as the program reads it (SDL_GetKeyboardState).
 *  - ITEM's rows 0 and 1 are empty, and drawn as blank boxes: held back.
 *  - the slot and button pieces cut messages in two ("You can't use that here", "Move to where?"): drawn whole.
 *  - a screen opened from the party screen, such as the Bag (RESTORE), is laid out as if it were the party screen, its
 *    pieces scrambled, or as choices with empty rows showing bits of the Bag: the pieces are held back and the whole
 *    bottom screen drawn instead. The program puts a press on a slot piece at the middle of that piece, wherever on it
 *    the press was (a click on one item could pick another), so no press on this view is passed on: the game's cursor
 *    is taken with the keys to what was pressed (an item, a pocket's tab, a popup's button) and A pressed.
 *  - with the processor busy, the program now and then lays the choices out as the party screen for a few frames: those
 *    pieces are held back and the choices drawn as they were. */
#define ML_MAX 4                        /* a Pokemon's moves */
#define SC_A 27                         /* the keyboard's A, B and arrows (SDL scancodes: X, Z, the arrow keys) */
#define SC_B 29
#define SC_UP 82
#define SC_DOWN 81
#define SC_LEFT 80
#define SC_RIGHT 79
enum { PS_NONE, PS_PARTY, PS_CHOICES, PS_OTHER };   /* what the read-back shows, on a screen laid out as the party's */
/* the party screen's pieces: the six slots (left and right, row by row), then the back, item and party buttons */
static const float PS_SRC[9][4] = { { 0, 5, 160, 66 }, { 163, 20, 155, 55 }, { 2, 74, 156, 57 }, { 163, 83, 155, 56 }, { 2, 138, 156, 57 },
                                    { 163, 147, 155, 56 }, { 282.5f, 211, 25.5f, 27 }, { 82.5f, 212.5f, 55, 25.5f }, { 12.5f, 212.5f, 56, 25.5f } };
static const float CHOICES_BG[3] = { 32 / 255.0f, 73 / 255.0f, 41 / 255.0f };   /* behind the choices */
static const float PARTY_BG[3] = { 62 / 255.0f, 120 / 255.0f, 98 / 255.0f };    /* behind the party's slots */
/* and under the choices on the console: that, and the slots, 0.59 of the way to white */
#define PS_WASH 0.59f
#define WASHED(c) (((c) * (1 - PS_WASH) + 255 * PS_WASH) / 255.0f)
static const float WASHED_BG[3] = { WASHED(62), WASHED(120), WASHED(98) };
#define PS_BG_X 160                     /* a point of the party screen that is its background, whatever is on it */
#define PS_BG_Y 200
static int ps_black;                    /* it went black, and no party screen or choices have been told since */
static int ps_screen;                   /* PS_..., from the last read-back that could tell */
static int ps_msg_top, ps_msg_low;      /* a message box at the top, or over the buttons */
static int ps_odd;                      /* one read-back has shown another screen */
static unsigned ps_since, ps_seen;      /* the party screen or its choices: up since, and last drawn by the program */
static unsigned ps_read_of;
static float ps_slot[2][4], ps_back[4]; /* where the program puts the first two slots and the back button */
static Pc col_pcs[16];                  /* the choices' pieces, as the program last drew them */
static int col_npcs;
static float col_map[4];                /* bottom-screen px to window px from the top: x * [0] + [2], y * [1] + [3] */
static int col_blank;                   /* bit k: row k of the choices is empty, its pieces held back */
static int ml_n, ml_cur;                /* the moves listed (0: not open), and the one the game's cursor is on (-1: none) */
static struct { int n; float r[ML_MAX][4]; } ml_pub;    /* the listed moves, window px, for presses (under lay_cs) */
static int ps_whole;                    /* the whole bottom screen is drawn in the pieces' place */
static int ps_wide;                     /* and full width, where the pieces were: the seam round them stays */
/* the one-screen layout as last seen: where the top screen and the box went, and the window it was for */
static float one_top[4], one_box[4], one_win[2];
/* the move to forget, for presses (under lay_cs): the box the list is in, and the program's pieces of it */
static struct { int on, n; float box[4]; Pc pc[MAXPC]; } fg_pub;
static int fg_down;                     /* a press that began on that box is still down */
/* the top screen's picture this frame, as forget_draw samples it: its size in the screen's points */
static int top_src_ok;
static int ps_forget;                   /* the move to forget is being drawn (see move_list) */
static float top_sw, top_sh, top_uvm[2][4];
static void top_src(int ok, const int *screen, int upright)
{
    top_src_ok = ok && screen[1] > 0 && screen[2] > 0 && screen[0] * 2 > screen[1] * 3;   /* (not the bottom screen's) */
    if (!top_src_ok) return;
    float sw = (float)screen[0], sh = (float)screen[1], z = (float)screen[2], off = (float)screen[3];
    top_sw = sw; top_sh = sh;
    memset(top_uvm, 0, sizeof top_uvm);
    if (upright) { top_uvm[0][0] = 1 / sw; top_uvm[1][1] = 1 / sh; }
    else { top_uvm[0][1] = -1 / sh; top_uvm[0][2] = 1; top_uvm[1][0] = -1 / z; top_uvm[1][2] = (z - off) / z; }
}
static void one_seen(void)
{
    if (!one_screen()) return;
    hw_boxed = frame;
    memcpy(one_top, top_rect, sizeof one_top); memcpy(one_box, box, sizeof one_box);
    one_win[0] = win_w; one_win[1] = win_h;
}
static int col_mine, slots_mine;        /* we draw the choices' buttons, the party's slots (cut to their outlines) */
static int col_junk;                    /* some row of the choices column has no button */
/* a press the program would put elsewhere is carried out with the keys: the game's cursor is taken to what was
   pressed, one key at a time, then A */
enum { T_NONE, T_MOVE, T_BTN, T_ROW, T_TAB, T_KEY };
static int tg_kind, tg_want, tg_new;    /* what was pressed, which one (T_KEY: the scancode), not yet started */
static int tg_way;                      /* T_ROW: up or down from the cursor, as the row was when pressed */
static volatile int scroll_want;        /* the Bag's list: rows still to move the cursor, down if positive (a drag, the wheel) */
static unsigned tg_hold = 4;            /* frames our key stays down (longer for those rows: nothing sees if one is missed) */
static unsigned tg_pressed, tg_at;      /* when it was pressed, and when a key of ours last went down or up */
static volatile int tg_key;             /* the scancode we hold down (0: none) */
static unsigned short tg_sig[13][134];  /* the name on the item row pressed */
static int bag_tab = -1, bag_rows, bag_cur = -1;   /* the Bag's list: the pocket shown (-1: not the list), the rows
                                                      with an item, the row the cursor is on */
static int btn_rows, btn_cur = -1;      /* the column's buttons (choices, popups): the rows with one, the cursor's */
static int btn_dy;                      /* how far below the choices' rows they are (a question's YES and NO: 10) */
static unsigned again_at;               /* when we last drew the choices in the program's place */
static struct { int on, bag, rows, btns, msg, dy, qty, wide; float r[4], right; } cl_pub;   /* presses to carry out with the keys: where
                                           the bottom screen's 320 x 240 is, and what is on it (under lay_cs) */

/* a piece of the choices column: its row (0 SUMMARY ... 5 BACK), or -1 */
static int col_row(const float *src)
{
    float y0;
    if (fabsf(src[0] - 220) < 0.6f && fabsf(src[2] - 99) < 0.6f && fabsf(src[3] - 28) < 0.6f) y0 = 61;
    else if (fabsf(src[0] - 217) < 0.6f && fabsf(src[2] - 103) < 0.6f && (fabsf(src[3] - 34) < 0.6f || fabsf(src[3] - 32) < 0.6f)) y0 = 58;
    else return -1;
    int k = (int)lrintf((src[1] - y0) / 30);
    return k >= 0 && k < 6 && fabsf(src[1] - y0 - 30 * k) < 0.6f ? k : -1;
}
static int ps_piece(const float *src)
{
    for (int i = 0; i < 9; i++)
        if (fabsf(src[0] - PS_SRC[i][0]) < 1 && fabsf(src[1] - PS_SRC[i][1]) < 1 && fabsf(src[2] - PS_SRC[i][2]) < 1 && fabsf(src[3] - PS_SRC[i][3]) < 1)
            return i;
    return -1;
}
/* the choices' question, its own piece */
static int ps_question(const float *src)
{
    return fabsf(src[0] - 8) < 1 && fabsf(src[1] - 6) < 1 && fabsf(src[2] - 300) < 1 && fabsf(src[3] - 48) < 1;
}
/* the Bag's pieces as the program cuts them: widened by stretching the column at 286, or (under an item's popup, at
   times) the one at 8, which smears the dimmed screen across the window. 2: a stretched column, 1: another piece */
static int bag_piece(const float *src)
{
    static const float PART[12][4] = { { 286, 0, 1, 209 }, { 8, 52, 1, 188 },
        { 0, 0, 286, 209 }, { 286, 0, 34, 209 }, { 0, 209, 238, 31 }, { 238, 209, 1, 31 }, { 238, 209, 82, 31 },
        { 0, 0, 286, 52 }, { 286, 0, 1, 52 }, { 286, 0, 34, 52 }, { 0, 52, 8, 188 }, { 8, 52, 312, 188 } };
    for (int i = 0; i < 12; i++)
        if (fabsf(src[0] - PART[i][0]) < 0.6f && fabsf(src[1] - PART[i][1]) < 0.6f && fabsf(src[2] - PART[i][2]) < 0.6f
            && fabsf(src[3] - PART[i][3]) < 0.6f) return i < 2 ? 2 : 1;
    return 0;
}
/* a box of the program's own (the question's, on its choices): one pixel of the top screen stretched over less than
   the window. Held back while the whole bottom screen is drawn, which it would stick out from behind */
static int own_box(const float *part, float w, float h)
{
    return part[2] > 0.5f && part[2] < 1.5f && part[3] > 0.5f && part[3] < 1.5f && (w < win_w - 2 || h < win_h - 2);
}
/* back from the choices, the program lays them out a few frames more over the party screen (see party_layout) */
static int ps_lag;
/* a piece of the program's to leave undrawn */
static int col_held(const float *src)
{
    int k = col_row(src), i = ps_piece(src);
    /* (full width, ours goes over them all but the clock's corner, where theirs then show under the clock) */
    if (ps_wide) return 0;
    if (ps_whole) return k >= 0 || i >= 0 || ps_question(src) || bag_piece(src);
    if (ps_lag && (k >= 0 || (i < 0 && ps_question(src)))) return 1;
    if (k >= 0) return (col_blank >> k & 1) || col_mine;
    /* (the question too: q_box draws it, and can look whether the game's box is still there to show) */
    if (i < 0) return col_mine && ps_question(src);
    if (ps_screen == PS_CHOICES) return 1;
    if (slots_mine) return 1;
    return ps_screen == PS_PARTY && ps_msg_low && i >= 7;   /* (the item and party buttons, under a message) */
}
/* is the screen fading, by the last read-back: its green at the background point, darker than it is (61,117,96),
   or black? (The read-back is a frame old: at full strength the choices may be coming up, and wash it out) */
static int ps_bg_point(void)
{
    const unsigned char *c = rb[PS_BG_Y][PS_BG_X];
    return rb_ok && c[1] < 110 && c[1] >= c[0] && c[1] >= c[2];
}
/* the party screen's background, which the program makes of one pixel of the bottom screen, stretched: with a
   Pokemon in the right column's middle place that pixel is its slot's, and the whole screen went tan. Ours in its
   place, the screen's own green (or the choices', which theirs would hide). The colour, or NULL: not held */
static const float *bg_held(const float *src)
{
    if (fabsf(src[0] - 300) >= 1 || fabsf(src[1] - 120) >= 1 || src[2] >= 1.5f || src[3] >= 1.5f) return NULL;
    if (ps_screen == PS_CHOICES) return ps_kept >= 0 ? WASHED_BG : CHOICES_BG;
    if (ps_screen == PS_PARTY) return PARTY_BG;
    /* (coming up out of black, not yet told which screen: theirs would still be the slot's colour) */
    return ps_black && !ps_whole && ps_bg_point() ? PARTY_BG : NULL;
}
/* the party screen's green, as behind its buttons */
static int party_green(int x, int y) { const unsigned char *c = rb[y][x]; return c[1] - c[0] >= 10 && c[0] < 215; }
static int ps_dark(int x, int y) { return xy_lum(x, y) < 60; }
/* a pill's light grey */
static int ps_pill(int x, int y) { const unsigned char *c = rb[y][x]; return c[0] >= 195 && abs(c[0] - c[1]) <= 12 && abs(c[1] - c[2]) <= 12; }
/* is there a k-th listed move: its pill's light grey above the name, and the dark outline under it */
static int ml_entry(int k)
{
    int y = 95 + 30 * k;
    if (!ps_pill(150, y) || !ps_pill(175, y) || !ps_pill(200, y)) return 0;
    for (int yy = y + 20; yy <= y + 24; yy++)
        if (xy_lum(170, yy) < 90) return 1;
    return 0;
}
/* the red cursor round the k-th move: some of it at each of the four corners */
static int ml_cursor_on(int k)
{
    static const int CX[2] = { 121, 208 }, CY[2] = { 86, 110 };
    for (int a = 0; a < 2; a++)
        for (int b = 0; b < 2; b++) {
            int red = 0;
            for (int y = CY[b] + 30 * k; y < CY[b] + 30 * k + 14; y++)
                for (int x = CX[a]; x < CX[a] + 13; x++) {
                    const unsigned char *c = rb[y][x];
                    red += c[0] > 180 && c[1] < 90 && c[2] < 90;
                }
            if (red < 8) return 0;
        }
    return 1;
}
/* what the last read-back shows of the choices: their empty rows, and the moves listed */
/* a row of the choices column without its label, which is near black: the screen behind, the party washed pale too,
   has nothing as dark */
static int col_unlabelled(int k)
{
    int dark = 0;
    for (int y = 64 + 30 * k; y <= 84 + 30 * k; y++)
        for (int x = 236; x <= 312; x++) {
            const unsigned char *c = rb[y][x];
            dark += c[0] < 120 && c[1] < 120 && c[2] < 120;
        }
    return dark < 16;
}
static void col_read(void)
{
    int was = ml_n;
    col_blank = 0;
    ml_n = 0;
    ml_cur = -1;
    if (!ps_msg_top) return;            /* (the choices' question is in a box at the top) */
    for (int k = 0; k < 6; k++)
        if ((party_green(250, 65 + 30 * k) && party_green(270, 65 + 30 * k) && party_green(290, 65 + 30 * k))
            || col_unlabelled(k)) col_blank |= 1 << k;
    while (ml_n < ML_MAX && ml_entry(ml_n)) ml_n++;
    for (int k = 0; k < ml_n; k++)
        if (ml_cursor_on(k)) ml_cur = k;
    if (ml_n != was) lg("frame %u: %d field moves listed, the cursor on %d", frame, ml_n, ml_cur);
}
/* what a screen that the program laid out as the party screen shows */
static int ps_read(void)
{
    static const int GX[6] = { 20, 60, 100, 140, 180, 205 };   /* (row 72: background on the party screen, choices or not) */
    int green = 0;
    for (int i = 0; i < 6; i++) green += party_green(GX[i], 72);
    if (green >= 4)
        return ps_msg_top && ps_pill(270, 125) && ps_pill(270, 215) ? PS_CHOICES : PS_PARTY;
    float lum = 0;
    for (int y = 8; y < 240; y += 16)
        for (int x = 8; x < 320; x += 16) lum += xy_lum(x, y);
    return lum < 30 * 300 ? PS_NONE : PS_OTHER;   /* (dark: a fade, nothing to tell by) */
}
/* what the party screen or its choices last showed, at 300 points: a fade to black is the same, only darker. It is
   no other screen, and nothing on it is read again until it is one or the other */
static unsigned char keep_px[15][20][3];
static void ps_keep(void)
{
    for (int j = 0; j < 15; j++)
        for (int i = 0; i < 20; i++) memcpy(keep_px[j][i], rb[8 + 16 * j][8 + 16 * i], 3);
}
static int ps_fading(void)
{
    long now = 0, then = 0;
    for (int j = 0; j < 15; j++)
        for (int i = 0; i < 20; i++)
            for (int c = 0; c < 3; c++) { now += rb[8 + 16 * j][8 + 16 * i][c]; then += keep_px[j][i][c]; }
    if (now * 100 >= then * 96) return 0;
    float k = (float)now / (float)then;
    int fit = 0;
    for (int j = 0; j < 15; j++)
        for (int i = 0; i < 20; i++) {
            int same = 1;
            for (int c = 0; c < 3; c++) same &= fabsf(rb[8 + 16 * j][8 + 16 * i][c] - k * keep_px[j][i][c]) <= 10;
            fit += same;
        }
    return fit >= 270;
}
/* a screen change goes through black; what comes up out of it is another screen at once, unless it shows the party
   screen's green, however dim */
static int ps_dim;              /* the screen is partly faded: its dark parts are no message's box */
static int ps_all_black(void)
{
    long sum = 0;
    for (int j = 0; j < 15; j++)
        for (int i = 0; i < 20; i++)
            for (int c = 0; c < 3; c++) sum += rb[8 + 16 * j][8 + 16 * i][c];
    return sum < 4 * 3 * 300;
}
static int ps_dim_green(void)
{
    static const int GX[6] = { 20, 60, 100, 140, 180, 205 };
    int n = 0;
    for (int i = 0; i < 6; i++) {
        const unsigned char *c = rb[72][GX[i]];
        n += c[1] > c[0] && c[1] * 100 >= c[0] * 105 && c[1] >= c[2];
    }
    return n >= 4;
}
/* the red of the game's cursor in a 15 x 11 corner */
static int red_at(int x0, int y0)
{
    int n = 0;
    for (int y = y0; y < y0 + 11 && y < 240; y++)
        for (int x = x0; x < x0 + 15 && x < 320; x++) {
            const unsigned char *c = rb[y][x];
            n += c[0] > 180 && c[1] < 90 && c[2] < 90;
        }
    return n;
}
/* the column's buttons (the choices, or a popup's): the rows with one, and the cursor's (its right-hand corners) */
static void btn_read(void)
{
    btn_rows = 0; btn_cur = -1;
    for (int k = 0; k < 6; k++) {
        if (!(ps_pill(240, 66 + 30 * k) && ps_pill(262, 66 + 30 * k) && ps_pill(290, 66 + 30 * k))) continue;
        btn_rows |= 1 << k;
        if (red_at(305, 58 + 30 * k) >= 8 && red_at(305, 81 + 30 * k) >= 8) btn_cur = k;
    }
    if (!(btn_rows >> 4 & 1)) btn_rows &= ~32;   /* (the Bag's white bottom bar passes for BACK: a column has two
                                                    buttons at least) */
}
/* buttons drawn lower than the choices' (a question's YES and NO are ten rows down, where the rows above miss them,
   and a press on NO was taken for one on a message: A, on YES). Found by their faces past the lettering, at the right:
   which rows have one (0: fewer than two), how far down they are, and the cursor's */
static int popup_rows(int *off, int *cur)
{
    for (int o = 0; o <= 10; o += 10) {
        int rows = 0, n = 0, at = -1;
        for (int k = 0; k < 6; k++) {
            int y = 66 + o + 30 * k;
            if (y + 8 >= 240) break;
            if (!(ps_pill(300, y) && ps_pill(308, y) && ps_pill(300, y + 8) && ps_pill(308, y + 8))) continue;
            if (ps_pill(300, y - 10) || (y + 26 < 240 && ps_pill(300, y + 26))) continue;   /* (not a taller box) */
            rows |= 1 << k; n++;
            if (red_at(305, 58 + o + 30 * k) >= 8 && red_at(305, 81 + o + 30 * k) >= 8) at = k;
        }
        if (n >= 2) { *off = o; *cur = at; return rows; }
    }
    return 0;
}
/* "how many?": the box with the game's blue plus, red minus and light panel */
static int qty_box(void)
{
    const unsigned char *p = rb[160][263], *m = rb[184][263];
    return p[2] > 200 && p[0] < 90 && m[0] > 180 && m[1] < 100 && m[2] < 90 && ps_pill(300, 125);
}
/* button-like faces anywhere in the right column (some not recognised above: a press must then not send A) */
static int faces_right(void)
{
    int run = 0;
    for (int y = 40; y < 206; y++)
        if ((run = ps_pill(300, y) && ps_pill(308, y) ? run + 1 : 0) >= 10) return 1;
    return 0;
}
static int gold(int x, int y) { const unsigned char *c = rb[y][x]; return (c[0] + c[1]) / 2 - c[2]; }
/* the Bag's list, when it is what shows: five pocket tabs, all but the shown one gold, and up to six items */
static void bag_read(void)
{
    int shown = -1, n = 0, golds = 0;
    for (int t = 0; t < 5; t++) {
        int x = 17 + 32 * t;
        if (gold(x - 9, 20) < 40 && gold(x + 9, 20) < 40 && xy_lum(x + 9, 20) > 90) { shown = t; n++; }
        else if (gold(x - 9, 20) > 60 || gold(x + 9, 20) > 60) golds++;
    }
    bag_tab = n == 1 && golds == 4 ? shown : -1;
    bag_rows = 0; bag_cur = -1;
    for (int k = 0; bag_tab >= 0 && k < 6; k++) {
        int pill = 1;
        for (int x = 180; x <= 300; x += 60) {
            const unsigned char *c = rb[21 + 30 * k][x];
            /* (cream: about 193,193,174 in the game's own, 175,175,146 in X Legacy's texture pack) */
            pill &= c[0] >= 160 && c[0] <= 210 && abs(c[0] - c[1]) <= 8 && c[0] - c[2] >= 10 && c[0] - c[2] <= 40;
        }
        if (!pill) continue;
        bag_rows |= 1 << k;
        if (red_at(161, 14 + 30 * k) >= 8 && red_at(161, 36 + 30 * k) >= 8 && red_at(301, 14 + 30 * k) >= 8
            && red_at(301, 36 + 30 * k) >= 8) bag_cur = k;
    }
}
/* the name on the Bag's k-th row, to know it again wherever the list scrolls it (256: the cursor's red, left out) */
static void row_sig(int k, unsigned short out[13][134])
{
    for (int y = 0; y < 13; y++)
        for (int x = 0; x < 134; x++) {
            const unsigned char *c = rb[24 + 30 * k + y][166 + x];
            out[y][x] = c[0] > 180 && c[1] < 110 && c[2] < 110 ? 256 : (unsigned short)xy_lum(166 + x, 24 + 30 * k + y);
        }
}
static int row_is(int k, unsigned short sig[13][134])
{
    static unsigned short now[13][134];
    int off = 0;
    row_sig(k, now);
    for (int y = 0; y < 13; y++)
        for (int x = 0; x < 134; x++)
            if (sig[y][x] < 256 && now[y][x] < 256 && abs(sig[y][x] - now[y][x]) > 48) off++;
    return off <= 12;
}
/* what a press at the bottom screen's (bx, by) is on, where presses are carried out with the keys */
static int press_what(float bx, float by, int *which)
{
    if (cl_pub.qty) {   /* + and - change the number, a press on it takes it (as in the game), the arrow goes back */
        if (bx >= 219 && bx < 306 && by >= 148 && by < 196) { *which = by < 172 ? SC_UP : SC_DOWN; return T_KEY; }
        if (bx >= 208 && bx < 316 && by >= 84 && by < 146) { *which = SC_A; return T_KEY; }
        if (bx >= 284 && bx < 313 && by >= 201 && by < 230) { *which = SC_B; return T_KEY; }
        return T_NONE;
    }
    for (int k = 0; k < 6; k++)
        if ((cl_pub.btns >> k & 1) && bx >= 220 && bx < 320 && by >= 60 + cl_pub.dy + 30 * k && by < 90 + cl_pub.dy + 30 * k) {
            if (k == 5) { *which = SC_B; return T_KEY; }          /* BACK, CANCEL */
            *which = k; return T_BTN;
        }
    if (bx >= 280 && bx < 310 && by >= 211 && by < 240) { *which = SC_B; return T_KEY; }   /* the back arrow */
    if (cl_pub.bag) {
        for (int t = 0; t < 5; t++)
            if (fabsf(bx - (17 + 32 * t)) <= 16 && fabsf(by - 20) <= 16) { *which = t; return T_TAB; }
        for (int k = 0; k < 6; k++)
            if ((cl_pub.rows >> k & 1) && bx >= 163 && bx < 314 && fabsf(by - (30 + 30 * k)) <= 14) { *which = k; return T_ROW; }
    }
    if (cl_pub.msg) { *which = SC_A; return T_KEY; }              /* a message: a press anywhere goes on */
    return T_NONE;
}
/* two of the program's control settings change what the keyboard does (config/settings.toml): "A/B layout: Xbox"
   (buttons) swaps its A and B keys, and "D-pad: touch cursor" (dpad) has its arrows move that cursor instead of
   the game's, so presses that need the arrows are then left alone */
static int ab_swapped, no_arrows;
static void read_controls(void)
{
    FILE *f = fopen(path_here("config/settings.toml"), "rb");
    ab_swapped = no_arrows = 0;
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        const char *eq = strchr(p, '=');
        if (!eq) continue;
        if (!strncmp(p, "buttons ", 8) || !strncmp(p, "buttons=", 8)) ab_swapped = strstr(eq, "Xbox") != NULL;
        if (!strncmp(p, "dpad ", 5) || !strncmp(p, "dpad=", 5)) no_arrows = strstr(eq, "\"Touch\"") != NULL;
    }
    fclose(f);
}
/* carry the press out, one key at a time, each seen in a read-back before the next */
static void drive(void)
{
    if (tg_key) {
        if (frame - tg_at < tg_hold) return;
        if (tg_key == SC_A || tg_key == SC_B) tg_kind = T_NONE;   /* done */
        tg_key = 0;
        tg_at = frame;
        return;
    }
    if (scroll_want && tg_kind == T_NONE) {   /* a drag or the wheel over the Bag's list: one arrow press a row */
        if (frame - tg_at < 8) return;
        read_controls();
        if (bag_tab < 0 || btn_rows || no_arrows) { scroll_want = 0; return; }
        tg_key = scroll_want > 0 ? SC_DOWN : SC_UP;
        scroll_want += scroll_want > 0 ? -1 : 1;
        tg_at = frame; tg_hold = 8;
        return;
    }
    if (tg_kind == T_NONE) return;
    if (tg_new) {
        tg_new = 0; tg_at = 0; tg_hold = 4;
        read_controls();
        if (tg_kind == T_KEY) { tg_key = tg_want; tg_at = frame; return; }
        if (tg_kind == T_ROW) {
            if (bag_tab < 0 || !(bag_rows >> tg_want & 1)) { tg_kind = T_NONE; return; }
            row_sig(tg_want, tg_sig);
            tg_way = tg_want > bag_cur ? SC_DOWN : SC_UP;
        }
    }
    if (frame - tg_pressed > 400) { tg_kind = T_NONE; return; }   /* (the cursor never got there) */
    if (frame - tg_at < 10 || rb_frame < tg_at + 4) return;
    int cur, there, key;
    if (tg_kind == T_MOVE && tg_want < ml_n) { cur = ml_cur; there = cur == tg_want; key = cur > tg_want ? SC_UP : SC_DOWN; }
    else if (tg_kind == T_BTN && (btn_rows >> tg_want & 1)) { cur = btn_cur; there = cur == tg_want; key = cur > tg_want ? SC_UP : SC_DOWN; }
    else if (tg_kind == T_ROW && bag_tab >= 0) { cur = bag_cur; there = cur >= 0 && row_is(cur, tg_sig); key = tg_way; }
    else if (tg_kind == T_TAB && bag_tab >= 0 && bag_tab != tg_want) { cur = bag_tab; there = 0; key = cur > tg_want ? SC_LEFT : SC_RIGHT; }
    else { tg_kind = T_NONE; return; }   /* (arrived at the tab, or what was pressed is gone) */
    if (cur < 0) return;
    if (!there && no_arrows) { lg("frame %u: D-pad set to the touch cursor: the press is left alone", frame); tg_kind = T_NONE; return; }
    tg_key = there ? SC_A : key;
    tg_at = frame;
    lg("frame %u: carrying out a press: kind %d, wanted %d, the cursor on %d: key %d", frame, tg_kind, tg_want, cur, tg_key);
}

/* X Legacy and Y Legacy's X menu: our dock is one row, Left and Right going one along it (round from each end to the other), while
   the game's cursor moves on its two columns: Left and Right change column, Up and Down go round a column. So after a
   press that leaves the game's cursor short of the next badge (Right from the right column, Left from the left one)
   or moves it elsewhere (Up, Down), one press of Up or Down is made for the game, at once, so that A pressed right
   after opens what is shown. When the game then still isn't there (a press it didn't take), it is taken there key by
   key. */
/* the listed moves, at the choices' size, each cut just inside its own outline, as the choices are (around it are
   the slots behind), with a soft shadow, a white rim under the pointer, and of the game's cursor only its red */
static void ml_draw(void)
{
    static const float CX[2] = { 119.5f, 204.5f }, CY[2] = { 85, 109 };
    float kx = col_map[0], ky = col_map[1], ox = col_map[2], oy = col_map[3], u = kx / 2;
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < ml_n; k++) {
            float cy = 104.35f + 30 * k;
            Quad *q;
            if (pass == 0) {
                if ((q = q_capsule_xy(K_SOLID, ox, oy + 2 * ky, kx, ky, 134.5f, 205.75f, cy, 11.1f, 13.65f, 0, 6)))
                    q_col(q, 0, 0, 0, 0.4f);
                continue;
            }
            int hover = ptr_in(121 * kx + ox, (90 + 30 * k) * ky + oy, 99 * kx, 30 * ky);
            if (hover && (q = q_capsule_xy(K_SOLID, ox, oy, kx, ky, 134.5f, 205.75f, cy, 11.1f, 13.65f, 2.5f * u / kx, 0)))
                q_col(q, 1, 1, 1, 0.8f);
            if ((q = q_capsule_xy(K_ART, ox, oy, kx, ky, 134.5f, 205.75f, cy, 11.1f, 13.65f, -0.15f, 0))) {
                q->misc[2] = bot_res;
                if (hover) { q_col(q, 1, 1, 1, 1); q->misc[3] = 0.12f; }
            }
        }
    /* and the cursor's four corners over them all (they breathe: room to spare; strong red only, not the slots'
       faded HP bars behind) */
    for (int c = 0; c < 4 && ml_cur >= 0 && ml_cur < ml_n; c++) {
        float x = CX[c & 1], y = CY[c >> 1] + 30 * ml_cur;
        Quad *q = q_add(K_ART, ox + x * kx, oy + y * ky, 17 * kx, 17 * ky);
        if (!q) continue;
        q_src(q, x, y, x + 17, y + 17);
        q->ext[0][0] = 2;
        q->misc[2] = bot_res;
    }
}
/* a part of the bottom screen (x0, y0, x1, y1), drawn on a panel with a shadow, its corners rounded by r of its px */
static void ps_panel(float x, float y, float w, float h, const float *src, float r)
{
    float u = win_h / 720;
    Pan p = { x, y, w, h, r * w / (src[2] - src[0]), 1 };
    pan_shadow(&p, u);
    pan_face(&p, src);
}
/* narrow a quad to a rectangle of the window, what it shows moving with it */
static void q_clip(Quad *q, float x0, float y0, float x1, float y1)
{
    float dx = q->dst[0], dy = q->dst[1], dw = q->dst[2], dh = q->dst[3];
    float ax = dx > x0 ? dx : x0, ay = dy > y0 ? dy : y0, bx = dx + dw < x1 ? dx + dw : x1, by = dy + dh < y1 ? dy + dh : y1;
    if (bx <= ax || by <= ay) { q->dst[2] = q->dst[3] = 0; return; }
    float kx = (q->src[2] - q->src[0]) / dw, ky = (q->src[3] - q->src[1]) / dh;
    float u = q->src[0] + (ax - dx) * kx, v = q->src[1] + (ay - dy) * ky;
    q->src[0] = u; q->src[1] = v; q->src[2] = u + (bx - ax) * kx; q->src[3] = v + (by - ay) * ky;
    q->dst[0] = ax; q->dst[1] = ay; q->dst[2] = bx - ax; q->dst[3] = by - ay;
}
/* the bar's buttons (back; item and party swap), cut just inside their own black outlines: around them is the grey
   bar, and the program's cuts showed it (and took the swaps' ends off) */
static void ps_button(int i, const float *s, const float *d)
{
    float kx = d[2] / s[2], ky = d[3] / s[3], ox = d[0] - s[0] * kx, oy = d[1] - s[1] * ky;
    float cx0 = i == 6 ? 294.67f : i == 7 ? 92.87f : 22.87f, cx1 = i == 6 ? cx0 : cx0 + 33.68f;
    Quad *q = q_capsule_xy(K_ART, ox, oy, kx, ky, cx0, cx1, 224.96f, 12.2f, 12.2f, -0.15f, 0);
    if (q) q->misc[2] = bot_res;
}
/* the choices' question as the program draws it (its piece's letters in a red-edged box), for a frame it does not */
static void q_box(const float *s, const float *d)
{
    static const float EDGE[4] = { 221 / 255.0f, 80 / 255.0f, 70 / 255.0f, 1 }, FILL[4] = { 89 / 255.0f, 134 / 255.0f, 130 / 255.0f, 1 };
    float kx = d[2] / s[2], ky = d[3] / s[3];
    Pan o = { d[0] - 6 * kx, d[1] - 3 * ky, d[2] + 16.5f * kx, d[3] + 7 * ky, 7 * ky, 1 };
    Pan in = { o.x + 3 * ky, o.y + 3 * ky, o.w - 6 * ky, o.h - 6 * ky, 5 * ky, 1 };
    /* the clock lies over the box's corner and this is drawn after it: above the clock, then right of it */
    float part[2][4] = { { 0, 0, win_w, win_h }, { 0, 0, 0, 0 } };
    int parts = 1;
    if (clk[2] > clk[0]) {
        float cut = floorf(clk[1]);     /* (on a pixel's edge: no row is shared by the two parts) */
        part[0][3] = cut;
        part[1][0] = clk[2]; part[1][1] = cut; part[1][2] = win_w; part[1][3] = win_h;
        parts = 2;
    }
    /* every part's box before any part's letters: a box's soft edge reaches past its cut, over the letters there */
    for (int letters = 0; letters < 2; letters++)
        for (int p = 0; p < parts; p++) {
            int from = nquads;
            if (!letters) {
                pan_solid(&o, EDGE, 1);
                pan_solid(&in, FILL, 1);
            } else {
                Quad *q = q_add(K_ART, d[0], d[1], d[2], d[3]);
                if (q) {
                    q_src(q, s[0], s[1], s[0] + s[2], s[1] + s[3]);
                    q_col(q, 0.95f, 0.96f, 0.96f, 1);
                    q->ext[0][1] = 1;       /* (the letters alone, as light as they are: sharp at any size) */
                    q->misc[2] = bot_res;
                }
            }
            /* (only while the game's box is still there: as the choices close, the slots are already under it) */
            for (int i = from; i < nquads; i++) {
                quads[i].col2[0] = 4; quads[i].col2[3] = 1;
                q_clip(&quads[i], part[p][0], part[p][1], part[p][2], part[p][3]);
            }
        }
}
/* one of the choices' pieces, as the program shows it: a button cut to its own outline (its ends are half ovals, the
   background outside them left out, with a soft shadow under it: pass 0), and of its wider piece only the red
   cursor. Anything else whole */
/* Is the choices' column drawn narrow, from x 231 (ITEM's own choices, and a Pokemon without field moves), and
   not from x 220 (USE A MOVE among them)? A narrow button has its dark outline, or the screen behind, where a
   wide one has its face. Judged for the column as a whole and against each button's own face: an outline can come
   out light, and the cursor's red on it says nothing of the width. */
static int col_narrow(void)
{
    for (int k = 0; k < 6; k++) {
        int y = 66 + 30 * k, face = 0;
        if (col_blank >> k & 1) continue;
        for (int x = 258; x <= 312; x++)
            if (ps_pill(x, y) && rb[y][x][0] + rb[y][x][1] + rb[y][x][2] > face) face = rb[y][x][0] + rb[y][x][1] + rb[y][x][2];
        if (!face) continue;                                   /* (no button in this row) */
        for (int x = 231; x <= 236; x++) {
            const unsigned char *c = rb[y][x];
            if (c[0] > 150 && c[1] < 120 && c[2] < 120) continue;
            if ((c[0] + c[1] + c[2]) * 100 < face * 85) return 1;
        }
    }
    return 0;
}
static void col_piece(const float *s, const float *d, int pass)
{
    int k = col_row(s), wide = k >= 0 && s[2] > 101;
    float kx = d[2] / s[2], ky = d[3] / s[3], ox = d[0] - s[0] * kx, oy = d[1] - s[1] * ky, cy = 74.35f + 30 * k;
    if (k >= 0 && !wide) {
        int narrow = rb_ok && col_narrow();
        float cx = narrow ? 242.5f : 231.5f;
        if (pass == 0) {
            Quad *q = q_capsule_xy(K_SOLID, ox, oy + 2 * ky, kx, ky, cx, 306.7f, cy, 11.1f, 13.65f, 0, 6);
            if (q) q_col(q, 0, 0, 0, 0.4f);
            return;
        }
        /* (just inside its dark outline: beyond it are the slots behind, their green and their "Lv. 100") */
        Quad *q = q_capsule_xy(K_ART, ox, oy, kx, ky, cx, 306.7f, cy, 11.1f, 13.65f, -0.15f, 0);
        if (q) q->misc[2] = bot_res;
        /* (USE A MOVE's little arrow, at its left and out over the outline) */
        if (rb_ok && !narrow && xy_lum(223, (int)cy) < 90) {
            float pts[6] = { 218.3f, cy, 227.5f, cy - 4.9f, 227.5f, cy + 4.9f };
            q = q_add(K_ART, ox + 217 * kx, oy + (cy - 6) * ky, 12 * kx, 12 * ky);
            if (q) { q_src(q, 217, cy - 6, 229, cy + 6); q_poly(q, 3, pts); q->misc[1] = 0.3f; q->misc[2] = bot_res; }
        }
        return;
    }
    if (pass == 0) return;
    /* (of the game's cursor, a little more than the program's piece, whose edges cut the corners' tips) */
    float m = wide ? 2 : 0;
    Quad *q = q_add(K_ART, d[0] - m * kx, d[1] - m * ky, d[2] + m * kx, d[3] + 2 * m * ky);
    if (!q) return;
    q_src(q, s[0] - m, s[1] - m, s[0] + s[2], s[1] + s[3] + m);
    q->misc[2] = bot_res;
    if (wide) q->ext[0][0] = 2;     /* (only what is strongly red of it) */
}
/* a strongly red pixel about (x, y) on the read-back */
static int ps_red(float x, float y)
{
    for (int j = -2; j <= 2; j++)
        for (int i = -2; i <= 2; i++) {
            int u = (int)x + i, v = (int)y + j;
            if (u < 0 || v < 0 || u >= 320 || v >= 240) continue;
            if (rb[v][u][0] > 150 && rb[v][u][1] < 90 && rb[v][u][2] < 90) return 1;
        }
    return 0;
}
/* one of the party's six slots (left and right, row by row: the right ones 10 lower), cut to its own outline; and the
   game's red cursor, the four curved corners round it, when it is on this slot: of the picture only what is red */
static void q_clip(Quad *q, float x0, float y0, float x1, float y1);
/* a piece that reads the bottom screen mirrored about the line x, its polygon with it (our rounded shapes are the
   same on both sides of their middle) */
static void q_flip_x(Quad *q, float x)
{
    q->src[0] = 2 * x - q->src[0]; q->src[2] = 2 * x - q->src[2];
    for (int j = 0; j < (int)q->info[1]; j++) q->poly[j / 2][(j & 1) * 2] = 2 * x - q->poly[j / 2][(j & 1) * 2];
}
/* is the game's red cursor round slot i: most of its corners, on the read-back */
static const float CURSOR_C[4][4] = { { 12.25f, 19.5f, -184, -82 }, { 147.75f, 19.5f, -98, 4 },
                                      { 12.25f, 50.0f, 82, 184 }, { 147.75f, 50.0f, -4, 98 } };
#define CURSOR_R 11.25f
static int ps_cursor_on(int i)
{
    float bx = 160.0f * (i & 1), by = 65.0f * (i >> 1) + 10.0f * (i & 1);
    int on = 0;
    for (int c = 0; c < 4; c++) {
        float a = (CURSOR_C[c][2] + CURSOR_C[c][3]) / 2 * 3.14159265f / 180;
        on += ps_red(bx + CURSOR_C[c][0] + CURSOR_R * cosf(a), by + CURSOR_C[c][1] + CURSOR_R * sinf(a));
    }
    return rb_ok && on >= 3;
}
/* cursor: -1, as the read-back has it now (the slots of the screen itself); 0 or 1, as it was when the screen was
   kept (behind the choices, or for a swap). foot: the shade to give the sixth slot's foot under a message, or NO_FOOT */
#define NO_FOOT -1000
static void ps_slot_piece(int i, const float *s, const float *d, int cursor, int foot5)
{
    float kx = d[2] / s[2], ky = d[3] / s[3], ox = d[0] - s[0] * kx, oy = d[1] - s[1] * ky;
    float bx = 160.0f * (i & 1), by = 65.0f * (i >> 1) + 10.0f * (i & 1);
    /* a message over the buttons covers the sixth slot's foot on the console, and shades the rows just above it: from
       there down only the slot's right end shows, past the message (x 279 on). The left end is drawn as that one's
       mirror and the run between as its first column; an empty slot lets the backdrop's shading through, so there they
       take the shades of the last clear row */
    int cut = i == 5 && foot5 != NO_FOOT;
    float low = cut ? oy + 201.0f * ky : (float)win_h;
    Quad *q;
    for (int foot = 0; foot <= cut; foot++) {
        q = q_capsule_xy(K_ART, ox, oy, kx, ky, 29.3f + bx, 130.5f + bx, 35.75f + by, 28.7f, 30.95f, 0.7f, 0);
        if (!q) return;
        q->misc[2] = bot_res;
        q_clip(q, 0, foot ? low : 0, (float)win_w, foot ? (float)win_h : low);
        if (foot) {
            q->ext[2][0] = 279.5f; q->ext[2][1] = 79.9f + bx; q->ext[2][2] = 200.5f;
            q->ext[2][3] = (float)foot5;
        }
    }
    /* each corner's centre, and the angles of its curve (down the screen is +90) */
    const float (*C)[4] = CURSOR_C;
    const float R = CURSOR_R, D = 3.14159265f / 180;
    if (!(cursor < 0 ? ps_cursor_on(i) : cursor)) return;
    for (int c = 0; c < 4; c++)
        for (int k = 0; k < 3; k++) {
            float a0 = C[c][2] + (C[c][3] - C[c][2]) * k / 3 - 3, a1 = C[c][2] + (C[c][3] - C[c][2]) * (k + 1) / 3 + 3;
            float cx = bx + C[c][0], cy = by + C[c][1], pts[8], x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            float r[4] = { R + 5, R + 5, R - 5, R - 5 }, at[4] = { a0, a1, a1, a0 };  /* (it pulses) */
            for (int j = 0; j < 4; j++) {
                float px = cx + r[j] * cosf(at[j] * D), py = cy + r[j] * sinf(at[j] * D);
                pts[2 * j] = px; pts[2 * j + 1] = py;
                if (px < x0) x0 = px;
                if (px > x1) x1 = px;
                if (py < y0) y0 = py;
                if (py > y1) y1 = py;
            }
            /* (the lower left corner goes on under the message as the lower right one's mirror) */
            for (int part = 0; part < (cut && c == 2 ? 2 : 1); part++) {
                q = q_add(K_ART, ox + (x0 - 1) * kx, oy + (y0 - 1) * ky, (x1 - x0 + 2) * kx, (y1 - y0 + 2) * ky);
                if (!q) return;
                q_src(q, x0 - 1, y0 - 1, x1 + 1, y1 + 1);
                q_poly(q, 4, pts);
                q->ext[0][0] = 1;       /* (only what is red) */
                /* (not past the screen's sides, nor reading past them) */
                if (!part) q_clip(q, ox + 0.5f * kx, 0, ox + 319.5f * kx, c == 2 ? low : (float)win_h);
                else {
                    q_clip(q, ox + (2 * (bx + 80) - 319.5f) * kx, low, ox + 319.5f * kx, (float)win_h);
                    q_flip_x(q, bx + 80);
                }
            }
        }
}
/* under a popup, and while the Bag's list scrolls, the program's own backdrop changes colour from frame to frame:
   ours over it, clear of the clock */
static const float DIM[4] = { 30 / 255.0f, 32 / 255.0f, 36 / 255.0f, 1 };
static void ps_backdrop(const float *colour)
{
    float x0 = clk[0], y0 = clk[1], x1 = clk[2], y1 = clk[3];
    if (x1 <= x0 || y1 <= y0) x0 = y0 = x1 = y1 = 0;
    /* (below, above, left and right of the clock, overlapping by a pixel so that no seam shows) */
    Pan part[4] = { { -2, y1 - 1, win_w + 4, win_h - y1 + 3, 0, 1 }, { -2, -2, win_w + 4, y0 + 3, 0, 1 },
                    { -2, y0 - 1, x0 + 3, y1 - y0 + 2, 0, 1 }, { x1 - 1, y0 - 1, win_w - x1 + 3, y1 - y0 + 2, 0, 1 } };
    for (int i = 0; i < (y1 > y0 ? 4 : 1); i++) pan_solid(&part[i], colour, 1);
}
/* The program, laid out, shows a Pokemon's choices on an empty green: the console shows the party under them,
   washed pale. So the party screen is kept as it last stood still, and drawn behind them like that. */
typedef struct {
    int n, cur;                     /* how many slots, and the one with the cursor (-1: none) */
    float win[2];                   /* the window's size then (the pieces are where it had them) */
    Pc card[6];                     /* the slots' pieces */
    char cursor[6];                 /* and which of them had the cursor */
} Cards;
static Cards ps_cards, ps_next;     /* those drawn behind the choices (copy ps_kept), and the latest look (ps_held) */
static unsigned char ps_next_rb[60][80][3];   /* the read-back of that look, every fourth pixel */
static int ps_run;                  /* the read-backs running that have shown the same */
static double ps_run_ms;
static int ps_stale;                /* a message or another screen has come since ps_cards was taken */
static unsigned char ps_last[15][20][3];
/* the read-back as the one before it (a moving icon or the cursor aside): a screen fading or washing out is not */
static int ps_stood(void)
{
    int moved = 0;
    for (int j = 0; j < 15; j++)
        for (int i = 0; i < 20; i++) {
            const unsigned char *c = rb[8 + 16 * j][8 + 16 * i];
            moved += abs(c[0] - ps_last[j][i][0]) > 6 || abs(c[1] - ps_last[j][i][1]) > 6 || abs(c[2] - ps_last[j][i][2]) > 6;
            memcpy(ps_last[j][i], c, 3);
        }
    return moved <= 12;
}
/* the cards as the read-back has them, into c: 0 if they are not all to hand */
static int ps_take(Cards *c)
{
    if (rb_slot < 0 || copy_frame[rb_slot] != rb_frame) return 0;
    Cards t = { 0 };
    t.cur = -1;
    for (int i = 0; i < pc_n && t.n < 6; i++) {
        int k = ps_piece(pc_cur[i].src);
        if (k < 0 || k >= 6) continue;
        t.card[t.n] = pc_cur[i];
        if ((t.cursor[t.n++] = (char)ps_cursor_on(k))) t.cur = k;
    }
    if (t.n < 4) return 0;
    t.win[0] = win_w; t.win[1] = win_h;
    *c = t;
    return 1;
}
/* does the read-back show what the one before it did? (The Pokemon's icons, down the left of the slots, bounce:
   left out. The rest hardly moves while the screen is left alone, and a press or a swap moves much of it) */
static int ps_same(void)
{
    int moved = 0;
    for (int j = 0; j < 60; j++)
        for (int i = 0; i < 80; i++) {
            const unsigned char *c = rb[2 + 4 * j][2 + 4 * i];
            if (i < 10 || (i >= 41 && i < 51)) continue;
            unsigned char *was = ps_next_rb[j][i];
            moved += abs(c[0] - was[0]) > 24 || abs(c[1] - was[1]) > 24 || abs(c[2] - was[2]) > 24;
            memcpy(was, c, 3);
        }
    return moved <= 60;
}
/* What the cards behind the choices are to be, after each read-back (clean: the party screen standing still with
   nothing over it). A look at them is taken up once it has lasted: a press shrinks the card pressed before its
   choices come up, and a swap slides two cards about, holding some of those looks for a few frames. The cursor
   moves with no animation, so a look with it newly moved is good at once */
static void ps_watch(int clean)
{
    int elsewhere = ps_held >= 0 && ps_next.cur >= 0 && ps_next.cur != ps_cards.cur;
    if (ps_screen == PS_CHOICES) {
        if (ps_held >= 0 && (ps_kept < 0 || ps_stale || elsewhere)) { ps_cards = ps_next; ps_kept = ps_held; ps_stale = 0; }
        ps_held = -1;
    } else if (ps_screen != PS_PARTY || ps_msg_top || ps_msg_low) {
        ps_stale = 1; ps_held = -1; ps_run = 0;
    } else if (clean) {
        if (!ps_same() || !ps_run) { ps_run = 0; ps_run_ms = now_ms(); }
        ps_run++;
        ps_held = ps_take(&ps_next) ? rb_slot : -1;
        if (ps_held < 0) return;
        int moved = !ps_stale && ps_next.cur >= 0 && ps_next.cur != ps_cards.cur;
        if (ps_kept < 0 || moved || (ps_run >= 8 && now_ms() - ps_run_ms >= 300)) {
            ps_cards = ps_next; ps_kept = ps_held; ps_stale = 0;
        }
    }
}
static void ps_behind(void)
{
    ps_backdrop(WASHED_BG);     /* (over the program's own green, which it paints under the choices) */
    int from = nquads;
    for (int n = 0; n < ps_cards.n; n++)
        ps_slot_piece(ps_piece(ps_cards.card[n].src), ps_cards.card[n].src, ps_cards.card[n].dst, ps_cards.cursor[n], NO_FOOT);
    for (int j = from; j < nquads; j++) {
        quads[j].col[0] = quads[j].col[1] = quads[j].col[2] = 1;
        quads[j].misc[3] = PS_WASH;
        quad_kept[j] = 1;
    }
}

/* whether the cursor was on the k-th slot in the cards kept */
static int ps_kept_cursor(int k)
{
    for (int n = 0; n < ps_cards.n; n++)
        if (ps_piece(ps_cards.card[n].src) == k) return ps_cards.cursor[n];
    return 0;
}

/* Two of the party changing places, after "Move to where?": the game slides the two cards across to each other's
   places. Laid out, each slot is cut to its own place, so a sliding card went out of its cut and came into the
   other's in halves. So from the moment both start to move, the cards are drawn from the copy of the screen taken as
   the question came up, and slid across in the places they have here. The live screen comes back once it shows the two
   changed round: the game's own slide ends in a long, slow settle (a couple of seconds on a slow machine). */
#define SW_MS 420.0
#define SW_W 72         /* what of a slot is compared, from (32, 25) in it: the name, the HP bar and the numbers */
#define SW_H 32
#define SW_BOX_W 190    /* what of the question's words is watched, from (10, 210) */
#define SW_BOX_H 20
enum { SW_NONE, SW_ARMED, SW_SLIDING };
static struct {
    int state;                      /* SW_... */
    int from, to, have;             /* the slot chosen, the one the cursor is on, and which slots there are (bits) */
    Pc card[6];                     /* their pieces, as the question came up */
    float win[2];
    int foot5;                      /* the shade under the sixth slot's foot then (see ps_slot_piece) */
    unsigned char name[6][SW_H][SW_W];  /* each slot's name and HP then, on the read-back */
    unsigned char box[SW_BOX_H][SW_BOX_W];  /* the question's words then */
    int quiet, fits;                /* read-backs running without the question; showing the two changed round */
    double t0;
} sw;
static void sw_off(void) { sw.state = SW_NONE; sw_ref = -1; }
static float sw_x(int i) { return 160.0f * (i & 1); }
static float sw_y(int i) { return 65.0f * (i >> 1) + 10.0f * (i & 1); }
static void sw_names(unsigned char name[6][SW_H][SW_W])
{
    for (int i = 0; i < 6; i++)
        for (int y = 0; y < SW_H; y++)
            for (int x = 0; x < SW_W; x++) name[i][y][x] = (unsigned char)xy_lum((int)sw_x(i) + 32 + x, (int)sw_y(i) + 25 + y);
}
/* how much of one is not the other (lettering against the card: a highlight or a cursor moving changes none) */
static int sw_differ(unsigned char a[SW_H][SW_W], unsigned char b[SW_H][SW_W])
{
    int n = 0;
    for (int y = 0; y < SW_H; y++)
        for (int x = 0; x < SW_W; x++) n += abs(a[y][x] - b[y][x]) > 60;
    return n;
}
/* where the question's letters are (white on its dark box) */
static void sw_box(unsigned char box[SW_BOX_H][SW_BOX_W])
{
    for (int y = 0; y < SW_BOX_H; y++)
        for (int x = 0; x < SW_BOX_W; x++) box[y][x] = xy_lum(10 + x, 210 + y) > 160;
}
static int sw_box_differs(unsigned char a[SW_BOX_H][SW_BOX_W], unsigned char b[SW_BOX_H][SW_BOX_W])
{
    int n = 0;
    for (int y = 0; y < SW_BOX_H; y++)
        for (int x = 0; x < SW_BOX_W; x++) n += a[y][x] != b[y][x];
    return n > 60;
}
/* each read-back of the party screen (still: it stands as the one before) */
static void sw_watch(int still)
{
    static unsigned char now[6][SW_H][SW_W], was[6][SW_H][SW_W], box[SW_BOX_H][SW_BOX_W], box_was[SW_BOX_H][SW_BOX_W];
    static double stirred[6], box_at;   /* when each slot, and the question, last changed from one read-back to the next */
    if (sw.state && (ps_screen != PS_PARTY || sw.win[0] != win_w || sw.win[1] != win_h)) sw_off();
    if (ps_screen != PS_PARTY) return;
    int cur = -1;
    for (int i = 0; i < 6 && cur < 0; i++)
        if (ps_cursor_on(i)) cur = i;
    sw_names(now);
    sw_box(box);
    double ms = now_ms();
    for (int i = 0; i < 6; i++)
        if (sw_differ(now[i], was[i]) > 8) stirred[i] = ms;
    if (sw_box_differs(box, box_was)) box_at = ms;
    memcpy(was, now, sizeof was);
    memcpy(box_was, box, sizeof box_was);

    if (sw.state == SW_SLIDING) {
        /* (back to the live screen once the two read as changed round, or neither has stirred for a while) */
        int there = sw_differ(now[sw.from], sw.name[sw.to]) <= 60 && sw_differ(now[sw.to], sw.name[sw.from]) <= 60;
        sw.fits = there ? sw.fits + 1 : 0;
        double t = ms - sw.t0;
        int rested = ms - stirred[sw.from] > 700 && ms - stirred[sw.to] > 700;
        if ((t >= SW_MS && (sw.fits >= 2 || rested)) || t > 6000) sw_off();
        return;
    }
    if (sw.state == SW_ARMED) {
        if (ps_msg_low) sw.quiet = 0;
        else if (++sw.quiet > 30) { sw_off(); return; }     /* (backed out) */
        int moved = 0, most = -1, most_n = 0;
        for (int i = 0; i < 6; i++) {
            int n = sw_differ(now[i], sw.name[i]);
            if (n <= 80 || !(sw.have >> i & 1)) continue;
            moved |= 1 << i;
            if (i != sw.from && n > most_n) { most = i; most_n = n; }
        }
        if (!moved && still && ps_msg_low && cur >= 0) sw.to = cur;
        /* (the press shrinks the card pressed: only its name moves. A swap moves the chosen one's too) */
        if (moved >> sw.from & 1 && most >= 0) {
            /* (where it was pressed: the cards slid past on the way move too) */
            if (cur >= 0 && cur != sw.from && moved >> cur & 1) sw.to = cur;
            else if (sw.to == sw.from || !(moved >> sw.to & 1)) sw.to = most;
            sw.state = SW_SLIDING; sw.t0 = ms; sw.fits = 0;
            lg("frame %u: two of the party change places: %d and %d", frame, sw.from, sw.to);
            return;
        }
    }
    /* Taken up as the question comes, the cursor on the one chosen; again when its words change (the swap button
       asks which one first, then where to), once all of it has come to rest */
    if (!still || !ps_msg_low || cur < 0 || rb_slot < 0 || copy_frame[rb_slot] != rb_frame) return;
    if (sw.state == SW_ARMED && !sw_box_differs(box, sw.box)) return;
    if (ms - box_at < 120) return;
    for (int i = 0; i < 6; i++)
        if (ms - stirred[i] < 120) return;
    int have = 0;
    for (int i = 0; i < pc_n; i++) {
        int k = ps_piece(pc_cur[i].src);
        if (k >= 0 && k < 6) { sw.card[k] = pc_cur[i]; have |= 1 << k; }
    }
    if (!(have >> cur & 1)) return;
    memcpy(sw.name, now, sizeof sw.name);
    memcpy(sw.box, box, sizeof sw.box);
    sw.have = have; sw.from = sw.to = cur; sw.quiet = 0;
    sw.win[0] = win_w; sw.win[1] = win_h;
    sw.foot5 = rb[200][283][1] < 150 ? 57 : -1;
    sw.state = SW_ARMED; sw_ref = rb_slot;
}
/* the slots while two change places: the two sliding over the rest, the chosen one over the other */
static void sw_draw(void)
{
    float t = (float)((now_ms() - sw.t0) / SW_MS);
    t = t < 0 ? 0 : t > 1 ? 1 : t * t * (3 - 2 * t);
    int first = nquads, order[8], n = 0;
    for (int k = 0; k < 6; k++)
        if (k != sw.from && k != sw.to) order[n++] = k;
    order[n++] = sw.to;
    order[n++] = sw.from;
    for (int m = 0; m < n; m++) {
        int k = order[m];
        if (!(sw.have >> k & 1)) continue;
        int j = k == sw.from ? sw.to : k == sw.to ? sw.from : k;
        const float *a = sw.card[k].dst, *as = sw.card[k].src, *b = sw.card[j].dst, *bs = sw.card[j].src;
        float kx = a[2] / as[2], ky = a[3] / as[3], lx = b[2] / bs[2], ly = b[3] / bs[3];
        /* the slot's corner, from its own place to the other's */
        float x = a[0] + (sw_x(k) - as[0]) * kx, y = a[1] + (sw_y(k) - as[1]) * ky;
        x += t * (b[0] + (sw_x(j) - bs[0]) * lx - x);
        y += t * (b[1] + (sw_y(j) - bs[1]) * ly - y);
        kx += t * (lx - kx); ky += t * (ly - ky);
        float d[4] = { x + (as[0] - sw_x(k)) * kx, y + (as[1] - sw_y(k)) * ky, as[2] * kx, as[3] * ky };
        ps_slot_piece(k, as, d, k == sw.from, k == 5 ? sw.foot5 : NO_FOOT);
    }
    for (int q = first; q < nquads; q++) quad_kept[q] = 2;
}
/* the copy a quad shows */
static int quad_from(int i)
{
    return quad_kept[i] == 2 && sw_ref >= 0 ? sw_ref : quad_kept[i] == 1 && ps_kept >= 0 ? ps_kept
         : quad_kept[i] == 3 && bag_kept >= 0 ? bag_kept : art_slot;
}

/* Going back from a Pokemon's choices (to "Move to where?", BACK, CANCEL) the program shows the party screen but
   lays it out as the choices for a while more (a second or two out of ITEM), and the two were mixed on the screen. So
   until it lays it out again the party is drawn as it was last laid out, from the copy of it standing. */
static Pc lay_pc[12]; static int lay_n;     /* the slots' and buttons' pieces then */
static float lay_win[2];
static unsigned lag_until, party_at;       /* (party_at: the last frame the party was drawn as it stood) */

/* A popup over the Bag's list (USE and GIVE, YES and NO) the program lays out by stretching column 8, which smears the
 * dimmed screen across the window, and drawn whole instead it made the picture jump from full width to a small one and
 * back. So the list is drawn as the program laid it out just before, from a copy of the screen taken then and dimmed as
 * the game dims it now, and on that the popup's own pieces from the screen as it is: the question's box, stretched as
 * the list is, and the buttons at the right end. */
static struct { float win[2], x0, y0, k, right, lum; } bag_was;   /* the window then, where the list's pieces were */
/* the brightness of the list's side of the screen: what a popup dims, clear of its box and its buttons */
static float bag_lum(void)
{
    float sum = 0;
    for (int y = 104; y <= 200; y += 32)
        for (int x = 24; x <= 200; x += 44) sum += xy_lum(x, y);
    return sum;
}
/* does a row of the list show at full strength? (Under a popup, and under the figures after a level, none does) */
static int bag_lit(void)
{
    for (int k = 0; k < 6; k++) {
        int pill = 1;
        for (int x = 180; x <= 300; x += 60) {
            const unsigned char *c = rb[21 + 30 * k][x];
            pill &= c[0] >= 160 && c[0] <= 210 && abs(c[0] - c[1]) <= 8 && c[0] - c[2] >= 10 && c[0] - c[2] <= 40;
        }
        if (pill) return 1;
    }
    return 0;
}
static void bag_keep(void)
{
    if (!rb_ok || rb_slot < 0 || copy_frame[rb_slot] != rb_frame || rb_frame < ps_since || btn_rows || !bag_lit()) return;
    const Pc *l = NULL, *r = NULL;
    for (int i = 0; i < pc_n; i++) {
        const float *s = pc_cur[i].src;
        if (s[1] > 0.5f || fabsf(s[3] - 209) > 0.6f) continue;
        if (s[0] < 0.5f && fabsf(s[2] - 286) < 0.6f) l = &pc_cur[i];
        else if (fabsf(s[0] - 286) < 0.6f && fabsf(s[2] - 34) < 0.6f) r = &pc_cur[i];
    }
    if (l && r) {
        bag_was.win[0] = win_w; bag_was.win[1] = win_h;
        bag_was.x0 = l->dst[0]; bag_was.y0 = l->dst[1]; bag_was.k = l->dst[3] / 209; bag_was.right = r->dst[0] + r->dst[2];
    } else if (bag_was.win[0] != win_w || bag_was.win[1] != win_h) return;   /* (split otherwise: where it was stands) */
    bag_kept = rb_slot;
    bag_was.lum = bag_lum();
}
/* the window but for the clock's corner, in up to four parts: what is drawn down there is cut to them */
static int clock_parts(float part[4][4])
{
    part[0][0] = part[0][1] = 0; part[0][2] = win_w; part[0][3] = win_h;
    if (clk[2] <= clk[0] || clk[3] <= clk[1]) return 1;
    float x0 = floorf(clk[0]), y0 = floorf(clk[1]), x1 = ceilf(clk[2]), y1 = ceilf(clk[3]);
    float rest[3][4] = { { 0, y0, x0, y1 }, { x1, y0, win_w, y1 }, { 0, y1, win_w, win_h } };
    part[0][3] = y0;
    memcpy(part[1], rest, sizeof rest);
    return 4;
}
/* a piece of the bottom screen, u0..u1 by v0..v1, on the window rectangle a..b by c..d, its edges moved to whole
   pixels (what it shows with them): an edge inside a pixel is drawn faint, and left a line where two pieces met */
static Quad *art_snapped(float a, float c, float b, float d, float u0, float v0, float u1, float v1)
{
    float ku = (u1 - u0) / (b - a), kv = (v1 - v0) / (d - c);
    float x0 = roundf(a), y0 = roundf(c), x1 = roundf(b), y1 = roundf(d);
    if (x1 <= x0 || y1 <= y0) return NULL;
    Quad *q = q_add(K_ART, x0, y0, x1 - x0, y1 - y0);
    if (q) q_src(q, u0 + (x0 - a) * ku, v0 + (y0 - c) * kv, u0 + (x1 - a) * ku, v0 + (y1 - c) * kv);
    return q;
}
/* a part of the bottom screen, xa..xb by ya..yb, drawn where the program's list layout puts it: as it is up to column c
   (286; 238 in the bottom bar), that column stretched over the window's extra width, then the rest at the right end.
   The first two from the given copy; the right end always from the screen as it is: a popup's buttons are put at that
   end too, over themselves, and the console hides the list's scroll bar and cursor under a popup */
static void bag_part(int copy, float xa, float xb, float ya, float yb)
{
    float x0 = bag_was.x0, y0 = bag_was.y0, k = bag_was.k, right = bag_was.right;
    for (int low = 0; low < 2; low++) {
        float c = low ? 238 : 286, top = low ? 209 : 0, end = low ? 240 : 209;
        float v0 = ya > top ? ya : top, v1 = yb < end ? yb : end;
        if (v1 <= v0) continue;
        for (int i = 0; i < 3; i++) {
            float u0, u1, a, b;
            if (i == 0) { u0 = xa; u1 = xb < c ? xb : c; a = x0 + u0 * k; b = x0 + u1 * k; }
            else if (i == 1) {
                if (xa > c || xb <= c) continue;
                u0 = c - 3000; u1 = c + 3000; a = x0 + c * k; b = right - (320 - c) * k;
            } else { u0 = xa > c ? xa : c; u1 = xb; a = right - (320 - u0) * k; b = right - (320 - u1) * k; }
            if (u1 <= u0 || b <= a) continue;
            Quad *q = art_snapped(a, y0 + v0 * k, b, y0 + v1 * k, u0, v0, u1, v1);
            if (!q) continue;
            q->info[2] = 1 / k;
            if (i == 1) q->ext[0][2] = c + 0.5f;        /* (that one column all the way across) */
            q->misc[2] = bot_res;
            quad_kept[nquads - 1] = (unsigned char)(i == 2 ? 0 : copy);
        }
    }
}
/* the list under a popup: as the screen is now (the game dims it) where the popup covers nothing; and where its
   buttons would show twice, right of column BAG_BTNS_X from row bt to bb short of the right end, from the copy kept
   before the popup, under a black of the given strength to match */
#define BAG_BTNS_X 224     /* (just short of the buttons' shadows and of the cursor round one) */
static void bag_under(float bt, float bb, float shade)
{
    float part[4][4];
    int parts = clock_parts(part);
    for (int p = 0; p < parts; p++) {
        int from = nquads;
        bag_part(0, 0, BAG_BTNS_X, 0, 240);
        bag_part(0, BAG_BTNS_X, 320, 0, bt);
        bag_part(0, BAG_BTNS_X, 320, bb, 240);
        if (bb > bt) {
            bag_part(3, BAG_BTNS_X, 320, bt, bb);
            for (int low = 0; low < 2; low++) {
                float c = low ? 238 : 286, v0 = low && bt < 209 ? 209 : bt, v1 = !low && bb > 209 ? 209 : bb;
                if (v1 <= v0) continue;
                float x = roundf(bag_was.x0 + BAG_BTNS_X * bag_was.k), y = roundf(bag_was.y0 + v0 * bag_was.k);
                float w = roundf(bag_was.right - (320 - c) * bag_was.k) - x, h = roundf(bag_was.y0 + v1 * bag_was.k) - y;
                Quad *q = q_add(K_SOLID, x, y, w, h);
                if (q) { q_src(q, 0, 0, w, h); q_col(q, 0, 0, 0, shade); }
            }
            /* (the bottom bar's swap button, which the console greys, lies across column BAG_BTNS_X; its right rim, under
               CANCEL's shadow there, as the left one's mirror) */
            for (int side = 0; side < 2 && bb > 209; side++) {
                /* (a little wider than the button, to hide all of the copy's, which is not greyed) */
                Quad *q = q_capsule_xy(K_ART, bag_was.x0, bag_was.y0, bag_was.k, bag_was.k, 220, 220, 225, 13.5f, 13.5f, 0, 0);
                if (!q) break;
                q->misc[2] = bot_res;
                float rim = roundf(bag_was.x0 + 228 * bag_was.k);
                if (!side) q_clip(q, 0, 0, rim, win_h);
                else { q_clip(q, rim, 0, win_w, win_h); q_flip_x(q, 220); }
            }
        }
        for (int i = from; i < nquads; i++) q_clip(&quads[i], part[p][0], part[p][1], part[p][2], part[p][3]);
    }
}
/* the whole list as it stood before a popup, all of it from the copy kept then */
static void bag_held(void)
{
    float part[4][4];
    int parts = clock_parts(part);
    for (int p = 0; p < parts; p++) {
        int from = nquads;
        bag_part(3, 0, 320, 0, 240);
        for (int i = from; i < nquads; i++) { quad_kept[i] = 3; q_clip(&quads[i], part[p][0], part[p][1], part[p][2], part[p][3]); }
    }
}
/* the popup's own pieces, from the screen as it is: its question's box (stretched at column 300), its buttons at the
   right end with their shadows, and the game's cursor round one */
static void bag_popup(void)
{
    float x0 = bag_was.x0, y0 = bag_was.y0, k = bag_was.k, right = bag_was.right;
    float h = ps_dark(20, 50) ? 57 : 37;
    float u[3][2] = { { 3, 300 }, { -2700, 3300 }, { 300, 317 } };
    float x[4] = { x0 + 3 * k, x0 + 300 * k, right - 20 * k, right - 3 * k };
    for (int i = 0; i < 3; i++) {
        Quad *q = art_snapped(x[i], y0 + 3 * k, x[i + 1], y0 + h * k, u[i][0], 3, u[i][1], h);
        if (!q) continue;
        q->info[2] = 1 / k;
        if (i == 1) q->ext[0][2] = 300.5f;      /* (that one column all the way across) */
        q->misc[2] = bot_res;
    }
    float ox = right - 320 * k;
    int first = -1, last = -1;
    for (int i = 0; i < 6; i++) {
        if (!(btn_rows >> i & 1)) continue;
        float cy = 74.35f + btn_dy + 30 * i;
        /* (the shadow short of the right end, where the screen's own shows) */
        Quad *q = q_capsule_xy(K_SOLID, ox, y0 + 2 * k, k, k, 242.5f, 306.7f, cy, 11.1f, 13.65f, 0, 6);
        if (q) { q_col(q, 0, 0, 0, 0.4f); q_clip(q, 0, 0, roundf(right - (320 - (cy > 209 ? 238 : 286)) * k), win_h); }
        q = q_capsule_xy(K_ART, ox, y0, k, k, 242.5f, 306.7f, cy, 11.1f, 13.65f, -0.15f, 0);
        if (q) q->misc[2] = bot_res;
        if (first < 0) first = i;
        last = i;
    }
    if (first >= 0) {           /* (of what is round them, the cursor alone: only what is strongly red) */
        float v0 = 55 + btn_dy + 30 * first, v1 = 94 + btn_dy + 30 * last;
        Quad *q = q_add(K_ART, ox + 224 * k, y0 + v0 * k, 96 * k, (v1 - v0) * k);
        if (q) { q_src(q, 224, v0, 320, v1); q->ext[0][0] = 2; q->misc[2] = bot_res; }
    }
}
/* the frame's party screen: what to hold back, and what to draw over it. 1 if anything was drawn */
/* the move list: the orange sides of its five pills down the right of the bottom screen (the four moves known and
   the new one). Over the Bag it is the move to forget (a level up from a Rare Candy, or a machine) */
static int rb_orange(int x, int y)
{
    const unsigned char *c = rb[y][x];
    return c[0] > 50 && c[1] * 100 > c[0] * 40 && c[1] * 100 < c[0] * 75 && c[2] * 3 < c[1];   /* (dimmed too, as
                                                                                                 FORGET comes up) */
}
static int move_list(void)
{
    static const int at[5] = { 20, 59, 99, 139, 190 };
    int n = 0;
    for (int k = 0; k < 5; k++) {
        int l = 0, r = 0;
        for (int d = -1; d <= 1; d++) l |= rb_orange(144 + d, at[k]), r |= rb_orange(314 + d, at[k]);
        n += l && r;
    }
    return n >= 4;     /* (one may be lit, pressed) */
}
/* the move to forget: the Bag's layout cuts up both screens for it, stretching the summary and the list into
   stripes. Drawn instead as it comes after an evolution, the whole top screen with the list in the box on it */
static void forget_draw(float *box_out)
{
    float top[4] = { 0, 0, win_w, win_h };
    float m = win_h / 60, h = 0.42f * win_h;     /* (the box as the program has it by default) */
    float box[4] = { win_w - h * 4 / 3 - m, win_h - h - m, h * 4 / 3, h };
    if (one_win[0] == win_w && one_win[1] == win_h) { memcpy(top, one_top, sizeof top); memcpy(box, one_box, sizeof box); }
    Pan all = { -2, -2, win_w + 4, win_h + 4, 0, 1 };
    static const float BLACK[4] = { 0, 0, 0, 1 };
    pan_solid(&all, BLACK, 1);          /* (round a picture that does not fill the window) */
    /* filling its place, as the program does: what does not fit cut off */
    float k = top[2] / top_sw > top[3] / top_sh ? top[2] / top_sw : top[3] / top_sh;
    float cw = top[2] / k, ch = top[3] / k;
    Quad *q = q_add(K_COPY, top[0], top[1], top[2], top[3]);
    if (q) {
        q_src(q, (top_sw - cw) / 2, (top_sh - ch) / 2, (top_sw + cw) / 2, (top_sh + ch) / 2);
        quad_kept[nquads - 1] = 4;
    }
    q = q_add(K_ART, box[0], box[1], box[2], box[3]);
    if (q) { q_src(q, 0, 0, 320, 240); q->misc[2] = bot_res; }
    memcpy(box_out, box, sizeof box);
}
static int party_layout(void)
{
    static const float MSG_TOP[4] = { 4, 4, 316, 56 }, MSG_LOW[4] = { 4, 204, 276, 236 }, WHOLE[4] = { 0, 0, 320, 240 };
    int col = 0, slots = 0, bag = 0, split = 0;
    for (int i = 0; i < pc_n; i++) {
        const float *src = pc_cur[i].src, *dst = pc_cur[i].dst;
        if (bag_piece(src) == 2) { bag = 1; split |= src[0] < 100; }   /* (split: the list's other layout, at column 8) */
        int k = ps_piece(src);
        if (k >= 0 && k < 6) slots++;
        if (k == 0 || k == 1) memcpy(ps_slot[k], dst, sizeof ps_slot[k]);
        if (k == 6) memcpy(ps_back, dst, sizeof ps_back);
        if (!col && col_row(src) >= 0) {
            col = 1;
            col_map[0] = dst[2] / src[2]; col_map[1] = dst[3] / src[3];
            col_map[2] = dst[0] - src[0] * col_map[0]; col_map[3] = dst[1] - src[1] * col_map[1];
        }
    }
    if (col) {
        col_npcs = 0;
        for (int i = 0; i < pc_n && col_npcs < 16; i++)
            if (pc_cur[i].src[2] >= 2) col_pcs[col_npcs++] = pc_cur[i];
    }
    if (col || slots >= 4 || bag) {
        if (!ps_seen || frame - ps_seen > 4) { ps_since = frame; ps_screen = PS_NONE; ps_odd = 0; ps_black = 0; }
        ps_seen = frame;
    }
    int live = ps_seen && frame - ps_seen <= 4;   /* (a frame now and then has none) */
    if (!live || ps_cards.win[0] != win_w || ps_cards.win[1] != win_h) ps_kept = -1;
    if (!live || ps_next.win[0] != win_w || ps_next.win[1] != win_h) ps_held = -1;
    if (!live) {
        ps_screen = PS_NONE; col_blank = 0; ml_n = 0; col_npcs = 0; ps_msg_top = ps_msg_low = 0; ps_whole = ps_wide = 0;
        btn_rows = 0; bag_tab = -1; again_at = 0; ps_run = 0; bag_kept = -1;
        sw_off(); lay_n = 0; lag_until = 0;
    }
    else if (rb_ok && ps_read_of != rb_frame && rb_frame >= ps_since) {   /* (not a read-back from before) */
        ps_read_of = rb_frame;
        if (ps_all_black()) ps_black = 1;
        else if (!((ps_screen == PS_PARTY || ps_screen == PS_CHOICES) && ps_fading())) {
            /* (between and beside its two lines of text) */
            ps_msg_top = ps_dark(16, 28) && ps_dark(100, 28) && ps_dark(200, 28) && ps_dark(306, 20) && ps_dark(306, 40);
            ps_msg_low = ps_dark(140, 225) && ps_dark(200, 215) && ps_dark(230, 215) && ps_dark(250, 225);
            ps_dim = xy_lum(20, 72) + xy_lum(100, 72) + xy_lum(205, 72) < 3 * 80;
            int s = ps_read(), was = ps_screen;
            /* (coming up out of black the party screen is at first too dim for its green to be told at every point.
               Taken for another screen, it showed the program's own layout for a frame or two) */
            if (s == PS_OTHER && ps_dim && ps_dim_green()) s = ps_black ? PS_PARTY : PS_NONE;
            if (s == PS_PARTY || s == PS_CHOICES) { ps_keep(); ps_black = 0; }
            int came = ps_black && s != PS_PARTY && s != PS_CHOICES && !ps_dim_green();
            if (came) s = PS_OTHER;
            /* (two cards sliding across can cover the points the background is told by) */
            if (s == PS_OTHER && sw.state == SW_SLIDING) s = PS_PARTY;
            /* (another screen must otherwise show twice running before the pieces are given up) */
            if (s == PS_OTHER && ps_screen != PS_OTHER && !ps_odd && !came) ps_odd = 1;
            else if (s != PS_NONE) { ps_screen = s; ps_odd = 0; }
            if (ps_screen != was) lg("frame %u: laid out as the party screen: screen %d", frame, ps_screen);
            /* (backing out of a choices' own submenu takes the program a second or two to lay out) */
            if (was == PS_CHOICES && ps_screen == PS_PARTY) lag_until = frame + 90;
            int still = ps_stood();
            ps_watch(s == PS_PARTY && still && !col && !ps_dim);
            sw_watch(still && !col && !ps_dim);
            if (col || ps_screen == PS_CHOICES) col_read();
            else { col_blank = 0; ml_n = 0; }
            btn_read();
            if (ps_screen == PS_CHOICES) btn_rows &= ~col_blank;   /* (the party behind them has light greys of its own) */
            btn_dy = 0;
            if (!btn_rows && ps_msg_top && ps_screen == PS_OTHER) btn_rows = popup_rows(&btn_dy, &btn_cur);
            /* a pressed button grows and shrinks for a moment, out of where it is looked for: the Bag's popup is still
               there while its question is up and the list stays dimmed */
            {
                static int held_rows, held_dy;
                static unsigned held_at;
                if (btn_rows & btn_rows >> 1) { held_rows = btn_rows; held_dy = btn_dy; held_at = frame; }
                else if (bag && ps_screen == PS_OTHER && ps_msg_top && held_rows && frame - held_at <= 30 && !bag_lit()) {
                    btn_rows = held_rows; btn_dy = held_dy;
                } else held_rows = 0;
            }
            if (ps_screen == PS_OTHER) bag_read();
            else bag_tab = -1;
            if (col) {
                col_junk = 0;
                for (int k = 0; k < 6; k++)
                    if (!ps_pill(240, 66 + 30 * k) || !ps_pill(262, 66 + 30 * k) || !ps_pill(290, 66 + 30 * k)) col_junk = 1;
            }
        }
    }
    /* (the program's column over what the read-back takes for the party screen: see lay_pc. Either the choices have just
       closed, or they are coming up and the read-back has yet to tell of them: that showed the program's dark green
       with no party on it) */
    int opening = ps_kept >= 0 && !ps_stale && frame - party_at <= 4;
    ps_lag = live && col && ps_screen == PS_PARTY && (opening || (!ps_msg_top && frame < lag_until)) && lay_n
             && lay_win[0] == win_w && lay_win[1] == win_h;
    if (ps_lag) col = 0;
    if (!col) col_junk = 1;             /* (until a column is read, one over another screen counts as having gaps) */
    drive();
    int slotted = live && !col && (slots >= 4 || ps_lag);
    int again = slotted && ps_screen == PS_CHOICES && art_slot >= 0;   /* the choices, drawn by us for this frame */
    /* the Bag's item menu (a question at the top, a column of buttons), which its layout smears: drawn whole */
    int qty = live && bag && ps_msg_top && qty_box();
    if (qty) btn_rows = 0;   /* (its arrows change the number: never treated as a column of buttons) */
    int pop = live && bag && ps_msg_top && (qty || (btn_rows & btn_rows >> 1));
    int forget = live && bag && ps_screen == PS_OTHER && art_slot >= 0 && rb_ok && top_src_ok && move_list();
    int whole = !forget && live && ps_screen == PS_OTHER && art_slot >= 0 && (pop || (col ? col_junk : slots >= 4));
    ps_whole = whole;
    if (forget != ps_forget) lg("frame %u: the move to forget over the Bag %s", frame, forget ? "drawn over the whole top screen" : "gone");
    ps_forget = forget;
    if (bag_kept >= 0 && (bag_was.win[0] != win_w || bag_was.win[1] != win_h)) bag_kept = -1;
    if (live && bag && !whole && !forget) bag_keep();
    int wide = whole && pop && !qty && bag_kept >= 0;   /* a popup of the Bag's, drawn full width */
    ps_wide = wide;
    int list = ml_n && (col || again) && art_slot >= 0;
    int msgs = slotted && ps_screen == PS_PARTY && !ps_dim && art_slot >= 0;
    int drawn = nquads;
    if (again) again_at = frame;
    /* the choices' buttons, cut to their own outlines: in the program's place, and by us when it draws none */
    col_mine = !whole && art_slot >= 0 && (again || (col && ps_screen == PS_CHOICES));
    /* the party, washed pale, behind them (only when they are ours: it would cover the program's) */
    if (col_mine && live && ps_screen == PS_CHOICES && ps_kept >= 0) ps_behind();
    if (col_mine)
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < col_npcs; i++) {
                const float *s = col_pcs[i].src, *d = col_pcs[i].dst;
                if (ps_piece(s) >= 0 || (col_row(s) >= 0 && (col_blank >> col_row(s) & 1))) continue;
                if (ps_question(s)) { if (pass == 0) q_box(s, d); }
                else col_piece(s, d, pass);
            }
    /* and the party's slots, each cut to its own */
    slots_mine = slotted && ps_screen == PS_PARTY && art_slot >= 0;
    if (slots_mine && !ps_lag) {        /* (kept for the frames the program is late with them) */
        lay_n = 0;
        for (int i = 0; i < pc_n && lay_n < 12; i++)
            if (ps_piece(pc_cur[i].src) >= 0) lay_pc[lay_n++] = pc_cur[i];
        lay_win[0] = win_w; lay_win[1] = win_h;
        party_at = frame;
    }
    if (ps_lag && slots_mine) {     /* (over whatever it has drawn meanwhile, the clock's corner too) */
        Pan all = { -2, -2, win_w + 4, win_h + 4, 0, 1 };
        pan_solid(&all, PARTY_BG, 1);
    }
    if (slots_mine) {
        const Pc *p = ps_lag ? lay_pc : pc_cur;
        int from = nquads, kept = ps_lag && ps_kept >= 0 && !ps_stale;
        for (int i = 0, n = ps_lag ? lay_n : pc_n; i < n; i++) {
            int k = ps_piece(p[i].src);
            if (k >= 0 && k < 6) {
                int foot5 = k == 5 && ps_msg_low ? (rb_ok && rb[200][283][1] < 150 ? 57 : -1) : NO_FOOT;
                if (sw.state != SW_SLIDING) ps_slot_piece(k, p[i].src, p[i].dst, kept ? ps_kept_cursor(k) : -1, foot5);
            } else if (k == 6 || (k > 6 && !ps_msg_low)) ps_button(k, p[i].src, p[i].dst);
        }
        /* (the picture has the choices on it, coming or going: the party from the copy of it standing) */
        for (int j = from; kept && j < nquads; j++) quad_kept[j] = 1;
        if (sw.state == SW_SLIDING) sw_draw();
    }
    if (list) ml_draw();
    if (msgs && ps_msg_top && ps_slot[0][2] > 0 && ps_slot[1][2] > 0) {
        /* (over the two cut pieces of it, on the first two slots) */
        float x0 = ps_slot[0][0] + 4 * ps_slot[0][2] / 160, x1 = ps_slot[1][0] + (316 - 163) * ps_slot[1][2] / 155;
        float ky = ps_slot[0][3] / 66;
        ps_panel(x0, ps_slot[0][1] + (4 - 5) * ky, x1 - x0, 52 * ky, MSG_TOP, 8);
    }
    if (msgs && ps_msg_low && ps_back[2] > 0) {
        /* (over the buttons it covers on the console, ending short of the back button as there) */
        float k = ps_back[2] / 25.5f;
        float x1 = ps_back[0] - (282.5f - 276) * k;
        ps_panel(x1 - (276 - 4) * k, ps_back[1] + (204 - 211) * k, (276 - 4) * k, 32 * k, MSG_LOW, 8);
    }
    float fw = 0.92f * win_h * 4 / 3, fh = 0.92f * win_h;
    if (fw > 0.96f * win_w) { fw = 0.96f * win_w; fh = fw * 3 / 4; }
    float fx = (win_w - fw) / 2, fy = (win_h - fh) / 2;
    float fg_box[4] = { 0 };
    if (forget) forget_draw(fg_box);
    else if (wide) {
        float lit = bag_lum() / (bag_was.lum > 1 ? bag_was.lum : 1);
        int first = 0, last = 5;        /* the rows of the buttons, with room for the cursor round them */
        while (first < 5 && !(btn_rows >> first & 1)) first++;
        while (last > first && !(btn_rows >> last & 1)) last--;
        float bb = 94 + btn_dy + 30 * last;
        bag_under(55 + btn_dy + 30 * first, bb < 240 ? bb : 240, 1 - (lit < 0.25f ? 0.25f : lit > 1 ? 1 : lit));
        bag_popup();
    } else if (whole) {
        ps_backdrop(DIM);
        ps_panel(fx, fy, fw, fh, WHOLE, 4);
    }
    static int pop_was;
    static unsigned pop_at;
    /* (a fade, black: the move list may be next, which the Bag's layout shows stretched until it is told) */
    int dark = live && bag && !forget && rb_ok && ps_all_black();
    if (!whole && !forget && pop_was && bag) {     /* (the menu just gone, and this frame's pieces already held for it) */
        if (pop_was == 2) bag_under(0, 0, 0);
        else { ps_backdrop(DIM); ps_panel(fx, fy, fw, fh, WHOLE, 4); }
    } else if (!whole && !forget && live && bag && ps_screen == PS_OTHER && (ps_msg_top || (split && frame - pop_at < 90))
               && rb_ok && bag_lit() && bag_kept >= 0) {
        /* (a popup's buttons are on the screen a frame or two before they are told, and the program's pieces cut
           through them; for a while under and after one it also splits the list at column 8, which carries its left
           side across. With the question's box up and the list still lit: the whole of it, as last read) */
        bag_held();
    }
    pop_was = whole && pop ? 1 + wide : 0;
    if (pop_was) pop_at = frame;
    if (dark) {
        Pan all = { -2, -2, win_w + 4, win_h + 4, 0, 1 };
        static const float BLACK[4] = { 0, 0, 0, 1 };
        pan_solid(&all, BLACK, 1);
    }
    EnterCriticalSection(&lay_cs);
    fg_pub.on = forget; fg_pub.n = pc_n;
    memcpy(fg_pub.box, fg_box, sizeof fg_box); memcpy(fg_pub.pc, pc_cur, sizeof pc_cur);
    ml_pub.n = list ? ml_n : 0;
    for (int k = 0; k < ml_pub.n; k++) {
        ml_pub.r[k][0] = 121 * col_map[0] + col_map[2]; ml_pub.r[k][1] = (90 + 30 * k) * col_map[1] + col_map[3];
        ml_pub.r[k][2] = 99 * col_map[0]; ml_pub.r[k][3] = 30 * col_map[1];
    }
    /* (the choices: once the program has begun to lay them out as the party screen, a press could land on a piece) */
    int chosen = !whole && (col || again) && again_at && frame - again_at < 90 && art_slot >= 0;
    cl_pub.on = whole || chosen;
    cl_pub.bag = whole && bag_tab >= 0;
    cl_pub.rows = bag_rows;
    cl_pub.btns = btn_rows;
    cl_pub.dy = btn_dy;
    cl_pub.qty = whole && qty;
    cl_pub.msg = whole && ps_msg_top && !btn_rows && !qty && !faces_right();
    cl_pub.wide = wide;
    if (wide) {
        cl_pub.r[0] = bag_was.x0; cl_pub.r[1] = bag_was.y0; cl_pub.r[2] = 320 * bag_was.k; cl_pub.r[3] = 240 * bag_was.k;
        cl_pub.right = bag_was.right;
    }
    else if (whole) { cl_pub.r[0] = fx; cl_pub.r[1] = fy; cl_pub.r[2] = fw; cl_pub.r[3] = fh; }
    else if (chosen) {
        cl_pub.r[0] = col_map[2]; cl_pub.r[1] = col_map[3];
        cl_pub.r[2] = 320 * col_map[0]; cl_pub.r[3] = 240 * col_map[1];
    }
    LeaveCriticalSection(&lay_cs);
    return nquads > drawn;
}

/* Options, laid out: the program widens its list by stretching the one column of the 3DS picture at x 150. That
   cuts through the left arrows (they come out as long bars) and parts the sentence in the "make these changes?"
   box. We draw the same picture over it, widened at columns that cross nothing: x 140 for the list (between the
   names and the arrows), x 308 for the box (by its right end). */
static int options_is(void)
{
    /* the red cross of its bottom bar (darker under the box's shade), and plain grey where the list is cut */
    const unsigned char *x = rb[224][60];
    if (x[0] < 40 || x[1] * 4 > x[0] || x[2] * 4 > x[0]) return 0;
    for (int y = 75; y <= 195; y += 30) {
        const unsigned char *c = rb[y][140];
        if (abs(c[0] - c[1]) > 14 || abs(c[1] - c[2]) > 14) return 0;
    }
    return 1;
}
/* rows y0..y1 of the bottom screen over the program's pieces, widened at column c (the picture's left end is at
   x0 and its width w on the window, a 3DS pixel kx by ky, its top at y0w) */
static void options_rows(float x0, float y0w, float w, float kx, float ky, float y0, float y1, float c)
{
    float l = x0 + c * kx, r = x0 + w - (320 - c) * kx, over = 24;
    /* first the middle, from the few plain columns left of c, a little wide so that no seam shows where the
       ends meet it; it is sampled as finely down the screen as the ends are, or its lines would not match theirs */
    Quad *q = q_add(K_ART, l - over, y0w + y0 * ky, r - l + 2 * over, (y1 - y0) * ky);
    if (q) { q_src(q, c - 6, y0, c, y1); q->info[2] = 1 / ky; q->misc[2] = bot_res; }
    q = q_add(K_ART, x0, y0w + y0 * ky, c * kx, (y1 - y0) * ky);
    if (q) { q_src(q, 0, y0, c, y1); q->misc[2] = bot_res; }
    q = q_add(K_ART, r, y0w + y0 * ky, (320 - c) * kx, (y1 - y0) * ky);
    if (q) { q_src(q, c, y0, 320, y1); q->misc[2] = bot_res; }
}
static int options_layout(void)
{
    const Pc *l = NULL, *m = NULL, *r = NULL;
    for (int i = 0; i < pc_n; i++) {
        const float *s = pc_cur[i].src;
        if (s[1] > 0.5f || fabsf(s[3] - 206) > 1) continue;
        if (s[0] < 0.5f && fabsf(s[2] - 150) < 1) l = &pc_cur[i];
        else if (fabsf(s[0] - 150) < 1 && s[2] < 2) m = &pc_cur[i];
        else if (fabsf(s[0] - 150) < 1 && fabsf(s[2] - 170) < 1) r = &pc_cur[i];
    }
    if (!l || !m || !r || !rb_ok || art_slot < 0 || !options_is()) return 0;
    float kx = l->dst[2] / l->src[2], ky = l->dst[3] / l->src[3];
    float x0 = l->dst[0], y0 = l->dst[1], w = r->dst[0] + r->dst[2] - x0;
    /* the box: dark where its text is not, and much darker than the list under it */
    int box = ps_dark(16, 28) && ps_dark(100, 28) && ps_dark(200, 28) && ps_dark(306, 20) && ps_dark(306, 40)
              && ps_dark(100, 48) && xy_lum(16, 28) < 0.6f * xy_lum(140, 75);
    /* (to y 211: the bottom bar's own cut, at x 86, runs through the half-shown row above its buttons. The box
       from y 50 down is widened as the list is: its lower edge lets the list show through) */
    if (box) options_rows(x0, y0, w, kx, ky, 0, 50, 308);
    options_rows(x0, y0, w, kx, ky, box ? 50 : 0, 211, 140);
    return 1;
}

/* switched off (usumfix_off.txt): nothing of the party screen's stays in force, and no key of ours stays down */
static void party_off(void)
{
    ps_seen = 0; ps_screen = PS_NONE; ps_whole = ps_wide = ps_forget = 0; col_blank = 0; ml_n = 0; col_npcs = 0; ps_msg_top = ps_msg_low = 0;
    col_mine = slots_mine = 0; ps_kept = ps_held = bag_kept = -1;
    sw_off(); ps_lag = 0; lay_n = 0; lag_until = 0;
    btn_rows = 0; bag_tab = -1; again_at = 0; tg_kind = T_NONE; tg_new = 0; tg_key = 0; scroll_want = 0;
    EnterCriticalSection(&lay_cs);
    ml_pub.n = 0; cl_pub.on = 0; fg_pub.on = 0;
    LeaveCriticalSection(&lay_cs);
}

/* the program's own menu is up: nothing of ours is drawn over it, presses go to it and no key of ours stays
   down; the screen under it is still there, so what was held back stays held back (for the frame it closes on) */
static void party_paused(void)
{
    if (ps_seen && frame - ps_seen <= 4) ps_seen = frame;
    ps_lag = 0;
    tg_kind = T_NONE; tg_new = 0; tg_key = 0; scroll_want = 0;
    EnterCriticalSection(&lay_cs);
    ml_pub.n = 0; cl_pub.on = 0; fg_pub.on = 0;
    LeaveCriticalSection(&lay_cs);
}

static void read_battle_size(void);
static float ui_scale;
/* the frame's decision: from the last read-back, which menu, and our quads for it */
static Scene scene;
static unsigned last_known_frame;   /* the last read-back that showed a battle screen we know */
static void layout_frame(void)
{
    info_box_new[2] = info_box_new[3] = 0;
    q_reset();
    nhit_new = 0;
    npieces = 0;
    int held = xm_hold, held_box = ui_box;
    ui_on = 0; ui_box = 0; xm_hold = 0; lay_off[0] = lay_off[1] = 0; xy_grab = 0; msg_menu = 0; pk_grab = 0;
    /* the X menu, in pieces: drawn anew, presses going to the program as they are */
    /* X Legacy and Y Legacy: their X menu, or their battle buttons, and their party screen and Bag popups */
    if (xy_legacy) {
        static int menu_was;
        if (frame % 120 == 0) read_battle_size();
        if (ui_menu != menu_was) lg("frame %u: the program's menu %s", frame, ui_menu ? "is up" : "has closed");
        menu_was = ui_menu;
        if (!fix_off && ui_menu) {
            xm_hold = held; ui_box = held_box;
            ui_watch = 1;                /* (the program's menu goes on being seen, to tell when it closes) */
            party_paused();
        } else if (!fix_off) {
            if (xn_layout()) { xm_hold = 1; ui_on = 1; }
            else if (xb_layout()) { ui_on = 1; ui_box = 1; }
            if (party_layout()) { ui_on = 1; msg_menu = ps_screen == PS_CHOICES; }
            if (options_layout()) { ui_on = 1; msg_menu = 1; }
            for (int i = 0; i < nquads; i++) {
                quads[i].win[0] = win_w; quads[i].win[1] = win_h;
                memcpy(quads[i].uvm, quad_kept[i] == 4 ? top_uvm : art_uvm, sizeof art_uvm);
            }
            ui_watch = ui_on;            /* (the battle buttons too have to step aside for the program's menu) */
        } else { ui_watch = 0; party_off(); }
        dock_pub.on = xy_grab;
        EnterCriticalSection(&lay_cs);
        pk_pad_on = pk_grab;
        if (pk_grab) pk_navpub = pk_nav;
        LeaveCriticalSection(&lay_cs);
        publish(nhit_new > 0);     /* (presses on what we draw) */
        return;
    }
    /* X and Y: their X menu only */
    if (game_xy) {
        if (!fix_off && xy_layout()) {
            xm_hold = 1; ui_on = 1;
            for (int i = 0; i < nquads; i++) {
                quads[i].win[0] = win_w; quads[i].win[1] = win_h;
                memcpy(quads[i].uvm, art_uvm, sizeof art_uvm);
            }
        }
        publish(0);
        return;
    }
    if (game_on && !fix_off && xm_layout()) {
        xm_hold = 1; ui_on = 1;
        for (int i = 0; i < nquads; i++) {
            quads[i].win[0] = win_w; quads[i].win[1] = win_h;
            memcpy(quads[i].uvm, art_uvm, sizeof art_uvm);
        }
        publish(0);
        return;
    }
    /* only with the bottom screen in a box on the top screen (one screen); in the other layouts the program's own picture is right */
    {
        /* (for the log: why the box is or is not taken over, when that changes) */
        static int last_why = -1;
        int why = !game_on ? 1 : fix_off ? 2 : !rb_ok ? 3 : !seen_bottom ? 4 : box_n > 1 ? 5 : !box_on ? 6 : !top_seen ? 7 : !one_screen() ? 8 : 0;
        if (why != last_why) {
            lg("frame %u: %s (boxes %d, box %.0f,%.0f %.0fx%.0f, top %d %.0f,%.0f %.0fx%.0f)", frame,
               why == 0 ? "one screen, the box is ours" : why == 4 ? "no bottom screen drawn" : why == 5 ? "the bottom screen drawn in pieces" :
               why == 6 ? "the bottom screen not in a box" : why == 7 ? "no top screen" : why == 8 ? "not the one-screen layout" : "off",
               box_n, box[0], box[1], box[2], box[3], top_seen, top_rect[0], top_rect[1], top_rect[2], top_rect[3]);
            last_why = why;
        }
    }
    if (!game_on || fix_off || !rb_ok || !one_screen()) { publish(0); return; }
    static unsigned read_of;
    if (read_of != rb_frame) {
        read_of = rb_frame;
        Scene s = read_scene();
        if (s.sel < 0 && s.state == scene.state) s.sel = scene.sel;   /* the arrow bobs: keep the last place seen */
        if (s.state != scene.state || s.zinfo != scene.zinfo || s.sel != scene.sel || s.big != scene.big || s.big_on != scene.big_on || s.bag != scene.bag || s.ball != scene.ball || s.run != scene.run || s.back != scene.back || s.weather != scene.weather)
            lg("frame %u: %s, bars %d%d%d%d, big %d%s, bag %d, ball %d, weather %d, run %d, back %d, cursor %d", rb_frame, state_name[s.state],
               s.bars[0], s.bars[1], s.bars[2], s.bars[3], s.big, s.big_on ? " (on)" : "", s.bag, s.ball, s.weather, s.run, s.back, s.sel);
        scene = s;
        if (s.state != S_NONE) last_known_frame = rb_frame;
        if (s.state == S_MOVES || s.state == S_ZMOVE || s.state == S_TARGETS) back_save();
    }
    if (frame % 120 == 0) read_battle_size();
    /* the frame: the top screen's picture, inside the window */
    {
        float x0 = top_rect[0], y0 = top_rect[1], x1 = top_rect[0] + top_rect[2], y1 = top_rect[1] + top_rect[3];
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > win_w) x1 = win_w;
        if (y1 > win_h) y1 = win_h;
        if (x1 - x0 < 0.5f * win_w || y1 - y0 < 0.5f * win_h) { x0 = 0; y0 = 0; x1 = win_w; y1 = win_h; }
        lay_off[0] = x0; lay_off[1] = y0; lay_w = x1 - x0; lay_h = y1 - y0;
        static float last[4];
        if (fabsf(last[0] - x0) + fabsf(last[1] - y0) + fabsf(last[2] - lay_w) + fabsf(last[3] - lay_h) > 1) {
            lg("frame %u: battle laid out in %.0f,%.0f %.0fx%.0f of the window's %.0fx%.0f", frame, x0, y0, lay_w, lay_h, win_w, win_h);
            last[0] = x0; last[1] = y0; last[2] = lay_w; last[3] = lay_h;
        }
    }
    float u = lay_h / 720.0f * ui_scale;
    if (file_here("usumfix_hide.txt")) ui_on = 1;   /* (for pictures of the battle: the box held back, nothing drawn) */
    else switch (scene.state) {
    case S_CMD: lay_commands(&scene, u); ui_on = 1; break;
    case S_MOVES: case S_ZMOVE: lay_moves(&scene, u); ui_on = 1; break;
    case S_TARGETS: lay_targets(&scene, u); ui_on = 1; break;
    case S_YESNO: lay_yesno(u); ui_on = 1; break;
    case S_MOVEINFO: lay_moveinfo(&scene, u); ui_on = 1; break;
    case S_IDLE: ui_on = 1; break;                   /* between turns: nothing on screen */
    default:
        /* something else: shortly after a battle screen we know it is most likely a change of screens,
           so keep the box back a moment; then show the program's own box */
        ui_on = last_known_frame && rb_frame - last_known_frame < 10;
        break;
    }
    if (ui_on) pieces_draw();
    /* to the frame's place in the window (the panels' own rectangles too, which their gradients are measured in) */
    for (int i = 0; i < nquads; i++) {
        Quad *q = &quads[i];
        int kind = (int)(q->info[0] + 0.5f);
        q->dst[0] += lay_off[0]; q->dst[1] += lay_off[1];
        if (kind == K_BODY || kind == K_ARTBODY) { q->pad[0][0] += lay_off[0]; q->pad[0][1] += lay_off[1]; }
        q->win[0] = win_w; q->win[1] = win_h;
        memcpy(q->uvm, art_uvm, sizeof art_uvm);
    }
    for (int i = 0; i < nhit_new; i++) { hit_new[i].dst[0] += lay_off[0]; hit_new[i].dst[1] += lay_off[1]; }
    if (info_box_new[2] > 0) { info_box_new[0] += lay_off[0]; info_box_new[1] += lay_off[1]; }
    lay_off[0] = lay_off[1] = 0;
    ui_box = ui_on;
    publish(ui_on);
}

/* ======================================================== OpenGL backend */
typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef float GLfloat;
typedef unsigned char GLboolean;
typedef ptrdiff_t GLsizeiptr, GLintptr;
typedef char GLchar;
typedef struct __GLsync *GLsync;
typedef uint64_t GLuint64;
#define GL_TRIANGLE_STRIP 0x0005
#define GL_SCISSOR_TEST 0x0C11
#define GL_BLEND 0x0BE2
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_STENCIL_TEST 0x0B90
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_RGBA 0x1908
#define GL_RED 0x1903
#define GL_R8 0x8229
#define GL_RGBA8 0x8058
#define GL_UNSIGNED_BYTE 0x1401
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_LINEAR 0x2601
#define GL_NEAREST 0x2600
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_ONE 1
#define GL_FUNC_ADD 0x8006
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_PIXEL_UNPACK_BUFFER 0x88EC
#define GL_PIXEL_UNPACK_BUFFER_BINDING 0x88EF
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_PIXEL_PACK_BUFFER_BINDING 0x88ED
#define GL_MAP_READ_BIT 0x0001
#define GL_STREAM_READ 0x88E1
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#define GL_ALREADY_SIGNALED 0x911A
#define GL_CONDITION_SATISFIED 0x911C
#define GL_CURRENT_PROGRAM 0x8B8D
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#define GL_VERTEX_ARRAY_BINDING 0x85B5
#define GL_ARRAY_BUFFER_BINDING 0x8894
#define GL_ACTIVE_TEXTURE 0x84E0
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_SAMPLER_BINDING 0x8919
#define GL_VIEWPORT 0x0BA2
#define GL_SCISSOR_BOX 0x0C10
#define GL_COLOR_CLEAR_VALUE 0x0C22
#ifndef GL_COLOR_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT 0x00004000
#endif
#define GL_BLEND_SRC_RGB 0x80C9
#define GL_BLEND_DST_RGB 0x80C8
#define GL_BLEND_SRC_ALPHA 0x80CB
#define GL_BLEND_DST_ALPHA 0x80CA
#define GL_BLEND_EQUATION_RGB 0x8009
#define GL_BLEND_EQUATION_ALPHA 0x883D
#define GL_COLOR_WRITEMASK 0x0C23

#define GLFN(ret, name, args) typedef ret (*t_##name) args; static t_##name r_##name;
GLFN(void, glBindFramebuffer, (GLenum, GLuint))
GLFN(void, glBindTexture, (GLenum, GLuint))
GLFN(void, glActiveTexture, (GLenum))
GLFN(void, glUseProgram, (GLuint))
GLFN(GLint, glGetUniformLocation, (GLuint, const GLchar *))
GLFN(void, glUniform1i, (GLint, GLint))
GLFN(void, glUniform2i, (GLint, GLint, GLint))
GLFN(void, glUniform4i, (GLint, GLint, GLint, GLint, GLint))
GLFN(void, glUniform1f, (GLint, GLfloat))
GLFN(void, glUniform2f, (GLint, GLfloat, GLfloat))
GLFN(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat))
GLFN(void, glUniform1fv, (GLint, GLsizei, const GLfloat *))
GLFN(void, glUniform2fv, (GLint, GLsizei, const GLfloat *))
GLFN(void, glUniform4fv, (GLint, GLsizei, const GLfloat *))
GLFN(void, glUniform2iv, (GLint, GLsizei, const GLint *))
GLFN(void, glUniform4iv, (GLint, GLsizei, const GLint *))
GLFN(void, glViewport, (GLint, GLint, GLsizei, GLsizei))
GLFN(void, glScissor, (GLint, GLint, GLsizei, GLsizei))
GLFN(void, glEnable, (GLenum))
GLFN(void, glDisable, (GLenum))
GLFN(void, glBindVertexArray, (GLuint))
GLFN(void, glBindBuffer, (GLenum, GLuint))
GLFN(void, glBlendFunc, (GLenum, GLenum))
GLFN(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum))
GLFN(void, glBlendEquation, (GLenum))
GLFN(void, glBlendEquationSeparate, (GLenum, GLenum))
GLFN(void, glBindSampler, (GLuint, GLuint))
GLFN(void, glColorMask, (GLboolean, GLboolean, GLboolean, GLboolean))
GLFN(void, glDrawArrays, (GLenum, GLint, GLsizei))
GLFN(void, glDrawElements, (GLenum, GLsizei, GLenum, const void *))
GLFN(void, glClear, (GLbitfield))
GLFN(void, glGenTextures, (GLsizei, GLuint *))
GLFN(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *))
GLFN(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *))
GLFN(void, glTexParameteri, (GLenum, GLenum, GLint))
GLFN(void, glPixelStorei, (GLenum, GLint))
GLFN(GLuint, glCreateShader, (GLenum))
GLFN(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *))
GLFN(void, glCompileShader, (GLuint))
GLFN(void, glGetShaderiv, (GLuint, GLenum, GLint *))
GLFN(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))
GLFN(GLuint, glCreateProgram, (void))
GLFN(void, glAttachShader, (GLuint, GLuint))
GLFN(void, glLinkProgram, (GLuint))
GLFN(GLboolean, glIsProgram, (GLuint))
GLFN(void, glGetProgramiv, (GLuint, GLenum, GLint *))
GLFN(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))
GLFN(void, glGenVertexArrays, (GLsizei, GLuint *))
GLFN(void, glGenSamplers, (GLsizei, GLuint *))
GLFN(void, glSamplerParameteri, (GLuint, GLenum, GLint))
GLFN(void, glGetIntegerv, (GLenum, GLint *))
GLFN(GLboolean, glIsEnabled, (GLenum))
GLFN(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat))
GLFN(void, glGetFloatv, (GLenum, GLfloat *))
GLFN(void, glGetBooleanv, (GLenum, GLboolean *))
GLFN(void, glGenFramebuffers, (GLsizei, GLuint *))
GLFN(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))
GLFN(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *))
GLFN(void, glGenBuffers, (GLsizei, GLuint *))
GLFN(void, glBufferData, (GLenum, GLsizeiptr, const void *, GLenum))
GLFN(void *, glMapBufferRange, (GLenum, GLintptr, GLsizeiptr, GLbitfield))
GLFN(GLboolean, glUnmapBuffer, (GLenum))
GLFN(void, glBufferSubData, (GLenum, GLintptr, GLsizeiptr, const void *))
GLFN(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *))
GLFN(GLsync, glFenceSync, (GLenum, GLbitfield))
GLFN(GLenum, glClientWaitSync, (GLsync, GLbitfield, GLuint64))
GLFN(void, glDeleteSync, (GLsync))
GLFN(void, glDrawArraysInstanced, (GLenum, GLint, GLsizei, GLsizei))
GLFN(void, glDrawElementsInstanced, (GLenum, GLsizei, GLenum, const void *, GLsizei))
GLFN(void, glGetActiveUniform, (GLuint, GLuint, GLsizei, GLsizei *, GLint *, GLenum *, GLchar *))
GLFN(void, glGetUniformfv, (GLuint, GLint, GLfloat *))
GLFN(void, glGetUniformiv, (GLuint, GLint, GLint *))
GLFN(void, glUniform1iv, (GLint, GLsizei, const GLint *))
GLFN(void, glUniform3fv, (GLint, GLsizei, const GLfloat *))
GLFN(void, glUniform3iv, (GLint, GLsizei, const GLint *))
GLFN(void, glUniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat *))

#ifdef _WIN32
typedef PROC (WINAPI *wglGPA_t)(LPCSTR);
typedef FARPROC (WINAPI *GPA_t)(HMODULE, LPCSTR);
typedef BOOL (WINAPI *Swap_t)(HDC);
static wglGPA_t real_wglGPA;
static GPA_t real_GPA;
static Swap_t real_Swap;
static void *gp(const char *n)
{
    void *p = real_wglGPA ? (void *)real_wglGPA(n) : NULL;
    if ((uintptr_t)p <= 3 || p == (void *)-1) {
        HMODULE gl = GetModuleHandleA("opengl32.dll");
        p = gl ? (void *)real_GPA(gl, n) : NULL;
    }
    return p;
}
#else
/* EGL's eglGetProcAddress and eglSwapBuffers as the program got them, and the library it found OpenGL ES's own
   functions in */
static void *(*real_egpa)(const char *);
static unsigned (*real_eglSwap)(void *, void *);
static void *gl_lib;
static void *gp(const char *n)
{
    void *p = real_egpa ? real_egpa(n) : NULL;
    if (!p && gl_lib) p = dlsym(gl_lib, n);
    return p;
}
#endif

static unsigned long gl_thread;
#define ON_GL (cur_tid() == gl_thread)
static int gl_drawlog_on;
static GLuint draw_fb, read_fb, cur_prog, active_unit, bound_tex[32], sampler_of[32];
static GLint vp[4], sc[4];
static int scissor_on;

/* the program's composite programs (uniforms "area" and "screen") */
#define NCOMP 16
enum { U_AREA, U_SCREEN, U_UPRIGHT, U_SMOOTH, U_SOURCE, U_WINDOW, U_N };
static const char *u_names[U_N] = { "area", "screen", "upright", "smooth_scale", "source", "window" };
/* the program's UI programs: their "size" uniform (the UI's own pixels), and the vertices last uploaded for the window */
#define NUIP 8
static struct { GLuint prog; GLint loc; float size[2]; } gl_uip[NUIP];
static unsigned char gl_vshadow[65536]; static int gl_vshadow_n;
typedef struct { GLint loc; int kind; float f[4]; } UVal;
static struct { GLuint prog; UVal u[U_N]; unsigned long thread; } comp[NCOMP];
static void *gl_current(void);          /* the graphics context current on this thread */
static int comp_index(GLuint p) { for (int i = 0; i < NCOMP; i++) if (p && comp[i].prog == p) return i; return -1; }
static int is_comp(GLuint p)
{
    int i = comp_index(p);
    return i >= 0 && comp[i].u[U_AREA].loc >= 0 && comp[i].u[U_SCREEN].loc >= 0 && comp[i].u[U_AREA].loc != comp[i].u[U_SCREEN].loc;
}
/* "screen": the screen's size in the program's pixels (400x240 or 428x240 top, 320x240 bottom, times the resolution) */
static int scr_is(const UVal *s, float w) { return s->kind && s->f[1] >= 120 && fabsf(s->f[0] * 240.0f - s->f[1] * w) <= s->f[1] * 2.4f; }
static UVal *comp_uval(GLint loc)
{
    int i = comp_index(cur_prog);
    if (i < 0 || loc < 0) return NULL;
    for (int k = 0; k < U_N; k++) if (comp[i].u[k].loc == loc) return &comp[i].u[k];
    return NULL;
}
static void set_uval(GLint loc, int n, const float *v) { UVal *u = comp_uval(loc); if (u) { u->kind = n; for (int k = 0; k < n && k < 4; k++) u->f[k] = v[k]; } }

static GLuint gl_bottom_tex;               /* the bottom screen's texture, as last drawn */
/* the top screen's, as last drawn, and the small picture its menu bar is read from (bar_quads) */
static GLuint gl_top_tex, g_probe_tex, g_probe_fb, g_probe_pbo;
/* the newest picture the program saved away this frame (see hw_paste), and the points read from it (hw_quads) */
static GLuint hw_gl_tex, g_hw_tex, g_hw_fb, g_hw_pbo; static unsigned hw_gl_frame; static GLsync g_hw_fence;
static int gl_top_screen[4], gl_top_upright;
static unsigned gl_top_frame, g_probe_frame;
static GLsync g_probe_fence;
/* "is a message box up?", worked out on the graphics card from the top screen's picture into a 1x1 one, and the
   window as it was before the kept overlays went on (see msg_init) */
static GLuint g_msg_prog, g_msg_tex, g_msg_fb, g_undo_prog, g_undo_tex;
static GLint g_msg_utop, g_msg_uat, g_undo_uwin, g_undo_ubox;
static int g_undo_w, g_undo_h;
static GLuint g_prog, g_vao, g_samp, g_atlas, g_bagtex, g_rbtex, g_rbfb, g_pbo[NSLOT], g_copy[NSLOT], g_copyfb[NSLOT];
static GLsync g_fence[NSLOT];
static unsigned g_pbo_frame[NSLOT];
static int g_busy[NSLOT];
static GLint g_uU, g_ubot, g_uatlas;
static int g_ready, g_failed;
static int g_copy_w[NSLOT];             /* each copy's width now */
static void *gl_ctx;                    /* the context ours are in */

static GLuint gl_compile(GLenum type, const char *src)
{
    GLuint s = r_glCreateShader(type);
    r_glShaderSource(s, 1, &src, NULL);
    r_glCompileShader(s);
    GLint ok = 0; r_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char b[2048]; r_glGetShaderInfoLog(s, sizeof b, NULL, b); lg("GL shader: %s", b); return 0; }
    return s;
}
/* The game's message boxes (the white one people talk in, the striped one signs use) are part of its own top screen.
   An overlay we keep over one (see uik_keep) covers the start of its words. So the graphics card looks at rows the
   text never reaches: in a box each is one colour from side to side, light inside and darker at the edge. Four rows,
   two along its top and two along its bottom, find a box in its place; three along the top find the signs' on its way
   up from below. The card writes its answer into a picture of one pixel, and where that says box, the window is put
   back as it was before the kept overlays went on. The program never waits for the card. */
#define GL_TRIANGLES 0x0004
#define GL_RGB8 0x8051
#ifndef GL_RGB
#define GL_RGB 0x1907
#endif
#define MSG_ACROSS 7                    /* points across each row */
#define MSG_ROWS 16                     /* 4 for a box in its place, then 3 for each step of the signs' way up */
GLFN(void, glCopyTexSubImage2D, (GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei))
GLFN(GLenum, glGetError, (void))
static const char *msg_vs =
    "#version 300 es\n"
    "out vec2 v_uv;\n"
    "void main(){\n"
    " vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);\n"
    " v_uv = p * 0.5 + 0.5;\n"
    " gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n";
static const char *msg_fs =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform sampler2D u_top; uniform vec2 u_at[112]; out vec4 o;\n"
    "void main(){\n"
    " float m[16]; bool p[16];\n"
    " for (int r = 0; r < 16; r++) {\n"
    "  float lo = 1.0, hi = 0.0, sum = 0.0;\n"
    "  for (int i = 0; i < 7; i++) {\n"
    "   float v = dot(textureLod(u_top, u_at[r * 7 + i], 0.0).rgb, vec3(0.299, 0.587, 0.114));\n"
    "   lo = min(lo, v); hi = max(hi, v); sum += v;\n"
    "  }\n"
    "  m[r] = sum / 7.0; p[r] = hi - lo <= 0.07;\n"
    " }\n"
    " bool box = p[0] && p[1] && p[2] && p[3] && m[1] > 0.6 && m[2] > 0.6 && m[1] - m[0] > 0.08 && m[2] - m[3] > 0.08;\n"
    " for (int r = 4; r < 16; r += 3)\n"
    "  box = box || (p[r] && p[r + 1] && p[r + 2] && m[r + 1] > 0.6 && m[r + 2] > 0.6 && m[r + 1] - m[r] > 0.06);\n"
    " o = vec4(box ? 1.0 : 0.0);\n"
    "}\n";
static const char *undo_fs =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform sampler2D u_win; uniform sampler2D u_box; in vec2 v_uv; out vec4 o;\n"
    "void main(){\n"
    " if (texelFetch(u_box, ivec2(0), 0).r < 0.5) discard;\n"
    " o = vec4(texture(u_win, v_uv).rgb, 1.0);\n"
    "}\n";
static GLuint msg_link(const char *fs_src)
{
    GLuint vs = gl_compile(GL_VERTEX_SHADER, msg_vs), fs = gl_compile(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) return 0;
    GLuint prog = r_glCreateProgram();
    r_glAttachShader(prog, vs); r_glAttachShader(prog, fs);
    r_glLinkProgram(prog);
    GLint ok = 0; r_glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { lg("GL: the message box check did not link"); return 0; }
    return prog;
}
static void msg_init(void)
{
    if (!r_glCopyTexSubImage2D) r_glCopyTexSubImage2D = (t_glCopyTexSubImage2D)gp("glCopyTexSubImage2D");
    if (!r_glUniform2fv) r_glUniform2fv = (t_glUniform2fv)gp("glUniform2fv");
    if (!r_glGetError) r_glGetError = (t_glGetError)gp("glGetError");
    if (!r_glCopyTexSubImage2D || !r_glUniform2fv || !r_glGetError) return;
    g_msg_prog = msg_link(msg_fs);
    g_undo_prog = msg_link(undo_fs);
    if (!g_msg_prog || !g_undo_prog) { g_msg_prog = 0; return; }
    g_msg_utop = r_glGetUniformLocation(g_msg_prog, "u_top");
    g_msg_uat = r_glGetUniformLocation(g_msg_prog, "u_at");
    g_undo_uwin = r_glGetUniformLocation(g_undo_prog, "u_win");
    g_undo_ubox = r_glGetUniformLocation(g_undo_prog, "u_box");
    r_glGenTextures(1, &g_msg_tex);
    r_glBindTexture(GL_TEXTURE_2D, g_msg_tex);
    r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    r_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    r_glGenFramebuffers(1, &g_msg_fb);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_msg_fb);
    r_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_msg_tex, 0);
    r_glGenTextures(1, &g_undo_tex);
    g_undo_w = g_undo_h = 0;
}

static int gl_load(void)
{
#define L(n) if (!r_##n) r_##n = (t_##n)gp(#n); if (!r_##n) { lg("GL: no %s", #n); return 0; }
    L(glGenTextures) L(glTexImage2D) L(glTexSubImage2D) L(glTexParameteri) L(glPixelStorei) L(glCreateShader) L(glShaderSource)
    L(glCompileShader) L(glGetShaderiv) L(glGetShaderInfoLog) L(glCreateProgram) L(glAttachShader) L(glLinkProgram)
    L(glGetProgramiv) L(glGetProgramInfoLog) L(glGenVertexArrays) L(glGenSamplers) L(glSamplerParameteri)
    L(glGetIntegerv) L(glIsEnabled) L(glGetBooleanv) L(glGenFramebuffers) L(glFramebufferTexture2D) L(glReadPixels)
    L(glGenBuffers) L(glBufferData) L(glMapBufferRange) L(glUnmapBuffer) L(glFenceSync) L(glClientWaitSync) L(glDeleteSync)
    L(glUseProgram) L(glIsProgram) L(glGetActiveUniform) L(glGetUniformfv) L(glGetUniformiv) L(glBindVertexArray) L(glBindTexture) L(glActiveTexture) L(glBindSampler) L(glUniform4fv) L(glUniform1i) L(glUniform4i)
    L(glViewport) L(glScissor) L(glEnable) L(glDisable) L(glBlendFuncSeparate) L(glBlendEquationSeparate) L(glColorMask)
    L(glDrawArrays) L(glBindFramebuffer) L(glBindBuffer) L(glGetUniformLocation) L(glClear) L(glClearColor) L(glGetFloatv)
#undef L
    return 1;
}
static int gl_init(void)
{
    if (g_ready) return 1;
    if (g_failed) return 0;
    g_failed = 1;
    if (!gl_load()) return 0;
    GLuint vs = gl_compile(GL_VERTEX_SHADER, gl_vs), fs = gl_compile(GL_FRAGMENT_SHADER, gl_fs);
    if (!vs || !fs) return 0;
    g_prog = r_glCreateProgram();
    r_glAttachShader(g_prog, vs); r_glAttachShader(g_prog, fs);
    r_glLinkProgram(g_prog);
    GLint ok = 0; r_glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) { char b[2048]; r_glGetProgramInfoLog(g_prog, sizeof b, NULL, b); lg("GL link: %s", b); return 0; }
    g_uU = r_glGetUniformLocation(g_prog, "U");
    g_ubot = r_glGetUniformLocation(g_prog, "u_bot");
    g_uatlas = r_glGetUniformLocation(g_prog, "u_atlas");
    r_glGenVertexArrays(1, &g_vao);
    r_glGenSamplers(1, &g_samp);
    r_glSamplerParameteri(g_samp, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    r_glSamplerParameteri(g_samp, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    r_glSamplerParameteri(g_samp, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    r_glSamplerParameteri(g_samp, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    GLint ub = 0, ua = 4, rl = 0;
    r_glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &ub);
    r_glGetIntegerv(GL_UNPACK_ALIGNMENT, &ua);
    r_glGetIntegerv(GL_UNPACK_ROW_LENGTH, &rl);
    r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    r_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    r_glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    r_glGenTextures(1, &g_atlas);
    r_glBindTexture(GL_TEXTURE_2D, g_atlas);
    r_glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, ATLAS_W, ATLAS_H, 0, GL_RED, GL_UNSIGNED_BYTE, atlas_px);
    r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    r_glGenTextures(1, &g_bagtex);                  /* (the Bag's item pictures) */
    r_glBindTexture(GL_TEXTURE_2D, g_bagtex);
    r_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, BAG_TW, BAG_TH, 0, GL_RGBA, GL_UNSIGNED_BYTE, bag_tex);
    r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    r_glGenTextures(1, &g_rbtex);
    r_glBindTexture(GL_TEXTURE_2D, g_rbtex);
    r_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 320, 240, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)ub);
    r_glPixelStorei(GL_UNPACK_ALIGNMENT, ua);
    r_glPixelStorei(GL_UNPACK_ROW_LENGTH, rl);
    r_glGenFramebuffers(1, &g_rbfb);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_rbfb);
    r_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_rbtex, 0);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw_fb);
    r_glGenBuffers(NSLOT, g_pbo);
    for (int i = 0; i < NSLOT; i++) {
        r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_pbo[i]);
        r_glBufferData(GL_PIXEL_PACK_BUFFER, 320 * 240 * 4, NULL, GL_STREAM_READ);
    }
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    r_glGenTextures(NSLOT, g_copy);
    r_glGenFramebuffers(NSLOT, g_copyfb);
    r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    for (int i = 0; i < NSLOT; i++) {
        r_glBindTexture(GL_TEXTURE_2D, g_copy[i]);
        r_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, CW, CH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        g_copy_w[i] = CW;
        r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_copyfb[i]);
        r_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_copy[i], 0);
    }
    if (xy_legacy) {   /* the small picture the X menu's bar is read from */
        r_glGenTextures(1, &g_probe_tex);
        r_glBindTexture(GL_TEXTURE_2D, g_probe_tex);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        r_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, BAR_N, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        r_glGenFramebuffers(1, &g_probe_fb);
        r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_probe_fb);
        r_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_probe_tex, 0);
        r_glGenBuffers(1, &g_probe_pbo);
        r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_probe_pbo);
        r_glBufferData(GL_PIXEL_PACK_BUFFER, 4 * BAR_N, NULL, GL_STREAM_READ);
        r_glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        msg_init();
        r_glGenTextures(1, &g_hw_tex);
        r_glBindTexture(GL_TEXTURE_2D, g_hw_tex);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        r_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, HW_W, HW_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        r_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        r_glGenFramebuffers(1, &g_hw_fb);
        r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_hw_fb);
        r_glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_hw_tex, 0);
        r_glGenBuffers(1, &g_hw_pbo);
        r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_hw_pbo);
        r_glBufferData(GL_PIXEL_PACK_BUFFER, 4 * HW_W * HW_H, NULL, GL_STREAM_READ);
        r_glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
    r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)ub);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw_fb);
    g_failed = 0; g_ready = 1;
    gl_ctx = gl_current();
    lg("GL: our drawing is ready");
    return 1;
}

/* the program's state, kept round our drawing */
static struct {
    GLint prog, vao, unit, tex0, tex1, samp0, samp1, dfb, rfb, vp[4], sc[4], pack, packalign;
    GLint bsrc, bdst, bsrca, bdsta, beq, beqa;
    GLboolean blend, scissor, cull, depth, stencil, mask[4];
} gs;
static void gl_save(void)
{
    r_glGetIntegerv(GL_CURRENT_PROGRAM, &gs.prog);
    r_glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &gs.vao);
    r_glGetIntegerv(GL_ACTIVE_TEXTURE, &gs.unit);
    r_glActiveTexture(GL_TEXTURE0); r_glGetIntegerv(GL_TEXTURE_BINDING_2D, &gs.tex0); r_glGetIntegerv(GL_SAMPLER_BINDING, &gs.samp0);
    r_glActiveTexture(GL_TEXTURE0 + 1); r_glGetIntegerv(GL_TEXTURE_BINDING_2D, &gs.tex1); r_glGetIntegerv(GL_SAMPLER_BINDING, &gs.samp1);
    r_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &gs.dfb);
    r_glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &gs.rfb);
    r_glGetIntegerv(GL_VIEWPORT, gs.vp);
    r_glGetIntegerv(GL_SCISSOR_BOX, gs.sc);
    r_glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &gs.pack);
    r_glGetIntegerv(GL_PACK_ALIGNMENT, &gs.packalign);
    r_glGetIntegerv(GL_BLEND_SRC_RGB, &gs.bsrc); r_glGetIntegerv(GL_BLEND_DST_RGB, &gs.bdst);
    r_glGetIntegerv(GL_BLEND_SRC_ALPHA, &gs.bsrca); r_glGetIntegerv(GL_BLEND_DST_ALPHA, &gs.bdsta);
    r_glGetIntegerv(GL_BLEND_EQUATION_RGB, &gs.beq); r_glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &gs.beqa);
    gs.blend = r_glIsEnabled(GL_BLEND); gs.scissor = r_glIsEnabled(GL_SCISSOR_TEST);
    gs.cull = r_glIsEnabled(GL_CULL_FACE); gs.depth = r_glIsEnabled(GL_DEPTH_TEST); gs.stencil = r_glIsEnabled(GL_STENCIL_TEST);
    r_glGetBooleanv(GL_COLOR_WRITEMASK, gs.mask);
}
static void gl_restore(void)
{
    r_glUseProgram((GLuint)gs.prog);
    r_glBindVertexArray((GLuint)gs.vao);
    r_glActiveTexture(GL_TEXTURE0 + 1); r_glBindTexture(GL_TEXTURE_2D, (GLuint)gs.tex1); r_glBindSampler(1, (GLuint)gs.samp1);
    r_glActiveTexture(GL_TEXTURE0); r_glBindTexture(GL_TEXTURE_2D, (GLuint)gs.tex0); r_glBindSampler(0, (GLuint)gs.samp0);
    r_glActiveTexture((GLenum)gs.unit);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)gs.dfb);
    r_glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)gs.rfb);
    r_glViewport(gs.vp[0], gs.vp[1], gs.vp[2], gs.vp[3]);
    r_glScissor(gs.sc[0], gs.sc[1], gs.sc[2], gs.sc[3]);
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)gs.pack);
    r_glPixelStorei(GL_PACK_ALIGNMENT, gs.packalign);
    r_glBlendFuncSeparate((GLenum)gs.bsrc, (GLenum)gs.bdst, (GLenum)gs.bsrca, (GLenum)gs.bdsta);
    r_glBlendEquationSeparate((GLenum)gs.beq, (GLenum)gs.beqa);
    if (gs.blend) r_glEnable(GL_BLEND); else r_glDisable(GL_BLEND);
    if (gs.scissor) r_glEnable(GL_SCISSOR_TEST); else r_glDisable(GL_SCISSOR_TEST);
    if (gs.cull) r_glEnable(GL_CULL_FACE); else r_glDisable(GL_CULL_FACE);
    if (gs.depth) r_glEnable(GL_DEPTH_TEST); else r_glDisable(GL_DEPTH_TEST);
    if (gs.stencil) r_glEnable(GL_STENCIL_TEST); else r_glDisable(GL_STENCIL_TEST);
    r_glColorMask(gs.mask[0], gs.mask[1], gs.mask[2], gs.mask[3]);
}
static void gl_quad(const Quad *q)
{
    r_glUniform4fv(g_uU, NU, (const GLfloat *)q);
    r_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
/* the copy and the read-back: the bottom screen drawn upright into a copy of ours (CWxCH), and that
   drawn small (320x240) and read through a pixel buffer, picked up a frame or two later without
   making the program wait; we draw from the copy whose read-back we have, so what we show always
   matches what we read */
/* a copy as fine as the program draws the bottom screen (four times the 3DS's at least, nine at most): shrunk into a
   coarser one with a single sample, its letters came out ragged above 720p */
static int copy_width(void)
{
    float k = bot_res < 4 ? 4 : bot_res > 9 ? 9 : bot_res;
    return (int)lrintf(320 * k);
}
static void gl_copy_issue(void)
{
    int slot = -1;
    for (int i = 0; i < NSLOT; i++) if (!g_busy[i] && i != art_slot && i != ps_kept && i != ps_held && i != sw_ref && i != bag_kept) { slot = i; break; }
    if (slot < 0 || !gl_bottom_tex) return;
    r_glDisable(GL_BLEND);
    Quad q; memset(&q, 0, sizeof q);
    q.info[0] = K_COPY; q.info[2] = 1;
    q.src[2] = 320; q.src[3] = 240;
    /* the program's texture into our copy */
    int w = copy_width(), h = w * 3 / 4;
    r_glActiveTexture(GL_TEXTURE0);
    if (g_copy_w[slot] != w) {
        GLint ub = 0;
        r_glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &ub);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        r_glBindTexture(GL_TEXTURE_2D, g_copy[slot]);
        r_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)ub);
        g_copy_w[slot] = w;
    }
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_copyfb[slot]);
    r_glViewport(0, 0, w, h);
    r_glBindTexture(GL_TEXTURE_2D, gl_bottom_tex);
    q.dst[2] = (float)w; q.dst[3] = (float)h; q.win[0] = (float)w; q.win[1] = (float)h;
    memcpy(q.uvm, bot_uvm, sizeof bot_uvm);
    gl_quad(&q);
    /* the copy, small, to read */
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_rbfb);
    r_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_rbfb);
    r_glViewport(0, 0, 320, 240);
    r_glBindTexture(GL_TEXTURE_2D, g_copy[slot]);
    q.dst[2] = 320; q.dst[3] = 240; q.win[0] = 320; q.win[1] = 240;
    memcpy(q.uvm, art_uvm_gl, sizeof art_uvm_gl);
    gl_quad(&q);
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_pbo[slot]);
    r_glPixelStorei(GL_PACK_ALIGNMENT, 4);
    r_glReadPixels(0, 0, 320, 240, GL_RGBA, GL_UNSIGNED_BYTE, (void *)0);
    g_fence[slot] = r_glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    g_busy[slot] = 1; g_pbo_frame[slot] = copy_frame[slot] = frame;
}
static void gl_probe_issue(void)
{
    if (g_probe_fence || !bar_on || gl_top_frame != frame || !gl_top_tex) return;
    Quad q[BAR_N];
    bar_quads(q, gl_top_screen, gl_top_upright);
    r_glDisable(GL_BLEND);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_probe_fb);
    r_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_probe_fb);
    r_glViewport(0, 0, BAR_N, 1);
    r_glActiveTexture(GL_TEXTURE0); r_glBindTexture(GL_TEXTURE_2D, gl_top_tex);
    for (int i = 0; i < BAR_N; i++) gl_quad(&q[i]);
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_probe_pbo);
    r_glPixelStorei(GL_PACK_ALIGNMENT, 4);
    r_glReadPixels(0, 0, BAR_N, 1, GL_RGBA, GL_UNSIGNED_BYTE, (void *)0);
    g_probe_fence = r_glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    g_probe_frame = frame;
}
static void gl_probe_collect(void)
{
    if (!g_probe_fence) return;
    GLenum r = r_glClientWaitSync(g_probe_fence, 0, 0);
    if (r != GL_ALREADY_SIGNALED && r != GL_CONDITION_SATISFIED) return;
    r_glDeleteSync(g_probe_fence); g_probe_fence = 0;
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_probe_pbo);
    const unsigned char *m = (const unsigned char *)r_glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 4 * BAR_N, GL_MAP_READ_BIT);
    if (m) {
        unsigned char px[4 * BAR_N];
        memcpy(px, m, sizeof px);
        r_glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        bar_read(px, g_probe_frame);
    }
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}
static void gl_hw_issue(void)
{
    if (g_hw_fence || !g_hw_fb || !xy_legacy || fix_off || hw_gl_frame != frame || !hw_gl_tex || gl_top_frame != frame) return;
    Quad q[HW_QUADS];
    hw_quads(q, gl_top_screen, gl_top_upright);
    r_glDisable(GL_BLEND);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_hw_fb);
    r_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_hw_fb);
    r_glViewport(0, 0, HW_W, HW_H);
    r_glActiveTexture(GL_TEXTURE0); r_glBindTexture(GL_TEXTURE_2D, hw_gl_tex);
    for (int i = 0; i < HW_QUADS; i++) gl_quad(&q[i]);
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_hw_pbo);
    r_glPixelStorei(GL_PACK_ALIGNMENT, 4);
    r_glReadPixels(0, 0, HW_W, HW_H, GL_RGBA, GL_UNSIGNED_BYTE, (void *)0);
    g_hw_fence = r_glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}
static void gl_hw_collect(void)
{
    if (!g_hw_fence) return;
    GLenum r = r_glClientWaitSync(g_hw_fence, 0, 0);
    if (r != GL_ALREADY_SIGNALED && r != GL_CONDITION_SATISFIED) return;
    r_glDeleteSync(g_hw_fence); g_hw_fence = 0;
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_hw_pbo);
    const unsigned char *m = (const unsigned char *)r_glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 4 * HW_W * HW_H, GL_MAP_READ_BIT);
    if (m) {
        static unsigned char px[4 * HW_W * HW_H];
        /* (OpenGL reads it bottom row first) */
        for (int r = 0; r < HW_H; r++) memcpy(px + 4 * HW_W * r, m + 4 * HW_W * (HW_H - 1 - r), 4 * HW_W);
        r_glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        hw_decide(px);
    }
    r_glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}
static void gl_copy_collect(void)
{
    int done[NSLOT] = { 0 }, best = -1;
    for (int i = 0; i < NSLOT; i++) {
        if (!g_busy[i]) continue;
        GLenum r = r_glClientWaitSync(g_fence[i], 0, 0);
        if (r != GL_ALREADY_SIGNALED && r != GL_CONDITION_SATISFIED) continue;
        done[i] = 1;
        if (best < 0 || g_pbo_frame[i] > g_pbo_frame[best]) best = i;
    }
    if (best >= 0) {
        r_glBindBuffer(GL_PIXEL_PACK_BUFFER, g_pbo[best]);
        const unsigned char *m = (const unsigned char *)r_glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 320 * 240 * 4, GL_MAP_READ_BIT);
        if (m) {
            for (int y = 0; y < 240; y++) memcpy(rb[y], m + (size_t)(239 - y) * 320 * 4, 320 * 4);   /* GL rows go up */
            r_glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            rb_frame = g_pbo_frame[best]; rb_ok = 1; rb_slot = best;
            if (art_slot < 0 || !xy_frozen()) art_slot = best;
            rb_arrived();
        }
        r_glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
    for (int i = 0; i < NSLOT; i++) if (done[i]) { r_glDeleteSync(g_fence[i]); g_fence[i] = 0; g_busy[i] = 0; }
}

/* the program's calls we watch */
static void W_glBindFramebuffer(GLenum t, GLuint f)
{
    if (ON_GL) {
        if (t == GL_FRAMEBUFFER || t == GL_DRAW_FRAMEBUFFER) draw_fb = f;
        if (t == GL_FRAMEBUFFER || t == GL_READ_FRAMEBUFFER) read_fb = f;
    }
    r_glBindFramebuffer(t, f);
}
static void W_glBindTexture(GLenum t, GLuint tex) { if (ON_GL && t == GL_TEXTURE_2D && active_unit < 32) bound_tex[active_unit] = tex; r_glBindTexture(t, tex); }
static void W_glActiveTexture(GLenum u) { if (ON_GL) active_unit = u - GL_TEXTURE0; r_glActiveTexture(u); }
static void W_glBindSampler(GLuint u, GLuint s) { if (ON_GL && u < 32) sampler_of[u] = s; r_glBindSampler(u, s); }
static void W_glUseProgram(GLuint p) { if (ON_GL) cur_prog = p; r_glUseProgram(p); }
static GLint W_glGetUniformLocation(GLuint p, const GLchar *n)
{
    GLint l = r_glGetUniformLocation(p, n);
    if (n && !strcmp(n, "size") && l >= 0) {
        int i;
        for (i = 0; i < NUIP && gl_uip[i].prog && gl_uip[i].prog != p; i++) {}
        if (i < NUIP) { gl_uip[i].prog = p; gl_uip[i].loc = l; gl_uip[i].size[0] = gl_uip[i].size[1] = 0; }
    }
    for (int k = 0; k < U_N; k++) if (n && !strcmp(n, u_names[k])) {
        int i = comp_index(p);
        if (i >= 0 && comp[i].thread != cur_tid())
            for (int j = 0; j < U_N; j++) { comp[i].u[j].loc = -1; comp[i].u[j].kind = 0; }
        if (i < 0) for (i = 0; i < NCOMP; i++) if (!comp[i].prog) {
            comp[i].prog = p;
            for (int j = 0; j < U_N; j++) { comp[i].u[j].loc = -1; comp[i].u[j].kind = 0; }
            break;
        }
        if (i >= 0 && i < NCOMP) { comp[i].u[k].loc = l; comp[i].thread = cur_tid(); }
    }
    return l;
}
/* what was noted of a program that had this number before (only one program at a time has it) */
static void gl_drop_prog(GLuint p)
{
    int i = comp_index(p), n = 0;
    if (i >= 0) memset(&comp[i], 0, sizeof comp[i]);
    for (i = 0; i < NUIP; i++) if (gl_uip[i].prog && gl_uip[i].prog != p) gl_uip[n++] = gl_uip[i];
    memset(gl_uip + n, 0, (NUIP - n) * sizeof gl_uip[0]);
}
static GLuint W_glCreateProgram(void)
{
    GLuint p = r_glCreateProgram();
    if (p) gl_drop_prog(p);
    return p;
}
static void W_glUniform1i(GLint l, GLint a) { if (ON_GL) { float f = (float)a; set_uval(l, 1, &f); } r_glUniform1i(l, a); }
static void gl_ui_size(GLint l, float a, float b);
static void W_glUniform2i(GLint l, GLint a, GLint b) { if (ON_GL) { float v[2] = { (float)a, (float)b }; set_uval(l, 2, v); gl_ui_size(l, v[0], v[1]); } r_glUniform2i(l, a, b); }
static void W_glUniform4i(GLint l, GLint a, GLint b, GLint c, GLint d) { if (ON_GL) { float v[4] = { (float)a, (float)b, (float)c, (float)d }; set_uval(l, 4, v); } r_glUniform4i(l, a, b, c, d); }
static void W_glUniform1f(GLint l, GLfloat a) { if (ON_GL) set_uval(l, 1, &a); r_glUniform1f(l, a); }
static void gl_ui_size(GLint l, float a, float b)
{
    for (int i = 0; i < NUIP && gl_uip[i].prog; i++) if (gl_uip[i].prog == cur_prog && gl_uip[i].loc == l) { gl_uip[i].size[0] = a; gl_uip[i].size[1] = b; }
}
static void W_glUniform2f(GLint l, GLfloat a, GLfloat b) { if (ON_GL) { float v[2] = { a, b }; set_uval(l, 2, v); gl_ui_size(l, a, b); } r_glUniform2f(l, a, b); }
static void W_glUniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { if (ON_GL) { float v[4] = { a, b, c, d }; set_uval(l, 4, v); } r_glUniform4f(l, a, b, c, d); }
static void W_glUniform1fv(GLint l, GLsizei n, const GLfloat *v) { if (ON_GL && n == 1) set_uval(l, 1, v); r_glUniform1fv(l, n, v); }
static void W_glUniform2fv(GLint l, GLsizei n, const GLfloat *v) { if (ON_GL && n == 1) { set_uval(l, 2, v); gl_ui_size(l, v[0], v[1]); } r_glUniform2fv(l, n, v); }
static void W_glUniform4fv(GLint l, GLsizei n, const GLfloat *v) { if (ON_GL && n == 1) set_uval(l, 4, v); r_glUniform4fv(l, n, v); }
static void W_glUniform2iv(GLint l, GLsizei n, const GLint *v) { if (ON_GL && n == 1) { float f[2] = { (float)v[0], (float)v[1] }; set_uval(l, 2, f); gl_ui_size(l, f[0], f[1]); } r_glUniform2iv(l, n, v); }
static void W_glUniform4iv(GLint l, GLsizei n, const GLint *v) { if (ON_GL && n == 1) { float f[4] = { (float)v[0], (float)v[1], (float)v[2], (float)v[3] }; set_uval(l, 4, f); } r_glUniform4iv(l, n, v); }
static void W_glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { if (ON_GL) { vp[0] = x; vp[1] = y; vp[2] = w; vp[3] = h; } r_glViewport(x, y, w, h); }
static void W_glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { if (ON_GL) { sc[0] = x; sc[1] = y; sc[2] = w; sc[3] = h; } r_glScissor(x, y, w, h); }
static void W_glEnable(GLenum c) { if (ON_GL && c == GL_SCISSOR_TEST) scissor_on = 1; r_glEnable(c); }
static void W_glDisable(GLenum c) { if (ON_GL && c == GL_SCISSOR_TEST) scissor_on = 0; r_glDisable(c); }
static void W_glClear(GLbitfield m)
{
    if (ON_GL && draw_fb == 0) {
        /* the window cleared whole: its size */
        if (!scissor_on && vp[0] == 0 && vp[1] == 0 && vp[2] > 0 && vp[3] > 0) { win_w = (float)vp[2]; win_h = (float)vp[3]; }
        /* the little square the program marks a touch with, on the box */
        if (scissor_on && sc[2] <= 16 && sc[3] <= 16 && (ui_on || (xy_closed && frame - xy_closed < 40) || (box_blank && frame - box_blank < 2))) return;
    }
    r_glClear(m);
}
/* the viewport filled with a colour, the program's state left as it was */
static void gl_fill(const float *col)
{
    if (!r_glClearColor || !r_glGetFloatv || !r_glClear) return;
    GLfloat was[4] = { 0, 0, 0, 0 };
    GLboolean mask[4] = { 1, 1, 1, 1 }, on = r_glIsEnabled(GL_SCISSOR_TEST);
    GLint box_[4] = { 0, 0, 0, 0 };
    r_glGetFloatv(GL_COLOR_CLEAR_VALUE, was); r_glGetBooleanv(GL_COLOR_WRITEMASK, mask); r_glGetIntegerv(GL_SCISSOR_BOX, box_);
    r_glEnable(GL_SCISSOR_TEST); r_glScissor(vp[0], vp[1], vp[2], vp[3]); r_glColorMask(1, 1, 1, 1);
    r_glClearColor(col[0], col[1], col[2], 1); r_glClear(GL_COLOR_BUFFER_BIT);
    r_glClearColor(was[0], was[1], was[2], was[3]); r_glColorMask(mask[0], mask[1], mask[2], mask[3]);
    r_glScissor(box_[0], box_[1], box_[2], box_[3]);
    if (!on) r_glDisable(GL_SCISSOR_TEST);
}
/* ---- the program's own overlays (the map in the corner and the first Pokemon of the party while walking, the
   clock): it leaves them out of the pictures it makes in between the game's own, so they flicker. The draws of
   its interface are kept from one frame and drawn again on a frame that has none. */
#define UIK_N 24                        /* draws, and room for their vertices and indices */
#define UIK_ARENA (96 * 1024)
#define UIK_U 6                         /* uniforms of a draw */
typedef struct { GLint loc; GLenum type; union { GLfloat f[16]; GLint i[4]; } v; } UikVal;
typedef struct {
    GLuint prog, vao, vbo, tex, samp;
    GLenum mode, type; GLsizei count; const void *offset;
    GLint vp[4], sc[4], blend[4], eq[2]; GLboolean on_blend, on_scissor;
    int vat, vn, iat, in;
    int nu; UikVal u[UIK_U];
    int quad, kx, ky;           /* which corner it keeps to (-1: none), and roughly where it starts */
    int clock;                  /* the clock, which may come and go by itself (see saw_ui) */
} UikDraw;
typedef struct { int n, used, bad, cover; UikDraw d[UIK_N]; unsigned char arena[UIK_ARENA]; } UikList;
static UikList uik[2];
static int uik_now, uik_drew;           /* the list this frame fills; the program drew its interface this frame */
static int gl_gen;                      /* one more each time the program makes its graphics context anew */
static unsigned uik_at;                 /* the frame the other list is from */
static unsigned char uik_vs[32768], uik_is[16384];     /* the last vertices and indices uploaded */
static int uik_vn, uik_in;

static void uik_upload(GLenum t, GLsizeiptr n, const void *d)
{
    if (t == 0x8892) {                  /* GL_ARRAY_BUFFER */
        uik_vn = d && n > 0 && n <= (GLsizeiptr)sizeof uik_vs ? (int)n : 0;
        if (uik_vn) memcpy(uik_vs, d, (size_t)uik_vn);
    } else if (t == 0x8893) {           /* GL_ELEMENT_ARRAY_BUFFER */
        uik_in = d && n > 0 && n <= (GLsizeiptr)sizeof uik_is ? (int)n : 0;
        if (uik_in) memcpy(uik_is, d, (size_t)uik_in);
    }
}
static int uik_fns(void)
{
    static int have = -1;
    if (have < 0) {
#define U(n) if (!r_##n) r_##n = (t_##n)gp(#n); if (!r_##n) have = 0;
        have = 1;
        U(glGetActiveUniform) U(glGetUniformfv) U(glGetUniformiv) U(glUniform1iv) U(glUniform2iv) U(glUniform3iv)
        U(glUniform4iv) U(glUniform1fv) U(glUniform2fv) U(glUniform3fv) U(glUniform4fv) U(glUniformMatrix4fv)
        U(glBindBuffer) U(glBufferData) U(glBindSampler) U(glDrawElements) U(glGetUniformLocation)
#undef U
    }
    return have;
}
/* the interface's program now drawing (its programs are the ones with a "size"), or -1 */
static int uik_prog(void)
{
    int k = 0;
    while (k < NUIP && gl_uip[k].prog && gl_uip[k].prog != cur_prog) k++;
    return k < NUIP && gl_uip[k].prog == cur_prog ? k : -1;
}
/* the bounds of the vertices just uploaded (x, y, u, v and a colour each) */
static void uik_bounds(float b[4])
{
    b[0] = b[1] = 1e9f; b[2] = b[3] = -1e9f;
    for (int v = 0; v + 20 <= uik_vn; v += 20) {
        float p[2];
        memcpy(p, uik_vs + v, sizeof p);
        b[0] = p[0] < b[0] ? p[0] : b[0]; b[2] = p[0] > b[2] ? p[0] : b[2];
        b[1] = p[1] < b[1] ? p[1] : b[1]; b[3] = p[1] > b[3] ? p[1] : b[3];
    }
}
/* The program's overlays, meshes that keep to a corner (the map, the party box, the clock). Each is followed by
   where it is (not by what it is drawn with, so a panel and what lies on it go together). Over the X menu, and as
   the screens it opens close, the program draws them for a frame or two at a time, which blinks: one that has not
   been up for a while is held back until it has come steadily for a moment, and those of the walking-around screen
   are not drawn over the X menu at all. */
/* FullDex leaves the map and the party box out of some frames while they are up (2 or 3 frames in a row have been
   seen): they still count as up if drawn this recently. At a high refresh rate that is more frames, not more time */
#define OVL_GAP 4               /* frames */
#define OVL_MS 100
static int ovl_recent(unsigned f, double ms) { return frame - f <= OVL_GAP || now_ms() - ms < OVL_MS; }
#define SEEN_N 32
#define SEEN_OFF 12             /* (interface pixels each edge may differ by and still be the same place) */
static struct { float at[4]; int field; unsigned run_at, last; double run_ms, last_ms; } uik_seen[SEEN_N];
/* the corner of the window an interface draw with these bounds (in a w by h interface) belongs to: 0 top left,
   1 top right, 2 bottom left, 3 bottom right, or -1. The party box with a full party is a strip from the bottom
   left corner to past the middle. */
static int uik_corner(const float b[4], float w, float h)
{
    if (!(w > 0 && h > 0)) return -1;
    if (b[1] >= 0.55f * h && b[0] <= 0.1f * w && b[2] <= 0.8f * w) return 2;
    if (!((b[2] <= 0.45f * w || b[0] >= 0.55f * w) && (b[3] <= 0.45f * h || b[1] >= 0.55f * h))) return -1;
    return (b[0] >= 0.55f * w) + 2 * (b[1] >= 0.55f * h);
}
static int uik_hold(void)
{
    int k = uik_prog();
    if (k < 0 || !(gl_uip[k].size[0] > 0) || !(gl_uip[k].size[1] > 0)) return 0;
    float b[4], w = gl_uip[k].size[0], h = gl_uip[k].size[1];
    uik_bounds(b);
    if (uik_corner(b, w, h) < 0) return 0;
    double now = now_ms();
    int i = 0, oldest = 0;
    for (; i < SEEN_N; i++) {
        const float *o = uik_seen[i].at;
        if (uik_seen[i].last_ms && fabsf(o[0] - b[0]) < SEEN_OFF && fabsf(o[1] - b[1]) < SEEN_OFF &&
            fabsf(o[2] - b[2]) < SEEN_OFF && fabsf(o[3] - b[3]) < SEEN_OFF) break;
        if (uik_seen[i].last_ms < uik_seen[oldest].last_ms) oldest = i;
    }
    if (i == SEEN_N) { i = oldest; memset(&uik_seen[i], 0, sizeof uik_seen[i]); }
    memcpy(uik_seen[i].at, b, sizeof b);
    if (!uik_seen[i].last_ms || !ovl_recent(uik_seen[i].last, uik_seen[i].last_ms))
        uik_seen[i].run_at = frame, uik_seen[i].run_ms = now;
    uik_seen[i].last = frame; uik_seen[i].last_ms = now;
    if ((xm_hold || xn_since) && !ui_menu) {
        if (uik_seen[i].field) return 1;
    } else if (!seen_bottom) uik_seen[i].field = 1;
    return frame - uik_seen[i].run_at < 12 || now - uik_seen[i].run_ms < 150;
}
/* a draw of the program's interface on the window: kept */
static void uik_record(GLenum mode, GLsizei count, GLenum type, const void *offset)
{
    int k = uik_prog();
    if (k < 0 || !g_ready || !uik_fns()) return;
    uik_drew = 1;
    if (count <= 0) return;
    UikList *L = &uik[uik_now];
    if (L->n == UIK_N || !uik_vn || !uik_in || L->used + uik_vn + uik_in > UIK_ARENA) { L->bad = 1; return; }
    UikDraw *d = &L->d[L->n];
    GLint x = 0, nu = 0;
    d->prog = cur_prog; d->mode = mode; d->type = type; d->count = count; d->offset = offset;
    r_glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &x); d->vao = (GLuint)x;
    r_glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &x); d->vbo = (GLuint)x;
    d->tex = bound_tex[0]; d->samp = sampler_of[0];
    memcpy(d->vp, vp, sizeof d->vp);
    r_glGetIntegerv(GL_SCISSOR_BOX, d->sc);
    d->on_blend = r_glIsEnabled(GL_BLEND); d->on_scissor = r_glIsEnabled(GL_SCISSOR_TEST);
    r_glGetIntegerv(GL_BLEND_SRC_RGB, &d->blend[0]); r_glGetIntegerv(GL_BLEND_DST_RGB, &d->blend[1]);
    r_glGetIntegerv(GL_BLEND_SRC_ALPHA, &d->blend[2]); r_glGetIntegerv(GL_BLEND_DST_ALPHA, &d->blend[3]);
    r_glGetIntegerv(GL_BLEND_EQUATION_RGB, &d->eq[0]); r_glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &d->eq[1]);
    r_glGetProgramiv(cur_prog, 0x8B86 /* GL_ACTIVE_UNIFORMS */, &nu);
    d->nu = 0;
    for (GLint i = 0; i < nu; i++) {
        char name[64] = ""; GLsizei len = 0; GLint size = 0; GLenum t = 0;
        r_glGetActiveUniform(cur_prog, (GLuint)i, sizeof name, &len, &size, &t, name);
        GLint loc = r_glGetUniformLocation(cur_prog, name);
        if (loc < 0) continue;
        if (d->nu == UIK_U || size != 1) { L->bad = 1; return; }
        UikVal *v = &d->u[d->nu++];
        v->loc = loc; v->type = t;
        if (t == 0x1406 || (t >= 0x8B50 && t <= 0x8B52) || t == 0x8B5C) r_glGetUniformfv(cur_prog, loc, v->v.f);
        else r_glGetUniformiv(cur_prog, loc, v->v.i);
    }
    d->vat = L->used; d->vn = uik_vn; memcpy(L->arena + L->used, uik_vs, (size_t)uik_vn); L->used += uik_vn;
    d->iat = L->used; d->in = uik_in; memcpy(L->arena + L->used, uik_is, (size_t)uik_in); L->used += uik_in;
    L->n++;
    /* (over the whole window: the program's own menu or a fade, not one to keep) */
    float b[4];
    uik_bounds(b);
    float w = gl_uip[k].size[0], h = gl_uip[k].size[1];
    if (w > 0 && b[2] - b[0] > 0.97f * w && b[3] - b[1] > 0.97f * h) L->cover = 1;
    d->quad = uik_corner(b, w, h);
    d->kx = (int)(b[0] / 8); d->ky = (int)(b[1] / 8);
    d->clock = b[1] >= 0.91f * h && b[2] <= 0.15f * w;
}
/* draw again the draws of L that pick[] marks (all of them without it) */
static void uik_draw(const UikList *L, const int *pick)
{
    GLint abuf = 0;
    r_glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &abuf);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    r_glColorMask(1, 1, 1, 1);
    r_glDisable(GL_CULL_FACE); r_glDisable(GL_DEPTH_TEST); r_glDisable(GL_STENCIL_TEST);
    for (int n = 0; n < L->n; n++) {
        const UikDraw *d = &L->d[n];
        if (pick && !pick[n]) continue;
        r_glUseProgram(d->prog);
        for (int i = 0; i < d->nu; i++) {
            const UikVal *v = &d->u[i];
            switch (v->type) {
            case 0x1406: r_glUniform1fv(v->loc, 1, v->v.f); break;
            case 0x8B50: r_glUniform2fv(v->loc, 1, v->v.f); break;
            case 0x8B51: r_glUniform3fv(v->loc, 1, v->v.f); break;
            case 0x8B52: r_glUniform4fv(v->loc, 1, v->v.f); break;
            case 0x8B5C: r_glUniformMatrix4fv(v->loc, 1, 0, v->v.f); break;
            case 0x8B53: case 0x8B57: r_glUniform2iv(v->loc, 1, v->v.i); break;
            case 0x8B54: case 0x8B58: r_glUniform3iv(v->loc, 1, v->v.i); break;
            case 0x8B55: case 0x8B59: r_glUniform4iv(v->loc, 1, v->v.i); break;
            default: r_glUniform1iv(v->loc, 1, v->v.i); break;
            }
        }
        r_glBindVertexArray(d->vao);
        r_glBindBuffer(0x8892 /* GL_ARRAY_BUFFER */, d->vbo);
        r_glBufferData(0x8892, d->vn, L->arena + d->vat, 0x88E0 /* GL_STREAM_DRAW */);
        r_glBufferData(0x8893, d->in, L->arena + d->iat, 0x88E0);
        r_glActiveTexture(GL_TEXTURE0); r_glBindTexture(GL_TEXTURE_2D, d->tex); r_glBindSampler(0, d->samp);
        r_glViewport(d->vp[0], d->vp[1], d->vp[2], d->vp[3]);
        r_glScissor(d->sc[0], d->sc[1], d->sc[2], d->sc[3]);
        if (d->on_scissor) r_glEnable(GL_SCISSOR_TEST); else r_glDisable(GL_SCISSOR_TEST);
        if (d->on_blend) r_glEnable(GL_BLEND); else r_glDisable(GL_BLEND);
        r_glBlendFuncSeparate((GLenum)d->blend[0], (GLenum)d->blend[1], (GLenum)d->blend[2], (GLenum)d->blend[3]);
        r_glBlendEquationSeparate((GLenum)d->eq[0], (GLenum)d->eq[1]);
        r_glDrawElements(d->mode, d->count, d->type, d->offset);
    }
    r_glBindBuffer(0x8892, (GLuint)abuf);
}
/* before the kept overlays: ask whether this frame's top screen has a message box (see msg_init) and keep the
   window as it is, to go back to if it has. 1 if done */
static int msg_ask(void)
{
    /* of the top screen's 240: the box in its place, then 5, 10, 20 and 30 lower */
    static const int rows[MSG_ROWS] = { 178, 182, 223, 227, 183, 186, 189, 188, 191, 194, 198, 201, 204, 208, 211, 214 };
    if (!g_msg_prog || !gl_top_tex || gl_top_frame != frame) return 0;
    float sw = (float)gl_top_screen[0], sh = (float)gl_top_screen[1], z = (float)gl_top_screen[2], off = (float)gl_top_screen[3];
    float at[MSG_ROWS * MSG_ACROSS][2];
    for (int r = 0; r < MSG_ROWS; r++)
        for (int i = 0; i < MSG_ACROSS; i++) {
            /* (about the middle: the box stays the 3DS's size on a wider screen) */
            float x = floorf(sw / 2 + (float)(i - MSG_ACROSS / 2) * 50) + 0.5f, y = floorf((float)rows[r] * sh / 240) + 0.5f;
            float *uv = at[r * MSG_ACROSS + i];
            uv[0] = gl_top_upright ? x / sw : 1 - y / sh;      /* (else the texture holds the 3DS's turned picture) */
            uv[1] = gl_top_upright ? y / sh : (z - off - x) / z;
        }
    r_glDisable(GL_SCISSOR_TEST); r_glDisable(GL_BLEND); r_glDisable(GL_CULL_FACE); r_glDisable(GL_DEPTH_TEST); r_glDisable(GL_STENCIL_TEST);
    r_glColorMask(1, 1, 1, 1);
    r_glUseProgram(g_msg_prog);
    r_glUniform1i(g_msg_utop, 0);
    r_glUniform2fv(g_msg_uat, MSG_ROWS * MSG_ACROSS, &at[0][0]);
    r_glBindVertexArray(g_vao);
    r_glActiveTexture(GL_TEXTURE0); r_glBindTexture(GL_TEXTURE_2D, gl_top_tex); r_glBindSampler(0, g_samp);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_msg_fb);
    r_glViewport(0, 0, 1, 1);
    r_glDrawArrays(GL_TRIANGLES, 0, 3);
    int w = (int)win_w, h = (int)win_h;
    r_glBindTexture(GL_TEXTURE_2D, g_undo_tex);
    int fresh = w != g_undo_w || h != g_undo_h;
    if (fresh) {
        GLint ub = 0;
        r_glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &ub);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        r_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)ub);
        g_undo_w = w; g_undo_h = h;
    }
    r_glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    if (fresh) while (r_glGetError()) ;
    r_glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
    if (fresh && r_glGetError()) {       /* (a window that cannot be copied: without a copy there is no going back) */
        lg("GL: the window cannot be copied; kept overlays are not taken back over message boxes");
        g_msg_prog = 0;
        return 0;
    }
    return 1;
}
/* after them: where there is a box, the window as it was */
static void msg_undo(void)
{
    r_glUseProgram(g_undo_prog);
    r_glUniform1i(g_undo_uwin, 0);
    r_glUniform1i(g_undo_ubox, 1);
    r_glBindVertexArray(g_vao);
    r_glActiveTexture(GL_TEXTURE0 + 1); r_glBindTexture(GL_TEXTURE_2D, g_msg_tex); r_glBindSampler(1, g_samp);
    r_glActiveTexture(GL_TEXTURE0); r_glBindTexture(GL_TEXTURE_2D, g_undo_tex); r_glBindSampler(0, g_samp);
    r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    r_glViewport(0, 0, (GLsizei)win_w, (GLsizei)win_h);
    r_glDisable(GL_SCISSOR_TEST); r_glDisable(GL_BLEND); r_glDisable(GL_CULL_FACE); r_glDisable(GL_DEPTH_TEST); r_glDisable(GL_STENCIL_TEST);
    r_glColorMask(1, 1, 1, 0);
    r_glDrawArrays(GL_TRIANGLES, 0, 3);
    r_glColorMask(1, 1, 1, 1);
}
/* FullDex now and then draws its interface without the map and the party box for a few frames (the clock only),
   which blinks. So each corner's draws are kept as last seen in full, and those missing from a frame are drawn
   again: for long enough to cover such a gap, and no longer once they are really gone. Not over the X menu or the
   program's own menu, not once the screens shown have changed (a battle, the Bag), and not over a message box. */
static void uik_keep(const UikList *now_up)
{
    static UikList kept[4];
    static double kept_ms[4];
    static unsigned kept_at[4];             /* the frame and time the kept ones are from */
    static int kept_screens[4], kept_gen;
    if (kept_gen != gl_gen) {               /* (their programs and buffers went with the old context) */
        for (int q = 0; q < 4; q++) kept[q].n = 0;
        kept_gen = gl_gen;
    }
    if (!xy_legacy || fix_off || xm_hold || xn_since || xb_fought) {
        for (int q = 0; q < 4; q++) kept[q].n = 0;
        return;
    }
    if (ui_menu || now_up->cover || now_up->bad) return;
    double now = now_ms();
    int screens = (seen_bottom != 0) | (box_on != 0) << 1, asked = 0;     /* (see msg_ask) */
    for (int q = 0; q < 4; q++) {
        UikList *K = &kept[q];
        int there[UIK_N] = { 0 }, gone[UIK_N] = { 0 }, more = 0, fewer = 0;
        for (int i = 0; i < now_up->n; i++) {
            const UikDraw *d = &now_up->d[i];
            if (d->quad != q) continue;
            int j = 0;
            while (j < K->n && (there[j] || d->tex != K->d[j].tex || d->count != K->d[j].count || d->kx != K->d[j].kx || d->ky != K->d[j].ky)) j++;
            if (j < K->n) there[j] = 1; else if (!d->clock) more = 1;      /* (the clock alone is not a new box) */
        }
        for (int j = 0; j < K->n; j++) fewer |= gone[j] = !there[j];
        if (fewer && !more && ovl_recent(kept_at[q], kept_ms[q])) {
            if (screens == kept_screens[q]) {
                if (!asked) asked = msg_ask() ? 1 : -1;
                uik_draw(K, gone);
            }
            continue;
        }
        if (!uik_drew) continue;
        K->n = K->used = 0;
        for (int i = 0; i < now_up->n; i++) {
            const UikDraw *d = &now_up->d[i];
            if (d->quad != q) continue;
            UikDraw *c = &K->d[K->n++];
            *c = *d;
            c->vat = K->used; memcpy(K->arena + K->used, now_up->arena + d->vat, (size_t)d->vn); K->used += d->vn;
            c->iat = K->used; memcpy(K->arena + K->used, now_up->arena + d->iat, (size_t)d->in); K->used += d->in;
        }
        kept_at[q] = frame; kept_ms[q] = now; kept_screens[q] = screens;
    }
    if (asked > 0) msg_undo();
}
/* the frame's end: this one's draws kept, or the last one's drawn again (between the game's pictures there is
   one such frame at 60, two or three with the rate higher or the frames uneven) */
static void uik_frame(void)
{
    const UikList *up = &uik[uik_now];      /* what is on screen of the interface */
    if (!xy_legacy || fix_off) uik_at = 0;
    else if (uik_drew) { uik_at = frame ? frame : 1; uik_now ^= 1; }
    else if (uik_at && frame - uik_at <= 4 && !uik[uik_now ^ 1].bad && !uik[uik_now ^ 1].cover) {
        up = &uik[uik_now ^ 1];
        uik_draw(up, NULL);
    }
    uik_keep(up);
    UikList *next = &uik[uik_now];
    next->n = next->used = next->bad = next->cover = 0;
    uik_drew = 0;
}

/* the party screen's background as the program draws it, but from a point that is background: it then fades with
   the rest of the screen, where a colour of ours stayed bright round slots gone dark */
static void gl_draw_bg(GLenum mode, GLint f, GLsizei c, const UVal *w, float k)
{
    r_glUniform4f(w->loc, PS_BG_X * k, PS_BG_Y * k, w->f[2], w->f[3]);
    r_glDrawArrays(mode, f, c);
    r_glUniform4f(w->loc, w->f[0], w->f[1], w->f[2], w->f[3]);
}
/* is this screen's size one of the top screen's? (400 x 240, or wider: 428 for 16:9, more with "Fill screen") */
static int scr_is_top(const UVal *s) { return s->kind && s->f[1] >= 120 && s->f[0] * 240.0f >= s->f[1] * 398.0f && s->f[0] <= s->f[1] * 4.0f; }
/* the composite program's texture: its unit, or -1 */
static int comp_unit(int ci)
{
    const UVal *src = &comp[ci].u[U_SOURCE];
    int unit = (src->loc >= 0 && src->kind) ? (int)src->f[0] : 0;
    return unit >= 0 && unit < 32 ? unit : -1;
}
/* is this draw of the top screen an in-between picture? (the program has just saved another: see hw_paste) */
static int hw_halfway(int ci)
{
    int unit = comp_unit(ci);
    return xy_legacy && !fix_off && hw_gl_frame == frame && hw_gl_tex && unit >= 0 && bound_tex[unit] != hw_gl_tex;
}
/* after the draw of an in-between picture: the message box again, from the picture saved (see hw_quads), by the
   program's own draw with that texture and a scissor, so it is scaled as the frames before and after it are */
static void hw_paste(GLenum mode, GLint f, GLsizei c, int ci)
{
    const UVal *scr = &comp[ci].u[U_SCREEN], *ar = &comp[ci].u[U_AREA], *w = &comp[ci].u[U_WINDOW];
    int screen[4], area[4];
    float part[HW_PARTS][4];
    for (int j = 0; j < 4; j++) { screen[j] = (int)lrintf(scr->f[j]); area[j] = (int)lrintf(ar->f[j]); }
    if (ar->kind != 4) return;
    int n = hw_parts(screen, part);
    if (!n) return;
    int unit = comp_unit(ci), was_on = r_glIsEnabled(GL_SCISSOR_TEST);
    GLint was[4], active = GL_TEXTURE0;
    r_glGetIntegerv(GL_SCISSOR_BOX, was);
    r_glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    r_glActiveTexture(GL_TEXTURE0 + unit);
    r_glBindTexture(GL_TEXTURE_2D, hw_gl_tex);
    r_glEnable(GL_SCISSOR_TEST);
    for (int i = 0; i < n; i++) {
        int at[4];
        if (!hw_place(part[i], area, w->loc >= 0 && w->kind == 4 ? w->f : NULL, screen, at)) continue;
        if (was_on) {   /* (within the draw's own cut) */
            int x1 = at[0] + at[2] < was[0] + was[2] ? at[0] + at[2] : was[0] + was[2];
            int y1 = at[1] + at[3] < was[1] + was[3] ? at[1] + at[3] : was[1] + was[3];
            if (was[0] > at[0]) at[0] = was[0];
            if (was[1] > at[1]) at[1] = was[1];
            at[2] = x1 - at[0]; at[3] = y1 - at[1];
            if (at[2] <= 0 || at[3] <= 0) continue;
        }
        r_glScissor(at[0], at[1], at[2], at[3]);
        r_glDrawArrays(mode, f, c);
        hw_tell("OpenGL");
    }
    r_glScissor(was[0], was[1], was[2], was[3]);
    if (!was_on) r_glDisable(GL_SCISSOR_TEST);
    r_glBindTexture(GL_TEXTURE_2D, bound_tex[unit]);
    r_glActiveTexture((GLenum)active);
}
static void W_glDrawArrays(GLenum mode, GLint f, GLsizei c)
{
    /* (X and Y Legacy: the program saves its newest picture away before it shows an in-between one: see hw_paste) */
    if (ON_GL && xy_legacy && draw_fb != 0 && is_comp(cur_prog)) {
        int ci = comp_index(cur_prog), unit = comp_unit(ci);
        if (unit >= 0 && scr_is_top(&comp[ci].u[U_SCREEN])) { hw_gl_tex = bound_tex[unit]; hw_gl_frame = frame; }
    }
    if (ON_GL && gl_drawlog_on) lg("  gl draw arrays mode %x first %d count %d | prog %u fb %u tex0 %u | viewport %d,%d %dx%d", mode, f, c, cur_prog, draw_fb, bound_tex[0], vp[0], vp[1], vp[2], vp[3]);
    if (ON_GL && draw_fb == 0 && is_comp(cur_prog)) {
        int ci = comp_index(cur_prog);
        UVal *scr = &comp[ci].u[U_SCREEN];
        if (scr_is(scr, 320)) {
            UVal *src = &comp[ci].u[U_SOURCE];
            int unit = (src->loc >= 0 && src->kind) ? (int)src->f[0] : 0;
            if (unit < 0 || unit > 31) unit = 0;
            gl_bottom_tex = bound_tex[unit];
            bot_res = scr->f[1] / 240;
            int cut = scissor_on && (sc[2] < vp[2] - 2 || sc[3] < vp[3] - 2);
            /* the part shown ("window"), in the screen's own pixels as the Resolution setting scales them: in the 3DS's */
            UVal *w = &comp[ci].u[U_WINDOW];
            /* (and in those frames without the X menu's layout, the touch screen over the whole window: left out) */
            if (xy_legacy && w->loc < 0 && bar_drawn == frame && vp[2] >= win_w - 2 && vp[3] >= win_h - 2) return;
            float part_n[4]; const float *part = NULL;
            if (w->loc >= 0 && w->kind == 4 && w->f[2] > 0.5f && scr->f[1] > 1) {
                for (int j = 0; j < 4; j++) part_n[j] = w->f[j] * 240.0f / scr->f[1];
                part = part_n;
            }
            saw_bottom((float)vp[0], win_h - (vp[1] + vp[3]), (float)vp[2], (float)vp[3], cut, part);
            if (box_on && ui_box) return;             /* held back: our menu is drawn instead */
            /* (the Legacy hacks: the whole screen in a box while it is black, as Save fades in and out: a black box, left out) */
            if (xy_legacy && !fix_off && !ui_menu && rb_ok && xy_whole(part) && (vp[2] < win_w - 2 || vp[3] < win_h - 2) && rb_black()) return;
            /* (and while it is blank, as behind an evolution) */
            if (xy_legacy && !fix_off && !ui_menu && rb_ok && xy_whole(part) && (vp[2] < win_w - 2 || vp[3] < win_h - 2) && rb_backing(0)) { box_blank = frame; return; }
            if (xy_stale()) {                         /* (the X menu, left on the screen after our dock) */
                if (xy_stale_fill(part)) gl_fill(XY_BLACK);
                return;
            }
            if (part && ((xm_hold && menu_piece_of(part) >= 0) || xy_early(part))) return;
            if (xy_whole(part) && xy_doubled()) return;
            const float *bg = xy_legacy && part ? bg_held(part) : NULL;
            if (bg) {
                if (bg == PARTY_BG && ps_bg_point()) gl_draw_bg(mode, f, c, w, scr->f[1] / 240);
                else gl_fill(bg);
                return;
            }
            if (xy_legacy && part && col_held(part)) return;
        } else if (scr->kind && scr->f[1] >= 120 && scr->f[0] * 240.0f >= scr->f[1] * 398.0f && scr->f[0] <= scr->f[1] * 4.0f) {
            /* the top screen: 400 x 240, or wider (428 for 16:9, more with "Fill screen") */
            UVal *w = &comp[ci].u[U_WINDOW];
            if (((ps_whole && !ps_wide) || ps_lag) && w->kind == 4 && own_box(w->f, (float)vp[2], (float)vp[3])) return;
            if (w->loc >= 0 && w->kind == 4 && w->f[2] <= 4 && w->f[3] <= 4
                && xy_strip((float)vp[0], win_h - (vp[1] + vp[3]), (float)vp[2], (float)vp[3])) return;
            saw_top((float)vp[0], win_h - (vp[1] + vp[3]), (float)vp[2], (float)vp[3]);
            if (xy_legacy && g_ready) {   /* the X menu's blinking: see bar_laid */
                UVal *ar = &comp[ci].u[U_AREA], *src = &comp[ci].u[U_SOURCE], *up = &comp[ci].u[U_UPRIGHT];
                int area[4], screen[4], to[4];
                for (int j = 0; j < 4; j++) { area[j] = (int)lrintf(ar->f[j]); screen[j] = (int)lrintf(scr->f[j]); }
                int unit = src->kind ? (int)src->f[0] : 0;
                if (unit >= 0 && unit < 32) {
                    gl_top_tex = bound_tex[unit]; gl_top_upright = up->kind && up->f[0] > 0.5f; gl_top_frame = frame;
                    memcpy(gl_top_screen, screen, sizeof gl_top_screen);
                }
                if (w->loc >= 0) { if (w->kind == 4) bar_laid(area, screen, w->f); }
                else if (ar->kind == 4 && ar->loc >= 0 && bar_raw(area, screen, to)) {
                    r_glUniform4i(ar->loc, to[0], to[1], to[2], to[3]);
                    r_glDrawArrays(mode, f, c);
                    if (hw_halfway(ci)) {
                        for (int j = 0; j < 4; j++) ar->f[j] = (float)to[j];
                        hw_paste(mode, f, c, ci);
                        for (int j = 0; j < 4; j++) ar->f[j] = (float)area[j];
                    }
                    r_glUniform4i(ar->loc, area[0], area[1], area[2], area[3]);
                    return;
                }
            }
            if (hw_halfway(ci)) {
                r_glDrawArrays(mode, f, c);
                hw_paste(mode, f, c, ci);
                return;
            }
        }
    }
    r_glDrawArrays(mode, f, c);
}
static void W_glBindBuffer(GLenum t, GLuint b) { if (ON_GL && gl_drawlog_on) lg("  gl bind buffer %x %u", t, b); r_glBindBuffer(t, b); }
static void W_glBufferData(GLenum t, GLsizeiptr n, const void *d, GLenum u)
{
    if (ON_GL && xy_legacy) uik_upload(t, n, d);
    if (ON_GL && t == 0x8892 && (xm_hold || ui_watch || (ps_seen && frame - ps_seen <= 4) || hw_at_clock())) {   /* GL_ARRAY_BUFFER: the UI's vertices, uploaded before each of its draws */
        if (draw_fb == 0 && d && n > 0 && n <= (GLsizeiptr)sizeof gl_vshadow) { memcpy(gl_vshadow, d, (size_t)n); gl_vshadow_n = (int)n; }
        else gl_vshadow_n = 0;
    }
    if (ON_GL && gl_drawlog_on) {
        char b[400]; int k = 0;
        if (d && t == 0x8892) { const float *f = (const float *)d; for (int i = 0; i < 10 && (i + 1) * 4 <= n; i++) k += snprintf(b + k, sizeof b - k, " %.4g", f[i]); }
        lg("  gl buffer data %x size %lld usage %x:%s", t, (long long)n, u, b);
    }
    r_glBufferData(t, n, d, u);
}
static void W_glBufferSubData(GLenum t, GLintptr o, GLsizeiptr n, const void *d) { if (ON_GL && gl_drawlog_on) lg("  gl buffer sub data %x off %lld size %lld", t, (long long)o, (long long)n); r_glBufferSubData(t, o, n, d); }
static void W_glVertexAttribPointer(GLuint i, GLint sz, GLenum ty, GLboolean nm, GLsizei st, const void *p)
{
    if (ON_GL && gl_drawlog_on) lg("  gl attrib %u size %d type %x stride %d offset %lld", i, sz, ty, st, (long long)(intptr_t)p);
    r_glVertexAttribPointer(i, sz, ty, nm, st, p);
}
static void W_glBindVertexArray(GLuint v) { if (ON_GL && gl_drawlog_on) lg("  gl bind vertex array %u", v); r_glBindVertexArray(v); }
/* is a UI mesh (window px from the top) all inside the program's L/R strip, which we hold back? */
static int xm_in_zone(float x0, float y0, float x1, float y1)
{
    return x1 > x0 && x0 >= xm_zone[0] && y0 >= xm_zone[1] && x1 <= xm_zone[2] && y1 <= xm_zone[3];
}
static void W_glDrawElements(GLenum m, GLsizei c, GLenum t, const void *i)
{
    if (ON_GL && (xm_hold || ui_watch || (ps_seen && frame - ps_seen <= 4) || hw_at_clock()) && draw_fb == 0 && gl_vshadow_n >= 20) {
        int k;
        for (k = 0; k < NUIP && gl_uip[k].prog && gl_uip[k].prog != cur_prog; k++) {}
        if (k < NUIP && gl_uip[k].prog == cur_prog && gl_uip[k].size[0] > 0 && gl_uip[k].size[1] > 0) {
            /* the UI's vertices: x, y, u, v and a colour, 20 bytes each */
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (int v = 0; v + 20 <= gl_vshadow_n; v += 20) {
                const float *p = (const float *)(gl_vshadow + v);
                if (p[0] < x0) x0 = p[0];
                if (p[0] > x1) x1 = p[0];
                if (p[1] < y0) y0 = p[1];
                if (p[1] > y1) y1 = p[1];
            }
            /* (the UI over the whole window: its own pixels from the window's top left) */
            float kx = win_w / gl_uip[k].size[0], ky = win_h / gl_uip[k].size[1];
            if (vp[0] == 0 && vp[1] == 0 && fabsf(vp[2] - win_w) < 2 && fabsf(vp[3] - win_h) < 2) {
                if (saw_ui(x0 * kx, y0 * ky, x1 * kx, y1 * ky)) { uik_drew = 1; return; }
                if (xm_hold && xm_in_zone(x0 * kx, y0 * ky, x1 * kx, y1 * ky)) return;
            }
        }
    }
    if (ON_GL && gl_drawlog_on) lg("  gl draw elements mode %x count %d type %x offset %lld | prog %u fb %u tex0 %u | viewport %d,%d %dx%d | scissor %s %d,%d %dx%d",
                                   m, c, t, (long long)(intptr_t)i, cur_prog, draw_fb, bound_tex[0], vp[0], vp[1], vp[2], vp[3], scissor_on ? "on" : "off", sc[0], sc[1], sc[2], sc[3]);
    if (ON_GL && xy_legacy && draw_fb == 0) {
        if (!fix_off && uik_hold()) return;
        uik_record(m, c, t, i);
    }
    r_glDrawElements(m, c, t, i);
}
static void W_glDrawArraysInstanced(GLenum m, GLint f, GLsizei c, GLsizei n) { r_glDrawArraysInstanced(m, f, c, n); }
static void W_glDrawElementsInstanced(GLenum m, GLsizei c, GLenum t, const void *i, GLsizei n) { r_glDrawElementsInstanced(m, c, t, i, n); }

/* the end of a frame on OpenGL: what was read, the decision, our drawing, the next copy */
static void gl_frame_end(void)
{
    one_seen();
    if (!game_on || !gl_init()) return;
    gl_save();
    gl_copy_collect();
    gl_probe_collect();
    gl_hw_collect();
    memcpy(art_uvm, art_uvm_gl, sizeof art_uvm);
    top_src(gl_top_frame == frame && gl_top_tex, gl_top_screen, gl_top_upright);
    layout_frame();
    if (atlas_dy1 > atlas_dy0) {
        GLint ub = 0, ua = 4, rl = 0;
        r_glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &ub);
        r_glGetIntegerv(GL_UNPACK_ALIGNMENT, &ua);
        r_glGetIntegerv(GL_UNPACK_ROW_LENGTH, &rl);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        r_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        r_glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        r_glActiveTexture(GL_TEXTURE0 + 1);
        r_glBindTexture(GL_TEXTURE_2D, g_atlas);
        r_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, atlas_dy0, ATLAS_W, atlas_dy1 - atlas_dy0, GL_RED, GL_UNSIGNED_BYTE, atlas_px[atlas_dy0]);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)ub);
        r_glPixelStorei(GL_UNPACK_ALIGNMENT, ua);
        r_glPixelStorei(GL_UNPACK_ROW_LENGTH, rl);
        atlas_dy0 = atlas_dy1 = 0;
    }
    if (bag_tex_dirty) {
        GLint ub = 0, ua = 4, rl = 0;
        r_glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &ub);
        r_glGetIntegerv(GL_UNPACK_ALIGNMENT, &ua);
        r_glGetIntegerv(GL_UNPACK_ROW_LENGTH, &rl);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        r_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        r_glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        r_glActiveTexture(GL_TEXTURE0 + 1);
        r_glBindTexture(GL_TEXTURE_2D, g_bagtex);
        r_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, BAG_TW, BAG_TH, GL_RGBA, GL_UNSIGNED_BYTE, bag_tex);
        r_glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)ub);
        r_glPixelStorei(GL_UNPACK_ALIGNMENT, ua);
        r_glPixelStorei(GL_UNPACK_ROW_LENGTH, rl);
        bag_tex_dirty = 0;
    }
    uik_frame();
    r_glUseProgram(g_prog);
    r_glBindVertexArray(g_vao);
    r_glUniform1i(g_ubot, 0);
    r_glUniform1i(g_uatlas, 1);
    r_glActiveTexture(GL_TEXTURE0 + 1); r_glBindTexture(GL_TEXTURE_2D, g_atlas); r_glBindSampler(1, g_samp);
    r_glActiveTexture(GL_TEXTURE0); r_glBindSampler(0, g_samp);
    r_glDisable(GL_SCISSOR_TEST); r_glDisable(GL_CULL_FACE); r_glDisable(GL_DEPTH_TEST); r_glDisable(GL_STENCIL_TEST);
    r_glColorMask(1, 1, 1, 1);
    if (nquads && ui_on && art_slot >= 0) {
        r_glBindTexture(GL_TEXTURE_2D, g_copy[art_slot]);
        r_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        r_glViewport(0, 0, (GLsizei)win_w, (GLsizei)win_h);
        r_glEnable(GL_BLEND);
        r_glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        r_glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        for (int i = 0, bound = art_slot; i < nquads; i++) {
            int from = quad_from(i);
            if (quad_kept[i] == 4) {    /* (the top screen's picture: the newest one, in an in-between frame) */
                r_glBindTexture(GL_TEXTURE_2D, hw_gl_frame == frame && hw_gl_tex ? hw_gl_tex : gl_top_tex);
                bound = -1;
            } else if (from != bound) r_glBindTexture(GL_TEXTURE_2D, g_copy[bound = from]);
            int icon = (int)(quads[i].info[0] + 0.5f) == K_ICON;    /* (the item pictures' texture where the atlas is) */
            if (icon) { r_glActiveTexture(GL_TEXTURE0 + 1); r_glBindTexture(GL_TEXTURE_2D, g_bagtex); r_glActiveTexture(GL_TEXTURE0); }
            gl_quad(&quads[i]);
            if (icon) { r_glActiveTexture(GL_TEXTURE0 + 1); r_glBindTexture(GL_TEXTURE_2D, g_atlas); r_glActiveTexture(GL_TEXTURE0); }
        }
    }
    if (seen_bottom && gl_bottom_tex) gl_copy_issue();
    gl_probe_issue();
    gl_hw_issue();
    gl_restore();
}

static const struct { const char *name; void **real; void *wrap; } gl_wraps[] = {
#define WR(n) { #n, (void **)&r_##n, (void *)W_##n }
    WR(glBindFramebuffer), WR(glBindTexture), WR(glActiveTexture), WR(glUseProgram), WR(glGetUniformLocation),
    WR(glUniform1i), WR(glUniform2i), WR(glUniform4i), WR(glUniform1f), WR(glUniform2f), WR(glUniform4f),
    WR(glUniform1fv), WR(glUniform2fv), WR(glUniform4fv), WR(glUniform2iv), WR(glUniform4iv),
    WR(glViewport), WR(glScissor), WR(glEnable), WR(glDisable), WR(glBindSampler), WR(glClear),
    WR(glDrawArrays), WR(glDrawElements), WR(glDrawArraysInstanced), WR(glDrawElementsInstanced),
    WR(glBindBuffer), WR(glBufferData), WR(glBufferSubData), WR(glVertexAttribPointer), WR(glBindVertexArray),
    WR(glCreateProgram),
#undef WR
};
static void *gl_wrap_proc(const char *name, void *real)
{
    if (!real || !game_on || (uintptr_t)name <= 0xFFFF) return real;
    for (size_t i = 0; i < sizeof gl_wraps / sizeof gl_wraps[0]; i++)
        if (!strcmp(name, gl_wraps[i].name)) {
            if (!*gl_wraps[i].real) *gl_wraps[i].real = real;
            return gl_wraps[i].wrap;
        }
    return real;
}
/* Changing Resolution, the program makes its graphics context anew, or draws from another thread from then on, or
   both. What we made in an old context goes with it, and the numbers it went by then name the program's own things,
   or nothing: kept on with them, our menus stayed gone until a restart, and drew over what the program had. */
static void *gl_current(void)
{
    static void *(*get)(void);
#ifdef _WIN32
    if (!get) get = (void *(*)(void))gp("wglGetCurrentContext");
#else
    if (!get) get = (void *(*)(void))gp("eglGetCurrentContext");
    if (!get) get = (void *(*)(void))dlsym(RTLD_DEFAULT, "eglGetCurrentContext");
#endif
    return get ? get() : NULL;
}
/* is what we made still here? (a new context can have the address of the last, and a program of ours' number) */
static int gl_ours_gone(void)
{
    if (!g_ready) return 0;
    if (gl_current() != gl_ctx) return 1;
    return !r_glIsProgram(g_prog) || r_glGetUniformLocation(g_prog, "u_atlas") != g_uatlas;
}
/* all of it let go (not deleted: the numbers are the program's now), to be made again */
static void gl_forget(void)
{
    lg("frame %u: the program's graphics context is a new one: ours made again", frame);
    gl_ctx = NULL;
    g_ready = g_failed = 0;
    gl_gen++;
    memset(g_fence, 0, sizeof g_fence); memset(g_busy, 0, sizeof g_busy); g_probe_fence = 0;
    g_probe_tex = g_probe_fb = g_probe_pbo = 0; gl_bottom_tex = gl_top_tex = 0;
    hw_gl_tex = g_hw_tex = g_hw_fb = g_hw_pbo = 0; g_hw_fence = 0; memset(hw_still, 0, sizeof hw_still); hw_nbox = hw_box_hold = 0;
    g_msg_prog = g_msg_tex = g_msg_fb = g_undo_prog = g_undo_tex = 0;
    art_slot = ps_kept = ps_held = bag_kept = -1; rb_ok = 0;
    sw_off(); lay_n = 0;
    for (int i = 0; i < 2; i++) uik[i].n = uik[i].used = uik[i].bad = uik[i].cover = 0;
    uik_at = 0; uik_drew = 0;
    gl_vshadow_n = 0;
}
/* the program's bindings and uniforms read from OpenGL itself: after a move to another thread or context some were
   set while we were not following */
static void gl_resync(void)
{
    if (!r_glGetIntegerv || !r_glActiveTexture || !r_glIsEnabled || !r_glIsProgram) return;
    GLint v = 0, unit = GL_TEXTURE0;
    r_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &v); draw_fb = (GLuint)v;
    r_glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &v); read_fb = (GLuint)v;
    r_glGetIntegerv(GL_CURRENT_PROGRAM, &v); cur_prog = (GLuint)v;
    r_glGetIntegerv(GL_ACTIVE_TEXTURE, &unit); active_unit = (GLuint)(unit - GL_TEXTURE0);
    for (int i = 0; i < 8; i++) {
        r_glActiveTexture(GL_TEXTURE0 + i);
        v = 0; r_glGetIntegerv(GL_TEXTURE_BINDING_2D, &v); bound_tex[i] = (GLuint)v;
        v = 0; r_glGetIntegerv(GL_SAMPLER_BINDING, &v); sampler_of[i] = (GLuint)v;
    }
    r_glActiveTexture((GLenum)unit);
    r_glGetIntegerv(GL_VIEWPORT, vp); r_glGetIntegerv(GL_SCISSOR_BOX, sc);
    scissor_on = r_glIsEnabled(GL_SCISSOR_TEST);
    for (int i = 0; i < NCOMP; i++) {
        GLuint p = comp[i].prog;
        if (!p) continue;
        if (!r_glIsProgram(p)) { gl_drop_prog(p); continue; }
        GLint nu = 0;
        r_glGetProgramiv(p, 0x8B86 /* GL_ACTIVE_UNIFORMS */, &nu);
        for (GLint j = 0; j < nu; j++) {
            char name[64] = ""; GLsizei len = 0; GLint size = 0; GLenum t = 0;
            r_glGetActiveUniform(p, (GLuint)j, sizeof name, &len, &size, &t, name);
            for (int k = 0; k < U_N; k++) if (comp[i].u[k].loc >= 0 && !strcmp(name, u_names[k])) {
                UVal *u = &comp[i].u[k];
                int n = t == 0x8B50 || t == 0x8B53 ? 2 : t == 0x8B52 || t == 0x8B55 ? 4 : t == 0x8B51 || t == 0x8B54 ? 3 : 1;
                if (t == 0x1406 || (t >= 0x8B50 && t <= 0x8B52)) {
                    GLfloat f[4] = { 0 }; r_glGetUniformfv(p, u->loc, f);
                    for (int c = 0; c < n; c++) u->f[c] = f[c];
                } else {
                    GLint a[4] = { 0 }; r_glGetUniformiv(p, u->loc, a);
                    for (int c = 0; c < n; c++) u->f[c] = (float)a[c];
                }
                u->kind = n;
            }
        }
    }
    for (int i = 0; i < NUIP; i++) {
        GLuint p = gl_uip[i].prog;
        if (!p) break;
        if (!r_glIsProgram(p)) { gl_drop_prog(p); i--; continue; }
        GLfloat f[4] = { 0 }; r_glGetUniformfv(p, gl_uip[i].loc, f);
        gl_uip[i].size[0] = f[0]; gl_uip[i].size[1] = f[1];
    }
}
/* a frame shown on OpenGL: the thread that shows them is the one we watch */
static void gl_swapping(void)
{
    if (!gl_thread) gl_thread = cur_tid();
    if (!game_on) return;
    int moved = 0;
    static unsigned long other;
    static int others;
    if (!ON_GL) {
        /* another thread shows the window: the one to watch once it has done so a few times running */
        if (cur_tid() != other) { other = cur_tid(); others = 0; }
        if (++others < 3) return;
        gl_thread = cur_tid(); moved = 1;
        lg("frame %u: the program draws from another thread now", frame);
    }
    others = 0;
    if (gl_ours_gone()) { gl_forget(); moved = 1; }
    if (moved) gl_resync();
    fix_off = file_here("usumfix_off.txt");
    gl_frame_end();
    pc_n = 0;
    memset(clk, 0, sizeof clk);
    ui_menu = 0;
    if (gl_drawlog_on) { gl_drawlog_on = 0; lg("(gl draw log ends)"); }
    if (debug_on && file_here("usumfix_drawlog.txt")) { remove(path_here("usumfix_drawlog.txt")); gl_drawlog_on = 1; lg("gl draw log, frame %u:", frame + 1); }
    frame++;
    box_on = 0; seen_bottom = 0; box_n = 0; top_seen = 0;
}
#ifdef _WIN32
static PROC WINAPI my_wglGetProcAddress(LPCSTR n) { return (PROC)gl_wrap_proc(n, (void *)real_wglGPA(n)); }
static BOOL WINAPI my_SwapBuffers(HDC dc)
{
    gl_swapping();
    return real_Swap(dc);
}
#else
static void *my_egpa(const char *n) { return gl_wrap_proc(n, real_egpa ? real_egpa(n) : NULL); }
static unsigned my_eglSwapBuffers(void *dpy, void *surf)
{
    gl_swapping();
    return real_eglSwap(dpy, surf);
}
#endif

/* ======================================================== Vulkan backend */
static PFN_vkGetInstanceProcAddr r_GIPA;
static PFN_vkGetDeviceProcAddr r_GDPA;
static VkInstance vk_inst;
static VkPhysicalDevice vk_phys;
static VkDevice vk_dev;
#define VKF(n) static PFN_##n r_##n;
VKF(vkCreateInstance) VKF(vkCreateDevice) VKF(vkGetPhysicalDeviceMemoryProperties)
VKF(vkCreateImage) VKF(vkCreateImageView) VKF(vkCreateSwapchainKHR) VKF(vkGetSwapchainImagesKHR)
VKF(vkQueuePresentKHR) VKF(vkQueueSubmit) VKF(vkCmdBeginRendering) VKF(vkCmdEndRendering)
VKF(vkCmdBindPipeline) VKF(vkCmdPushDescriptorSetKHR) VKF(vkCmdSetViewport) VKF(vkCmdSetScissor)
static int vk_srgb;                     /* the window's pictures are sRGB */
VKF(vkCmdDraw) VKF(vkCmdBlitImage) VKF(vkCmdClearAttachments) VKF(vkCmdDrawIndexed) VKF(vkCmdUpdateBuffer) VKF(vkCmdBindDescriptorSets)
VKF(vkMapMemory2KHR) VKF(vkCmdBindVertexBuffers) VKF(vkCmdBindIndexBuffer) VKF(vkDestroyPipeline)
/* ours */
VKF(vkGetImageMemoryRequirements) VKF(vkAllocateMemory) VKF(vkBindImageMemory) VKF(vkCreateBuffer)
VKF(vkGetBufferMemoryRequirements) VKF(vkBindBufferMemory) VKF(vkMapMemory) VKF(vkCreateSampler)
VKF(vkCreateDescriptorSetLayout) VKF(vkCreatePipelineLayout) VKF(vkCreateShaderModule) VKF(vkCreateGraphicsPipelines)
VKF(vkCmdPipelineBarrier) VKF(vkCmdCopyImageToBuffer) VKF(vkCmdCopyBufferToImage) VKF(vkCmdPushConstants)
VKF(vkCreateFence) VKF(vkGetFenceStatus) VKF(vkResetFences) VKF(vkDestroyImageView) VKF(vkDestroyImage)

#define VK_MAXI 4096
static CRITICAL_SECTION vk_cs;
static struct { VkImage img; VkExtent3D ext; VkFormat fmt; VkImageUsageFlags use; } vk_imgs[VK_MAXI];
static int vk_nimg;
static struct { VkImageView view; VkImage img; } vk_views[VK_MAXI * 2];
static int vk_nview;
static VkImage vk_swap_imgs[16]; static int vk_nswap;
static VkExtent2D vk_swap_ext;
static int vk_img_find(VkImage im) { for (int i = vk_nimg - 1; im && i >= 0; i--) if (vk_imgs[i].img == im) return i; return -1; }
static int vk_view_img(VkImageView v)
{
    for (int i = vk_nview - 1; v && i >= 0; i--) if (vk_views[i].view == v) return vk_img_find(vk_views[i].img);
    return -1;
}
static int vk_is_swap(VkImage im) { for (int i = 0; i < vk_nswap; i++) if (vk_swap_imgs[i] == im) return 1; return 0; }

/* the command buffer being recorded: what it draws into and with */
static struct {
    VkCommandBuffer cb;
    int target_win;              /* rendering into the window's picture */
    int last_b0_img;             /* the image bound at binding 0 by the last push */
    VkImageView last_b0_view;
    VkImageLayout last_b0_layout;
    VkViewport viewport;
    VkRect2D scissor;
    VkImage win_img;             /* the window's picture (rendered into, then blitted to the swapchain) */
    VkImageView win_view;        /* the program's view of it */
    VkImageLayout win_layout;
    int pc_valid; int pc_area[4]; float pc_src[4];   /* the last piece's rectangles (its "area", and the part shown) */
    float ui_size[2];            /* the program's UI: its own pixels */
    float ui_block[4];           /* and the whole block it pushed that size in */
    VkPipeline pipe;             /* the graphics pipeline bound */
    /* the last screen draw's uniform block (area, screen, upright, ...; laid out: the window at word 44) */
    uint32_t ubo[48]; VkDeviceSize ubo_len; VkDescriptorBufferInfo ubo_bi; VkPipelineLayout ubo_layout; uint32_t ubo_set;
    int scr[4], scr_upright;                          /* the last screen draw's picture size, whatever it drew of it */
    VkSampler last_b0_sampler; VkPipelineLayout b0_layout; uint32_t b0_set;   /* how binding 0 was pushed (window) */
    int att_w, att_h;            /* the size of the picture being rendered into */
    int off_b0_img; VkImageView off_b0_view; VkImageLayout off_b0_layout;     /* binding 0 in a pass off the window */
} rec;
static VkImageView vk_bottom_view; static VkImageLayout vk_bottom_layout;
static int vk_bottom_img = -1;

/* ours */
static int vk_ready, vk_failed;
static VkPhysicalDeviceMemoryProperties vk_memp;
static VkDescriptorSetLayout v_dsl;
static VkPipelineLayout v_pl;
static VkPipeline v_pipe, v_pipe_copy;
static VkFormat v_pipe_fmt;
static VkSampler v_samp;
static VkImage v_atlas; static VkImageView v_atlas_view; static int v_atlas_ready;
static VkImage v_bagimg; static VkImageView v_bagview; static int v_bag_ready;    /* the Bag's item pictures */
static VkBuffer v_bagstage; static unsigned char *v_bagstage_map;
static VkBuffer v_ubo; static unsigned char *v_ubo_map; static VkDeviceSize v_ubo_stride = 512;
/* for the program's own overlays, drawn again (see vhk_end): one slot of it a frame, VHK_SLOTS in turn */
#define VHK_SLOT (64 * 1024)
#define VHK_SLOTS 8
static VkBuffer v_hkbuf; static unsigned char *v_hkmap;
static VkBuffer v_stage; static unsigned char *v_stage_map;
static VkImage v_rbimg; static VkImageView v_rbview;
static VkBuffer v_rbbuf; static unsigned char *v_rbmap;
static VkFence v_rbfence[NSLOT]; static int v_rbbusy[NSLOT]; static unsigned v_rbframe[NSLOT]; static int v_rbqueued = -1;
static VkCommandBuffer v_rbcb;      /* the program's command buffer our read-back went into */
static VkImage v_copy[NSLOT]; static VkImageView v_copyview[NSLOT];
/* the top screen as last drawn, and the small picture its menu bar is read from (bar_quads) */
static VkImageView vk_top_view; static VkImageLayout vk_top_layout; static int vk_top_screen[4], vk_top_upright; static unsigned vk_top_frame;
/* and for forget_draw, from the menu layout's pieces of it too */
static VkImageView fg_view; static VkImageLayout fg_layout; static int fg_screen[4], fg_upright; static unsigned fg_frame;
static VkImage v_probeimg; static VkImageView v_probeview; static VkBuffer v_probebuf; static unsigned char *v_probemap;
static VkFence v_probefence; static int v_probebusy, v_probequeued; static unsigned v_probeframe; static VkCommandBuffer v_probecb;
/* the newest picture the program saved away this frame (see hw_vk_paste), and the points read from it (hw_quads) */
static VkImageView hw_vk_view; static VkImageLayout hw_vk_layout; static int hw_vk_img = -1; static unsigned hw_vk_frame;
static VkImage v_hwimg; static VkImageView v_hwview; static VkBuffer v_hwbuf; static unsigned char *v_hwmap;
static VkFence v_hwfence; static int v_hwbusy, v_hwqueued; static VkCommandBuffer v_hwcb;
static int v_flip = 1;    /* the window's picture is stored bottom row first (the blit turns it over) */
#define V_UBO_SLOTS (3 * (MAXQ + 32))
static unsigned v_ubo_next;

#include "vk_shaders.h"   /* usumfix_vert_spv, usumfix_frag_spv */

static int vk_memtype(uint32_t bits, VkMemoryPropertyFlags want)
{
    for (uint32_t i = 0; i < vk_memp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (vk_memp.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}
static int vk_buffer(VkDeviceSize size, VkBufferUsageFlags use, VkBuffer *b, unsigned char **map)
{
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size; bi.usage = use; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (r_vkCreateBuffer(vk_dev, &bi, NULL, b) != VK_SUCCESS) return 0;
    VkMemoryRequirements mr; r_vkGetBufferMemoryRequirements(vk_dev, *b, &mr);
    int t = vk_memtype(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (t < 0) return 0;
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = mr.size; ai.memoryTypeIndex = (uint32_t)t;
    VkDeviceMemory m;
    if (r_vkAllocateMemory(vk_dev, &ai, NULL, &m) != VK_SUCCESS) return 0;
    if (r_vkBindBufferMemory(vk_dev, *b, m, 0) != VK_SUCCESS) return 0;
    if (r_vkMapMemory(vk_dev, m, 0, VK_WHOLE_SIZE, 0, (void **)map) != VK_SUCCESS) return 0;
    return 1;
}
static int vk_image(uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags use, VkImage *img, VkImageView *view)
{
    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = fmt; ii.extent.width = w; ii.extent.height = h; ii.extent.depth = 1;
    ii.mipLevels = 1; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = use; ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (r_vkCreateImage(vk_dev, &ii, NULL, img) != VK_SUCCESS) return 0;
    VkMemoryRequirements mr; r_vkGetImageMemoryRequirements(vk_dev, *img, &mr);
    int t = vk_memtype(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (t < 0) t = vk_memtype(mr.memoryTypeBits, 0);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = mr.size; ai.memoryTypeIndex = (uint32_t)t;
    VkDeviceMemory m;
    if (r_vkAllocateMemory(vk_dev, &ai, NULL, &m) != VK_SUCCESS) return 0;
    if (r_vkBindImageMemory(vk_dev, *img, m, 0) != VK_SUCCESS) return 0;
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = *img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = fmt;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
    return r_vkCreateImageView(vk_dev, &vi, NULL, view) == VK_SUCCESS;
}
static VkPipeline vk_make_pipeline(VkFormat fmt, int blend)
{
    VkShaderModule mv, mf;
    VkShaderModuleCreateInfo si = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    si.codeSize = sizeof usumfix_vert_spv; si.pCode = usumfix_vert_spv;
    if (r_vkCreateShaderModule(vk_dev, &si, NULL, &mv) != VK_SUCCESS) return VK_NULL_HANDLE;
    si.codeSize = sizeof usumfix_frag_spv; si.pCode = usumfix_frag_spv;
    if (r_vkCreateShaderModule(vk_dev, &si, NULL, &mf) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = mv; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = mf; st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    VkPipelineViewportStateCreateInfo vps = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vps.viewportCount = 1; vps.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba = { 0 };
    ba.blendEnable = blend ? VK_TRUE : VK_FALSE;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; ba.colorBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1; cb.pAttachments = &ba;
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    ds.dynamicStateCount = 2; ds.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo pr = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    pr.colorAttachmentCount = 1; pr.pColorAttachmentFormats = &fmt;
    VkGraphicsPipelineCreateInfo gi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gi.pNext = &pr; gi.stageCount = 2; gi.pStages = st; gi.pVertexInputState = &vin; gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vps; gi.pRasterizationState = &rs; gi.pMultisampleState = &ms; gi.pColorBlendState = &cb;
    gi.pDynamicState = &ds; gi.layout = v_pl;
    VkPipeline p = VK_NULL_HANDLE;
    if (r_vkCreateGraphicsPipelines(vk_dev, VK_NULL_HANDLE, 1, &gi, NULL, &p) != VK_SUCCESS) return VK_NULL_HANDLE;
    return p;
}
static int vk_init(VkFormat win_fmt)
{
    if (vk_ready && win_fmt == v_pipe_fmt) return 1;
    if (vk_failed) return 0;
    vk_failed = 1;
#define D(n) if (!r_##n) r_##n = (PFN_##n)r_GDPA(vk_dev, #n); if (!r_##n) { lg("Vulkan: no %s", #n); return 0; }
    D(vkGetImageMemoryRequirements) D(vkAllocateMemory) D(vkBindImageMemory) D(vkCreateBuffer) D(vkGetBufferMemoryRequirements)
    D(vkBindBufferMemory) D(vkMapMemory) D(vkCreateSampler) D(vkCreateDescriptorSetLayout) D(vkCreatePipelineLayout)
    D(vkCreateShaderModule) D(vkCreateGraphicsPipelines) D(vkCmdPipelineBarrier) D(vkCmdCopyImageToBuffer) D(vkCmdCopyBufferToImage)
    D(vkCmdPushConstants) D(vkCreateFence) D(vkGetFenceStatus) D(vkResetFences) D(vkCmdBindPipeline) D(vkCmdSetViewport) D(vkCmdSetScissor)
    D(vkCmdDraw) D(vkCreateImage) D(vkCreateImageView) D(vkDestroyImageView) D(vkDestroyImage)
#undef D
    if (!r_vkCmdBeginRendering) { r_vkCmdBeginRendering = (PFN_vkCmdBeginRendering)r_GDPA(vk_dev, "vkCmdBeginRendering"); }
    if (!r_vkCmdBeginRendering) { r_vkCmdBeginRendering = (PFN_vkCmdBeginRendering)r_GDPA(vk_dev, "vkCmdBeginRenderingKHR"); }
    if (!r_vkCmdEndRendering) { r_vkCmdEndRendering = (PFN_vkCmdEndRendering)r_GDPA(vk_dev, "vkCmdEndRendering"); }
    if (!r_vkCmdEndRendering) { r_vkCmdEndRendering = (PFN_vkCmdEndRendering)r_GDPA(vk_dev, "vkCmdEndRenderingKHR"); }
    if (!r_vkCmdPushDescriptorSetKHR) r_vkCmdPushDescriptorSetKHR = (PFN_vkCmdPushDescriptorSetKHR)r_GDPA(vk_dev, "vkCmdPushDescriptorSetKHR");
    if (!r_vkCmdBeginRendering || !r_vkCmdEndRendering || !r_vkCmdPushDescriptorSetKHR) { lg("Vulkan: no dynamic rendering or push descriptors"); return 0; }
    if (!vk_ready) {
        PFN_vkGetPhysicalDeviceMemoryProperties gmp = (PFN_vkGetPhysicalDeviceMemoryProperties)r_GIPA(vk_inst, "vkGetPhysicalDeviceMemoryProperties");
        if (!gmp || !vk_phys) { lg("Vulkan: no memory properties"); return 0; }
        gmp(vk_phys, &vk_memp);
        VkDescriptorSetLayoutBinding b[3] = { { 0 } };
        b[0].binding = 0; b[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[0].descriptorCount = 1; b[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        b[1].binding = 1; b[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[1].descriptorCount = 1; b[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        b[2].binding = 2; b[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; b[2].descriptorCount = 1; b[2].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo dl = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        dl.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR; dl.bindingCount = 3; dl.pBindings = b;
        if (r_vkCreateDescriptorSetLayout(vk_dev, &dl, NULL, &v_dsl) != VK_SUCCESS) { lg("Vulkan: descriptor set layout"); return 0; }
        VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pli.setLayoutCount = 1; pli.pSetLayouts = &v_dsl;
        if (r_vkCreatePipelineLayout(vk_dev, &pli, NULL, &v_pl) != VK_SUCCESS) { lg("Vulkan: pipeline layout"); return 0; }
        VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        sci.magFilter = sci.minFilter = VK_FILTER_LINEAR; sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; sci.maxLod = 0;
        if (r_vkCreateSampler(vk_dev, &sci, NULL, &v_samp) != VK_SUCCESS) { lg("Vulkan: sampler"); return 0; }
        if (!vk_buffer(V_UBO_SLOTS * v_ubo_stride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &v_ubo, &v_ubo_map)) { lg("Vulkan: uniform buffer"); return 0; }
        if (!vk_buffer(VHK_SLOTS * VHK_SLOT, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &v_hkbuf, &v_hkmap))
            { v_hkbuf = VK_NULL_HANDLE; lg("Vulkan: no buffer for the program's overlays; they may blink"); }
        if (!vk_buffer(3 * ATLAS_W * ATLAS_H, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &v_stage, &v_stage_map)) { lg("Vulkan: staging buffer"); return 0; }
        if (!vk_image(ATLAS_W, ATLAS_H, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &v_atlas, &v_atlas_view)) { lg("Vulkan: atlas"); return 0; }
        if (!vk_buffer(3 * BAG_TW * BAG_TH * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &v_bagstage, &v_bagstage_map)
            || !vk_image(BAG_TW, BAG_TH, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &v_bagimg, &v_bagview)) { lg("Vulkan: item pictures"); return 0; }
        if (!vk_image(320, 240, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &v_rbimg, &v_rbview)) { lg("Vulkan: read-back image"); return 0; }
        if (!vk_buffer(NSLOT * 320 * 240 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &v_rbbuf, &v_rbmap)) { lg("Vulkan: read-back buffer"); return 0; }
        for (int i = 0; i < NSLOT; i++)
            if (!vk_image(CW, CH, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, &v_copy[i], &v_copyview[i])) { lg("Vulkan: copy image"); return 0; }
        VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        for (int i = 0; i < NSLOT; i++) if (r_vkCreateFence(vk_dev, &fi, NULL, &v_rbfence[i]) != VK_SUCCESS) { lg("Vulkan: fence"); return 0; }
        if (xy_legacy && (!vk_image(BAR_N, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &v_probeimg, &v_probeview)
            || !vk_buffer(4 * BAR_N, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &v_probebuf, &v_probemap)
            || r_vkCreateFence(vk_dev, &fi, NULL, &v_probefence) != VK_SUCCESS)) { lg("Vulkan: menu bar read"); return 0; }
        if (xy_legacy && (!vk_image(HW_W, HW_H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &v_hwimg, &v_hwview)
            || !vk_buffer(4 * HW_W * HW_H, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &v_hwbuf, &v_hwmap)
            || r_vkCreateFence(vk_dev, &fi, NULL, &v_hwfence) != VK_SUCCESS)) { lg("Vulkan: message box read"); return 0; }
    }
    v_pipe = vk_make_pipeline(win_fmt, 1);
    v_pipe_copy = vk_make_pipeline(VK_FORMAT_R8G8B8A8_UNORM, 0);
    if (!v_pipe || !v_pipe_copy) { lg("Vulkan: pipelines"); return 0; }
    v_pipe_fmt = win_fmt;
    vk_failed = 0; vk_ready = 1;
    lg("Vulkan: our drawing is ready (window format %d)", win_fmt);
    return 1;
}
static void vk_barrier_img(VkCommandBuffer c, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags sa, VkAccessFlags da,
                           VkPipelineStageFlags ss, VkPipelineStageFlags ds)
{
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.srcAccessMask = sa; b.dstAccessMask = da; b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; b.subresourceRange.levelCount = 1; b.subresourceRange.layerCount = 1;
    r_vkCmdPipelineBarrier(c, ss, ds, 0, 0, NULL, 0, NULL, 1, &b);
}
static void vk_push_and_draw(VkCommandBuffer c, const Quad *q, VkImageView bottom, VkImageLayout bl)
{
    unsigned slot = v_ubo_next++ % V_UBO_SLOTS;
    memcpy(v_ubo_map + slot * v_ubo_stride, q, sizeof *q);
    VkImageView second = (int)(q->info[0] + 0.5f) == K_ICON ? v_bagview : v_atlas_view;
    VkDescriptorImageInfo ii[2] = { { v_samp, bottom, bl }, { v_samp, second, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } };
    VkDescriptorBufferInfo bi = { v_ubo, slot * v_ubo_stride, sizeof(Quad) };
    VkWriteDescriptorSet w[3] = { { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET }, { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET }, { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET } };
    w[0].dstBinding = 0; w[0].descriptorCount = 1; w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &ii[0];
    w[1].dstBinding = 1; w[1].descriptorCount = 1; w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[1].pImageInfo = &ii[1];
    w[2].dstBinding = 2; w[2].descriptorCount = 1; w[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w[2].pBufferInfo = &bi;
    r_vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v_pl, 0, 3, w);
    r_vkCmdDraw(c, 4, 1, 0, 0);
}
/* a pass of ours drawing one quad into an image of ours (no blending) */
static void vk_pass(VkCommandBuffer c, VkImageView target, uint32_t w, uint32_t h, const Quad *q, VkImageView src, VkImageLayout sl)
{
    VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    ca.imageView = target; ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent.width = w; ri.renderArea.extent.height = h; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &ca;
    r_vkCmdBeginRendering(c, &ri);
    r_vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v_pipe_copy);
    VkViewport v = { 0, 0, (float)w, (float)h, 0, 1 };
    VkRect2D s = { { 0, 0 }, { w, h } };
    r_vkCmdSetViewport(c, 0, 1, &v);
    r_vkCmdSetScissor(c, 0, 1, &s);
    vk_push_and_draw(c, q, src, sl);
    r_vkCmdEndRendering(c);
}
/* the top screen's menu bar, read back small (see bar_quads) */
static void vk_probe(VkCommandBuffer c)
{
    if (!bar_on || vk_top_frame != frame || !vk_top_view || v_probebusy || v_probequeued) return;
    Quad q[BAR_N];
    bar_quads(q, vk_top_screen, vk_top_upright);
    vk_barrier_img(c, v_probeimg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    ca.imageView = v_probeview; ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent.width = BAR_N; ri.renderArea.extent.height = 1; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &ca;
    r_vkCmdBeginRendering(c, &ri);
    r_vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v_pipe_copy);
    VkViewport v = { 0, 0, BAR_N, 1, 0, 1 };
    VkRect2D s = { { 0, 0 }, { BAR_N, 1 } };
    r_vkCmdSetViewport(c, 0, 1, &v);
    r_vkCmdSetScissor(c, 0, 1, &s);
    for (int i = 0; i < BAR_N; i++) vk_push_and_draw(c, &q[i], vk_top_view, vk_top_layout);
    r_vkCmdEndRendering(c);
    vk_barrier_img(c, v_probeimg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy r = { 0 };
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; r.imageSubresource.layerCount = 1;
    r.imageExtent.width = BAR_N; r.imageExtent.height = 1; r.imageExtent.depth = 1;
    r_vkCmdCopyImageToBuffer(c, v_probeimg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, v_probebuf, 1, &r);
    v_probequeued = 1; v_probeframe = frame; v_probecb = c;
}
static void vk_hw_probe(VkCommandBuffer c)
{
    if (!v_hwimg || !xy_legacy || fix_off || hw_vk_frame != frame || vk_top_frame != frame || !hw_vk_view || v_hwbusy || v_hwqueued) return;
    Quad q[HW_QUADS];
    hw_quads(q, vk_top_screen, vk_top_upright);
    vk_barrier_img(c, v_hwimg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    ca.imageView = v_hwview; ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent.width = HW_W; ri.renderArea.extent.height = HW_H; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &ca;
    r_vkCmdBeginRendering(c, &ri);
    r_vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v_pipe_copy);
    VkViewport v = { 0, 0, HW_W, HW_H, 0, 1 };
    VkRect2D s = { { 0, 0 }, { HW_W, HW_H } };
    r_vkCmdSetViewport(c, 0, 1, &v);
    r_vkCmdSetScissor(c, 0, 1, &s);
    for (int i = 0; i < HW_QUADS; i++) vk_push_and_draw(c, &q[i], hw_vk_view, hw_vk_layout);
    r_vkCmdEndRendering(c);
    vk_barrier_img(c, v_hwimg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy r = { 0 };
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; r.imageSubresource.layerCount = 1;
    r.imageExtent.width = HW_W; r.imageExtent.height = HW_H; r.imageExtent.depth = 1;
    r_vkCmdCopyImageToBuffer(c, v_hwimg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, v_hwbuf, 1, &r);
    v_hwqueued = 1; v_hwcb = c;
}
/* is this draw of the top screen an in-between picture? (the program has just saved another) */
static int hw_vk_halfway(void)
{
    return xy_legacy && !fix_off && vk_ready && hw_vk_frame == frame && hw_vk_view && rec.last_b0_img >= 0 && rec.last_b0_img != hw_vk_img;
}
/* as hw_paste on OpenGL: the message box again from the saved picture, by the program's draw, with its scissor cut */
static void hw_vk_paste(VkCommandBuffer c, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi, const int *area)
{
    int screen[4];
    float window[4] = { 0 }, part[HW_PARTS][4];
    if (rec.ubo_len < 40) return;
    memcpy(screen, rec.ubo + 4, sizeof screen);
    if (rec.ubo_len >= 192) memcpy(window, rec.ubo + 44, sizeof window);
    int n = hw_parts(screen, part);
    if (!n) return;
    VkDescriptorImageInfo ii = { rec.last_b0_sampler, hw_vk_view, hw_vk_layout };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstBinding = 0; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
    r_vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, rec.b0_layout, rec.b0_set, 1, &w);
    for (int i = 0; i < n; i++) {
        int at[4];
        if (!hw_place(part[i], area, window, screen, at)) continue;
        const VkRect2D *cut = &rec.scissor;
        int x0 = at[0] > cut->offset.x ? at[0] : cut->offset.x, y0 = at[1] > cut->offset.y ? at[1] : cut->offset.y;
        int64_t x1 = at[0] + at[2], y1 = at[1] + at[3], cx = (int64_t)cut->offset.x + cut->extent.width, cy = (int64_t)cut->offset.y + cut->extent.height;
        if (cx < x1) x1 = cx;
        if (cy < y1) y1 = cy;
        if (x1 <= x0 || y1 <= y0) continue;
        VkRect2D s = { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } };
        r_vkCmdSetScissor(c, 0, 1, &s);
        r_vkCmdDraw(c, vc, ic, fv, fi);
        hw_tell("Vulkan");
    }
    r_vkCmdSetScissor(c, 0, 1, &rec.scissor);
    ii.imageView = rec.last_b0_view; ii.imageLayout = rec.last_b0_layout;
    r_vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, rec.b0_layout, rec.b0_set, 1, &w);
}
/* the X menu's blinking on Vulkan (see bar_laid): a top screen's draw, 1 if drawn here instead */
static int vk_bar_top(VkCommandBuffer c, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi)
{
    const VkViewport v = rec.viewport;
    int area[4], screen[4], to[4], upright;
    if (!vk_ready || rec.ubo_len < 40 || rec.ubo_len > sizeof rec.ubo) return 0;
    memcpy(area, rec.ubo, sizeof area); memcpy(screen, rec.ubo + 4, sizeof screen); upright = rec.ubo[8] != 0;
    if (area[0] != (int)lrintf(v.x) || area[2] != (int)lrintf(v.width) || area[3] != (int)lrintf(v.height)) return 0;
    vk_top_view = rec.last_b0_view; vk_top_layout = rec.last_b0_layout; vk_top_upright = upright;
    memcpy(vk_top_screen, screen, sizeof vk_top_screen); vk_top_frame = frame;
    if (rec.ubo_len >= 192) {
        float window[4];
        memcpy(window, rec.ubo + 44, sizeof window);
        if (window[2] <= 4 && window[3] <= 4 && xy_strip(v.x, win_h - (v.y + v.height), v.width, v.height)) return 1;
        bar_laid(area, screen, window);
        return 0;
    }
    if (!bar_raw(area, screen, to)) return 0;
    /* the same block with the laid out area, pushed in place of the program's for this one draw */
    unsigned slot = v_ubo_next++ % V_UBO_SLOTS;
    unsigned char *m = v_ubo_map + slot * v_ubo_stride;
    memcpy(m, rec.ubo, (size_t)rec.ubo_len);
    memcpy(m, to, sizeof to);
    VkDescriptorBufferInfo bi = { v_ubo, slot * v_ubo_stride, rec.ubo_len };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstBinding = 65; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w.pBufferInfo = &bi;
    r_vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, rec.ubo_layout, rec.ubo_set, 1, &w);
    r_vkCmdDraw(c, vc, ic, fv, fi);
    if (hw_vk_halfway()) hw_vk_paste(c, vc, ic, fv, fi, to);
    w.pBufferInfo = &rec.ubo_bi;
    r_vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, rec.ubo_layout, rec.ubo_set, 1, &w);
    return 1;
}
/* ---- the program's own overlays on Vulkan (as uik_keep does on OpenGL). The program draws the map and the party
   box only on the game's new pictures: one it shows again, or one it makes in between, may get the clock alone, so
   they blink, the clock (under the party box) flashing through. Each corner's draws are copied as the program makes
   them, and those a picture lacks are drawn again from the copy. */
#define VHK_N 24                    /* draws a corner can hold, their vertices (20 bytes each) and indices */
#define VHK_V 1024
#define VHK_I 1536
typedef struct {
    VkPipeline pipe; VkPipelineLayout layout; uint32_t set;
    VkImageView view; VkSampler samp; VkImageLayout il;
    VkViewport vp; VkRect2D sc;
    float ui[4], at[4];             /* the UI block, and where the draw lies (window pixels) */
    int vat, vn, iat, in, kx, ky;   /* its vertices and indices in the list, and roughly where it starts */
    int clock;                      /* the clock, which may come and go by itself (see saw_ui) */
} VhkDraw;
typedef struct { int n, nv, ni, bad; VhkDraw d[VHK_N]; unsigned char v[VHK_V * 20]; uint32_t i[VHK_I]; } VhkList;
static VhkList vhk_now[4], vhk_kept[4];     /* this frame's, and each corner's as last seen in full */
static unsigned vhk_at[4];                  /* the frame and time the kept ones are from */
static double vhk_ms[4];
static int vhk_screens[4], vhk_cover;       /* the screens shown then; a draw over the whole window this frame */
static void vhk_forget_all(void) { for (int q = 0; q < 4; q++) vhk_kept[q].n = 0, vhk_now[q].n = vhk_now[q].nv = vhk_now[q].ni = 0; }
static void vhk_forget(VkImageView view, VkPipeline pipe)    /* (a picture or pipeline of the program's is going) */
{
    for (int q = 0; q < 4; q++)
        for (int i = 0; i < vhk_kept[q].n; i++)
            if ((view && vhk_kept[q].d[i].view == view) || (pipe && vhk_kept[q].d[i].pipe == pipe)) { vhk_kept[q].n = 0; break; }
}
static int vhk_same(const VhkDraw *a, const VhkDraw *b) { return a->view == b->view && a->in == b->in && a->kx == b->kx && a->ky == b->ky; }
/* after the program's own draws of a frame, before ours: what a corner had a moment ago and now lacks, drawn again.
   Not over our menus or the program's own, not once the screens shown have changed */
static void vhk_end(VkCommandBuffer c, VkImage win, VkImageView view, VkImageLayout win_layout, VkImageLayout draw_layout)
{
    static int pick[4][VHK_N];
    int any = 0, screens = (seen_bottom != 0) | (box_on != 0) << 1;
    if (!xy_legacy || fix_off || ui_on || xm_hold || xn_since || xb_fought || ui_menu || vhk_cover) {
        for (int q = 0; q < 4; q++) vhk_kept[q].n = 0;
        return;
    }
    memset(pick, 0, sizeof pick);
    for (int q = 0; q < 4; q++) {
        VhkList *N = &vhk_now[q], *K = &vhk_kept[q];
        int there[VHK_N] = { 0 }, more = 0, fewer = 0;
        if (N->bad) { K->n = 0; continue; }
        for (int i = 0; i < N->n; i++) {
            int j = 0;
            while (j < K->n && (there[j] || !vhk_same(&N->d[i], &K->d[j]))) j++;
            if (j < K->n) there[j] = 1; else if (!N->d[i].clock) more = 1;     /* (the clock alone is not a new box) */
        }
        for (int j = 0; j < K->n; j++) fewer |= !there[j];
        if (fewer && !more && ovl_recent(vhk_at[q], vhk_ms[q]) && screens == vhk_screens[q]) {
            for (int j = 0; j < K->n; j++)
                if (!there[j] && !saw_ui(K->d[j].at[0], K->d[j].at[1], K->d[j].at[2], K->d[j].at[3])) pick[q][j] = any = 1;
            continue;
        }
        K->n = N->n; K->nv = N->nv; K->ni = N->ni;
        memcpy(K->d, N->d, (size_t)N->n * sizeof N->d[0]);
        memcpy(K->v, N->v, (size_t)N->nv * 20);
        memcpy(K->i, N->i, (size_t)N->ni * 4);
        vhk_at[q] = frame; vhk_ms[q] = now_ms(); vhk_screens[q] = screens;
    }
    if (!any || !v_hkbuf || !r_vkCmdBindVertexBuffers || !r_vkCmdBindIndexBuffer || !r_vkCmdDrawIndexed) return;
    vk_barrier_img(c, win, win_layout, draw_layout, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    ca.imageView = view; ca.imageLayout = draw_layout; ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent.width = (uint32_t)win_w; ri.renderArea.extent.height = (uint32_t)win_h;
    ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &ca;
    r_vkCmdBeginRendering(c, &ri);
    static unsigned ring;
    VkDeviceSize base = (VkDeviceSize)(ring++ % VHK_SLOTS) * VHK_SLOT, used = 0;
    for (int q = 0; q < 4; q++)
        for (int j = 0; j < vhk_kept[q].n; j++) {
            const VhkDraw *d = &vhk_kept[q].d[j];
            if (!pick[q][j]) continue;
            VkDeviceSize vb = used, ib = vb + (VkDeviceSize)d->vn * 20, end = ib + (VkDeviceSize)d->in * 4;
            if (end > VHK_SLOT) break;
            used = (end + 15) & ~(VkDeviceSize)15;
            memcpy(v_hkmap + base + vb, vhk_kept[q].v + d->vat * 20, (size_t)d->vn * 20);
            memcpy(v_hkmap + base + ib, vhk_kept[q].i + d->iat, (size_t)d->in * 4);
            unsigned slot = v_ubo_next++ % V_UBO_SLOTS;
            memcpy(v_ubo_map + slot * v_ubo_stride, d->ui, sizeof d->ui);
            VkDescriptorImageInfo ii = { d->samp, d->view, d->il };
            VkDescriptorBufferInfo bi = { v_ubo, slot * v_ubo_stride, sizeof d->ui };
            VkWriteDescriptorSet w[2] = { { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET }, { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET } };
            w[0].dstBinding = 0; w[0].descriptorCount = 1; w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &ii;
            w[1].dstBinding = 64; w[1].descriptorCount = 1; w[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w[1].pBufferInfo = &bi;
            r_vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, d->pipe);
            r_vkCmdSetViewport(c, 0, 1, &d->vp);
            r_vkCmdSetScissor(c, 0, 1, &d->sc);
            r_vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, d->layout, d->set, 2, w);
            /* (the program's three attributes: one buffer of x, y, u, v and a colour) */
            VkBuffer bufs[3] = { v_hkbuf, v_hkbuf, v_hkbuf };
            VkDeviceSize offs[3] = { base + vb, base + vb + 8, base + vb + 16 };
            r_vkCmdBindVertexBuffers(c, 0, 3, bufs, offs);
            r_vkCmdBindIndexBuffer(c, v_hkbuf, base + ib, VK_INDEX_TYPE_UINT32);
            r_vkCmdDrawIndexed(c, (uint32_t)d->in, 1, 0, 0, 0);
        }
    r_vkCmdEndRendering(c);
    vk_barrier_img(c, win, draw_layout, win_layout, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
}
/* our drawing in the program's command buffer, just before it copies the window's picture to the screen:
   what was read, the decision, our drawing (from the copy that was read), the next copy and read-back */
static void vk_frame_end(VkCommandBuffer c, VkImage win, VkImageLayout win_layout)
{
    int wi = vk_img_find(win);
    if (wi < 0 || !vk_init(vk_imgs[wi].fmt)) return;
    fix_off = file_here("usumfix_off.txt");
    one_seen();
    {
        int best = -1, done[NSLOT] = { 0 };
        for (int i = 0; i < NSLOT; i++) if (v_rbbusy[i] && r_vkGetFenceStatus(vk_dev, v_rbfence[i]) == VK_SUCCESS) {
            done[i] = 1;
            if (best < 0 || v_rbframe[i] > v_rbframe[best]) best = i;
        }
        if (best >= 0) {
            const unsigned char *m = v_rbmap + (size_t)best * 320 * 240 * 4;
            for (int y = 0; y < 240; y++) memcpy(rb[y], m + (size_t)y * 320 * 4, 320 * 4);
            rb_frame = v_rbframe[best]; rb_ok = 1; rb_slot = best;
            if (art_slot < 0 || !xy_frozen()) art_slot = best;
            rb_arrived();
        }
        for (int i = 0; i < NSLOT; i++) if (done[i]) { r_vkResetFences(vk_dev, 1, &v_rbfence[i]); v_rbbusy[i] = 0; }
    }
    if (v_probebusy && r_vkGetFenceStatus(vk_dev, v_probefence) == VK_SUCCESS) {
        unsigned char px[4 * BAR_N];
        memcpy(px, v_probemap, sizeof px);
        r_vkResetFences(vk_dev, 1, &v_probefence); v_probebusy = 0;
        bar_read(px, v_probeframe);
    }
    if (v_hwbusy && r_vkGetFenceStatus(vk_dev, v_hwfence) == VK_SUCCESS) {
        static unsigned char px[4 * HW_W * HW_H];
        memcpy(px, v_hwmap, sizeof px);
        r_vkResetFences(vk_dev, 1, &v_hwfence); v_hwbusy = 0;
        hw_decide(px);
    }
    win_w = (float)vk_imgs[wi].ext.width; win_h = (float)vk_imgs[wi].ext.height;
    memcpy(art_uvm, art_uvm_vk, sizeof art_uvm);
    top_src(fg_frame == frame && fg_view, fg_screen, fg_upright);
    layout_frame();
    /* a view of the window's picture to draw into (one per picture the program uses; a new one after a resize) */
    static struct { VkImage img; VkImageView view; } wv[8];
    static int nwv;
    VkImageView our_win_view = VK_NULL_HANDLE;
    for (int i = 0; i < nwv; i++) if (wv[i].img == win) our_win_view = wv[i].view;
    if (!our_win_view) {
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = win; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = vk_imgs[wi].fmt;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        if (r_vkCreateImageView(vk_dev, &vi, NULL, &our_win_view) != VK_SUCCESS) return;
        int k = nwv < 8 ? nwv++ : (int)(frame % 8);
        wv[k].img = win; wv[k].view = our_win_view;
    }
    if (!v_atlas_ready || atlas_dy1 > atlas_dy0) {
        static unsigned ring;
        unsigned slot = ring++ % 3;
        int y0 = v_atlas_ready ? atlas_dy0 : 0, y1 = v_atlas_ready ? atlas_dy1 : ATLAS_H;
        memcpy(v_stage_map + (size_t)slot * ATLAS_W * ATLAS_H + (size_t)y0 * ATLAS_W, atlas_px[y0], (size_t)(y1 - y0) * ATLAS_W);
        atlas_dy0 = atlas_dy1 = 0;
        vk_barrier_img(c, v_atlas, v_atlas_ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       v_atlas_ready ? VK_ACCESS_SHADER_READ_BIT : 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                       v_atlas_ready ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy r = { 0 };
        r.bufferOffset = (VkDeviceSize)slot * ATLAS_W * ATLAS_H + (VkDeviceSize)y0 * ATLAS_W;
        r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; r.imageSubresource.layerCount = 1;
        r.imageOffset.y = y0;
        r.imageExtent.width = ATLAS_W; r.imageExtent.height = (uint32_t)(y1 - y0); r.imageExtent.depth = 1;
        r_vkCmdCopyBufferToImage(c, v_stage, v_atlas, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        vk_barrier_img(c, v_atlas, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        v_atlas_ready = 1;
    }
    if (!v_bag_ready || bag_tex_dirty) {
        static unsigned ring;
        unsigned slot = ring++ % 3;
        memcpy(v_bagstage_map + (size_t)slot * sizeof bag_tex, bag_tex, sizeof bag_tex);
        bag_tex_dirty = 0;
        vk_barrier_img(c, v_bagimg, v_bag_ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       v_bag_ready ? VK_ACCESS_SHADER_READ_BIT : 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                       v_bag_ready ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy r = { 0 };
        r.bufferOffset = (VkDeviceSize)slot * sizeof bag_tex;
        r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; r.imageSubresource.layerCount = 1;
        r.imageExtent.width = BAG_TW; r.imageExtent.height = BAG_TH; r.imageExtent.depth = 1;
        r_vkCmdCopyBufferToImage(c, v_bagstage, v_bagimg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        vk_barrier_img(c, v_bagimg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        v_bag_ready = 1;
    }
    VkImageLayout draw_layout = win_layout == VK_IMAGE_LAYOUT_GENERAL ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    vhk_end(c, win, our_win_view, win_layout, draw_layout);
    if (nquads && ui_on && art_slot >= 0) {
        vk_barrier_img(c, win, win_layout, draw_layout, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                       VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        ca.imageView = our_win_view; ca.imageLayout = draw_layout; ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
        ri.renderArea.extent.width = (uint32_t)win_w; ri.renderArea.extent.height = (uint32_t)win_h;
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &ca;
        r_vkCmdBeginRendering(c, &ri);
        r_vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v_pipe);
        VkViewport v = { 0, 0, win_w, win_h, 0, 1 };
        VkRect2D s = { { 0, 0 }, { (uint32_t)win_w, (uint32_t)win_h } };
        r_vkCmdSetViewport(c, 0, 1, &v);
        r_vkCmdSetScissor(c, 0, 1, &s);
        for (int i = 0; i < nquads; i++) {
            quads[i].win[2] = (float)v_flip;
            int newest = hw_vk_frame == frame && hw_vk_view;   /* (the top screen's, in an in-between frame) */
            if (quad_kept[i] == 4) vk_push_and_draw(c, &quads[i], newest ? hw_vk_view : fg_view, newest ? hw_vk_layout : fg_layout);
            else vk_push_and_draw(c, &quads[i], v_copyview[quad_from(i)], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        r_vkCmdEndRendering(c);
        vk_barrier_img(c, win, draw_layout, win_layout, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    }
    vk_probe(c);
    vk_hw_probe(c);
    /* this frame's bottom screen: into a free copy, and small into the read-back */
    if (seen_bottom && vk_bottom_view && v_rbqueued < 0) {
        int slot = -1;
        for (int i = 0; i < NSLOT; i++) if (!v_rbbusy[i] && i != art_slot && i != ps_kept && i != ps_held && i != sw_ref && i != bag_kept) { slot = i; break; }
        if (slot >= 0) {
            Quad q; memset(&q, 0, sizeof q);
            q.info[0] = K_COPY; q.info[2] = 1; q.src[2] = 320; q.src[3] = 240;
            vk_barrier_img(c, v_copy[slot], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            q.dst[2] = CW; q.dst[3] = CH; q.win[0] = CW; q.win[1] = CH; q.win[2] = 0;
            memcpy(q.uvm, bot_uvm, sizeof bot_uvm);
            vk_pass(c, v_copyview[slot], CW, CH, &q, vk_bottom_view, vk_bottom_layout);
            vk_barrier_img(c, v_copy[slot], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                           VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            vk_barrier_img(c, v_rbimg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            q.dst[2] = 320; q.dst[3] = 240; q.win[0] = 320; q.win[1] = 240;
            memcpy(q.uvm, art_uvm_vk, sizeof art_uvm_vk);
            vk_pass(c, v_rbview, 320, 240, &q, v_copyview[slot], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            vk_barrier_img(c, v_rbimg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                           VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy r = { 0 };
            r.bufferOffset = (VkDeviceSize)slot * 320 * 240 * 4;
            r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; r.imageSubresource.layerCount = 1;
            r.imageExtent.width = 320; r.imageExtent.height = 240; r.imageExtent.depth = 1;
            r_vkCmdCopyImageToBuffer(c, v_rbimg, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, v_rbbuf, 1, &r);
            v_rbqueued = slot; v_rbframe[slot] = copy_frame[slot] = frame; v_rbcb = c;
        }
    }
}

/* the program's calls we watch */
static VkResult VKAPI_CALL W_vkCreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *d)
{
    VkResult r = r_vkCreateDevice(pd, ci, a, d);
    if (r == VK_SUCCESS) {
        vk_phys = pd; vk_dev = *d; lg("Vulkan: device made");
        vhk_forget_all();
    }
    return r;
}
/* Only the window's picture, the screens and what they are drawn into are ever looked up, none of them small. The
   program also makes little pictures by the dozen a second: listed, they pushed those out of the list within minutes,
   and from then on nothing was fixed or drawn until a restart. Entries go when their picture or view is destroyed, and
   the free places are used again (the rest stay where they are: a command buffer being recorded holds their numbers) */
static VkResult VKAPI_CALL W_vkCreateImage(VkDevice d, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a, VkImage *out)
{
    VkResult r = r_vkCreateImage(d, ci, a, out);
    if (r == VK_SUCCESS && (ci->extent.width >= 200 || ci->extent.height >= 200)) {
        EnterCriticalSection(&vk_cs);
        int k = vk_img_find(*out);
        for (int i = 0; k < 0 && i < vk_nimg; i++) if (!vk_imgs[i].img) k = i;
        if (k < 0) {
            if (vk_nimg >= VK_MAXI) { memmove(vk_imgs, vk_imgs + VK_MAXI / 2, sizeof vk_imgs[0] * (VK_MAXI / 2)); vk_nimg = VK_MAXI / 2; }
            k = vk_nimg++;
        }
        vk_imgs[k].img = *out; vk_imgs[k].ext = ci->extent; vk_imgs[k].fmt = ci->format; vk_imgs[k].use = ci->usage;
        LeaveCriticalSection(&vk_cs);
    }
    return r;
}
static void VKAPI_CALL W_vkDestroyImage(VkDevice d, VkImage im, const VkAllocationCallbacks *a)
{
    EnterCriticalSection(&vk_cs);
    int k = vk_img_find(im);
    if (k >= 0) vk_imgs[k].img = VK_NULL_HANDLE;
    LeaveCriticalSection(&vk_cs);
    r_vkDestroyImage(d, im, a);
}
static VkResult VKAPI_CALL W_vkCreateImageView(VkDevice d, const VkImageViewCreateInfo *ci, const VkAllocationCallbacks *a, VkImageView *out)
{
    VkResult r = r_vkCreateImageView(d, ci, a, out);
    if (r == VK_SUCCESS) {
        EnterCriticalSection(&vk_cs);
        if (vk_img_find(ci->image) >= 0) {
            int k = -1;
            for (int i = 0; k < 0 && i < vk_nview; i++) if (!vk_views[i].view || vk_views[i].view == *out) k = i;
            if (k < 0) {
                if (vk_nview >= VK_MAXI * 2) { memmove(vk_views, vk_views + VK_MAXI, sizeof vk_views[0] * VK_MAXI); vk_nview = VK_MAXI; }
                k = vk_nview++;
            }
            vk_views[k].view = *out; vk_views[k].img = ci->image;
        }
        LeaveCriticalSection(&vk_cs);
    }
    return r;
}
static void VKAPI_CALL W_vkDestroyImageView(VkDevice d, VkImageView v, const VkAllocationCallbacks *a)
{
    vhk_forget(v, VK_NULL_HANDLE);
    EnterCriticalSection(&vk_cs);
    for (int i = 0; v && i < vk_nview; i++) if (vk_views[i].view == v) vk_views[i].view = VK_NULL_HANDLE;
    LeaveCriticalSection(&vk_cs);
    r_vkDestroyImageView(d, v, a);
}
static void VKAPI_CALL W_vkDestroyPipeline(VkDevice d, VkPipeline p, const VkAllocationCallbacks *a) { vhk_forget(VK_NULL_HANDLE, p); r_vkDestroyPipeline(d, p, a); }
static VkResult VKAPI_CALL W_vkCreateSwapchainKHR(VkDevice d, const VkSwapchainCreateInfoKHR *ci, const VkAllocationCallbacks *a, VkSwapchainKHR *s)
{
    vk_swap_ext = ci->imageExtent;
    lg("Vulkan: swapchain %ux%u format %d", ci->imageExtent.width, ci->imageExtent.height, ci->imageFormat);
    vk_srgb = ci->imageFormat == VK_FORMAT_B8G8R8A8_SRGB || ci->imageFormat == VK_FORMAT_R8G8B8A8_SRGB;
    return r_vkCreateSwapchainKHR(d, ci, a, s);
}
static VkResult VKAPI_CALL W_vkGetSwapchainImagesKHR(VkDevice d, VkSwapchainKHR s, uint32_t *n, VkImage *im)
{
    VkResult r = r_vkGetSwapchainImagesKHR(d, s, n, im);
    if (im && (r == VK_SUCCESS || r == VK_INCOMPLETE)) {
        EnterCriticalSection(&vk_cs);
        vk_nswap = 0;
        for (uint32_t i = 0; i < *n && i < 16; i++) vk_swap_imgs[vk_nswap++] = im[i];
        LeaveCriticalSection(&vk_cs);
    }
    return r;
}
static void VKAPI_CALL W_vkCmdBeginRendering(VkCommandBuffer c, const VkRenderingInfo *ri)
{
    rec.cb = c;
    rec.target_win = 0;
    rec.att_w = rec.att_h = 0; rec.off_b0_img = -1;
    if (ri->colorAttachmentCount == 1) {
        int k = vk_view_img(ri->pColorAttachments[0].imageView);
        if (k >= 0) { rec.att_w = (int)vk_imgs[k].ext.width; rec.att_h = (int)vk_imgs[k].ext.height; }
        if (k >= 0 && vk_swap_ext.width && vk_imgs[k].ext.width == vk_swap_ext.width && vk_imgs[k].ext.height == vk_swap_ext.height) {
            rec.target_win = 1;
            rec.win_img = vk_imgs[k].img;
            rec.win_view = ri->pColorAttachments[0].imageView;
            rec.win_layout = ri->pColorAttachments[0].imageLayout;
        }
    }
    r_vkCmdBeginRendering(c, ri);
}
static void VKAPI_CALL W_vkCmdEndRendering(VkCommandBuffer c) { rec.target_win = 0; r_vkCmdEndRendering(c); }
/* (debug: usumfix_drawlog.txt logs every draw into the window for one frame) */
static int drawlog_on;
static void drawlog(const char *what, uint32_t n, uint32_t first)
{
    if (!drawlog_on || !rec.target_win) return;
    VkExtent3D e = { 0, 0, 0 }; int fmt = 0;
    if (rec.last_b0_img >= 0) { e = vk_imgs[rec.last_b0_img].ext; fmt = vk_imgs[rec.last_b0_img].fmt; }
    lg("  draw %s n %u first %u | b0 %ux%u fmt %d | viewport %.1f,%.1f %.1fx%.1f | scissor %d,%d %ux%u", what, n, first, e.width, e.height, fmt,
       rec.viewport.x, rec.viewport.y, rec.viewport.width, rec.viewport.height, rec.scissor.offset.x, rec.scissor.offset.y, rec.scissor.extent.width, rec.scissor.extent.height);
}
/* the program's buffers: which memory each is in, and where that memory is mapped, so what it hands its shaders
   (a menu piece's rectangles, its UI's vertices) can be read. Tables by handle, entries gone with the handle. */
#define HM_N 16384
typedef struct { uint64_t k, a, b, c; } HmEnt;
static HmEnt hm_buf[HM_N];    /* buffer: its memory, its offset in it */
static HmEnt hm_mem[HM_N];    /* memory, while mapped: where, from which offset, how many bytes */
static HmEnt hm_alloc[HM_N];  /* memory: its size */
static CRITICAL_SECTION dl_cs; static int dl_cs_ok;
static uint32_t hm_hash(uint64_t k) { k ^= k >> 33; k *= 0xff51afd7ed558ccdULL; k ^= k >> 33; return (uint32_t)k & (HM_N - 1); }
static void hm_put(HmEnt *t, uint64_t k, uint64_t a, uint64_t b, uint64_t c)
{
    if (!k) return;
    uint32_t i = hm_hash(k);
    for (int n = 0; n < HM_N; n++, i = (i + 1) & (HM_N - 1))
        if (!t[i].k || t[i].k == k) { t[i].k = k; t[i].a = a; t[i].b = b; t[i].c = c; return; }
}
static HmEnt *hm_get(HmEnt *t, uint64_t k)
{
    if (!k) return NULL;
    uint32_t i = hm_hash(k);
    for (int n = 0; n < HM_N; n++, i = (i + 1) & (HM_N - 1)) { if (!t[i].k) return NULL; if (t[i].k == k) return &t[i]; }
    return NULL;
}
static void hm_del(HmEnt *t, uint64_t k)
{
    if (!k) return;
    uint32_t i = hm_hash(k); int n;
    for (n = 0; n < HM_N; n++, i = (i + 1) & (HM_N - 1)) { if (!t[i].k) return; if (t[i].k == k) break; }
    if (n == HM_N) return;
    /* the entries after it that belong further back move up */
    for (uint32_t j = i;;) {
        j = (j + 1) & (HM_N - 1);
        if (!t[j].k) break;
        uint32_t h = hm_hash(t[j].k);
        int move = j > i ? (h <= i || h > j) : (h <= i && h > j);
        if (move) { t[i] = t[j]; i = j; }
    }
    t[i].k = 0;
}
static PFN_vkMapMemory r2_vkMapMemory; static PFN_vkUnmapMemory r2_vkUnmapMemory; static PFN_vkFreeMemory r2_vkFreeMemory;
static PFN_vkAllocateMemory r2_vkAllocateMemory;
static VkResult VKAPI_CALL W_vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo *ai, const VkAllocationCallbacks *a, VkDeviceMemory *m)
{
    VkResult r = r2_vkAllocateMemory(d, ai, a, m);
    if (r == VK_SUCCESS && m && ai && dl_cs_ok) { EnterCriticalSection(&dl_cs); hm_put(hm_alloc, (uint64_t)(uintptr_t)*m, ai->allocationSize, 0, 0); LeaveCriticalSection(&dl_cs); }
    return r;
}
static PFN_vkBindBufferMemory r2_vkBindBufferMemory; static PFN_vkBindBufferMemory2 r2_vkBindBufferMemory2; static PFN_vkDestroyBuffer r2_vkDestroyBuffer;
static VkResult VKAPI_CALL W_vkMapMemory(VkDevice d, VkDeviceMemory m, VkDeviceSize off, VkDeviceSize size, VkMemoryMapFlags f, void **pp)
{
    VkResult r = r2_vkMapMemory(d, m, off, size, f, pp);
    if (r == VK_SUCCESS && pp && *pp && dl_cs_ok) {
        EnterCriticalSection(&dl_cs);
        /* the bytes mapped (the rest of the allocation when the whole is asked for; none known: nothing is read there) */
        HmEnt *al = hm_get(hm_alloc, (uint64_t)(uintptr_t)m);
        uint64_t n = size != VK_WHOLE_SIZE ? size : al && al->a > off ? al->a - off : 0;
        hm_put(hm_mem, (uint64_t)(uintptr_t)m, (uint64_t)(uintptr_t)*pp, off, n);
        LeaveCriticalSection(&dl_cs);
    }
    return r;
}
static void VKAPI_CALL W_vkUnmapMemory(VkDevice d, VkDeviceMemory m)
{
    if (dl_cs_ok) { EnterCriticalSection(&dl_cs); hm_del(hm_mem, (uint64_t)(uintptr_t)m); LeaveCriticalSection(&dl_cs); }
    r2_vkUnmapMemory(d, m);
}
static void VKAPI_CALL W_vkFreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a)
{
    if (dl_cs_ok) { EnterCriticalSection(&dl_cs); hm_del(hm_mem, (uint64_t)(uintptr_t)m); hm_del(hm_alloc, (uint64_t)(uintptr_t)m); LeaveCriticalSection(&dl_cs); }
    r2_vkFreeMemory(d, m, a);
}
static VkResult VKAPI_CALL W_vkBindBufferMemory(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize off)
{
    if (dl_cs_ok) { EnterCriticalSection(&dl_cs); hm_put(hm_buf, (uint64_t)(uintptr_t)b, (uint64_t)(uintptr_t)m, off, 0); LeaveCriticalSection(&dl_cs); }
    return r2_vkBindBufferMemory(d, b, m, off);
}
static VkResult VKAPI_CALL W_vkBindBufferMemory2(VkDevice d, uint32_t n, const VkBindBufferMemoryInfo *bi)
{
    if (dl_cs_ok) {
        EnterCriticalSection(&dl_cs);
        for (uint32_t i = 0; i < n; i++) hm_put(hm_buf, (uint64_t)(uintptr_t)bi[i].buffer, (uint64_t)(uintptr_t)bi[i].memory, bi[i].memoryOffset, 0);
        LeaveCriticalSection(&dl_cs);
    }
    return r2_vkBindBufferMemory2(d, n, bi);
}
static void VKAPI_CALL W_vkDestroyBuffer(VkDevice d, VkBuffer b, const VkAllocationCallbacks *a)
{
    if (dl_cs_ok) { EnterCriticalSection(&dl_cs); hm_del(hm_buf, (uint64_t)(uintptr_t)b); LeaveCriticalSection(&dl_cs); }
    r2_vkDestroyBuffer(d, b, a);
}
/* where the program sees a buffer's byte off, if that is in mapped memory, and how many bytes from there are mapped */
static const float *dl_buf_ptr_n(VkBuffer b, VkDeviceSize off, uint64_t *avail)
{
    *avail = 0;
    if (!dl_cs_ok || !b) return NULL;
    const float *res = NULL;
    EnterCriticalSection(&dl_cs);
    HmEnt *e = hm_get(hm_buf, (uint64_t)(uintptr_t)b);
    if (e) {
        HmEnt *m = hm_get(hm_mem, e->a);
        uint64_t at = e->b + off;
        if (m && at >= m->b && at < m->b + m->c && !((at - m->b) & 3)) {
            res = (const float *)((char *)(uintptr_t)m->a + (at - m->b));
            *avail = m->b + m->c - at;
        }
    }
    LeaveCriticalSection(&dl_cs);
    return res;
}
/* the same, when at least need bytes are there */
static const float *dl_buf_ptr(VkBuffer b, VkDeviceSize off, uint64_t need)
{
    uint64_t n;
    const float *p = dl_buf_ptr_n(b, off, &n);
    return p && n >= need ? p : NULL;
}
static void VKAPI_CALL W_vkCmdPushDescriptorSetKHR(VkCommandBuffer c, VkPipelineBindPoint bp, VkPipelineLayout l, uint32_t set, uint32_t n, const VkWriteDescriptorSet *w)
{
    if (drawlog_on && rec.target_win)
        for (uint32_t i = 0; i < n; i++) {
            const VkWriteDescriptorSet *x = &w[i];
            if (x->pBufferInfo && (x->descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || x->descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)) {
                VkDeviceSize range = x->pBufferInfo[0].range == VK_WHOLE_SIZE ? 64 : x->pBufferInfo[0].range;
                const float *f = dl_buf_ptr(x->pBufferInfo[0].buffer, x->pBufferInfo[0].offset, range < 256 ? range : 256);
                char t[900]; int k = 0;
                if (f) for (VkDeviceSize j = 0; j < range / 4 && j < 64 && k < 660; j++) {
                    uint32_t u; memcpy(&u, &f[j], 4);
                    if ((u & 0x7F800000u) == 0 && u) k += snprintf(t + k, sizeof t - k, " i%d", (int)u);
                    else k += snprintf(t + k, sizeof t - k, " %.4g", f[j]);
                }
                lg("  push descriptor binding %u type %d buffer offset %llu range %llu:%s", x->dstBinding, x->descriptorType,
                   (unsigned long long)x->pBufferInfo[0].offset, (unsigned long long)x->pBufferInfo[0].range, f ? t : " (not mapped)");
            } else lg("  push descriptor binding %u type %d", x->dstBinding, x->descriptorType);
        }
    if (rec.target_win)
        for (uint32_t i = 0; i < n; i++) {
            const VkWriteDescriptorSet *x = &w[i];
            if (!x->pBufferInfo || x->descriptorType != VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) continue;
            VkDeviceSize range = x->pBufferInfo[0].range;
            const float *f = x->dstBinding == 65 || x->dstBinding == 64 ? dl_buf_ptr(x->pBufferInfo[0].buffer, x->pBufferInfo[0].offset,
                                 x->dstBinding == 64 ? 8 : range < 192 ? range : 192) : NULL;
            if (x->dstBinding == 65) {
                /* a screen's draw: area (ints), screen, ..., and at the end the part of it shown (window) */
                rec.pc_valid = 0;
                rec.ubo_len = 0;
                if (f && (range == VK_WHOLE_SIZE || range >= 40)) { memcpy(rec.scr, f + 4, sizeof rec.scr); rec.scr_upright = f[8] != 0; }
                if (f && range != VK_WHOLE_SIZE && range >= 40 && range <= sizeof rec.ubo) {
                    memcpy(rec.ubo, f, (size_t)range); rec.ubo_len = range;
                    rec.ubo_bi = x->pBufferInfo[0]; rec.ubo_layout = l; rec.ubo_set = set;
                }
                if (f && (range == VK_WHOLE_SIZE || range >= 192)) {
                    memcpy(rec.pc_area, f, sizeof rec.pc_area);
                    /* the part shown is in the screen's own pixels, which the Resolution setting scales (words 4-6:
                       the screen's width and height there): in the 3DS's pixels, 240 high */
                    int sh; memcpy(&sh, f + 5, sizeof sh);
                    float k = sh > 0 ? 240.0f / sh : 1.0f;
                    for (int j = 0; j < 4; j++) rec.pc_src[j] = f[44 + j] * k;
                    rec.pc_valid = 1;
                }
            } else if (x->dstBinding == 64 && f && (range == VK_WHOLE_SIZE || range >= 8)) {
                rec.ui_size[0] = f[0]; rec.ui_size[1] = f[1];
                memset(rec.ui_block, 0, sizeof rec.ui_block);
                memcpy(rec.ui_block, f, 8);
                if (range != VK_WHOLE_SIZE && range >= 16 && dl_buf_ptr(x->pBufferInfo[0].buffer, x->pBufferInfo[0].offset, 16)) memcpy(rec.ui_block, f, 16);
            }
        }
    if (rec.target_win) {
        rec.last_b0_img = -1;
        for (uint32_t i = 0; i < n; i++)
            if (w[i].dstBinding == 0 && w[i].pImageInfo && w[i].descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
                rec.last_b0_view = w[i].pImageInfo[0].imageView;
                rec.last_b0_layout = w[i].pImageInfo[0].imageLayout;
                rec.last_b0_img = vk_view_img(rec.last_b0_view);
                rec.last_b0_sampler = w[i].pImageInfo[0].sampler; rec.b0_layout = l; rec.b0_set = set;
            }
    } else if (xy_legacy) {
        for (uint32_t i = 0; i < n; i++)
            if (w[i].dstBinding == 0 && w[i].pImageInfo && w[i].descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
                rec.off_b0_view = w[i].pImageInfo[0].imageView;
                rec.off_b0_layout = w[i].pImageInfo[0].imageLayout;
                rec.off_b0_img = vk_view_img(rec.off_b0_view);
            }
    }
    r_vkCmdPushDescriptorSetKHR(c, bp, l, set, n, w);
}
static void VKAPI_CALL W_vkCmdPushConstants(VkCommandBuffer c, VkPipelineLayout l, VkShaderStageFlags st, uint32_t off, uint32_t size, const void *v)
{
    if (drawlog_on && rec.target_win) {
        char b[600]; int k = 0;
        const float *f = (const float *)v;
        for (uint32_t i = 0; i < size / 4 && i < 32 && k < 560; i++) k += snprintf(b + k, sizeof b - k, " %.4g", f[i]);
        lg("  push constants off %u size %u stages %x:%s", off, size, st, b);
    }
    r_vkCmdPushConstants(c, l, st, off, size, v);
}
static struct { VkBuffer vb; VkDeviceSize vbo; VkBuffer ib; VkDeviceSize ibo; VkIndexType it; } dl_geo;
static void VKAPI_CALL W_vkCmdBindVertexBuffers(VkCommandBuffer c, uint32_t first, uint32_t n, const VkBuffer *b, const VkDeviceSize *o)
{
    if (first == 0 && n) { dl_geo.vb = b[0]; dl_geo.vbo = o[0]; }
    r_vkCmdBindVertexBuffers(c, first, n, b, o);
}
static void VKAPI_CALL W_vkCmdBindIndexBuffer(VkCommandBuffer c, VkBuffer b, VkDeviceSize o, VkIndexType t)
{
    dl_geo.ib = b; dl_geo.ibo = o; dl_geo.it = t;
    r_vkCmdBindIndexBuffer(c, b, o, t);
}
static void VKAPI_CALL W_vkCmdUpdateBuffer(VkCommandBuffer c, VkBuffer b, VkDeviceSize off, VkDeviceSize size, const void *v)
{
    if (drawlog_on && rec.target_win) {
        char t[600]; int k = 0; const float *f = (const float *)v;
        for (VkDeviceSize i = 0; i < size / 4 && i < 32 && k < 560; i++) k += snprintf(t + k, sizeof t - k, " %.4g", f[i]);
        lg("  update buffer off %llu size %llu:%s", (unsigned long long)off, (unsigned long long)size, t);
    }
    r_vkCmdUpdateBuffer(c, b, off, size, v);
}
static void VKAPI_CALL W_vkCmdBindDescriptorSets(VkCommandBuffer c, VkPipelineBindPoint bp, VkPipelineLayout l, uint32_t first, uint32_t n, const VkDescriptorSet *ds, uint32_t nd, const uint32_t *dyn)
{
    if (drawlog_on && rec.target_win) lg("  bind descriptor sets first %u n %u dynamic %u (%u)", first, n, nd, nd ? dyn[0] : 0);
    r_vkCmdBindDescriptorSets(c, bp, l, first, n, ds, nd, dyn);
}
static void VKAPI_CALL W_vkCmdBindPipeline(VkCommandBuffer c, VkPipelineBindPoint bp, VkPipeline p)
{
    if (bp == VK_PIPELINE_BIND_POINT_GRAPHICS) rec.pipe = p;
    r_vkCmdBindPipeline(c, bp, p);
}
/* one that comes back after being gone is held until it has come steadily: over a conversation the program draws the
   map and party box for a picture now and then, which blinks. Those of the walking-around screen are not drawn over
   the X menu at all (as uik_hold does on OpenGL) */
static int vhk_hold(const float *b)
{
    static struct { float at[4]; unsigned last; double ms; int runs, field; } seen[SEEN_N];
    int i = 0, oldest = 0;
    for (; i < SEEN_N; i++) {
        const float *o = seen[i].at;
        if (seen[i].runs && fabsf(o[0] - b[0]) < SEEN_OFF && fabsf(o[1] - b[1]) < SEEN_OFF &&
            fabsf(o[2] - b[2]) < SEEN_OFF && fabsf(o[3] - b[3]) < SEEN_OFF) break;
        if (seen[i].last < seen[oldest].last) oldest = i;
    }
    if (i == SEEN_N) { i = oldest; seen[i].runs = seen[i].field = 0; }
    memcpy(seen[i].at, b, sizeof seen[i].at);
    if (!seen[i].runs || !ovl_recent(seen[i].last, seen[i].ms)) seen[i].runs = 1;
    else if (frame != seen[i].last && seen[i].runs < 1000) seen[i].runs++;
    seen[i].last = frame; seen[i].ms = now_ms();
    if ((xm_hold || xn_since) && !ui_menu) {
        if (seen[i].field) return 1;
    } else if (!seen_bottom) seen[i].field = 1;
    return seen[i].runs < 4;
}
/* a draw of the program's UI on the window: one that keeps to a corner is copied (see vhk_end). 1 to hold it back */
static int vhk_take(uint32_t ic, uint32_t fi, int32_t vo)
{
    float w = rec.ui_size[0], h = rec.ui_size[1];
    VkViewport vp = rec.viewport;
    if (!(w > 0 && h > 0 && win_w > 0) || !rec.pipe || rec.last_b0_img < 0 || !ic || ic > VHK_I ||
        !(fabsf(vp.x) < 1 && fabsf(vp.width - win_w) < 2 && fabsf(fabsf(vp.height) - win_h) < 2)) return 0;
    uint64_t vn = 0, in_ = 0, isz = dl_geo.it == VK_INDEX_TYPE_UINT16 ? 2 : 4;
    const unsigned char *v = (const unsigned char *)dl_buf_ptr_n(dl_geo.vb, dl_geo.vbo, &vn);
    const void *ix = dl_buf_ptr_n(dl_geo.ib, dl_geo.ibo, &in_);
    if (!v || !ix || ((uint64_t)fi + ic) * isz > in_) return 0;
    float b[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
    int64_t lo = INT64_MAX, hi = -1;
    for (uint32_t i = 0; i < ic; i++) {
        uint32_t id = isz == 2 ? ((const uint16_t *)ix)[fi + i] : ((const uint32_t *)ix)[fi + i];
        int64_t at = (int64_t)id + vo;
        if (at < 0 || (uint64_t)at * 20 + 20 > vn) return 0;
        float p[2];
        memcpy(p, v + at * 20, sizeof p);
        b[0] = p[0] < b[0] ? p[0] : b[0]; b[1] = p[1] < b[1] ? p[1] : b[1];
        b[2] = p[0] > b[2] ? p[0] : b[2]; b[3] = p[1] > b[3] ? p[1] : b[3];
        lo = at < lo ? at : lo; hi = at > hi ? at : hi;
    }
    if (b[2] - b[0] > 0.97f * w && b[3] - b[1] > 0.97f * h) { vhk_cover = 1; return 0; }
    int q = uik_corner(b, w, h);
    if (q < 0) return 0;
    if (vhk_hold(b)) return 1;
    VhkList *L = &vhk_now[q];
    if (L->n == VHK_N || hi - lo >= VHK_V - L->nv || (int)ic > VHK_I - L->ni) { L->bad = 1; return 0; }
    VhkDraw *d = &L->d[L->n++];
    d->pipe = rec.pipe; d->layout = rec.b0_layout; d->set = rec.b0_set;
    d->view = rec.last_b0_view; d->samp = rec.last_b0_sampler; d->il = rec.last_b0_layout;
    d->vp = rec.viewport; d->sc = rec.scissor;
    memcpy(d->ui, rec.ui_block, sizeof d->ui);
    d->at[0] = b[0] * win_w / w; d->at[1] = b[1] * win_h / h; d->at[2] = b[2] * win_w / w; d->at[3] = b[3] * win_h / h;
    d->kx = (int)(b[0] / 8); d->ky = (int)(b[1] / 8);
    d->clock = b[1] >= 0.91f * h && b[2] <= 0.15f * w;
    d->vat = L->nv; d->vn = (int)(hi - lo) + 1;
    memcpy(L->v + d->vat * 20, v + lo * 20, (size_t)d->vn * 20); L->nv += d->vn;
    d->iat = L->ni; d->in = (int)ic;
    for (uint32_t i = 0; i < ic; i++) {
        uint32_t id = isz == 2 ? ((const uint16_t *)ix)[fi + i] : ((const uint32_t *)ix)[fi + i];
        L->i[L->ni++] = (uint32_t)((int64_t)id + vo - lo);
    }
    return 0;
}
static void VKAPI_CALL W_vkCmdDrawIndexed(VkCommandBuffer c, uint32_t ic, uint32_t inst, uint32_t fi, int32_t vo, uint32_t finst)
{
    if ((xm_hold || ui_watch || (ps_seen && frame - ps_seen <= 4) || hw_at_clock()) && rec.target_win && rec.ui_size[0] > 0 && rec.ui_size[1] > 0 && ic && ic <= 65536) {
        /* the program's UI: its vertices (x, y, u, v and a colour, 20 bytes each), named by the indices */
        uint64_t vn = 0, in_ = 0;
        const float *v = dl_buf_ptr_n(dl_geo.vb, dl_geo.vbo, &vn);
        const char *ix = (const char *)dl_buf_ptr_n(dl_geo.ib, dl_geo.ibo, &in_);
        uint64_t isz = dl_geo.it == VK_INDEX_TYPE_UINT16 ? 2 : 4;
        if (v && ix && ((uint64_t)fi + ic) * isz <= in_) {
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            int bad = 0;
            for (uint32_t i = 0; i < ic && !bad; i++) {
                uint32_t id = isz == 2 ? ((const uint16_t *)ix)[fi + i] : ((const uint32_t *)ix)[fi + i];
                int64_t at = (int64_t)id + vo;
                if (at < 0 || (uint64_t)at * 20 + 8 > vn) { bad = 1; break; }
                const float *p = v + (size_t)at * 5;
                if (p[0] < x0) x0 = p[0];
                if (p[0] > x1) x1 = p[0];
                if (p[1] < y0) y0 = p[1];
                if (p[1] > y1) y1 = p[1];
            }
            if (!bad) {
            /* (the UI over the whole window: its own pixels from the window's top left) */
            VkViewport vp_ = rec.viewport;
            float kx = win_w / rec.ui_size[0], ky = win_h / rec.ui_size[1];
            if (fabsf(vp_.x) < 1 && fabsf(vp_.width - win_w) < 2 && fabsf(fabsf(vp_.height) - win_h) < 2) {
                if (saw_ui(x0 * kx, y0 * ky, x1 * kx, y1 * ky)) return;
                if (xm_hold && xm_in_zone(x0 * kx, y0 * ky, x1 * kx, y1 * ky)) return;
            }
            }
        }
    }
    if (xy_legacy && !fix_off && rec.target_win && vhk_take(ic, fi, vo)) return;
    drawlog("indexed", ic, fi);
    if (drawlog_on && rec.target_win) {
        uint64_t vn = 0, in_ = 0, isz = dl_geo.it == VK_INDEX_TYPE_UINT16 ? 2 : 4;
        const float *v = dl_buf_ptr_n(dl_geo.vb, dl_geo.vbo, &vn);
        const char *ix = (const char *)dl_buf_ptr_n(dl_geo.ib, dl_geo.ibo, &in_);
        lg("    vertex offset %d, index type %d, vertex buffer %s, index buffer %s", vo, dl_geo.it, v ? "mapped" : "not mapped", ix ? "mapped" : "not mapped");
        if (v && ix) {
            char t[900]; int k = 0;
            /* the first 6 indices, and the vertices they name: x, y, u, v and a colour (20 bytes) */
            for (uint32_t i = 0; i < 6 && i < ic && k < 800 && ((uint64_t)fi + i + 1) * isz <= in_; i++) {
                uint32_t id = isz == 2 ? ((const uint16_t *)ix)[fi + i] : ((const uint32_t *)ix)[fi + i];
                int64_t at = (int64_t)id + vo;
                if (at < 0 || (uint64_t)at * 20 + 20 > vn) break;
                const float *p = v + (size_t)at * 5;
                k += snprintf(t + k, sizeof t - k, " [%lld: %.1f %.1f %.3f %.3f %08x]", (long long)at, p[0], p[1], p[2], p[3], *(const uint32_t *)&p[4]);
            }
            lg("    %s", t);
        }
    }
    r_vkCmdDrawIndexed(c, ic, inst, fi, vo, finst);
}
static void VKAPI_CALL W_vkCmdSetViewport(VkCommandBuffer c, uint32_t f, uint32_t n, const VkViewport *v) { if (n) rec.viewport = v[0]; r_vkCmdSetViewport(c, f, n, v); }
static void VKAPI_CALL W_vkCmdSetScissor(VkCommandBuffer c, uint32_t f, uint32_t n, const VkRect2D *r) { if (n) rec.scissor = r[0]; r_vkCmdSetScissor(c, f, n, r); }
/* a rectangle of the window's picture filled with a colour */
static void vk_fill(VkCommandBuffer c, const VkRect2D *r, const float *col)
{
    if (!r_vkCmdClearAttachments) return;
    VkClearAttachment a = { VK_IMAGE_ASPECT_COLOR_BIT, 0, { { { col[0], col[1], col[2], 1 } } } };
    VkClearRect cr = { *r, 0, 1 };
    if (vk_srgb)
        for (int i = 0; i < 3; i++) a.clearValue.color.float32[i] = powf((col[i] + 0.055f) / 1.055f, 2.4f);
    r_vkCmdClearAttachments(c, 1, &a, 1, &cr);
}
/* the party screen's background from its background point, as gl_draw_bg does: 0 if the block is not to hand */
static int vk_draw_bg(VkCommandBuffer c, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi)
{
    int sh;
    if (!vk_ready || rec.ubo_len != sizeof rec.ubo) return 0;
    unsigned slot = v_ubo_next++ % V_UBO_SLOTS;
    unsigned char *m = v_ubo_map + slot * v_ubo_stride;
    memcpy(m, rec.ubo, sizeof rec.ubo);
    memcpy(&sh, rec.ubo + 5, sizeof sh);
    float at[2] = { PS_BG_X * sh / 240.0f, PS_BG_Y * sh / 240.0f };
    memcpy(m + 44 * 4, at, sizeof at);
    VkDescriptorBufferInfo bi = { v_ubo, slot * v_ubo_stride, sizeof rec.ubo };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstBinding = 65; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; w.pBufferInfo = &bi;
    r_vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, rec.ubo_layout, rec.ubo_set, 1, &w);
    r_vkCmdDraw(c, vc, ic, fv, fi);
    w.pBufferInfo = &rec.ubo_bi;
    r_vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, rec.ubo_layout, rec.ubo_set, 1, &w);
    return 1;
}
static void VKAPI_CALL W_vkCmdDraw(VkCommandBuffer c, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi)
{
    drawlog("plain", vc, fv);
    /* (X and Y Legacy: the program saves its newest picture away, turned upright, before it shows an in-between one) */
    if (game_on && xy_legacy && !rec.target_win && vc == 3 && rec.off_b0_img >= 0) {
        VkExtent3D e = vk_imgs[rec.off_b0_img].ext;
        if (e.width >= 200 && e.height && (float)e.width / e.height > 0.25f && (float)e.width / e.height < 0.61f
            && rec.att_w == (int)e.height && rec.att_h == (int)e.width) {
            hw_vk_view = rec.off_b0_view; hw_vk_layout = rec.off_b0_layout; hw_vk_img = rec.off_b0_img; hw_vk_frame = frame;
        }
    }
    if (game_on && rec.target_win && vc == 3 && rec.last_b0_img >= 0) {
        VkExtent3D e = vk_imgs[rec.last_b0_img].ext;
        /* the bottom screen: stored turned, 240 wide and 320 tall (times the resolution) */
        if (e.height && fabsf((float)e.width / e.height - 0.75f) < 0.01f && e.width >= 200) {
            vk_bottom_view = rec.last_b0_view; vk_bottom_layout = rec.last_b0_layout; vk_bottom_img = rec.last_b0_img;
            bot_res = e.width / 240.0f;
            VkViewport v = rec.viewport;
            VkRect2D r = rec.scissor;
            int cut = (float)r.extent.width < v.width - 2 || (float)r.extent.height < v.height - 2;
            /* (in frames without the X menu's layout, the touch screen over the whole window: left out, as on OpenGL) */
            if (xy_legacy && bar_drawn == frame && rec.ubo_len >= 40 && rec.ubo_len < 192 && v.width >= win_w - 2 && v.height >= win_h - 2) return;
            /* the part shown, when the pushed rectangles are this draw's */
            const float *part = NULL;
            if (rec.pc_valid && rec.pc_area[0] == (int)lrintf(v.x) && rec.pc_area[2] == (int)lrintf(v.width) && rec.pc_area[3] == (int)lrintf(v.height)
                && rec.pc_src[2] > 0.5f && rec.pc_src[3] > 0.5f) part = rec.pc_src;
            saw_bottom(v.x, win_h - (v.y + v.height), v.width, v.height, cut, part);
            if (box_on && ui_box) return;
            if (xy_legacy && !fix_off && !ui_menu && rb_ok && xy_whole(part) && (v.width < win_w - 2 || v.height < win_h - 2) && rb_black()) return;
            if (xy_legacy && !fix_off && !ui_menu && rb_ok && xy_whole(part) && (v.width < win_w - 2 || v.height < win_h - 2) && rb_backing(0)) { box_blank = frame; return; }
            if (xy_stale()) {
                if (xy_stale_fill(part)) vk_fill(c, &rec.scissor, XY_BLACK);
                return;
            }
            if (part && ((xm_hold && menu_piece_of(part) >= 0) || xy_early(part))) return;
            if (xy_whole(part) && xy_doubled()) return;
            const float *bg = xy_legacy && part ? bg_held(part) : NULL;
            if (bg) {
                if (!(bg == PARTY_BG && ps_bg_point() && vk_draw_bg(c, vc, ic, fv, fi))) vk_fill(c, &rec.scissor, bg);
                return;
            }
            if (xy_legacy && part && col_held(part)) return;
        } else if (e.height && (float)e.width / e.height > 0.25f && (float)e.width / e.height < 0.61f && e.width >= 200) {
            /* the top screen: stored turned, 240 wide and 400 tall, or more (428 for 16:9, more with "Fill screen") */
            VkViewport v = rec.viewport;
            fg_view = rec.last_b0_view; fg_layout = rec.last_b0_layout; fg_upright = rec.scr_upright; fg_frame = frame;
            memcpy(fg_screen, rec.scr, sizeof fg_screen);
            if (((ps_whole && !ps_wide) || ps_lag) && rec.pc_valid && rec.pc_area[0] == (int)lrintf(v.x) && rec.pc_area[2] == (int)lrintf(v.width)
                && rec.pc_area[3] == (int)lrintf(v.height) && own_box(rec.pc_src, v.width, v.height)) return;
            saw_top(v.x, win_h - (v.y + v.height), v.width, v.height);
            if (xy_legacy && vk_bar_top(c, vc, ic, fv, fi)) return;
            if (hw_vk_halfway() && rec.ubo_len >= 40) {
                int area[4];
                memcpy(area, rec.ubo, sizeof area);
                r_vkCmdDraw(c, vc, ic, fv, fi);
                hw_vk_paste(c, vc, ic, fv, fi, area);
                return;
            }
        }
    }
    r_vkCmdDraw(c, vc, ic, fv, fi);
}
static void VKAPI_CALL W_vkCmdClearAttachments(VkCommandBuffer c, uint32_t n, const VkClearAttachment *a, uint32_t nr, const VkClearRect *r)
{
    /* the little square the program marks a touch with, on the box */
    if (game_on && rec.target_win && (ui_on || (xy_closed && frame - xy_closed < 40) || (box_blank && frame - box_blank < 2)) && nr == 1 && r->rect.extent.width <= 16 && r->rect.extent.height <= 16) return;
    r_vkCmdClearAttachments(c, n, a, nr, r);
}
static void VKAPI_CALL W_vkCmdBlitImage(VkCommandBuffer c, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n, const VkImageBlit *r, VkFilter f)
{
    if (game_on && vk_is_swap(d) && vk_img_find(s) >= 0) {
        static int told;
        if (!told++) lg("Vulkan: the window's picture goes to the screen by a blit, %d,%d-%d,%d to %d,%d-%d,%d, layout %d",
                        r->srcOffsets[0].x, r->srcOffsets[0].y, r->srcOffsets[1].x, r->srcOffsets[1].y,
                        r->dstOffsets[0].x, r->dstOffsets[0].y, r->dstOffsets[1].x, r->dstOffsets[1].y, sl);
        v_flip = (r->srcOffsets[1].y - r->srcOffsets[0].y) * (r->dstOffsets[1].y - r->dstOffsets[0].y) < 0;
        vk_frame_end(c, s, sl);
    }
    r_vkCmdBlitImage(c, s, sl, d, dl, n, r, f);
}
/* our read-back went into a command buffer of the program's: once that is sent, a fence of ours after it on the same queue */
static void rb_sent(VkQueue q)
{
    int slot = v_rbqueued;
    if (slot >= 0 && r_vkQueueSubmit(q, 0, NULL, v_rbfence[slot]) == VK_SUCCESS) v_rbbusy[slot] = 1;
    v_rbqueued = -1;
    if (v_probequeued && r_vkQueueSubmit(q, 0, NULL, v_probefence) == VK_SUCCESS) v_probebusy = 1;
    v_probequeued = 0;
    if (v_hwqueued && r_vkQueueSubmit(q, 0, NULL, v_hwfence) == VK_SUCCESS) v_hwbusy = 1;
    v_hwqueued = 0;
}
static int rb_ours(VkCommandBuffer cb) { return (v_rbqueued >= 0 && cb == v_rbcb) || (v_probequeued && cb == v_probecb) || (v_hwqueued && cb == v_hwcb); }
static VkResult VKAPI_CALL W_vkQueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *si, VkFence fence)
{
    VkResult r = r_vkQueueSubmit(q, n, si, fence);
    if ((v_rbqueued >= 0 || v_probequeued || v_hwqueued) && r == VK_SUCCESS)
        for (uint32_t i = 0; i < n; i++) for (uint32_t j = 0; j < si[i].commandBufferCount; j++)
            if (rb_ours(si[i].pCommandBuffers[j])) { rb_sent(q); return r; }
    return r;
}
static PFN_vkQueueSubmit2 r_vkQueueSubmit2;
static VkResult VKAPI_CALL W_vkQueueSubmit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *si, VkFence fence)
{
    VkResult r = r_vkQueueSubmit2(q, n, si, fence);
    if ((v_rbqueued >= 0 || v_probequeued || v_hwqueued) && r == VK_SUCCESS)
        for (uint32_t i = 0; i < n; i++) for (uint32_t j = 0; j < si[i].commandBufferInfoCount; j++)
            if (rb_ours(si[i].pCommandBufferInfos[j].commandBuffer)) { rb_sent(q); return r; }
    return r;
}
static VkResult VKAPI_CALL W_vkQueuePresentKHR(VkQueue q, const VkPresentInfoKHR *pi)
{
    if (v_rbqueued >= 0 || v_probequeued || v_hwqueued) rb_sent(q);   /* (sent some other way: the present queue, as a last resort) */
    if (drawlog_on) { drawlog_on = 0; lg("(draw log ends)"); }
    pc_n = 0;
    memset(clk, 0, sizeof clk);
    ui_menu = 0;
    if (debug_on && file_here("usumfix_drawlog.txt")) { remove(path_here("usumfix_drawlog.txt")); drawlog_on = 1; lg("draw log, frame %u:", frame + 1); }
    frame++;
    box_on = 0; seen_bottom = 0; box_n = 0; top_seen = 0;
    for (int i = 0; i < 4; i++) vhk_now[i].n = vhk_now[i].nv = vhk_now[i].ni = vhk_now[i].bad = 0;
    vhk_cover = 0;
    return r_vkQueuePresentKHR(q, pi);
}

#define VW(n) if (!strcmp(name, #n)) { if (!r_##n) r_##n = (PFN_##n)real; return (PFN_vkVoidFunction)W_##n; }
static PFN_vkVoidFunction vk_wrap(const char *name, PFN_vkVoidFunction real)
{
    if (!real || !game_on) return real;
    VW(vkCreateDevice) VW(vkCreateImage) VW(vkCreateImageView) VW(vkCreateSwapchainKHR) VW(vkGetSwapchainImagesKHR)
    VW(vkCmdBeginRendering) VW(vkCmdEndRendering) VW(vkCmdPushDescriptorSetKHR) VW(vkCmdSetViewport) VW(vkCmdSetScissor) VW(vkCmdDraw)
    VW(vkCmdClearAttachments) VW(vkCmdBlitImage) VW(vkQueueSubmit) VW(vkQueuePresentKHR) VW(vkCmdDrawIndexed) VW(vkCmdPushConstants)
    VW(vkCmdUpdateBuffer) VW(vkCmdBindDescriptorSets) VW(vkCmdBindVertexBuffers) VW(vkCmdBindIndexBuffer)
    VW(vkCmdBindPipeline) VW(vkDestroyImageView) VW(vkDestroyImage) VW(vkDestroyPipeline)
#define VW2(n) if (!strcmp(name, #n)) { if (!r2_##n) r2_##n = (PFN_##n)real; return (PFN_vkVoidFunction)W_##n; }
    VW2(vkAllocateMemory) VW2(vkMapMemory) VW2(vkUnmapMemory) VW2(vkFreeMemory) VW2(vkBindBufferMemory) VW2(vkBindBufferMemory2) VW2(vkDestroyBuffer)
    if (!strcmp(name, "vkBindBufferMemory2KHR")) { if (!r2_vkBindBufferMemory2) r2_vkBindBufferMemory2 = (PFN_vkBindBufferMemory2)real; return (PFN_vkVoidFunction)W_vkBindBufferMemory2; }
#undef VW2
    VW(vkQueueSubmit2)
    if (!strcmp(name, "vkQueueSubmit2KHR")) { if (!r_vkQueueSubmit2) r_vkQueueSubmit2 = (PFN_vkQueueSubmit2)real; return (PFN_vkVoidFunction)W_vkQueueSubmit2; }
    if (!strcmp(name, "vkCmdBeginRenderingKHR")) { if (!r_vkCmdBeginRendering) r_vkCmdBeginRendering = (PFN_vkCmdBeginRendering)real; return (PFN_vkVoidFunction)W_vkCmdBeginRendering; }
    if (!strcmp(name, "vkCmdEndRenderingKHR")) { if (!r_vkCmdEndRendering) r_vkCmdEndRendering = (PFN_vkCmdEndRendering)real; return (PFN_vkVoidFunction)W_vkCmdEndRendering; }
    return real;
}
static PFN_vkVoidFunction VKAPI_CALL my_GDPA(VkDevice d, const char *name) { return vk_wrap(name, r_GDPA(d, name)); }
static PFN_vkVoidFunction VKAPI_CALL my_GIPA(VkInstance i, const char *name)
{
    if (!strcmp(name, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)my_GIPA;
    PFN_vkVoidFunction f = r_GIPA(i, name);
    if (i) vk_inst = i;
    if (!strcmp(name, "vkGetDeviceProcAddr")) { if (f) r_GDPA = (PFN_vkGetDeviceProcAddr)f; return f ? (PFN_vkVoidFunction)my_GDPA : f; }
    return vk_wrap(name, f);
}

/* ========================================================== GetProcAddress */
#ifdef _WIN32
static FARPROC WINAPI my_GetProcAddress(HMODULE m, LPCSTR n)
{
    FARPROC f = real_GPA(m, n);
    if (!f || (ULONG_PTR)n <= 0xFFFF || !game_on) return f;
    if (!strcmp(n, "vkGetInstanceProcAddr")) {
        r_GIPA = (PFN_vkGetInstanceProcAddr)f;
        lg("Vulkan: vkGetInstanceProcAddr wrapped");
        return (FARPROC)my_GIPA;
    }
    if (n[0] == 'g' && n[1] == 'l') return (FARPROC)gl_wrap_proc(n, (void *)f);
    return f;
}
#else
/* Linux: the program's dlsym stands in for GetProcAddress. The program's own imports pointed at ours: dlsym and
 * SDL_PollEvent, in the slots of its global offset table that the dynamic linker filled with them (found from its
 * relocations), as the Windows build does with the program's import table. Only the program's: every library's own
 * calls go where they always went, so hooks of others in LD_PRELOAD, such as Steam's overlay (whose
 * dlsym(RTLD_NEXT, ...) looks past whoever calls dlsym), are left as they were. */
static uintptr_t exe_base;              /* the program's load address, its dynamic section, and the part made read-only */
static const ElfW(Dyn) *exe_dyn;        /* after relocation (RELRO) */
static uintptr_t exe_relro_lo, exe_relro_hi;
static int exe_seg(struct dl_phdr_info *i, size_t sz, void *d)
{
    (void)sz; (void)d;
    exe_base = i->dlpi_addr;
    for (int k = 0; k < i->dlpi_phnum; k++) {
        const ElfW(Phdr) *ph = &i->dlpi_phdr[k];
        if (ph->p_type == PT_DYNAMIC) exe_dyn = (const ElfW(Dyn) *)(i->dlpi_addr + ph->p_vaddr);
        if (ph->p_type == PT_GNU_RELRO) { exe_relro_lo = i->dlpi_addr + ph->p_vaddr; exe_relro_hi = exe_relro_lo + ph->p_memsz; }
    }
    return 1;   /* (the first object is the main executable) */
}
#if defined(__x86_64__)
#define GOT_SLOT(t) ((t) == R_X86_64_JUMP_SLOT || (t) == R_X86_64_GLOB_DAT || (t) == R_X86_64_64)
#elif defined(__aarch64__)
#define GOT_SLOT(t) ((t) == R_AARCH64_JUMP_SLOT || (t) == R_AARCH64_GLOB_DAT || (t) == R_AARCH64_ABS64)
#else
#define GOT_SLOT(t) 0
#endif
/* the slots of the program's imports of `name` set to `ours`: how many */
static int got_hook(const char *name, void *ours)
{
    const ElfW(Sym) *sym = NULL;
    const char *str = NULL;
    const ElfW(Rela) *rel[2] = { NULL, NULL };
    size_t rel_n[2] = { 0, 0 };
    if (!exe_dyn) return 0;
    /* (glibc has relocated the dynamic section's addresses in place; a loader that did not leaves them offsets) */
#define DPTR(v) ((uintptr_t)(v) < exe_base ? exe_base + (uintptr_t)(v) : (uintptr_t)(v))
    for (const ElfW(Dyn) *d = exe_dyn; d->d_tag != DT_NULL; d++)
        switch (d->d_tag) {
        case DT_SYMTAB: sym = (const ElfW(Sym) *)DPTR(d->d_un.d_ptr); break;
        case DT_STRTAB: str = (const char *)DPTR(d->d_un.d_ptr); break;
        case DT_JMPREL: rel[0] = (const ElfW(Rela) *)DPTR(d->d_un.d_ptr); break;
        case DT_PLTRELSZ: rel_n[0] = d->d_un.d_val / sizeof(ElfW(Rela)); break;
        case DT_RELA: rel[1] = (const ElfW(Rela) *)DPTR(d->d_un.d_ptr); break;
        case DT_RELASZ: rel_n[1] = d->d_un.d_val / sizeof(ElfW(Rela)); break;
        }
#undef DPTR
    if (!sym || !str) return 0;
    long page = sysconf(_SC_PAGESIZE);
    int n = 0;
    for (int t = 0; t < 2; t++)
        for (size_t k = 0; rel[t] && k < rel_n[t]; k++) {
            const ElfW(Rela) *r = &rel[t][k];
            if (!GOT_SLOT(ELF64_R_TYPE(r->r_info)) || !ELF64_R_SYM(r->r_info) || r->r_addend) continue;
            if (strcmp(str + sym[ELF64_R_SYM(r->r_info)].st_name, name)) continue;
            void **slot = (void **)(exe_base + r->r_offset);
            uintptr_t pg = (uintptr_t)slot & ~(uintptr_t)(page - 1);
            if (mprotect((void *)pg, (size_t)page, PROT_READ | PROT_WRITE)) continue;
            *slot = ours;
            if ((uintptr_t)slot >= exe_relro_lo && (uintptr_t)slot < exe_relro_hi) mprotect((void *)pg, (size_t)page, PROT_READ);
            n++;
        }
    return n;
}
/* the program's dlsym: OpenGL ES's and Vulkan's ways in watched, the rest as it was */
static void *my_dlsym(void *h, const char *n)
{
    void *f = dlsym(h, n);
    if (!f || !n || !game_on) return f;
    if (!strcmp(n, "vkGetInstanceProcAddr")) {
        r_GIPA = (PFN_vkGetInstanceProcAddr)f;
        lg("Vulkan: vkGetInstanceProcAddr wrapped");
        return (void *)my_GIPA;
    }
    if (!strcmp(n, "eglGetProcAddress")) { real_egpa = (void *(*)(const char *))f; lg("OpenGL ES: eglGetProcAddress wrapped"); return (void *)my_egpa; }
    if (!strcmp(n, "eglSwapBuffers")) { real_eglSwap = (unsigned (*)(void *, void *))f; lg("OpenGL ES: eglSwapBuffers wrapped"); return (void *)my_eglSwapBuffers; }
    if (n[0] == 'g' && n[1] == 'l') { gl_lib = h; return gl_wrap_proc(n, f); }
    return f;
}
#endif

/* =================================================================== input */
typedef int (*PollEvent_t)(void *);
typedef void *(*GetWindowFromID_t)(uint32_t);
typedef void (*GetWindowSize_t)(void *, int *, int *);
static PollEvent_t real_PollEvent;
static GetWindowFromID_t real_GetWindowFromID;
static GetWindowSize_t real_GetWindowSize;
static int press_hit = -1;
static float press_to[2];
static int swallowing;
/* the party-opened Bag's list: a press on it is a tap if it lets go where it went down, or else a drag, which moves
   the game's cursor a row for every row's height dragged (the positions are the bottom screen's) */
static int drag_on, drag_moved, drag_rows;
static float drag_x, drag_y;
static void press_keys(float bx, float by)
{
    int which = 0, what = press_what(bx, by, &which);
    if (what != T_NONE && tg_kind == T_NONE && !tg_key) { scroll_want = 0; tg_kind = what; tg_want = which; tg_new = 1; tg_pressed = frame; }
    lg("press on the bottom screen's %.0f,%.0f: kind %d, %d", bx, by, what, which);
}
static int in_rect(const float *r, float x, float y) { return x >= r[0] && y >= r[1] && x < r[0] + r[2] && y < r[1] + r[3]; }
/* a point of the move list's box, as a point of the window where the program's own pieces show it */
static void forget_at(float ox, float oy, float *x, float *y)
{
    float bx = (ox - fg_pub.box[0]) / fg_pub.box[2] * 320, by = (oy - fg_pub.box[1]) / fg_pub.box[3] * 240;
    bx = bx < 0.5f ? 0.5f : bx > 319.5f ? 319.5f : bx;
    by = by < 0.5f ? 0.5f : by > 239.5f ? 239.5f : by;
    for (int i = 0; i < fg_pub.n; i++) {
        const float *s = fg_pub.pc[i].src, *d = fg_pub.pc[i].dst;
        if (bx < s[0] || by < s[1] || bx >= s[0] + s[2] || by >= s[1] + s[3]) continue;
        *x = d[0] + (bx - s[0]) / s[2] * d[2]; *y = d[1] + (by - s[1]) / s[3] * d[3];
        return;
    }
}
/* where (x, y), in picture pixels, should go: 1 moved, 2 dropped, 0 left */
static int remap(float *x, float *y, int is_down, int is_up)
{
    int res = 0;
    float ox = *x, oy = *y;
    EnterCriticalSection(&lay_cs);
    ptr_x = ox; ptr_y = oy;
    if (is_down) swallowing = drag_on = pk_keys = 0;    /* (a touch: the cursor on a Pokemon's screens is the game's) */
    for (int k = 0; is_down && k < ml_pub.n; k++)
        if (in_rect(ml_pub.r[k], ox, oy)) {   /* a listed field move: chosen with the keys (party_layout) */
            if (tg_kind == T_NONE && !tg_key) { tg_kind = T_MOVE; tg_want = k; tg_new = 1; tg_pressed = frame; lg("field move %d pressed at %.0f,%.0f", k, ox, oy); }
            swallowing = 1;
            break;
        }
    if (press_hit >= 0 && !is_down) { *x = press_to[0]; *y = press_to[1]; res = 1; }
    else if (fg_pub.on && (is_down || fg_down)) {   /* the move to forget, in our box (forget_draw): a press on it
                                                       goes where the program's pieces show that point, elsewhere nowhere */
        if (is_down) fg_down = in_rect(fg_pub.box, ox, oy);
        if (fg_down) { forget_at(ox, oy, x, y); res = 1; }
        else { swallowing = 1; res = 2; }
        if (is_up) fg_down = 0;
    }
    else if (xy_legacy && swallowing && !is_down && !drag_on && lay_pub.active) res = 2;
    else if (lay_pub.active) {
        /* the topmost piece under the press, and the bottom-screen point it shows there */
        int h = -1; float sx = 0, sy = 0;
        for (int i = lay_pub.nhit - 1; i >= 0 && h < 0; i--) {
            const Hit *t = &lay_pub.hit[i];
            if (t->dst[2] <= 0 || t->dst[3] <= 0) continue;
            float px = t->src[0] + (*x - t->dst[0]) / t->dst[2] * (t->src[2] - t->src[0]);
            float py = t->src[1] + (*y - t->dst[1]) / t->dst[3] * (t->src[3] - t->src[1]);
            if (poly_has(&t->poly, px, py, t->grow)) {
                h = i;
                /* kept on the piece, and inside the bottom screen */
                sx = px < t->src[0] + 1 ? t->src[0] + 1 : px > t->src[2] - 1 ? t->src[2] - 1 : px;
                sy = py < t->src[1] + 1 ? t->src[1] + 1 : py > t->src[3] - 1 ? t->src[3] - 1 : py;
                if (t->fx >= 0) { sx = t->fx; sy = t->fy; }
            }
        }
        const Hit *t = h >= 0 ? &lay_pub.hit[h] : NULL;
        if (t && (t->act == HIT_BACK || t->act == HIT_DROP)) {   /* the X menu panel's X, and its bare parts */
            if (is_down) {
                press_hit = -1;
                swallowing = 1;
                if (t->act == HIT_BACK && tg_kind == T_NONE && !tg_key) { tg_kind = T_KEY; tg_want = SC_B; tg_new = 1; tg_pressed = frame; lg("the X pressed: B"); }
            }
            res = 2;
            h = -2;
        } else if (t && t->act == HIT_WIN) {                        /* one of the program's own pieces */
            *x = t->fx; *y = t->fy;
            res = 1;
            if (is_down) { press_hit = h; press_to[0] = *x; press_to[1] = *y; }
            h = -2;
        }
        if (is_down && h != -2) press_hit = h;
        if (h >= 0) {
            *x = lay_pub.box[0] + sx / 320.0f * lay_pub.box[2];
            *y = lay_pub.box[1] + sy / 240.0f * lay_pub.box[3];
            res = 1;
            if (is_down) lg("  piece %d, bottom screen %.0f,%.0f, box %.0f,%.0f %.0fx%.0f", h, sx, sy, lay_pub.box[0], lay_pub.box[1], lay_pub.box[2], lay_pub.box[3]);
            if (is_down) { press_to[0] = *x; press_to[1] = *y; }
        } else if (h == -1 && (is_down || swallowing)) {
            if (in_rect(lay_pub.box, *x, *y)) res = 2;   /* the held-back box: not a touch */
            if (swallowing) res = 2;
            if (is_down && res == 2) swallowing = 1;
        }
    } else if (is_down && cl_pub.on && !swallowing) {   /* carried out with the keys (drive), never passed on */
        float bx = (ox - cl_pub.r[0]) / cl_pub.r[2] * 320, by = (oy - cl_pub.r[1]) / cl_pub.r[3] * 240;
        if (cl_pub.wide) {       /* (a popup drawn full width: its buttons are at the right end) */
            float end = 320 - (cl_pub.right - ox) / cl_pub.r[2] * 320;
            bx = end >= 220 ? end : bx > 219 ? 219 : bx;
        }
        if (cl_pub.bag && !cl_pub.btns && bx >= 163 && bx < 320 && by >= 15 && by < 212) {
            drag_on = 1; drag_moved = drag_rows = 0; drag_x = bx; drag_y = by;   /* told apart when it lets go */
        } else press_keys(bx, by);
        swallowing = 1;
        res = 2;
    } else if (swallowing) {
        res = 2;
        if (drag_on && cl_pub.bag) {
            float by = (oy - cl_pub.r[1]) / cl_pub.r[3] * 240;
            float up = (drag_y - by) / 30;            /* dragged up: further down the list */
            int rows = (int)(up + (up > 0 ? 0.3f : -0.3f));
            if (rows != drag_rows) { scroll_want += rows - drag_rows; drag_rows = rows; }
            if (fabsf(by - drag_y) > 9) drag_moved = 1;
            if (is_up && !drag_moved) press_keys(drag_x, drag_y);
        }
    }
    if (is_up) { press_hit = -1; swallowing = drag_on = 0; }
    LeaveCriticalSection(&lay_cs);
    if ((is_down || is_up) && (res || lay_pub.active))
        lg("%s at %.0f,%.0f -> %s %.0f,%.0f", is_down ? "press" : "release", ox, oy, res == 2 ? "dropped" : res ? "moved to" : "kept", *x, *y);
    return res;
}
/* ---- the dock's D-pad and A. With "Menu layouts" on, the program has a cursor of its own over its pieces and moves
   the game's after it, its own way, which fights any other. So while the dock is up, the arrows, the D-pad, the left
   stick and A are kept from the program: Left and Right move the dock's selection along, Up and Down do nothing, and
   A touches the selected button (through the program's piece for it, as a press on it does). */
#define DK_UP 1          /* the directions; in dk_held the keys' in bits 0-3, the D-pad's in 8-11, the stick's in 16-19 */
#define DK_DOWN 2
#define DK_LEFT 4
#define DK_RIGHT 8
#define DK_KEY_A (1u << 4)
#define DK_PAD_A (1u << 12)
static unsigned dk_held;        /* what went down while the dock was up: kept from the program until it lets go */
static unsigned dock_win;       /* the window the program's events name */
static struct { int stage; unsigned at; float x, y; } dk_tap;   /* A's touch, going out as the program's own events */
static int dock_on(void) { return xy_legacy && dock_pub.on && !fix_off; }
static int pick_on(void) { return xy_legacy && pk_pad_on && !fix_off; }
static int pad_ours(void) { return dock_on() || pick_on(); }    /* (the D-pad, left stick and A are kept from the program) */
static int key_a(void) { return ab_swapped ? SC_B : SC_A; }
static int pad_a(void) { return ab_swapped ? 1 : 0; }           /* (SDL's buttons: 0 and 1, south and east) */

/* Left or Right moves along the dock; A (dir 0) touches the button selected */
static void dock_press(int dir)
{
    EnterCriticalSection(&lay_cs);
    int n = dock_pub.n, at = 0;
    for (int i = 0; i < n; i++) if (dock_pub.cell[i] == xy_sel) at = i;
    if (n && (dir & (DK_LEFT | DK_RIGHT))) {
        xy_sel = dock_pub.cell[(at + (dir & DK_RIGHT ? 1 : n - 1)) % n];
    } else if (n && !dir && xy_sel < 0) {
        xy_sel = dock_pub.cell[0];
    } else if (n && !dir && !dk_tap.stage) {
        dk_tap.x = dock_pub.x[at]; dk_tap.y = dock_pub.y[at]; dk_tap.stage = 1;
        lg("frame %u: A: the button %d of the dock touched", frame, at + 1);
    }
    LeaveCriticalSection(&lay_cs);
}
/* on a screen about one Pokemon, the Bag's pockets or an item's screen: the D-pad and left stick go to the next of our
   buttons that way, A presses the one they are on. B stays the game's */
static void pick_press(int dir)
{
    EnterCriticalSection(&lay_cs);
    int s = pk_navpub.screen, from = -1;
    volatile int *mem = s == XB_POCKETS || s == XB_USE ? &bag_mem[s == XB_USE]
                        : s >= XB_PICK && s <= XB_RESTORE ? &pk_mem[s - XB_PICK] : NULL;
    if (mem) {
        int at = *mem;
        if (at < 0 && pk_keys) at = pk_first(s);    /* (as drawn) */
        for (int i = 0; i < pk_navpub.n; i++) if (pk_navpub.it[i].code == at) from = i;
        if (from < 0) at = pk_first(s);             /* (the first press only shows it, as in the game) */
        else if (dir && at == BS_LAST && s == XB_POCKETS) {
            if (dir == DK_DOWN) at = bag_col;       /* (its bar runs over both columns: Left and Right stay) */
        } else if (dir) {
            int to = pk_toward(&pk_navpub, from, dir);
            if (to >= 0) {
                if (pk_navpub.it[to].code == BS_LAST) bag_col = at;
                at = pk_navpub.it[to].code;
            }
        } else if (!dk_tap.stage && lay_pub.box[2] > 0) {
            float x = pk_navpub.it[from].ax, y = pk_navpub.it[from].ay;
            dk_tap.x = lay_pub.box[0] + x / 320 * lay_pub.box[2];
            dk_tap.y = lay_pub.box[1] + y / 240 * lay_pub.box[3];
            dk_tap.stage = 1;
            lg("frame %u: A: %.0f,%.0f of the screen %d touched", frame, x, y, s);
        }
        *mem = at;
        pk_keys = 1;
    }
    LeaveCriticalSection(&lay_cs);
}
/* an event of the program's: 1 if it is the dock's or the choices', not the program's */
static int dock_event(uint32_t type, const unsigned char *e)
{
    unsigned bit;
    int down, dir = 0;
    if (type == 0x300 || type == 0x301) {                   /* a key (its scancode; e[13]: a repeat) */
        int32_t sc;
        memcpy(&sc, e + 16, 4);
        if (sc == SC_UP) dir = DK_UP; else if (sc == SC_DOWN) dir = DK_DOWN;
        else if (sc == SC_LEFT) dir = DK_LEFT; else if (sc == SC_RIGHT) dir = DK_RIGHT;
        else if (sc != key_a()) return 0;
        bit = dir ? (unsigned)dir : DK_KEY_A;
        down = type == 0x300;
        if (down && e[13]) return (dk_held & bit) != 0 || pad_ours();
    } else if (type == 0x651 || type == 0x652) {            /* a controller's button: the D-pad is 11 to 14 */
        if (e[12] >= 11 && e[12] <= 14) dir = 1 << (e[12] - 11); else if (e[12] != pad_a()) return 0;
        bit = dir ? (unsigned)dir << 8 : DK_PAD_A;
        down = type == 0x651;
    } else if (type == 0x650 && e[12] <= 1) {               /* the left stick (axes 0 and 1) */
        int16_t v;
        memcpy(&v, e + 16, 2);
        unsigned neg = (unsigned)(e[12] ? DK_UP : DK_LEFT) << 16, pos = (unsigned)(e[12] ? DK_DOWN : DK_RIGHT) << 16;
        if (v > -10000 && v < 10000) {                      /* back in the middle: let go of */
            int was = (dk_held & (neg | pos)) != 0;
            dk_held &= ~(neg | pos);
            return was;
        }
        bit = v > 0 ? pos : neg;
        if ((v > -18000 && v < 18000) || dk_held & bit) return (dk_held & (neg | pos)) != 0 || pad_ours();
        down = 1;
        dir = (int)(bit >> 16);
    } else return 0;
    if (down) {
        if (!pad_ours()) return 0;
        dk_held |= bit;
        if (dock_on()) dock_press(dir); else pick_press(dir);
        return 1;
    }
    if (!(dk_held & bit)) return 0;     /* (it went down before the dock came up: its release is the program's) */
    dk_held &= ~bit;
    return 1;
}
/* A's touch, as the program's events would bring it: the pointer there, down, and up a few frames later */
static int tap_event(unsigned char *ev)
{
    if (!dk_tap.stage || (dk_tap.stage == 3 && frame - dk_tap.at < 10)) return 0;
    int ww = 0, wh = 0;
    void *w = real_GetWindowFromID ? real_GetWindowFromID(dock_win) : NULL;
    for (unsigned id = 1; !w && real_GetWindowFromID && id <= 4; id++)     /* (no event has named it) */
        if ((w = real_GetWindowFromID(id))) dock_win = id;
    if (w && real_GetWindowSize) real_GetWindowSize(w, &ww, &wh);
    if (ww <= 0 || wh <= 0 || lay_pub.dw <= 0) { dk_tap.stage = 0; lg("A: no window to touch"); return 0; }
    int32_t x = (int32_t)(dk_tap.x * ww / lay_pub.dw), y = (int32_t)(dk_tap.y * wh / lay_pub.dh);
    uint32_t type = dk_tap.stage == 1 ? 0x400 : dk_tap.stage == 2 ? 0x401 : 0x402;
    memset(ev, 0, 56);
    memcpy(ev, &type, 4);
    memcpy(ev + 8, &dock_win, 4);
    if (type != 0x400) { ev[16] = 1; ev[17] = type == 0x401; ev[18] = 1; }   /* (the left button, one click) */
    memcpy(ev + 20, &x, 4);
    memcpy(ev + 24, &y, 4);
    if (dk_tap.stage == 2) dk_tap.at = frame;
    dk_tap.stage = (dk_tap.stage + 1) & 3;
    xy_press = frame;
    return 1;
}
/* the keyboard as the program reads it, without what is the dock's */
static void dock_keys(unsigned char *k)
{
    static const int SC[4] = { SC_UP, SC_DOWN, SC_LEFT, SC_RIGHT };
    int on = pad_ours();
    for (int i = 0; i < 4; i++) if (on || dk_held & (1u << i)) k[SC[i]] = 0;
    if (on || dk_held & DK_KEY_A) k[key_a()] = 0;
}
/* and the controller (SDL_GameControllerGetButton and GetAxis) */
typedef uint8_t (*GetButton_t)(void *, int);
typedef int16_t (*GetAxis_t)(void *, int);
static GetButton_t real_GetButton;
static GetAxis_t real_GetAxis;
static uint8_t get_button(void *gc, int b)
{
    if (!real_GetButton) {
#ifdef _WIN32
        HMODULE m = GetModuleHandleA("SDL2_real.dll");
        if (!m) m = LoadLibraryA("SDL2_real.dll");
        real_GetButton = (GetButton_t)GetProcAddress(m, "SDL_GameControllerGetButton");
#else
        real_GetButton = (GetButton_t)dlsym(RTLD_DEFAULT, "SDL_GameControllerGetButton");
#endif
    }
    uint8_t v = real_GetButton(gc, b);
    if (!xy_legacy) return v;
    if (b >= 11 && b <= 14) return pad_ours() || dk_held & (1u << (b - 11) << 8) ? 0 : v;
    if (b == pad_a()) return pad_ours() || dk_held & DK_PAD_A ? 0 : v;
    return v;
}
static int16_t get_axis(void *gc, int a)
{
    if (!real_GetAxis) {
#ifdef _WIN32
        HMODULE m = GetModuleHandleA("SDL2_real.dll");
        if (!m) m = LoadLibraryA("SDL2_real.dll");
        real_GetAxis = (GetAxis_t)GetProcAddress(m, "SDL_GameControllerGetAxis");
#else
        real_GetAxis = (GetAxis_t)dlsym(RTLD_DEFAULT, "SDL_GameControllerGetAxis");
#endif
    }
    int16_t v = real_GetAxis(gc, a);
    if (xy_legacy && (a == 0 || a == 1) && (pad_ours() || dk_held & (0xfu << 16))) return 0;
    return v;
}
typedef const unsigned char *(*GetKeys_t)(int *);
static GetKeys_t real_GetKeyboardState;
static const unsigned char *real_keys;
static int real_nkeys;
static unsigned char our_keys[1024];
static void keys_refresh(void)
{
    if (!real_keys) return;
    memcpy(our_keys, real_keys, (size_t)real_nkeys);
    dock_keys(our_keys);
    int k = tg_key;
    if (ab_swapped && (k == SC_A || k == SC_B)) k = SC_A + SC_B - k;
    if (k) our_keys[k] = 1;
}
/* SDL_GetKeyboardState, with the key we hold down (X Legacy and Y Legacy only; a program that keeps the pointer sees it too) */
static const unsigned char *get_keys(int *numkeys)
{
    if (!real_GetKeyboardState) {
#ifdef _WIN32
        HMODULE m = GetModuleHandleA("SDL2_real.dll");
        if (!m) m = LoadLibraryA("SDL2_real.dll");
        real_GetKeyboardState = (GetKeys_t)GetProcAddress(m, "SDL_GetKeyboardState");
#else
        real_GetKeyboardState = (GetKeys_t)dlsym(RTLD_DEFAULT, "SDL_GetKeyboardState");
#endif
    }
    int n = 0;
    const unsigned char *s = real_GetKeyboardState(&n);
    if (numkeys) *numkeys = n;
    if (!xy_legacy || !s || n <= 0 || n > (int)sizeof our_keys) return s;
    real_keys = s; real_nkeys = n;
    keys_refresh();
    return our_keys;
}
static int poll_event(void *ev)
{
    if (!real_PollEvent) {
#ifdef _WIN32
        HMODULE s = GetModuleHandleA("SDL2_real.dll");
        if (!s) s = LoadLibraryA("SDL2_real.dll");
        real_PollEvent = (PollEvent_t)GetProcAddress(s, "SDL_PollEvent");
        real_GetWindowFromID = (GetWindowFromID_t)GetProcAddress(s, "SDL_GetWindowFromID");
        real_GetWindowSize = (GetWindowSize_t)GetProcAddress(s, "SDL_GetWindowSize");
#else
        /* (the program's SDL: we define none of SDL's names, so the first found is its own) */
        real_PollEvent = (PollEvent_t)dlsym(RTLD_DEFAULT, "SDL_PollEvent");
        real_GetWindowFromID = (GetWindowFromID_t)dlsym(RTLD_DEFAULT, "SDL_GetWindowFromID");
        real_GetWindowSize = (GetWindowSize_t)dlsym(RTLD_DEFAULT, "SDL_GetWindowSize");
#endif
    }
    for (;;) {
        int r = real_PollEvent(ev);
        if (!r && ev && xy_legacy && tap_event(ev)) return 1;
        if (!r) keys_refresh();
        if (!r || !ev || !game_on) return r;
        uint32_t type = *(uint32_t *)ev;
        unsigned char *e = (unsigned char *)ev;
        int res = 0;
        if ((type == 0x300 || type == 0x401 || type == 0x651 || type == 0x700) && xy_legacy && dock_on()) xy_press = frame;   /* key, click, button, finger */
        if (type == 0x400 || type == 0x401 || type == 0x402) {           /* mouse motion / down / up */
            uint32_t wid = *(uint32_t *)(e + 8);
            int32_t *px = (int32_t *)(e + 20), *py = px + 1;
            int ww = 0, wh = 0;
            void *w = real_GetWindowFromID ? real_GetWindowFromID(wid) : NULL;
            if (w && real_GetWindowSize) real_GetWindowSize(w, &ww, &wh);
            if (ww > 0 && wh > 0 && lay_pub.dw > 0) {
                float kx = lay_pub.dw / ww, ky = lay_pub.dh / wh;
                float x = *px * kx, y = *py * ky;
                res = remap(&x, &y, type == 0x401, type == 0x402);
                if (res == 1) { *px = (int32_t)(x / kx); *py = (int32_t)(y / ky); }
            }
        } else if (type == 0x403) {                                       /* the wheel: over the info column, it scrolls it */
            int32_t wy = *(int32_t *)(e + 20);
            uint32_t dir = *(uint32_t *)(e + 24);
            if (dir == 1) wy = -wy;
            lg("wheel %d (direction %u) at %.0f,%.0f; column %.0f,%.0f %.0fx%.0f", wy, dir, ptr_x, ptr_y, info_box[0], info_box[1], info_box[2], info_box[3]);
            EnterCriticalSection(&lay_cs);
            if (cl_pub.on && cl_pub.bag && !cl_pub.btns && wy) {   /* the party-opened Bag's list */
                if (abs(scroll_want) < 12) scroll_want -= wy > 0 ? 1 : -1;
                res = 2;
            } else if (lay_pub.active && info_box[2] > 0 && ptr_x >= info_box[0] && ptr_y >= info_box[1] && ptr_x < info_box[0] + info_box[2] && ptr_y < info_box[1] + info_box[3]) {
                info_to -= wy * info_step;
                res = 2;
            }
            LeaveCriticalSection(&lay_cs);
        } else if (type == 0x700 || type == 0x701 || type == 0x702) {    /* finger down / up / motion */
            float *fx = (float *)(e + 24), *fy = (float *)(e + 28);
            if (lay_pub.dw > 0) {
                float x = *fx * lay_pub.dw, y = *fy * lay_pub.dh;
                res = remap(&x, &y, type == 0x700, type == 0x701);
                if (res == 1) { *fx = x / lay_pub.dw; *fy = y / lay_pub.dh; }
            }
        }
        if (xy_legacy) {
            if (type == 0x200 || type == 0x300 || type == 0x301 || (type >= 0x400 && type <= 0x402)) memcpy(&dock_win, e + 8, 4);
            if (dock_event(type, e) || (dk_tap.stage == 3 && type == 0x400)) res = 2;
        }
        if (res != 2) return r;
    }
}
#ifdef _WIN32
/* (the program's SDL_PollEvent: SDL2.dll's name, which the program imports from us) */
USUMFIX_EXPORT int SDL_PollEvent(void *ev) { return poll_event(ev); }
USUMFIX_EXPORT const unsigned char *SDL_GetKeyboardState(int *numkeys) { return get_keys(numkeys); }
USUMFIX_EXPORT uint8_t SDL_GameControllerGetButton(void *gc, int b) { return get_button(gc, b); }
USUMFIX_EXPORT int16_t SDL_GameControllerGetAxis(void *gc, int a) { return get_axis(gc, a); }
#endif

/* ================================================================== set up */
#ifdef _WIN32
static void patch_iat(HMODULE mod, const char *dll, const char *fn, void *hook, void **orig)
{
    BYTE *base = (BYTE *)mod;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp((char *)(base + d->Name), dll)) continue;
        IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, fn)) continue;
            DWORD old;
            VirtualProtect(&iat->u1.Function, sizeof(void *), PAGE_READWRITE, &old);
            if (!*orig) *orig = (void *)iat->u1.Function;
            iat->u1.Function = (ULONG_PTR)hook;
            VirtualProtect(&iat->u1.Function, sizeof(void *), old, &old);
        }
    }
}
#endif
/* which game: this folder's name is its title id (FullDex makes 3ds\<title id>); else the dump rom.txt names */
static int is_usum_id(unsigned long long id) { return id == 0x00040000001B5000ULL || id == 0x00040000001B5100ULL; }
/* X and Y, and the ROM hacks made from them with title ids of their own (X Legacy, Y Legacy: FullDex plays them from a
   copy carrying X's or Y's id, in a folder named after their own) */
static int is_xy_id(unsigned long long id)
{
    return id == 0x0004000000055D00ULL || id == 0x0004000000055E00ULL || id == 0x000400000E4C3100ULL || id == 0x000400000E4C3200ULL;
}
static int game_of(unsigned long long id) { return is_usum_id(id) ? 1 : is_xy_id(id) ? 2 : 0; }
static int is_legacy_id(unsigned long long id) { return id == 0x000400000E4C3100ULL || id == 0x000400000E4C3200ULL; }
static int detect_game(void)
{
    char d[MAX_PATH]; strcpy(d, here);
    size_t n = strlen(d);
    if (n && (d[n - 1] == '\\' || d[n - 1] == '/')) d[--n] = 0;
    const char *base = strrchr(d, '\\'); const char *b2 = strrchr(d, '/');
    if (b2 > base) base = b2;
    base = base ? base + 1 : d;
    if (strlen(base) == 16) { unsigned long long id = strtoull(base, NULL, 16); if (game_of(id)) { xy_legacy = is_legacy_id(id); return game_of(id); } }
    FILE *f = fopen(path_here("rom.txt"), "r");
    char p[1024] = "";
    if (f) { if (!fgets(p, sizeof p, f)) p[0] = 0; fclose(f); }
    p[strcspn(p, "\r\n")] = 0;
    FILE *g = p[0] ? fopen(p, "rb") : NULL;
    if (!g) g = fopen(path_here("game.3ds"), "rb");
    if (g) {
        unsigned char h[0x110];
        size_t got = fread(h, 1, sizeof h, g);
        fclose(g);
        if (got == sizeof h && !memcmp(h + 0x100, "NCSD", 4)) {
            unsigned long long id = 0; for (int i = 7; i >= 0; i--) id = id << 8 | h[0x108 + i];
            if (game_of(id)) { xy_legacy = is_legacy_id(id); return game_of(id); }
        }
    }
    return 0;
}
/* a texture pack's picture (Citra's naming: tex1_<size>_<hash>_<format>.png) in the folder, or in one inside it */
static int pack_in(const char *dir, int depth)
{
    int found = 0;
    char sub[MAX_PATH];
#ifdef _WIN32
    WIN32_FIND_DATAA e;
    snprintf(sub, sizeof sub, "%s\\*", dir);
    HANDLE d = FindFirstFileA(sub, &e);
    if (d == INVALID_HANDLE_VALUE) return 0;
    do {
        const char *n = e.cFileName;
#else
    DIR *d = opendir(dir);
    if (!d) return 0;
    for (struct dirent *e; !found && (e = readdir(d));) {
        const char *n = e->d_name;
#endif
        size_t len = strlen(n);
        if (n[0] == '.') continue;
        if (len > 9 && !strncmp(n, "tex1_", 5) && !strcmp(n + len - 4, ".png")) found = 1;
        else if (depth < 6) {
            snprintf(sub, sizeof sub, "%s/%s", dir, n);
            found = pack_in(sub, depth + 1);      /* (nothing there, if it is a file) */
        }
#ifdef _WIN32
    } while (!found && FindNextFileA(d, &e));
    FindClose(d);
#else
    }
    closedir(d);
#endif
    return found;
}
/* the size the player chose for the battle's buttons (Battle Button Size, 100 = as it comes), read again when the
   settings change; and whether the program redraws its own art, so that ours leaves it alone. HD Textures is on
   unless the player turns it off, and changes nothing without a pack (there when the game starts, as the program
   looks for it only then). Texture Upscaling's AI changes nothing without its model. */
static float ui_scale = 1;
static void read_battle_size(void)
{
    static int hd_off, upscale, pack = -1, model;    /* (upscale: 1 Smooth, 2 AI) */
    if (pack < 0) {
        const char *env = getenv("ZAKURO_HD_TEXTURES");
        pack = pack_in(env ? env : path_here("data/hd-textures"), 0);
        model = getenv("ZAKURO_TEX_MODEL") || file_here("models/textures.txa");
        lg("texture pack: %s, upscaling model: %s", pack ? "yes" : "none", model ? "yes" : "none");
    }
    art_redrawn = (pack && !hd_off) || upscale == 1 || (upscale == 2 && model);
#ifdef _WIN32
    static FILETIME seen;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExA(path_here("config/settings.toml"), GetFileExInfoStandard, &fa)) return;
    if (!CompareFileTime(&fa.ftLastWriteTime, &seen)) return;
    seen = fa.ftLastWriteTime;
#else
    static struct timespec seen;
    struct stat st;
    if (stat(path_here("config/settings.toml"), &st) != 0) return;
    if (st.st_mtim.tv_sec == seen.tv_sec && st.st_mtim.tv_nsec == seen.tv_nsec) return;
    seen = st.st_mtim;
#endif
    FILE *f = fopen(path_here("config/settings.toml"), "rb");
    if (!f) return;
    char line[256];
    hd_off = upscale = 0;
    while (fgets(line, sizeof line, f)) {
        int v;
        char t[24];
        if (sscanf(line, "hd_textures = %23s", t) == 1) hd_off = !strcmp(t, "false");
        if (sscanf(line, "upscale = \"%23[^\"]", t) == 1) upscale = !strcmp(t, "Smooth") ? 1 : !strcmp(t, "Ai") ? 2 : 0;
        if (sscanf(line, "battle_size = %d", &v) == 1) {
            float k = v / 100.0f;
            ui_scale = k < 0.5f ? 0.5f : k > 2.0f ? 2.0f : k;
            lg("Battle Button Size %d%%", v);
        }
    }
    fclose(f);
    art_redrawn = (pack && !hd_off) || upscale == 1 || (upscale == 2 && model);
}
/* the add-on works with the whole bottom screen in a box (Battle Buttons: Whole screen). The program only
   writes its settings once something is saved, and its own default is Buttons only: with no battle_buttons
   line (a new install, or settings from before the option) the line is added, at the top of the file, where
   it cannot fall inside a [table]; with no file yet, a file of that one line (the rest the program's defaults). */
static void want_whole_screen(void)
{
    static const char ON[] = "battle_buttons = true", OFF[] = "battle_buttons = false";
    const char *p = path_here("config/settings.toml");
    char buf[16384]; size_t n = 0;
    FILE *f = fopen(p, "rb");
    if (f) { n = fread(buf, 1, sizeof buf - 1, f); fclose(f); }
    buf[n] = 0;
    if (n + sizeof OFF + 2 >= sizeof buf) return;
    char *k = strstr(buf, ON);
    if (k) {
        memmove(k + strlen(OFF), k + strlen(ON), strlen(k + strlen(ON)) + 1);
        memcpy(k, OFF, strlen(OFF));
    } else if (!strstr(buf, "battle_buttons")) {
        const size_t L = strlen(OFF) + 1;
        memmove(buf + L, buf, n + 1);
        memcpy(buf, OFF, L - 1);
        buf[L - 1] = '\n';
#ifdef _WIN32
        CreateDirectoryA(path_here("config"), NULL);
#else
        mkdir(path_here("config"), 0755);
#endif
    } else return;   /* (already Whole screen) */
    f = fopen(p, "wb");
    if (f) { fwrite(buf, 1, strlen(buf), f); fclose(f); lg("Battle Buttons set to Whole screen for the add-on"); }
}

/* The program leaves whole frames undrawn when it falls behind, and X and Y paint a Pokemon's textures once, as the
   screen that shows it loads: with that frame left out, the Pokedex registration, nickname and Pokedex screens show
   the model flat red, yellow, green and blue until it is loaded again. So no frame is skipped in X and Y Legacy, and
   the game slows for a moment instead. A frame_skip of 1 or 2 in data/settings.toml, or a ZAKURO_FRAMESKIP set by
   hand, is left as it is. */
static void keep_every_frame(void)
{
#ifdef _WIN32
    if (GetEnvironmentVariableA("ZAKURO_FRAMESKIP", NULL, 0)) return;
#else
    if (getenv("ZAKURO_FRAMESKIP")) return;
#endif
    unsigned chosen = 0;
    FILE *f = fopen(path_here("data/settings.toml"), "rb");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) sscanf(line, "frame_skip = %u", &chosen);
        fclose(f);
    }
    if (chosen == 1 || chosen == 2) return;
#ifdef _WIN32
    SetEnvironmentVariableA("ZAKURO_FRAMESKIP", "0");
#else
    setenv("ZAKURO_FRAMESKIP", "0", 1);
#endif
    lg("no frames skipped, so a Pokemon's textures are always painted");
}

/* the set-up, once here (the program's folder) is known */
static void start(void)
{
    InitializeCriticalSection(&log_cs);
    InitializeCriticalSection(&lay_cs);
    InitializeCriticalSection(&vk_cs);
    InitializeCriticalSection(&dl_cs); dl_cs_ok = 1;
    debug_on = file_here("usumfix_debug.txt");
    game_on = detect_game();
#ifndef _WIN32
    /* (Linux: X, Y and their Legacy hacks only, so far. Ultra Sun and Ultra Moon's battle screen and X menu stay the Windows
       program's until they have been tried with the Linux one: here their games are left alone, settings and all.) */
    if (game_on == 1) game_on = 0;
#endif
    game_xy = game_on == 2;
    for (int i = 0; i < NCOMP; i++) for (int k = 0; k < U_N; k++) comp[i].u[k].loc = -1;
    atlas_make();
    if ((game_on == 1 || xy_legacy) && !file_here("usumfix_off.txt")) want_whole_screen();
    if (xy_legacy && !file_here("usumfix_off.txt")) keep_every_frame();
}
static const char *game_name(void) { return game_on == 1 ? "Ultra Sun / Ultra Moon" : game_on == 2 ? (xy_legacy ? "X Legacy / Y Legacy" : "X / Y (the X menu only)") : "another game (left alone)"; }
#ifdef _WIN32
BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)h; (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        GetModuleFileNameA(NULL, here, MAX_PATH);
        char *s = strrchr(here, '\\'); if (s) s[1] = 0; else here[0] = 0;
        start();
        HMODULE exe = GetModuleHandleA(NULL);
        patch_iat(exe, "OPENGL32.dll", "wglGetProcAddress", (void *)my_wglGetProcAddress, (void **)&real_wglGPA);
        patch_iat(exe, "GDI32.dll", "SwapBuffers", (void *)my_SwapBuffers, (void **)&real_Swap);
        patch_iat(exe, "kernel32.dll", "GetProcAddress", (void *)my_GetProcAddress, (void **)&real_GPA);
        patch_iat(exe, "KERNEL32.dll", "GetProcAddress", (void *)my_GetProcAddress, (void **)&real_GPA);
        if (!real_GPA) real_GPA = (GPA_t)GetProcAddress;
        lg("usumfix loaded in %s: %s; OpenGL %s, Vulkan %s", here, game_name(),
           real_wglGPA ? "watched" : "not used", real_GPA ? "watched" : "not used");
    }
    return TRUE;
}
#else
/* (Linux: loaded with LD_PRELOAD, in front of the program's libraries; in a program that is not a game's, such as one
   the program starts, nothing is done) */
__attribute__((constructor)) static void usumfix_load(void)
{
    ssize_t n = readlink("/proc/self/exe", here, MAX_PATH - 1);
    here[n > 0 ? n : 0] = 0;
    char *s = strrchr(here, '/'); if (s) s[1] = 0; else here[0] = 0;
    start();
    if (!game_on) return;
    dl_iterate_phdr(exe_seg, NULL);
    int nd = got_hook("dlsym", (void *)my_dlsym), np = got_hook("SDL_PollEvent", (void *)poll_event);
    int nk = xy_legacy ? got_hook("SDL_GetKeyboardState", (void *)get_keys) : 0;
    if (xy_legacy) {
        got_hook("SDL_GameControllerGetButton", (void *)get_button);
        got_hook("SDL_GameControllerGetAxis", (void *)get_axis);
    }
    lg("usumfix loaded in %s: %s; the program's dlsym %s, its SDL_PollEvent %s, its SDL_GetKeyboardState %s", here, game_name(),
       nd ? "watched" : "NOT FOUND", np ? "watched" : "NOT FOUND", nk ? "watched" : xy_legacy ? "NOT FOUND" : "left");
    if (!nd) game_on = game_xy = xy_legacy = 0;   /* (without it nothing of the program's drawing is ours to see) */
}
#endif
