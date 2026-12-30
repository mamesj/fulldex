/* usum_party_ui.h: the battle's Pokemon screens drawn in the battle buttons' style, included by usumfix.c after
 * usum_bag_ui.h: the party as six cards beside the other buttons, and a Pokemon's choices as its card with SWITCH,
 * SUMMARY, MOVES and RESTORE under it. What they show is read by usum_party.h; the game's own status tags and held item
 * mark are copied from its screen. */

enum { PK_SEL_CARD = 140, PK_SEL_SWITCH = 150, PK_SEL_RESTORE, PK_SEL_SUMMARY, PK_SEL_MOVES, PK_SEL_LEFT,
       PK_SEL_RIGHT, PK_SEL_OTHER, PK_SEL_MOVE = 160, PK_SEL_PIP = 164, PK_SEL_HPPP = 168, PK_SEL_STATUS };
/* on the screens about one Pokemon: what can be chosen, the game's arrow's tip on it, and where a press on it goes
   (bottom px) */
static const struct PkSpot { short screen, code; float tx, ty, ax, ay; } PK_SPOT[] = {
    { XB_PICK, PK_SEL_SWITCH, 161.8f, 49.2f, 160, 130 }, { XB_PICK, PK_SEL_RESTORE, 128.5f, 165.8f, 127, 175 },
    { XB_PICK, PK_SEL_SUMMARY, 66.0f, 200.6f, 64, 210 }, { XB_PICK, PK_SEL_MOVES, 191.0f, 201.4f, 190, 210 },
    { XB_SUMMARY, PK_SEL_LEFT, 36.4f, 192.8f, 35, 210 }, { XB_SUMMARY, PK_SEL_RIGHT, 96.8f, 192.6f, 95, 210 },
    { XB_SUMMARY, PK_SEL_OTHER, 191.0f, 202.8f, 190, 210 },
    { XB_PMOVES, PK_SEL_MOVE, 62.3f, 55.6f, 78, 74 }, { XB_PMOVES, PK_SEL_MOVE + 1, 261.8f, 55.6f, 242, 74 },
    { XB_PMOVES, PK_SEL_MOVE + 2, 62.3f, 120.7f, 78, 139 }, { XB_PMOVES, PK_SEL_MOVE + 3, 261.8f, 120.9f, 242, 139 },
    { XB_PMOVES, PK_SEL_LEFT, 36.4f, 192.8f, 35, 210 }, { XB_PMOVES, PK_SEL_RIGHT, 96.8f, 192.6f, 95, 210 },
    { XB_PMOVES, PK_SEL_OTHER, 191.0f, 202.8f, 190, 210 },
    { XB_MOVEINFO, PK_SEL_PIP, 136.0f, 192.8f, 135, 199 }, { XB_MOVEINFO, PK_SEL_PIP + 1, 186.9f, 192.8f, 185, 199 },
    { XB_MOVEINFO, PK_SEL_PIP + 2, 136.0f, 212.4f, 135, 219 }, { XB_MOVEINFO, PK_SEL_PIP + 3, 186.2f, 212.4f, 185, 219 },
    { XB_RESTORE, PK_SEL_HPPP, 128.5f, 166.2f, 127, 175 }, { XB_RESTORE, PK_SEL_STATUS, 127.8f, 200.5f, 127, 210 } };
static const struct PkSpot *pk_spot(int s, int code)
{
    for (unsigned i = 0; i < sizeof PK_SPOT / sizeof *PK_SPOT; i++)
        if (PK_SPOT[i].screen == s && PK_SPOT[i].code == code) return &PK_SPOT[i];
    return NULL;
}
/* what we draw on such a screen, for our cursor (usumfix.c's pick_press moves among them as they are laid out);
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
/* a thing drawn: a press on it goes to the game's, and our cursor knows it */
static void pk_press(const Trap *t, int code)
{
    const struct PkSpot *p = pk_spot(pk_nav.screen, code);
    if (!p) return;
    bag_hit(t, p->ax, p->ay);
    pk_item(code, t->x0b, t->y0, t->x1b, t->y1, p->ax, p->ay);
}
/* where our cursor starts on screen s */
static int pk_first(int s)
{
    return s == XB_PICK ? PK_SEL_SWITCH : s == XB_MOVEINFO ? PK_SEL_PIP + pk_sub.cur : s == XB_RESTORE ? PK_SEL_HPPP : PK_SEL_OTHER;
}
/* the next of the things from the one it is on, that way (dir: DK_UP 1, DK_DOWN 2, DK_LEFT 4, DK_RIGHT 8), or -1: the
   nearest ahead, those level with it first */
static int pk_toward(const struct PkNav *v, int from, int dir)
{
    int best = -1;
    float least = 1e9f;
    for (int j = 0; j < v->n; j++) {
        if (j == from) continue;
        float ax = (v->it[from].x0 + v->it[from].x1) / 2, ay = (v->it[from].y0 + v->it[from].y1) / 2,
              bx = (v->it[j].x0 + v->it[j].x1) / 2, by = (v->it[j].y0 + v->it[j].y1) / 2;
        int across = dir & (4 | 8);
        float ahead = dir & 1 ? ay - by : dir & 2 ? by - ay : dir & 4 ? ax - bx : bx - ax;
        float gap = dir & 1 ? v->it[from].y0 - v->it[j].y1 : dir & 2 ? v->it[j].y0 - v->it[from].y1
                    : dir & 4 ? v->it[from].x0 - v->it[j].x1 : v->it[j].x0 - v->it[from].x1;
        float side = across ? fmaxf(v->it[j].y0 - v->it[from].y1, v->it[from].y0 - v->it[j].y1)
                            : fmaxf(v->it[j].x0 - v->it[from].x1, v->it[from].x0 - v->it[j].x1);
        side = fmaxf(side, 0);
        if (ahead < 4 || side > 100) continue;
        float score = fmaxf(gap, 0) + 4 * side + 0.1f * fabsf(across ? by - ay : bx - ax);
        if (score < least) { least = score; best = j; }
    }
    return best;
}
static void pk_back(float x, float y)
{
    da_round(x, y, 25, &RB_BACK, XI_BACK, xb_sel == XI_BACK);
    pk_item(XI_BACK, x - 25, y - 25, x + 25, y + 25, XI_AT[XI_BACK][0], XI_AT[XI_BACK][1]);
}

/* what the arrow is on */
static int pk_selected(int s)
{
    if (s == XB_PARTY) {
        static const float TIP[6][2] = { { 28.7f, 19.1f }, { 196.7f, 22.0f }, { 28.7f, 79.0f }, { 196.7f, 82.0f },
                                         { 28.7f, 139.0f }, { 196.5f, 142.0f } };
        for (int i = 0; i < 6; i++)
            if (pk_ui.card[i].there && xb_find_arrow(TIP[i][0], TIP[i][1])) { pk_ui.last = i; return PK_SEL_CARD + i; }
    } else {
        for (unsigned i = 0; i < sizeof PK_SPOT / sizeof *PK_SPOT; i++)
            if (PK_SPOT[i].screen == s && xb_find_arrow(PK_SPOT[i].tx, PK_SPOT[i].ty)) return PK_SPOT[i].code;
    }
    return xb_find_arrow(XI_TIP[XI_BACK][0], XI_TIP[XI_BACK][1]) ? XI_BACK : -1;
}

/* ================================================================== letters of our own (usum_labels.h's TX) */
static int tx_find(unsigned c)
{
    int lo = 0, hi = TX_N - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (TX[m].c < c) lo = m + 1;
        else if (TX[m].c > c) hi = m - 1;
        else return m;
    }
    return -1;
}
/* UTF-8 as UTF-16 (the screen's words come as that already) */
static const uint16_t *tx_u(const char *s)
{
    static uint16_t ring[8][48];
    static int at;
    uint16_t *o = ring[at = (at + 1) & 7];
    int n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && n < 47; ) {
        unsigned c = *p++;
        if (c >= 0xE0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
        else if (c >= 0xC0 && p[0]) { c = (c & 31) << 6 | (p[0] & 63); p++; }
        o[n++] = (uint16_t)c;
    }
    o[n] = 0;
    return o;
}
/* whether all of a string can be drawn */
static int tx_has(const uint16_t *s)
{
    int n = 0;
    for (; s[n]; n++) if (s[n] != ' ' && tx_find(s[n]) < 0) return 0;
    return n > 0;
}
/* its width at font size (design px) */
static float tx_width(const uint16_t *s, float size)
{
    float w = 0;
    for (; *s; s++) {
        int i = *s == ' ' ? -1 : tx_find(*s);
        w += *s == ' ' ? TX_SPACE : i < 0 ? 0 : TX[i].adv;
    }
    return w * size / 32.0f;
}
/* a string at (x, y), y the middle of its capitals: align -1 from its left, 0 centred, 1 to its right. Its edge (design
   px, none 0) under all of it first. Wider than room (0: any), it is made smaller. Returns the width drawn */
static float tx_draw(const uint16_t *s, float x, float y, float size, int align, unsigned fill, unsigned line, float edge,
                     float room)
{
    float w = tx_width(s, size);
    if (room > 0 && w > room) { size *= room / w; w = room; }
    float k = size / 32.0f;                     /* design px a texel */
    float left = align < 0 ? x : align > 0 ? x - w : x - w / 2;
    for (int pass = edge > 0 ? 0 : 1; pass < 2; pass++) {
        float pen = left;
        for (const uint16_t *c = s; *c; c++) {
            if (*c == ' ') { pen += TX_SPACE * k; continue; }
            int i = tx_find(*c);
            if (i < 0) continue;
            float gx = pen + TX[i].left * k, gy = y - TX[i].mid * k;
            pen += TX[i].adv * k;
            Quad *q = q_add(K_SOLID, DX(gx), DY(gy), TX[i].w * k * da_s, TX[i].h * k * da_s);
            if (!q) return w;
            q_src(q, 0, 0, TX[i].w, TX[i].h);
            q->ext[7][0] = 1; q->ext[7][1] = (float)(LB_AX + TX[i].x); q->ext[7][2] = (float)(LB_AY + TX[i].y);
            q->ext[7][3] = LB_STEPS;
            q->misc[1] = pass ? 0 : fminf(edge / k, 6.0f);
            da_hex(q, pass ? fill : line, 1);
            if (da_what) { q->col2[0] = (float)da_what; q->col2[3] = 1; }
        }
    }
    return w;
}

/* ================================================================== pieces */
/* a capsule: its ends round */
static void pk_capsule(float x0, float y0, float x1, float y1, unsigned rgb, float a)
{
    if (x1 - x0 < y1 - y0) x1 = x0 + (y1 - y0);
    float r = (y1 - y0) / 2, pts[4] = { DX(x0), DY(y0), DX(x1), DY(y1) };
    Quad *q = da_shape(K_SOLID, pts, 2, 0, 0);
    if (!q) return;
    q->info[1] = 0;
    q->ext[5][0] = r * da_s; q->ext[5][3] = 1;
    q->ext[6][0] = DX(x0 + r); q->ext[6][1] = DX(x1 - r); q->ext[6][2] = DY((y0 + y1) / 2); q->ext[6][3] = r * da_s;
    da_hex(q, rgb, a);
}
/* an HP bar as the game's: green above half, yellow above a fifth, else red */
static void pk_hpbar(float x0, float y0, float w, float h, float r)
{
    pk_capsule(x0, y0, x0 + w, y0 + h, 0xe8e8e8, 1);
    pk_capsule(x0 + 1.5f, y0 + 1.5f, x0 + w - 1.5f, y0 + h - 1.5f, 0x2c2e34, 1);
    tx_draw(tx_u("HP"), x0 + 13, y0 + h / 2 + 0.5f, h - 0.5f, 0, 0xececec, 0, 0, 0);
    float a = x0 + 25, b = x0 + w - 4;
    pk_capsule(a, y0 + 3.5f, b, y0 + h - 3.5f, 0x606268, 1);
    if (r <= 0) return;
    unsigned col = r > 0.5f ? 0x1ad028 : r > 0.2f ? 0xf6c400 : 0xe82c1c;
    unsigned top = r > 0.5f ? 0x82fa78 : r > 0.2f ? 0xffea6e : 0xff8068;
    float e = a + fmaxf(6.0f, (b - a) * (r > 1 ? 1 : r));
    pk_capsule(a, y0 + 3.5f, e, y0 + h - 3.5f, col, 1);
    pk_capsule(a + 1, y0 + 4, e - 1, y0 + h / 2, top, 1);
}
/* one of the game's own pieces (the bottom screen's (sx0, sy0)-(sx1, sy1)) with its left middle at (x, y), h high */
static void pk_copy(float x, float y, float h, float sx0, float sy0, float sx1, float sy1, float r)
{
    if (sy1 <= sy0 || sx1 <= sx0) return;
    float k = h / (sy1 - sy0);
    da_art(x, y - h / 2, x + (sx1 - sx0) * k, y + h / 2, sx0, sy0, sx1, sy1, r);
}
/* the held item's mark as the card at (ox, oy) of the screen has it, centred on (x, y) */
static void pk_mark(float x, float y, float h, float sx0, float sy0)
{
    pk_copy(x - h * 9 / 22, y, h, sx0, sy0, sx0 + 9, sy0 + 11, h * 0.18f);
}
/* Pokemon icon k from the ROM, its 40 px across drawn wide design px, centred on (x, y), greyed for a fainted one */
static void pk_icon(int slot, int k, int grey, float x, float y, float wide)
{
    const unsigned char *p = pk_icon_px(k);
    if (!p) return;
    int x0 = 40, y0 = 30, x1 = 0, y1 = 0;
    for (int j = 0; j < 30; j++)
        for (int i = 0; i < 40; i++)
            if (p[4 * (40 * j + i) + 3]) { if (i < x0) x0 = i; if (i + 1 > x1) x1 = i + 1; if (j < y0) y0 = j; if (j + 1 > y1) y1 = j + 1; }
    if (x1 <= x0) return;
    float side = (float)(x1 - x0 > y1 - y0 ? x1 - x0 : y1 - y0);
    bag_icon(slot, (grey ? 2 : 1) * PK_ITEM + k, x, y, side * wide / 40);
}
/* a name: the Pokemon's own (from the game's memory) in our letters, else the screen's, cut out */
static void pk_name(const PkCard *c, float x, float y, float size, float room, int sex_after)
{
    const PkMon *m = c->slot >= 0 ? &pk_mon[c->slot] : NULL;
    float w;
    if (m && tx_has(m->nick))
        w = tx_draw(m->nick, x, y, size, -1, 0x16100c, 0, 0, room - (sex_after && m->gender < 2 ? size * 0.7f : 0));
    else {
        float k = fminf(size / 17.0f, room / (c->name[2] - c->name[0] + 1.5f));
        bag_cut(c->name, c->name[1] - 1, c->name[3] + 1, x, y, k, -1, 0x16100c, 0.58f, 0.28f);
        w = (c->name[2] - c->name[0]) * k;
    }
    if (sex_after && m && m->gender < 2)
        tx_draw(tx_u(m->gender ? "\xe2\x99\x80" : "\xe2\x99\x82"), x + w + 5, y, size * 0.82f, -1,
                m->gender ? 0xe8463c : 0x1a70e0, 0xffffff, 1, 0);
}
static const BagPal PK_GREEN = { 0x3ca84c, 0xace88c, 0x248030, 0x166024, 0x248030, 0x166024, 0, 0, 0 };
static const BagPal PK_RED = { 0xdd4a30, 0xf69680, 0x962418, 0xa02818, 0x962418, 0xa02818, 0, 0, 0 };

/* ================================================================== the party */
/* the panel's top and foot: should Battle Button Size grow it past the picture, it moves up */
static void pk_fit(float foot)
{
    float low = top_rect[1] + top_rect[3] - 4;
    if (top_seen && DY(foot) > low) da_y -= DY(foot) - low;
}
/* the game's card, as it is, for one whose numbers or icon are not made out (an egg) */
static void pk_raw_card(int i, float x0, float y0)
{
    float ox = (float)pk_ox(i), oy = (float)pk_oy(i);
    da_art(x0, y0 + 6, x0 + 240, y0 + 80, ox < 1 ? 0 : ox + 1, oy + 4, ox + 155, oy + 53, 12);
}
static void pk_draw_card(int i)
{
    const PkCard *c = &pk_ui.card[i];
    float x0 = 784 + 248.0f * (i & 1), y0 = 440 + 90.0f * (i / 2);
    int lit = xb_sel == PK_SEL_CARD + i;
    Trap t = bag_trap(x0, x0 + 240, y0, y0 + 84, 5);
    if (!c->icon || c->hp < 0 || c->max <= 0) {
        float pts[8];
        trap_pts(&t, 0, t.y0, t.y1, pts);
        if (lit) da_glow(pts, 4, 0);
        pk_raw_card(i, x0, y0);
        bag_hit(&t, pk_ox(i) + 80.0f, pk_oy(i) + 28.0f);
        return;
    }
    const BagPal *p = c->red ? &PK_RED : &PK_GREEN;
    bag_card(&t, p, y0 + 40, lit);
    bag_box(x0 + 9, y0 + 9, 66, c->hp == 0 ? 0xfad6d0 : 0xe8eee6);
    pk_icon(i, c->icon, c->hp == 0, x0 + 42, y0 + 41, 68);
    pk_name(c, x0 + 82, y0 + 22, 26, 150, 1);
    pk_hpbar(x0 + 82, y0 + 46, 148, 14, (float)c->hp / c->max);
    char num[16];
    snprintf(num, sizeof num, "%d/%d", c->hp, c->max);
    tx_draw(tx_u(num), x0 + 232, y0 + 70.5f, 20, 1, 0xffffff, 0x181414, 2, 0);
    if (c->tag)     /* (in the level's place, as the game has it) */
        pk_copy(x0 + 80, y0 + 70, 15, c->tagbox[0], c->tagbox[1], c->tagbox[2], c->tagbox[3], 1.5f);
    else if (c->level > 0) {
        snprintf(num, sizeof num, "Lv.%d", c->level);
        tx_draw(tx_u(num), x0 + 84, y0 + 70.5f, 17, -1, 0xffffff, p->cdark, 1.5f, 0);
    }
    if (c->held) pk_mark(x0 + 70, y0 + 66, 17, pk_ox(i) + 28.0f, pk_oy(i) + 29.0f);
    if (da_over(&t)) {
        float pts[8];
        trap_pts(&t, 0, t.y0, t.y1, pts);
        da_solid(pts, 4, 0, 0xffffff, 0.14f);
    }
    bag_hit(&t, pk_ox(i) + 80.0f, pk_oy(i) + 28.0f);
}
static void pk_draw_list(void)
{
    pk_fit(704);
    Trap head = bag_trap(784, 1272, 390, 432, 5);
    DaBtn hb = { head, 0x165c28, 0x96e296, 0x60c468, 0x3ca84c, 0x2c8c3c, 0xffffff, 0x165c28, 390 + 0.45f * 42, 390 + 0.83f * 42 };
    da_button(&hb, 0, 0);
    bag_icon(BAG_SLOT_HEAD, 4, 813, 411, 30);         /* (item 4: the Poke Ball) */
    float w = tx_draw(tx_u("POK\xc3\x89MON"), 836, 411.5f, 25, -1, 0xffffff, 0x165c28, 2, 0);
    if (pk_ui.msg[2] > pk_ui.msg[0]) {
        float k = bag_fit(pk_ui.msg, 1.3f, 1254 - 848 - w);
        bag_cut(pk_ui.msg, pk_ui.msg[1] - 0.75f, pk_ui.msg[3] + 0.75f, 1256, 411.5f, k, 1, 0xffffff, 0.45f, 0.75f);
    }
    for (int i = 0; i < 6; i++) {
        float x0 = 784 + 248.0f * (i & 1), y0 = 440 + 90.0f * (i / 2);
        if (pk_ui.card[i].there) { pk_draw_card(i); continue; }
        Trap t = bag_trap(x0, x0 + 240, y0, y0 + 84, 5);
        float pts[8];
        trap_pts(&t, 0, t.y0, t.y1, pts);
        da_solid(pts, 4, 0, 0x101014, 0.4f);
    }
    da_round(752, 666, 25, &RB_BACK, XI_BACK, xb_sel == XI_BACK);
}

/* ================================================================== a Pokemon's choices */
static const unsigned PK_TYPE[18] = { 0x9c9c78, 0xc03028, 0x8090e8, 0xa040a0, 0xc8a850, 0xb09838, 0xa8b820, 0x705898,
    0x8c8caa, 0xee6028, 0x5090f0, 0x60b840, 0xe4b010, 0xe84880, 0x78c8c8, 0x6848e8, 0x685040, 0xe888ac };
/* a type's badge, its left middle at (x, y), h high: its width */
static const uint16_t *pk_type_name(int type)
{
    static uint16_t name[18][16];
    if (type < 0 || type > 17) return NULL;
    if (!name[type][0]) {
        pk_text(PK_T_TYPES, type, name[type], 15);
        for (int i = 0; name[type][i]; i++) if (name[type][i] >= 'a' && name[type][i] <= 'z') name[type][i] -= 32;
    }
    return tx_has(name[type]) ? name[type] : NULL;
}
static float pk_badge_width(int type, float h)
{
    const uint16_t *name = pk_type_name(type);
    return name ? tx_width(name, h * 0.82f) + h * 0.9f : 0;
}
static float pk_badge(float x, float y, int type, float h)
{
    const uint16_t *name = pk_type_name(type);
    if (!name) return 0;
    unsigned col = PK_TYPE[type];
    float size = h * 0.82f, w = pk_badge_width(type, h);
    pk_capsule(x, y - h / 2, x + w, y + h / 2, 0xf5f5f5, 1);
    pk_capsule(x + 1.5f, y - h / 2 + 1.5f, x + w - 1.5f, y + h / 2 - 1.5f, col, 1);
    pk_capsule(x + 3, y - h / 2 + 2.5f, x + w - 3, y - 0.5f, da_mix(col, 0xffffff, 0.3f), 1);
    tx_draw(name, x + w / 2, y + 0.5f, size, 0, 0xffffff, da_mix(col, 0x000000, 0.45f), 1, 0);
    return w;
}
/* a button under the card: our word, or the game's own cut from its screen (box), dimmed when it cannot be used */
static void pk_button(const Trap *t, const unsigned pal[5], const char *word, const float *box, float size, unsigned ink,
                      unsigned rim, int lit, int off, int code)
{
    float h = t->y1 - t->y0, y = (t->y0 + t->y1) / 2;
    DaBtn b = { *t, pal[0], pal[1], pal[2], pal[3], pal[4], ink, rim, t->y0 + 0.45f * h, t->y0 + 0.83f * h };
    da_button(&b, lit, off ? 0.62f : 0);
    unsigned fill = off ? da_mix(ink, 0x8a8a90, 0.55f) : ink, edge = off ? da_mix(rim, 0x50505a, 0.6f) : rim;
    float room = t->x1b - t->x0b - 26;
    if (word) tx_draw(tx_u(word), (t->x0b + t->x1b) / 2, y, size, 0, fill, edge, 2, room);
    else if (box && box[2] > box[0]) {
        float k = bag_fit(box, size / 16.0f, room);
        for (int o = 0; o < 5; o++)             /* (their edge first, four ways round) */
            bag_cut(box, box[1] - 0.75f, box[3] + 0.75f, (t->x0b + t->x1b) / 2 + (o == 4 ? 0 : o & 1 ? 1.5f : -1.5f),
                    y + (o == 4 ? 0 : o & 2 ? 1.5f : -1.5f), k, 0, o == 4 ? fill : edge, 0.45f, 0.2f);
    }
    pk_press(t, code);
}
static const unsigned PK_STEEL[5] = { 0x283a5c, 0xbcd6f8, 0x8cb4e8, 0x548ad0, 0x406eb0 };
static const unsigned PK_GOLDBAR[5] = { 0x8a4e04, 0xffec82, 0xffd648, 0xf6b028, 0xe48206 };
static void pk_draw_pick(void)
{
    const PkCard *c = &pk_ui.pick;
    const PkMon *m = c->slot >= 0 ? &pk_mon[c->slot] : NULL;
    pk_fit(710);
    int fnt = c->red || (c->hp == 0);
    const BagPal *p = fnt ? &PK_RED : &PK_GREEN;
    Trap card = bag_trap(866, 1272, 374, 588, 9);
    bag_card(&card, p, 430, 0);
    bag_box(884, 386, 98, fnt ? 0xfad6d0 : 0xe8eee6);
    pk_icon(BAG_SLOT_USE, c->icon, fnt, 933, 435, 104);
    if (c->held) pk_mark(974, 474, 22, 171.5f, 90.0f);
    float room = c->level > 0 ? 178 : 262;
    pk_name(c, 994, 404, 34, room, 1);
    char num[24];
    if (c->level > 0) {
        snprintf(num, sizeof num, "Lv.%d", c->level);
        tx_draw(tx_u(num), 1250, 405, 23, 1, 0x16100c, 0, 0, 0);
    }
    /* its types (the icon's form's) */
    if (c->icon) {
        float x = 996, w = pk_badge(x, 451, pk_who[c->icon].type[0], 24);
        if (pk_who[c->icon].type[1] != pk_who[c->icon].type[0]) pk_badge(x + w + 5, 451, pk_who[c->icon].type[1], 24);
    }
    pk_hpbar(996, 476, 254, 18, c->max > 0 && c->hp >= 0 ? (float)c->hp / c->max : c->bar);
    if (c->max > 0 && c->hp >= 0) {
        snprintf(num, sizeof num, "%d/%d", c->hp, c->max);
        tx_draw(tx_u(num), 1251, 513, 27, 1, 0xffffff, 0x181414, 2, 0);
    }
    if (c->tag) pk_copy(996, 512, 18, c->tagbox[0], c->tagbox[1], c->tagbox[2], c->tagbox[3], 1.5f);
    /* its ability and held item (its form's ability, if not the one it has as itself, as after Mega Evolution) */
    if (m) {
        uint16_t abil[32], item[32];
        int a = c->form != m->form && c->icon ? pk_who[c->icon].abil : m->ability;
        pk_text(PK_T_ABILITIES, a, abil, 31);
        if (tx_has(abil)) {
            tx_draw(tx_u("Ability"), 890, 539, 21, -1, 0xc4f4b0, 0, 0, 0);
            tx_draw(abil, 966, 539, 22, -1, 0xffffff, fnt ? 0x5a0e08 : 0x0c3a14, 1, 290);
        }
        item[0] = 0;
        if (!c->held) { memcpy(item, tx_u("None"), 5 * sizeof *item); }
        else if (m->item) pk_text(PK_T_ITEMS, m->item, item, 31);
        if (tx_has(item)) {
            tx_draw(tx_u("Item"), 890, 567, 21, -1, 0xc4f4b0, 0, 0, 0);
            tx_draw(item, 966, 567, 22, -1, 0xffffff, fnt ? 0x5a0e08 : 0x0c3a14, 1, 290);
        }
    }
    Trap sum = bag_trap(866, 996, 596, 640, 4), mov = bag_trap(1004, 1134, 596, 640, 4), res = bag_trap(1142, 1272, 596, 640, 4);
    Trap sw = bag_trap(866, 1272, 650, 708, 7);
    pk_button(&sum, PK_STEEL, "SUMMARY", NULL, 24, 0xffffff, 0x182c54, xb_sel == PK_SEL_SUMMARY, 0, PK_SEL_SUMMARY);
    pk_button(&mov, PK_STEEL, "MOVES", NULL, 24, 0xffffff, 0x182c54, xb_sel == PK_SEL_MOVES, 0, PK_SEL_MOVES);
    pk_button(&res, PK_STEEL, "RESTORE", NULL, 24, 0xffffff, 0x182c54, xb_sel == PK_SEL_RESTORE, pk_ui.restore_off, PK_SEL_RESTORE);
    float lw = pk_ui.label[2] - pk_ui.label[0];
    pk_button(&sw, PK_GOLDBAR, pk_ui.can_switch && lw > 44 ? "SWITCH" : NULL, pk_ui.label, 34, 0x562c00, 0xfff4c8,
              xb_sel == PK_SEL_SWITCH, !pk_ui.can_switch, PK_SEL_SWITCH);
    pk_back(832, 678);
}

/* ================================================================== a summary, its moves, a move's details, Restore */
/* the screen's words cut out, light ink (as these screens have it), in rgb; wider than room, smaller */
static float pk_cut(const float *box, float x, float y, float k, int align, unsigned rgb, float room)
{
    if (box[2] <= box[0]) return 0;
    k = bag_fit(box, k, room);
    bag_cut(box, box[1] - 0.75f, box[3] + 0.75f, x, y, k, align, rgb, 0.45f, 0.75f);
    return (box[2] - box[0]) * k;
}
static const PkMon *pk_sub_mon(void) { return pk_sub.slot >= 0 && pk_sub.slot < pk_nmon ? &pk_mon[pk_sub.slot] : NULL; }
/* the Pokemon's name (its own from memory, else the screen's), its gender after */
static void pk_sub_name(float x, float y, float size, float room, unsigned ink)
{
    const PkMon *m = pk_sub_mon();
    float w = 0;
    if (m && tx_has(m->nick)) w = tx_draw(m->nick, x, y, size, -1, ink, 0, 0, room - size * 0.7f);
    else w = pk_cut(pk_sub.name, x, y, size / 17.0f, -1, ink, room - size * 0.7f);
    if (m && m->gender < 2)
        tx_draw(tx_u(m->gender ? "\xe2\x99\x80" : "\xe2\x99\x82"), x + w + 5, y, size * 0.82f, -1,
                m->gender ? 0xe8463c : 0x1a70e0, 0xffffff, 1, 0);
}
static int pk_fainted(void)
{
    const PkMon *m = pk_sub_mon();
    for (int i = 0; i < 6; i++)
        if (pk_ui.card[i].there && m && pk_ui.card[i].slot == pk_sub.slot) return pk_ui.card[i].red || !pk_ui.card[i].hp;
    return pk_sub.bar == 0;
}
/* the top of a card about the Pokemon, from row y0: its icon, name, types and status */
static void pk_head(float y0, int fnt)
{
    bag_box(880, y0 + 8, 58, fnt ? 0xfad6d0 : 0xe8eee6);
    if (pk_sub.icon) pk_icon(BAG_SLOT_USE, pk_sub.icon, fnt, 909, y0 + 37, 62);
    pk_sub_name(948, y0 + 22, 28, 222, 0x16100c);
    if (pk_sub.icon) {
        float x = 950, w = pk_badge(x, y0 + 53, pk_who[pk_sub.icon].type[0], 20);
        if (pk_who[pk_sub.icon].type[1] != pk_who[pk_sub.icon].type[0]) pk_badge(x + w + 5, y0 + 53, pk_who[pk_sub.icon].type[1], 20);
    }
    if (pk_sub.tag[2] > pk_sub.tag[0]) pk_copy(1170, y0 + 53, 18, pk_sub.tag[0], pk_sub.tag[1], pk_sub.tag[2], pk_sub.tag[3], 1.5f);
}
/* a triangle pointing left or right */
static void pk_tri(float x, float y, float s, int right, unsigned rgb)
{
    float d = right ? 1.0f : -1.0f, pts[6] = { DX(x - d * s * 0.55f), DY(y - s * 0.75f), DX(x + d * s * 0.7f), DY(y),
                                               DX(x - d * s * 0.55f), DY(y + s * 0.75f) };
    da_solid(pts, 3, 1.5f * da_s, rgb, 1);
}
/* the row under a summary or its moves: the party's others, the other of the two, and back */
static void pk_row(const char *other)
{
    for (int i = 0; i < 2; i++) {
        Trap t = bag_trap(866 + 76.0f * i, 934 + 76.0f * i, 650, 708, 4);
        int off = pk_sub.grey[i], code = i ? PK_SEL_RIGHT : PK_SEL_LEFT;
        pk_button(&t, PK_STEEL, "", NULL, 24, 0xffffff, 0x182c54, xb_sel == code, off, code);
        pk_tri((t.x0b + t.x1b) / 2, 679, 13, i, off ? 0x9aa4b8 : 0xffffff);
    }
    Trap o = bag_trap(1018, 1272, 650, 708, 7);
    pk_button(&o, PK_STEEL, other, NULL, 28, 0xffffff, 0x182c54, xb_sel == PK_SEL_OTHER, 0, PK_SEL_OTHER);
    pk_back(832, 678);
}
static void pk_draw_summary(void)
{
    pk_fit(710);
    int fnt = pk_fainted();
    const BagPal *p = fnt ? &PK_RED : &PK_GREEN;
    Trap card = bag_trap(866, 1272, 318, 640, 9);
    bag_card(&card, p, 390, 0);
    pk_head(318, fnt);
    unsigned lab = fnt ? 0xffcfc6 : 0xc4f4b0, edge = fnt ? 0x5a0e08 : 0x0c3a14;
    if (pk_sub.lv[2] > pk_sub.lv[0]) {
        float w = pk_cut(pk_sub.lv, 1256, 340, 1.6f, 1, 0x16100c, 80);
        tx_draw(tx_u("Lv."), 1252 - w, 341, 20, 1, 0x16100c, 0, 0, 0);
    }
    tx_draw(tx_u("HP"), 882, 409, 21, -1, lab, 0, 0, 0);
    pk_hpbar(924, 402, 216, 14, pk_sub.bar);
    pk_cut(pk_sub.hp, 1258, 409, 1.55f, 1, 0xffffff, 112);
    tx_draw(tx_u("EXP"), 882, 432, 17, -1, lab, 0, 0, 0);
    pk_capsule(924, 428, 1140, 437, 0xe8e8e8, 1);
    pk_capsule(925.5f, 429.5f, 1138.5f, 435.5f, 0x2c2e34, 1);
    if (pk_sub.exp > 0.02f) pk_capsule(925.5f, 429.5f, 925.5f + 213 * fminf(pk_sub.exp, 1), 435.5f, 0x38a8f0, 1);
    pk_cut(pk_sub.next, 1258, 432, 1.4f, 1, 0xffffff, 112);
    static const char *const STAT[5] = { "Attack", "Defense", "Sp. Atk", "Sp. Def", "Speed" };
    static const int AT[5][2] = { { 0, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 }, { 0, 2 } };
    for (int i = 0; i < 5; i++) {
        float x = AT[i][0] ? 1076 : 882, y = 457 + 25.0f * AT[i][1];
        tx_draw(tx_u(STAT[i]), x, y, 21, -1, lab, 0, 0, 0);
        pk_cut(pk_sub.stat[i], x + 178, y, 1.55f, 1, 0xffffff, 60);
    }
    float line[8];
    rect_pts(882, 522, 1256, 524, 0, line);
    da_solid(line, 4, 0, 0xffffff, 0.25f);
    tx_draw(tx_u("Ability"), 882, 540, 21, -1, lab, 0, 0, 0);
    pk_cut(pk_sub.abil, 966, 540, 1.5f, -1, 0xffffff, 292);
    float wide = 1;
    for (int i = 0; i < 2; i++) if (pk_sub.desc[i][2] - pk_sub.desc[i][0] > wide) wide = pk_sub.desc[i][2] - pk_sub.desc[i][0];
    float k = fminf(1.5f, 374.0f / (wide + 1.5f));
    for (int i = 0; i < 2; i++) {       /* (lines start where theirs do, so they stay aligned) */
        float box[4];
        memcpy(box, pk_sub.desc[i], sizeof box);
        if (box[2] > box[0]) bag_cut(box, 117.0f + 19 * i, 136.0f + 19 * i, 882 + (box[0] - pk_sub.desc[0][0]) * k,
                                     564 + fminf(19.0f * k, 25.0f) * i, k, -1, 0xeef6ea, 0.45f, 0.75f);
    }
    tx_draw(tx_u("Item"), 882, 621, 21, -1, lab, 0, 0, 0);
    /* the game's arrow on the other-Pokemon arrows reaches up into this line: then our letters if the memory's name is
       as wide as the screen's words, else those cut short of the arrow */
    float item[4];
    memcpy(item, pk_sub.item, sizeof item);
    int under = xb_find_arrow(36.4f, 192.8f) || xb_find_arrow(96.8f, 192.6f);
    uint16_t held[32];
    held[0] = 0;
    if (under) {
        const PkMon *m = pk_sub_mon();
        pk_ink(36, 162, 184, 176, 1, 160, item);
        if (m && m->item) pk_text(PK_T_ITEMS, m->item, held, 31);
    }
    float fits = tx_has(held) && item[2] > item[0] ? tx_width(held, 16) / (item[2] - item[0]) : 0;
    if (fits > 0.95f && fits < 1.25f) tx_draw(held, 966, 621, 22, -1, 0xffffff, 0, 0, 292);    /* (no edge, as theirs) */
    else if (item[2] > item[0]) pk_cut(item, 966, 621, 1.5f, -1, 0xffffff, 292);
    else tx_draw(tx_u("None"), 966, 621, 22, -1, 0xffffff, edge, 1, 0);
    pk_row("CHECK MOVES");
}
/* a move's name: the game's memory's in our letters, should it be about as wide as the screen's; else the screen's, cut
   (light: the details' light ink; else the moves' dark) */
static float pk_move_name(int k, const float *box, float x, float y, float size, float room, int align, int light)
{
    const PkMon *m = pk_sub_mon();
    uint16_t name[24];
    name[0] = 0;
    if (m && k >= 0 && m->move[k]) pk_text(PK_T_MOVES, m->move[k], name, 23);
    float ours = tx_has(name) ? tx_width(name, 16) : 0, theirs = box[2] - box[0];
    if (ours > 0 && (theirs <= 0 || (ours / theirs > 0.82f && ours / theirs < 1.3f)))
        return tx_draw(name, x, y, size, align, 0xffffff, 0x1a1414, 2.2f, room);
    if (box[2] <= box[0]) return 0;
    float fit = bag_fit(box, size / 15.0f, room);
    if (light) { bag_cut(box, box[1] - 0.75f, box[3] + 0.75f, x, y, fit, align, 0xffffff, 0.45f, 0.75f); return theirs * fit; }
    for (int o = 0; o < 5; o++)             /* (their edge first, four ways round) */
        bag_cut(box, box[1] - 0.75f, box[3] + 0.75f, x + (o == 4 ? 0 : o & 1 ? 1.5f : -1.5f),
                y + (o == 4 ? 0 : o & 2 ? 1.5f : -1.5f), fit, align, o == 4 ? 0xffffff : 0x1a1414, 0.45f, 0.2f);
    return theirs * fit;
}
static int pk_move_kind(int k)
{
    const PkMon *m = pk_sub_mon();
    return m && k >= 0 && k < 4 ? pk_move_type(m->move[k]) : -1;
}
static void pk_move_card(int k)
{
    float x0 = 866 + 207.0f * (k & 1), y0 = 466 + 90.0f * (k / 2);
    Trap t = bag_trap(x0, x0 + 199, y0, y0 + 82, 5);
    float pts[8];
    trap_pts(&t, 0, t.y0, t.y1, pts);
    if (!pk_sub.there[k]) { da_solid(pts, 4, 0, 0x101014, 0.4f); return; }
    int type = pk_move_kind(k), lit = xb_sel == PK_SEL_MOVE + k;
    unsigned col = type >= 0 ? PK_TYPE[type] : 0x3ca84c;
    if (lit) da_glow(pts, 4, 0);
    da_solid(pts, 4, 0, 0x0d0a0a, 1);
    trap_pts(&t, 1, t.y0 + 1, t.y1 - 1, pts);
    da_solid(pts, 4, 0, lit ? 0xfcd140 : da_mix(col, 0x000000, 0.55f), 1);
    trap_pts(&t, 3, t.y0 + 3, t.y1 - 3, pts);
    da_grad(pts, 4, 0, da_mix(col, 0xffffff, 0.22f), da_mix(col, 0x000000, 0.28f), 1, t.y0 + 3, t.y1 - 3);
    pk_move_name(k, pk_sub.mname[k], x0 + 99.5f, y0 + 24, 27, 180, 0, 0);
    if (type >= 0) pk_badge(x0 + 12, y0 + 59, type, 20);
    float w = 0;
    if (pk_sub.pp[k][2] > pk_sub.pp[k][0]) {
        float fit = bag_fit(pk_sub.pp[k], 1.45f, 84);   /* (their green is dark at the foot: only the ink) */
        for (int o = 0; o < 5; o++)
            bag_cut(pk_sub.pp[k], pk_sub.pp[k][1] - 0.75f, pk_sub.pp[k][3] + 0.75f, x0 + 188 + (o == 4 ? 0 : o & 1 ? 1.2f : -1.2f),
                    y0 + 59.5f + (o == 4 ? 0 : o & 2 ? 1.2f : -1.2f), fit, 1, o == 4 ? 0xffffff : 0x1a1414, 0.34f, 0.16f);
        w = (pk_sub.pp[k][2] - pk_sub.pp[k][0]) * fit;
    }
    tx_draw(tx_u("PP"), x0 + 180 - w, y0 + 59.5f, 19, 1, 0xffffff, 0x1a1414, 1.8f, 0);
    if (da_over(&t)) { trap_pts(&t, 0, t.y0, t.y1, pts); da_solid(pts, 4, 0, 0xffffff, 0.14f); }
    pk_press(&t, PK_SEL_MOVE + k);
}
static void pk_draw_pmoves(void)
{
    pk_fit(710);
    int fnt = pk_fainted();
    Trap card = bag_trap(866, 1272, 384, 458, 7);
    bag_card(&card, fnt ? &PK_RED : &PK_GREEN, 455, 0);
    pk_head(384, fnt);
    for (int k = 0; k < 4; k++) pk_move_card(k);
    pk_row("SUMMARY");
}
static void pk_draw_moveinfo(void)
{
    pk_fit(710);
    int fnt = pk_fainted(), cur = pk_sub.cur;
    const BagPal *p = fnt ? &PK_RED : &PK_GREEN;
    Trap card = bag_trap(866, 1272, 318, 640, 9);
    bag_card(&card, p, 390, 0);
    pk_head(318, fnt);
    unsigned lab = fnt ? 0xffcfc6 : 0xc4f4b0;
    int type = pk_move_kind(cur);
    float wide = pk_move_name(cur, pk_sub.dname, 882, 415, 30, 172, -1, 1), pp = 1258;
    if (pk_sub.dpp[2] > pk_sub.dpp[0]) {
        float w = pk_cut(pk_sub.dpp, 1258, 415, 1.55f, 1, 0xffffff, 90);
        tx_draw(tx_u("PP"), 1250 - w, 416, 20, 1, lab, 0, 0, 0);
        pp = 1250 - w - tx_width(tx_u("PP"), 20);
    }
    if (type >= 0) pk_badge(fminf(882 + wide + 12, pp - 8 - pk_badge_width(type, 20)), 415, type, 20);
    float line[8];
    rect_pts(882, 438, 1256, 440, 0, line);
    da_solid(line, 4, 0, 0xffffff, 0.25f);
    tx_draw(tx_u("Category"), 882, 461, 21, -1, lab, 0, 0, 0);
    pk_copy(988, 461, 26, 15, 92, 57, 109, 1.5f);
    pk_cut(pk_sub.cat, 1060, 461, 1.55f, -1, 0xffffff, 196);
    tx_draw(tx_u("Power"), 882, 491, 21, -1, lab, 0, 0, 0);
    pk_cut(pk_sub.power, 1056, 491, 1.55f, 1, 0xffffff, 60);
    tx_draw(tx_u("Accuracy"), 1076, 491, 21, -1, lab, 0, 0, 0);
    pk_cut(pk_sub.acc, 1258, 491, 1.55f, 1, 0xffffff, 60);
    rect_pts(882, 510, 1256, 512, 0, line);
    da_solid(line, 4, 0, 0xffffff, 0.25f);
    float left = 320;
    wide = 1;
    for (int i = 0; i < 3; i++) if (pk_sub.line[i][2] > pk_sub.line[i][0]) {
        if (pk_sub.line[i][2] - pk_sub.line[i][0] > wide) wide = pk_sub.line[i][2] - pk_sub.line[i][0];
        left = fminf(left, pk_sub.line[i][0]);
    }
    float k = fminf(1.55f, 374.0f / (wide + 3));
    for (int i = 0; i < 3; i++) if (pk_sub.line[i][2] > pk_sub.line[i][0])
        bag_cut(pk_sub.line[i], 120.0f + 19 * i, 139.0f + 19 * i, 882 + (pk_sub.line[i][0] - left) * k, 535 + 19.0f * k * i, k, -1,
                0xeef6ea, 0.45f, 0.75f);
    for (int i = 0; i < 4; i++) {          /* the moves, to see another */
        float x0 = 866 + 207.0f * (i & 1), y0 = 648 + 33.0f * (i / 2);
        Trap t = bag_trap(x0, x0 + 199, y0, y0 + 29, 3);
        const PkMon *m = pk_sub_mon();
        uint16_t name[24];
        name[0] = 0;
        if (m && m->move[i]) pk_text(PK_T_MOVES, m->move[i], name, 23);
        int on = i == cur, lit = xb_sel == PK_SEL_PIP + i;
        float pts[8];
        trap_pts(&t, 0, t.y0, t.y1, pts);
        if (lit) da_glow(pts, 4, 0);
        static const unsigned GOLD_TAB[5] = { 0x8a4e04, 0xffec82, 0xffd648, 0xf6b028, 0xe48206 };
        DaBtn b = { t, on ? GOLD_TAB[0] : PK_STEEL[0], on ? GOLD_TAB[1] : PK_STEEL[1], on ? GOLD_TAB[2] : PK_STEEL[2],
                    on ? GOLD_TAB[3] : PK_STEEL[3], on ? GOLD_TAB[4] : PK_STEEL[4], on ? 0x562c00 : 0xffffff,
                    on ? 0xfff4c8 : 0x182c54, t.y0 + 13, t.y0 + 24 };
        da_button(&b, lit, 0);
        if (tx_has(name)) tx_draw(name, (t.x0b + t.x1b) / 2, y0 + 15, 20, 0, on ? 0x562c00 : 0xffffff, on ? 0xfff4c8 : 0x182c54,
                                  1.5f, 180);
        pk_press(&t, PK_SEL_PIP + i);
    }
    pk_back(832, 678);
}
static void pk_draw_restore(void)
{
    pk_fit(710);
    const PkMon *m = pk_sub_mon();
    PkCard d;                   /* (its numbers as the list's card of it has them, else the memory's) */
    memset(&d, 0, sizeof d);
    d.hp = d.max = d.level = -1;
    for (int i = 0; i < 6; i++)
        if (pk_ui.card[i].there && m && pk_ui.card[i].slot == pk_sub.slot) { d = pk_ui.card[i]; break; }
    if (d.hp < 0 && m) { d.max = m->max; d.hp = (int)(pk_sub.bar * m->max + 0.5f); d.level = m->level; }
    int fnt = pk_sub.bar <= 0;
    const BagPal *p = fnt ? &PK_RED : &PK_GREEN;
    Trap card = bag_trap(866, 1272, 436, 576, 9);
    bag_card(&card, p, 492, 0);
    bag_box(884, 448, 98, fnt ? 0xfad6d0 : 0xe8eee6);
    if (pk_sub.icon) pk_icon(BAG_SLOT_USE, pk_sub.icon, fnt, 933, 497, 104);
    pk_sub_name(994, 466, 34, 262, 0x16100c);
    pk_hpbar(996, 505, 254, 18, pk_sub.bar);
    char num[24];
    if (d.hp >= 0 && d.max > 0) {
        snprintf(num, sizeof num, "%d/%d", d.hp, d.max);
        tx_draw(tx_u(num), 1251, 545, 27, 1, 0xffffff, 0x181414, 2, 0);
    }
    if (d.tag) pk_copy(996, 545, 18, d.tagbox[0], d.tagbox[1], d.tagbox[2], d.tagbox[3], 1.5f);
    else if (d.level > 0) {
        snprintf(num, sizeof num, "Lv.%d", d.level);
        tx_draw(tx_u(num), 996, 545, 22, -1, 0xffffff, p->cdark, 1.5f, 0);
    }
    Trap hp = bag_trap(866, 1272, 588, 640, 7), st = bag_trap(866, 1272, 650, 708, 7);
    pk_button(&hp, PK_GOLDBAR, "RESTORE HP/PP", NULL, 28, 0x562c00, 0xfff4c8, xb_sel == PK_SEL_HPPP, 0, PK_SEL_HPPP);
    pk_button(&st, PK_GOLDBAR, "RESTORE STATUS", NULL, 28, 0x562c00, 0xfff4c8, xb_sel == PK_SEL_STATUS, 0, PK_SEL_STATUS);
    pk_back(832, 678);
}
/* the screen about one Pokemon that s is */
static void pk_draw_sub(int s)
{
    pk_nav.screen = s;
    pk_nav.n = 0;
    if (s == XB_PICK) pk_draw_pick();
    else if (s == XB_SUMMARY) pk_draw_summary();
    else if (s == XB_PMOVES) pk_draw_pmoves();
    else if (s == XB_MOVEINFO) pk_draw_moveinfo();
    else pk_draw_restore();
}
