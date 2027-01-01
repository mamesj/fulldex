/* usum_bag_ui.h: the battle Bag's screens in the battle buttons' style, included by usumfix.c after them: the pockets as
 * the moves are laid out, a pocket's items on cards with their pictures, an item's screen with a USE bar. The words are
 * the game's own, cut out of the bottom screen; the pockets' names are ours, as FIGHT's is. */

/* each pocket: its colour, a lighter and darker of it, its edge, its cards' darker band and edge, the item whose picture
   stands for it where the ROM's pocket symbols are not found, its name's words */
typedef struct { unsigned col, light, dark, edge, cdark, cedge; int sym, w0, w1; } BagPal;
static const BagPal BAG_PAL[4] = {      /* HP/PP, Poke Balls, Status, Battle Items */
    { 0x2396dc, 0x84c9f4, 0x1c68aa, 0x0a3e6e, 0x16548c, 0x1c68aa, 17, LB_HP_PP, LB_RESTORE },
    { 0xdd2d0c, 0xf68f78, 0xb22816, 0x6e140a, 0x962214, 0xb22816, 4, LB_POKE, LB_BALLS },
    { 0x05a555, 0x7cd6a0, 0x168448, 0x0a4e28, 0x126c3c, 0x168448, 27, LB_STATUS, LB_RESTORE },
    { 0x9646da, 0xc496f0, 0x7034aa, 0x42186c, 0x5c2a8c, 0x7034aa, 57, LB_BATTLE, LB_ITEMS },
};
enum { BS_POCKET = 100, BS_LAST = 104, BS_PILL = 110, BS_USE = 120 };   /* what the arrow is on (Back: XI_BACK) */
static int bag_col = BS_POCKET;     /* the pocket our cursor went up to the last used item from, to come down to */

/* what the screen shows, read with each new copy of it */
static struct {
    int pocket;                 /* the list's (or item's) pocket, 0 to 3 */
    int pills;                  /* the list: the places filled */
    int items[6];               /* and what is in them (0 not known) */
    int item;                   /* the item's screen: the item; the pockets: the last used (0 not known) */
    int has_last;               /* the pockets: there is a last used item */
    float name[6][4], times[6][4], count[6][4], page[4], uname[4], utimes[4], ucount[4], udesc[4];  /* the words' places on the screen */
} bag_ui = { .pocket = 1 };

/* the bounds (x0, y0, x1, y1) of the ink in the read-back's (x0, y0)-(x1, y1), lighter (or darker) than t; all 0: none */
static void bag_ink(int x0, int y0, int x1, int y1, int light, int t, float *box)
{
    int ax = x1, ay = y1, bx = x0, by = y0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const unsigned char *c = rb[y][x];
            int l = (2 * c[0] + 5 * c[1] + c[2]) / 8;
            if (light ? l > t : l < t) {
                if (x < ax) ax = x;
                if (x >= bx) bx = x + 1;
                if (y < ay) ay = y;
                if (y >= by) by = y + 1;
            }
        }
    if (bx <= ax) ax = ay = bx = by = 0;
    box[0] = (float)ax; box[1] = (float)ay; box[2] = (float)bx; box[3] = (float)by;
}
/* a count's ink ("x 12"): its x into times, the digits left in box, so the wide gap between them can be closed */
static void bag_split(float *box, float *times, int t)
{
    times[0] = times[1] = times[2] = times[3] = 0;
    int end = -1;
    for (int x = (int)box[0]; x < (int)box[2]; x++) {
        int ink = 0;
        for (int y = (int)box[1]; y < (int)box[3] && !ink; y++) {
            const unsigned char *c = rb[y][x];
            ink = (2 * c[0] + 5 * c[1] + c[2]) / 8 > t;
        }
        if (!ink && end < 0) end = x;
        else if (ink && end >= 0) {
            if (x - end < 2) { end = -1; continue; }
            times[0] = box[0]; times[1] = box[1]; times[2] = (float)end; times[3] = box[3];
            box[0] = (float)x;
            return;
        }
    }
}
/* the item whose picture is at (x, y), one of the n in ids (NULL: any), matched again only when the pixels there or the
   ids change */
static int bag_seen(int x, int y, const int *ids, int n)
{
    static uint32_t was[2];
    static int item[2];
    int k = x != 35;
    uint32_t sum = 2166136261u;
    for (int j = -1; j <= 30; j++)
        for (int i = -1; i <= 30; i++)
            for (int c = 0; c < 3; c++) sum = (sum ^ rb[y + j][x + i][c]) * 16777619u;
    for (int i = 0; ids && i < n; i++) sum = (sum ^ (uint32_t)ids[i]) * 16777619u;
    if (sum != was[k] && bag_rom_open()) { was[k] = sum; item[k] = bag_match(x, y, ids, n); }
    return item[k];
}
/* the pocket an item's screen came from (a Full Restore is in two: the one last shown) */
static int bag_pocket_of(int item)
{
    unsigned f = item > 0 && item < BAG_IDS ? bag_flags[item] : 0;
    if ((f & 0x6000) == 0x6000) return bag_ui.pocket == 2 ? 2 : 0;
    return f & 0x2000 ? 0 : f & 0x800 ? 1 : f & 0x4000 ? 2 : f & 0x1000 ? 3 : -1;
}
/* the list's page an item's screen is picked from (or the last used, from the pockets), the item of it the arrow was last
   on, and what the item's screen was last seen to show */
static int bag_page[6], bag_picked, bag_shown;
static void bag_look(int s)
{
    if (s != XB_USE) bag_shown = 0;
    if (s == XB_POCKETS) {
        int c[3];
        xb_at(230, 215, c);
        bag_ui.has_last = c[0] > 220 && c[1] > 165;
        bag_ui.item = bag_ui.has_last ? bag_seen(13, 200, NULL, 0) : 0;
        memset(bag_page, 0, sizeof bag_page);
        bag_picked = bag_ui.item;
    } else if (s == XB_LIST) {
        int k = bag_pocket_shown();
        if (k >= 0) bag_ui.pocket = k;
        bag_ui.pills = bag_list_pills();
        /* the items: the pocket's page of six, where the screen's page numbers and places agree with the Bag's */
        int page = bag_digit(220), pages = bag_digit(240);
        int ok = k >= 0 && bag_pouches(), n = ok ? bag_len[k] : 0;
        int here = n - 6 * (page - 1);
        ok = ok && page >= 1 && page <= pages && pages == (n + 5) / 6 && here > 0 && bag_ui.pills == (1 << (here > 6 ? 6 : here)) - 1;
        for (int i = 0; i < 6; i++) {
            bag_ui.items[i] = ok && (bag_ui.pills >> i & 1) ? bag_list[k][6 * (page - 1) + i].id : 0;
            int x = i & 1 ? 240 : 80, y = 60 * (i / 2);
            bag_ink(x - 68, 21 + y, x + 68, 38 + y, 0, 90, bag_ui.name[i]);
            bag_ink(x + 4, 40 + y, x + 46, 53 + y, 1, 185, bag_ui.count[i]);
            bag_split(bag_ui.count[i], bag_ui.times[i], 185);
        }
        bag_ink(220, 203, 251, 218, 1, 150, bag_ui.page);
        if (ok && memcmp(bag_page, bag_ui.items, sizeof bag_page)) {    /* (not the zeros read while a card is pressed) */
            memcpy(bag_page, bag_ui.items, sizeof bag_page);
            bag_picked = 0;
        }
        for (int i = 0; i < 6; i++)
            if (bag_page[i] && xb_find_arrow(i & 1 ? 241.5f : 81.5f, 18.0f + 60 * (i / 2))) bag_picked = bag_page[i];
    } else if (s == XB_USE) {
        int any = 0;
        for (int i = 0; i < 6; i++) any |= bag_page[i];
        int it = bag_seen(35, 40, any ? bag_page : NULL, 6);
        if (it) bag_shown = it;
        bag_ui.item = bag_shown ? bag_shown : bag_picked;      /* (the picture telling nothing: the card that was on) */
        int p = bag_pocket_of(bag_ui.item);
        if (p >= 0) bag_ui.pocket = p;
        bag_ink(70, 47, 206, 64, 1, 178, bag_ui.uname);
        bag_ink(206, 47, 272, 64, 1, 178, bag_ui.ucount);
        bag_split(bag_ui.ucount, bag_ui.utimes, 178);
        bag_ink(6, 84, 316, 150, 1, 170, bag_ui.udesc);
    }
}
/* what the arrow is on */
static int bag_selected(int s)
{
    if (s == XB_POCKETS) {
        static const float TIP[5][2] = { { 32, 28 }, { 192, 28 }, { 32, 112 }, { 192, 112 }, { 126, 203 } };
        for (int i = 0; i < 5; i++) if (xb_find_arrow(TIP[i][0], TIP[i][1])) return BS_POCKET + i;
    } else if (s == XB_LIST) {
        int m = bag_list_pills();
        for (int i = 0; i < 6; i++) if ((m >> i & 1) && xb_find_arrow(i & 1 ? 241.5f : 81.5f, 18.0f + 60 * (i / 2))) return BS_PILL + i;
    } else if (xb_find_arrow(132, 206))
        return BS_USE;
    return xb_find_arrow(XI_TIP[XI_BACK][0], XI_TIP[XI_BACK][1]) ? XI_BACK : -1;
}

/* ================================================================== drawing */
/* a press on a trapezoid, or on a circle, is one on (fx, fy) of the bottom screen */
static void bag_hit(const Trap *t, float fx, float fy)
{
    float pts[8];
    trap_pts(t, 0, t->y0, t->y1, pts);
    float x0 = DX(t->x0b < t->x0t ? t->x0b : t->x0t), x1 = DX(t->x1b > t->x1t ? t->x1b : t->x1t);
    hit_add(x0, DY(t->y0), x1 - x0, (t->y1 - t->y0) * da_s, pts, 4, 1, fx, fy);
}
static void bag_hit_circle(float x, float y, float r, float fx, float fy)
{
    float pts[16];
    circle_pts(x, y, r, pts);
    hit_add(DX(x - r), DY(y - r), 2 * r * da_s, 2 * r * da_s, pts, 8, 1, fx, fy);
}
/* a trapezoid with its foot x0..x1, its top drawn in by flare */
static Trap bag_trap(float x0, float x1, float y0, float y1, float flare)
{
    Trap t = { x0 + flare, x1 - flare, x0, x1, y0, y1 };
    return t;
}
/* a pocket's button as the battle's: glossy, its edge its own dark */
static DaBtn bag_btn(const BagPal *p, const Trap *t)
{
    float h = t->y1 - t->y0;
    DaBtn b = { *t, p->edge, p->light, da_mix(p->light, p->col, 0.5f), p->col, da_mix(p->col, p->dark, 0.5f),
                0xffffff, p->edge, t->y0 + 0.45f * h, t->y0 + 0.83f * h };
    return b;
}
/* the white-framed square FIGHT keeps its Pokemon in, its inside col */
static void bag_box(float x, float y, float s, unsigned col)
{
    float pts[8];
    rect_pts(x, y, x + s, y + s, 9, pts);
    da_solid(pts, 4, 9 * da_s, 0xfafafa, 1);
    rect_pts(x + 2.5f, y + 2.5f, x + s - 2.5f, y + s - 2.5f, 7.5f, pts);
    da_solid(pts, 4, 7.5f * da_s, 0x2a0606, 1);
    rect_pts(x + 4, y + 4, x + s - 4, y + s - 4, 6.5f, pts);
    da_solid(pts, 4, 6.5f * da_s, col, 1);
    rect_pts(x + 5, y + 5, x + s - 5, y + s * 0.55f, 5.5f, pts);
    da_grad(pts, 4, 5.5f * da_s, da_mix(col, 0xffffff, 0.55f), col, 1, y + 5, y + s * 0.55f);
}
/* an item's picture, size design px, centred at (x, y), with a soft shadow under it (a pocket's, below 0: none) */
static void bag_icon(int slot, int item, float x, float y, float size)
{
    int px = (int)(size * da_s + 0.5f);
    float cx, cy;
    if (!item || !bag_cell(slot, item, px, &cx, &cy)) return;
    if (px > BAG_CELL - 4) px = BAG_CELL - 4;
    float wx = floorf(DX(x) - px / 2.0f + 0.5f), wy = floorf(DY(y) - px / 2.0f + 0.5f);
    static const float SH[3][3] = { { 0, 2.2f, 0.2f }, { 1.3f, 1.3f, 0.12f }, { -1.3f, 1.3f, 0.12f } };
    for (int i = item < 0 ? 3 : 0; i < 4; i++) {
        float ox = i < 3 ? SH[i][0] * da_s : 0, oy = i < 3 ? SH[i][1] * da_s : 0;
        Quad *q = q_add(K_ICON, wx + floorf(ox + 0.5f), wy + floorf(oy + 0.5f), (float)px, (float)px);
        if (!q) return;
        q_src(q, cx, cy, cx + px, cy + px);
        if (i < 3) { da_hex(q, 0x000000, SH[i][2]); q->misc[3] = 1; }
        q->col2[0] = (float)da_what; q->col2[3] = 1;
    }
}
/* words cut out of the bottom screen (its box x0..x1, rows y0..y1), ink darker (lo > hi) or lighter than the rest, laid
   at design (x, y) (their middle; align -1: their left end, 1: their right), k design px a bottom px, in colour rgb */
static float bag_ink_mode = 4;              /* 5: lo and hi count from the background round each pixel */
static void bag_cut(const float *box, float y0, float y1, float x, float y, float k, int align, unsigned rgb, float lo, float hi)
{
    if (box[2] <= box[0]) return;
    float sx0 = box[0] - 0.75f, sx1 = box[2] + 0.75f;
    float w = (sx1 - sx0) * k, h = (y1 - y0) * k;
    float left = align < 0 ? x - 0.75f * k : align > 0 ? x - w + 0.75f * k : x - w / 2;
    Quad *q = da_art(left, y - h / 2, left + w, y + h / 2, sx0, y0, sx1, y1, 0);
    if (!q) return;
    da_hex(q, rgb, 1);
    q->ext[0][1] = bag_ink_mode;            /* (the shader: the ink's own shade to alpha, between lo and hi) */
    q->ext[1][2] = lo;
    q->ext[1][3] = hi;
}
static float bag_fit(const float *box, float k, float room)
{
    float w = box[2] - box[0] + 1.5f;
    return w * k > room ? room / w : k;
}
/* a piece of the bottom screen round as a disc (its centre bx, by, radius br), at design (x, y), radius r */
static void bag_disc(float x, float y, float r, float bx, float by, float br)
{
    float k = br / r, m = 1.5f;
    Quad *q = da_art(x - r - m, y - r - m, x + r + m, y + r + m, bx - (r + m) * k, by - (r + m) * k, bx + (r + m) * k, by + (r + m) * k, 0);
    if (!q) return;
    q->info[1] = 0;
    q->ext[5][0] = br; q->ext[5][3] = 1;
    q->ext[6][0] = q->ext[6][1] = bx; q->ext[6][2] = by; q->ext[6][3] = br;
}
static void bag_back(void) { xb_draw_back(832 - 22.5f); }
/* The pockets and an item's screen have the last used item and Back elsewhere than the game's screen, whose cursor
   goes as its own is laid out. There the D-pad moves a cursor of our own, as on a Pokemon's screens (usum_party_ui.h).
   What we draw on such a screen, for that cursor (usumfix.c's pick_press moves among them as they are laid out);
   pk_navpub: as published (under lay_cs) */
static struct PkNav { int screen, n; struct { int code; float x0, y0, x1, y1, ax, ay; } it[12]; } pk_nav, pk_navpub;
static void pk_item(int code, float x0, float y0, float x1, float y1, float ax, float ay)
{
    if (pk_nav.n >= 12) return;
    pk_nav.it[pk_nav.n].code = code;
    pk_nav.it[pk_nav.n].x0 = x0; pk_nav.it[pk_nav.n].y0 = y0; pk_nav.it[pk_nav.n].x1 = x1; pk_nav.it[pk_nav.n].y1 = y1;
    pk_nav.it[pk_nav.n].ax = ax; pk_nav.it[pk_nav.n].ay = ay;
    pk_nav.n++;
}
/* a button of the Bag's: a press on it goes to (fx, fy) of the game's screen, and our cursor knows it */
static void bag_press(const Trap *t, int code, float fx, float fy)
{
    bag_hit(t, fx, fy);
    pk_item(code, t->x0b, t->y0, t->x1b, t->y1, fx, fy);
}
/* the back button on those two screens */
static void bag_back_known(void)
{
    bag_back();
    pk_item(XI_BACK, 806, 535, 858, 587, XI_AT[XI_BACK][0], XI_AT[XI_BACK][1]);
}
/* a count cut out as bag_cut does, its x close to its digits: at (x, y) its middle (align 0) or right end (1) */
static void bag_count(const float *times, const float *box, float y0, float y1, float x, float y, float k, float room, int align,
                      unsigned rgb, float lo, float hi)
{
    float x_w = times[2] > times[0] ? times[2] - times[0] + 3 : 0, w = x_w + box[2] - box[0];
    if (box[2] <= box[0]) return;
    if ((w + 1.5f) * k > room) k = room / (w + 1.5f);
    float left = align ? x - w * k : x - w * k / 2;
    bag_cut(times, y0, y1, left, y, k, -1, rgb, lo, hi);
    bag_cut(box, y0, y1, left + x_w * k, y, k, -1, rgb, lo, hi);
}
/* the pockets: the last used item's bar over four buttons */
static void bag_draw_pockets(void)
{
    pk_nav.screen = XB_POCKETS;
    pk_nav.n = 0;
    Trap last = bag_trap(868, 1268, 423, 465, 5);
    DaBtn lb = DA_ROW[0];
    lb.t = last;
    lb.gloss = last.y0 + 0.45f * 42; lb.band = last.y0 + 0.83f * 42;
    int lit = xb_sel == BS_LAST && bag_ui.has_last;
    da_button(&lb, lit, bag_ui.has_last ? 0 : 0.62f);
    if (bag_ui.has_last) {
        bag_icon(BAG_SLOT_LAST, bag_ui.item, 908, 444, 30);
        bag_press(&last, BS_LAST, 125, 215);
    }
    da_word(LB_LAST_USED_ITEM, 1078, 444.5f, 15.5f,
            bag_ui.has_last ? DA_ROW[0].word : da_mix(DA_ROW[0].word, 0x222228, 0.5f),
            bag_ui.has_last ? DA_ROW[0].halo : da_mix(DA_ROW[0].halo, 0x6a6a72, 0.6f), 1.5f, 1);
    static const float AT[4][2] = { { 866, 473 }, { 1072, 473 }, { 866, 533 }, { 1072, 533 } };
    static const float PRESS[4][2] = { { 84, 52 }, { 244, 52 }, { 84, 137 }, { 244, 137 } };
    static const int LABEL[4] = { LB_HP_PP, LB_BALLS, LB_STATUS, LB_BATTLE };
    for (int i = 0; i < 4; i++) {
        float x0 = AT[i][0], y0 = AT[i][1];
        Trap t = bag_trap(x0, x0 + 200, y0, y0 + 54, 7);
        DaBtn b = bag_btn(&BAG_PAL[i], &t);
        da_button(&b, xb_sel == BS_POCKET + i, 0);
        bag_press(&t, BS_POCKET + i, PRESS[i][0], PRESS[i][1]);
        /* the pocket's symbol (the screen's own has its arrow over it), or an item's picture for it */
        if (bag_pocket_art(i)) {
            bag_box(x0 + 8, y0 + 5, 44, BAG_PAL[i].light);
            bag_icon(i, -1 - i, x0 + 30, y0 + 27, 36);
        } else {
            bag_box(x0 + 8, y0 + 5, 44, da_mix(BAG_PAL[i].light, 0xffffff, 0.55f));
            bag_icon(i, BAG_PAL[i].sym, x0 + 30, y0 + 27, 33);
        }
        da_word(LABEL[i], (x0 + 56 + x0 + 192) / 2, y0 + 27.5f, 18, 0xffffff, BAG_PAL[i].edge, 1.8f, 1);
    }
    bag_back_known();
}
/* a card as a move's: a lighter band over a darker one, a gold edge when the arrow is on it */
static void bag_card(const Trap *t, const BagPal *p, float split, int lit)
{
    float pts[8];
    trap_pts(t, 0, t->y0, t->y1, pts);
    if (lit) da_glow(pts, 4, 0);
    da_solid(pts, 4, 0, 0x0d0a0a, 1);
    trap_pts(t, 1, t->y0 + 1, t->y1 - 1, pts);
    da_solid(pts, 4, 0, lit ? 0xfcd140 : da_mix(p->cedge, 0x000000, 0.5f), 1);
    unsigned mid = da_mix(p->light, p->cdark, 0.5f);
    trap_pts(t, 3, t->y0 + 3, split + 0.1f, pts);
    da_grad(pts, 4, 0, da_mix(p->light, mid, 0.5f), p->light, 1, t->y0 + 3, split);
    trap_pts(t, 3, split - 0.1f, t->y1 - 3, pts);
    da_grad(pts, 4, 0, p->cdark, da_mix(p->cdark, p->light, 0.5f), 1, split, t->y1 - 3);
}
/* a pocket's page: its name, the page and the game's arrows, six cards of items */
static void bag_draw_list(void)
{
    int k = bag_ui.pocket;
    const BagPal *p = &BAG_PAL[k];
    Trap head = bag_trap(866, 1272, 357, 399, 5);
    DaBtn b = bag_btn(p, &head);
    da_button(&b, 0, 0);
    bag_icon(BAG_SLOT_HEAD, bag_pocket_art(k) ? -5 - k : p->sym, 900, 378.5f, 34);
    {
        float cap = 16, s = cap / LB_CAP, x = 924;
        float wa = (LB[p->w0].w - 20) * s, wb = (LB[p->w1].w - 20) * s;
        da_word(p->w0, x + wa / 2, 378.5f, cap, 0xffffff, p->edge, 1.8f, 1);
        da_word(p->w1, x + wa + 6 + wb / 2, 378.5f, cap, 0xffffff, p->edge, 1.8f, 1);
    }
    bag_cut(bag_ui.page, 203, 217, 1184, 377.7f, 1.55f, 0, 0xffffff, 0.35f, 0.85f);
    bag_disc(1141, 378, 15, 30, 210, 20.7f);
    bag_disc(1227, 378, 15, 95, 210, 20.7f);
    bag_hit_circle(1141, 378, 17, 30, 210);
    bag_hit_circle(1227, 378, 17, 95, 210);
    for (int i = 0; i < 6; i++) {
        float x0 = i & 1 ? 1072 : 866, y0 = 407 + 61.0f * (i / 2);
        Trap t = bag_trap(x0, x0 + 200, y0, y0 + 55, 5);
        if (!(bag_ui.pills >> i & 1)) {
            float pts[8];
            trap_pts(&t, 0, t.y0, t.y1, pts);
            da_solid(pts, 4, 0, 0x101014, 0.4f);
            continue;
        }
        bag_card(&t, p, y0 + 29, xb_sel == BS_PILL + i);
        bag_box(x0 + 8, y0 + 3, 49, 0xe8ecf4);
        bag_icon(i, bag_ui.items[i], x0 + 32.5f, y0 + 27.5f, 36);
        float by = 60.0f * (i / 2);
        /* (to 37, halfway into the bottom row of p and y; 0.58: the pill's own shade stays out; the tag starts at 38) */
        float nk = bag_fit(bag_ui.name[i], 1.45f, 134);
        bag_cut(bag_ui.name[i], 20.5f + by, 37.0f + by, x0 + 125, y0 + 16.5f + 0.25f * nk, nk, 0, 0x1e0c0a, 0.58f, 0.28f);
        bag_count(bag_ui.times[i], bag_ui.count[i], 40.5f + by, 52.0f + by, x0 + 126.2f, y0 + 40.75f, 1.45f, 120, 0, 0x280804, 0.55f, 0.82f);
        bag_count(bag_ui.times[i], bag_ui.count[i], 40.5f + by, 52.0f + by, x0 + 125, y0 + 39.55f, 1.45f, 120, 0, 0xffffff, 0.55f, 0.82f);
        if (da_over(&t)) {
            float pts[8];
            trap_pts(&t, 0, t.y0, t.y1, pts);
            da_solid(pts, 4, 0, 0xffffff, 0.14f);
        }
        bag_hit(&t, i & 1 ? 240 : 80, 27 + by);
    }
    bag_back();
}
/* an item's screen: its picture large, its name, how many, what it does, and USE */
static void bag_draw_use(void)
{
    pk_nav.screen = XB_USE;
    pk_nav.n = 0;
    int k = bag_ui.pocket;
    const BagPal *p = &BAG_PAL[k];
    Trap card = bag_trap(866, 1272, 365, 521, 9);
    bag_card(&card, p, 411, 0);
    bag_box(884, 379, 86, 0xe8ecf4);
    bag_icon(BAG_SLOT_USE, bag_ui.item, 927, 422, 64);
    bag_ink_mode = 5;                       /* (the game's panel there is see-through: its shade varies across the words) */
    bag_cut(bag_ui.uname, 48, 62, 986, 388.5f, bag_fit(bag_ui.uname, 2.0f, 196), -1, 0x1e0c0a, 0.2f, 0.75f);
    bag_count(bag_ui.utimes, bag_ui.ucount, 48, 62, 1246, 388.5f, 1.75f, 70, 1, 0x1e0c0a, 0.2f, 0.75f);
    if (bag_ui.udesc[2] > bag_ui.udesc[0]) {
        float dk = bag_fit(bag_ui.udesc, 1.3f, 272);
        bag_cut(bag_ui.udesc, 86, 148, 986, 427 + 31 * dk, dk, -1, 0xffffff, 0.15f, 0.7f);
    }
    bag_ink_mode = 4;
    Trap use = bag_trap(866, 1272, 529, 587, 7);
    DaBtn ub = { use, 0x8a4e04, 0xffec82, 0xffd648, 0xf6b028, 0xe48206, 0x562c00, 0xfff4c8, 529 + 0.45f * 58, 529 + 0.83f * 58 };
    da_button(&ub, xb_sel == BS_USE, 0);
    da_word(LB_USE, 1069, 558.5f, 25, 0x562c00, 0xfff4c8, 1.8f, 1);
    bag_press(&use, BS_USE, 130, 215);
    bag_back_known();
}
