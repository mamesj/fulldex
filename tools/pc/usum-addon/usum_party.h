/* usum_party.h: the battle's Pokemon screens in X Legacy and Y Legacy, included by usumfix.c after usum_bag.h.
 *
 * The party list, a Pokemon's choices, its summary, its moves, a move's details and Restore are known by points of
 * their pictures. A card's HP and level are read by points of their digits, and its name, the message and a status tag
 * are cut out of the screen; which Pokemon it shows is its icon matched against the ROM's; the rest (name, ability, held
 * item, types) comes from the game's memory and the ROM. None of the game's art is kept here or in the repository. */

/* ================================================================== which screen */
/* the screens' green, of their cards and buttons: light at the top, dark at the foot */
static int pk_green(int x, int y)
{
    int c[3];
    xb_at(x, y, c);
    return c[1] > 120 && c[1] - c[0] > 50 && c[1] - c[2] > 40;
}
/* a party card: green, or red for a fainted one */
static int pk_body(int x, int y)
{
    int c[3];
    xb_at(x, y, c);
    return pk_green(x, y) || (c[0] > 100 && c[0] - c[1] > 60 && c[0] - c[2] > 50);
}
/* an arrow to the other Pokemon: blue, or greyed at the party's ends (which without the HD pack is see-through, so
   greener over the orange) */
static int pk_arrow(int x, int y)
{
    int c[3];
    xb_at(x, y, c);
    return c[1] > 100 && c[1] - c[0] > 20 && c[2] - c[0] > -10;
}
static int pk_dark_top(void)
{
    int c[3];
    xb_at(160, 10, c);
    return c[0] < 70 && c[1] < 60 && c[2] < 60;
}
/* the six cards of the list: their corners */
static int pk_ox(int i) { return (i & 1) * 168; }
static int pk_oy(int i) { return (i >> 1) * 60 + (i & 1) * 5; }
/* which party screen the read-back shows, or XB_NONE (the shader's shown() checks the same points) */
static int pk_screen(void)
{
    int c[3];
    /* the list: the first card, and the message bar over the Bag button's orange */
    if (pk_body(3, 30) && pk_body(4, 12) && pk_body(145, 45)) {
        xb_at(4, 222, c);
        if (c[0] > 80 && c[0] < 170 && c[1] > 40 && c[1] < 120 && c[2] < 70 && c[0] - c[2] > 40) return XB_PARTY;
    }
    if (!pk_dark_top()) return XB_NONE;
    /* the choices: the big card, Summary and Check Moves under it */
    if (pk_green(20, 115) && pk_green(100, 115) && pk_green(220, 115) && pk_green(300, 115) && pk_green(15, 210)
        && pk_green(240, 210))
        return XB_PICK;
    /* Restore: its two bars, no card above */
    if (pk_green(15, 175) && pk_green(240, 175) && pk_green(15, 210) && pk_green(240, 210) && !pk_green(20, 115))
        return XB_RESTORE;
    /* a summary or its moves: the two arrows and the button to the other */
    if (pk_arrow(35, 196) && pk_arrow(95, 196) && pk_green(140, 210) && pk_green(240, 210))
        return pk_green(30, 55) || pk_green(120, 55) ? XB_PMOVES : XB_SUMMARY;    /* (the first move's card, above its name) */
    /* a move's details: the four little moves */
    if (pk_green(120, 200) && pk_green(170, 200) && pk_green(120, 218) && pk_green(200, 218) && !pk_green(15, 210)
        && !pk_green(140, 210))
        return XB_MOVEINFO;
    return XB_NONE;
}

/* ================================================================== the numbers on a card */
static int pk_white(int x, int y)
{
    if (x < 0 || y < 0 || x >= 320 || y >= 240) return 0;
    const unsigned char *c = rb[y][x];
    int l = (2 * c[0] + 5 * c[1] + c[2]) / 8, mx = c[0], mn = c[0];
    for (int k = 1; k < 3; k++) { if (c[k] > mx) mx = c[k]; if (c[k] < mn) mn = c[k]; }
    return l > 170 && mx - mn < 50;
}
/* the card digits, told apart by points of them (from their left edge and top row) */
static const unsigned char PK_PT[17][2] = {
    { 0, 0 }, { 1, 0 }, { 0, 2 }, { 5, 0 }, { 0, 5 }, { 3, 0 }, { 0, 3 }, { 6, 1 }, { 4, 3 }, { 3, 4 }, { 6, 2 },
    { 0, 6 }, { 1, 6 }, { 6, 3 }, { 4, 0 }, { 4, 4 }, { 5, 7 } };
static const struct { char digit; unsigned on; } PK_DIGIT[22] = {
    /* as the HD pack draws them */
    { 0, 0x00074fe }, { 1, 0x0001000 }, { 1, 0x0001856 }, { 2, 0x0005b22 }, { 2, 0x0000833 }, { 3, 0x0008203 },
    { 4, 0x000c350 }, { 5, 0x0004067 }, { 6, 0x001507c }, { 7, 0x000c3af }, { 8, 0x00051ba }, { 9, 0x00064a4 },
    /* and as the game does without it */
    { 0, 0x0017cfe }, { 1, 0x0010220 }, { 2, 0x001d7aa }, { 3, 0x0015daa }, { 4, 0x001c118 }, { 5, 0x001596f },
    { 6, 0x00159fe }, { 7, 0x000c7af }, { 8, 0x0015dbe }, { 9, 0x0017dae } };
static int pk_digit_at(int l, int y)
{
    unsigned bits = 0;
    for (int i = 0; i < 17; i++) bits |= (unsigned)pk_white(l + PK_PT[i][0], y + PK_PT[i][1]) << i;
    int best = -1, bd = 3;
    for (int k = 0; k < (int)(sizeof PK_DIGIT / sizeof *PK_DIGIT); k++) {
        int d = 0;
        for (unsigned m = bits ^ PK_DIGIT[k].on; m; m &= m - 1) d++;
        if (d < bd) { bd = d; best = PK_DIGIT[k].digit; }
    }
    return best;
}
/* the numbers in columns x0..x1 of rows y..y+7: those left of split into *a, right of it into *b (a slash between them
   is left out); -1 where one does not read */
static void pk_numbers(int x0, int x1, int y, int split, int *a, int *b)
{
    int v[2] = { 0, 0 }, n[2] = { 0, 0 }, bad[2] = { 0, 0 };
    for (int x = x0; x < x1; ) {
        int lit = 0;
        for (int j = 0; j < 8; j++) lit |= pk_white(x, y + j);
        if (!lit) { x++; continue; }
        int l = x;
        while (x < x1 && lit) {
            x++;
            lit = 0;
            for (int j = 0; j < 8; j++) lit |= pk_white(x, y + j);
        }
        if (split && l >= split - 2 && l <= split + 4) continue;    /* (the slash) */
        int side = split && l > split, d = pk_digit_at(l, y);
        if (d < 0 || n[side] >= 3) { bad[side] = 1; continue; }
        v[side] = 10 * v[side] + d;
        n[side]++;
    }
    if (a) *a = !bad[0] && n[0] ? v[0] : -1;
    if (b) *b = !bad[1] && n[1] ? v[1] : -1;
}
/* a status tag where the level would be: a solid box, so its upper rows differ from the card right across (the level's
   letters leave gaps) */
static int pk_tag_at(int ox, int oy)
{
    for (int y = oy + 41; y < oy + 43; y++) {
        const unsigned char *ref = rb[y][ox + 66];
        int diff = 0;
        for (int x = ox + 14; x < ox + 52; x++)
            diff += abs(rb[y][x][0] - ref[0]) + abs(rb[y][x][1] - ref[1]) + abs(rb[y][x][2] - ref[2]) > 60;
        if (diff < 36) return 0;
    }
    return 1;
}
/* the held item's mark: a blue band across its yellow */
static int pk_held_at(int x, int y)
{
    int a[3], b[3];
    a[0] = rb[y][x][0]; a[1] = rb[y][x][1]; a[2] = rb[y][x][2];
    b[0] = rb[y + 4][x][0]; b[1] = rb[y + 4][x][1]; b[2] = rb[y + 4][x][2];
    return a[2] > a[0] + 90 && b[0] > 180 && b[1] > 120 && b[2] < 90;
}
/* how full the HP bar along row y from x0 to x1 is */
static float pk_bar(int x0, int x1, int y)
{
    int n = 0;
    for (int x = x0; x < x1; x++) {
        const unsigned char *c = rb[y][x];
        int mx = c[0] > c[1] ? c[0] : c[1], mn = c[0] < c[1] ? c[0] : c[1];
        if (c[2] > mx) mx = c[2];
        if (c[2] < mn) mn = c[2];
        n += mx - mn > 90;
    }
    return (float)n / (x1 - x0);
}

/* ================================================================== the ROM: who each icon shows */
#define PK_ICONS 1000       /* (a/0/9/3's 945, and room) */
#define PK_IW 40
#define PK_IH 30
static struct { unsigned short species; unsigned char form, type[2], abil; } pk_who[PK_ICONS];
static unsigned char (*pk_px)[PK_IW * PK_IH * 4];       /* the icons as drawn */
static unsigned char (*pk_soft)[PK_IW * PK_IH * 4];     /* and as the game draws them, a little soft */

/* the ROM's code (ExeFS .code), unpacked: the caller frees it */
static unsigned char *pk_code(uint32_t *len)
{
    unsigned char h[0x200], x[0x200], fl;
    if (!bag_at(bag_ncch, h, sizeof h) || !bag_at(bag_ncch + 0x200 + 0x0D, &fl, 1)) return NULL;
    uint64_t exefs = bag_ncch + (uint64_t)bag_u32(h + 0x1A0) * 0x200;
    if (!bag_at(exefs, x, sizeof x)) return NULL;
    for (int i = 0; i < 10; i++) {
        if (memcmp(x + 16 * i, ".code\0\0\0", 8)) continue;
        uint32_t off = bag_u32(x + 16 * i + 8), size = bag_u32(x + 16 * i + 12);
        if (size < 8 || size > 32u << 20) return NULL;
        unsigned char *d = malloc(size);
        if (!d || !bag_at(exefs + 0x200 + off, d, size)) { free(d); return NULL; }
        if (!(fl & 1)) { *len = size; return d; }
        /* packed backwards from its end (BLZ) */
        uint32_t tb = bag_u32(d + size - 8), extra = bag_u32(d + size - 4), top = tb & 0xFFFFFF, bottom = tb >> 24;
        if (extra > 32u << 20 || top > size || bottom > size) { free(d); return NULL; }
        uint32_t total = size + extra;
        unsigned char *o = realloc(d, total);
        if (!o) { free(d); return NULL; }
        memset(o + size, 0, extra);
        uint32_t src = size - bottom, dst = total, stop = size - top;
        while (src > stop) {
            int flags = o[--src];
            for (int b = 0; b < 8 && src > stop; b++) {
                if (flags & (0x80 >> b)) {
                    if (src < 2) break;
                    src -= 2;
                    unsigned seg = o[src] | o[src + 1] << 8;
                    uint32_t n = (seg >> 12) + 3, disp = (seg & 0xFFF) + 3;
                    for (uint32_t k = 0; k < n && dst; k++) { dst--; if (dst + disp < total) o[dst] = o[dst + disp]; }
                } else {
                    if (!src || !dst) break;
                    o[--dst] = o[--src];
                }
            }
        }
        *len = total;
        return o;
    }
    return NULL;
}
static unsigned pk_u16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
/* a move's type (a/2/1/2), or -1 */
static int pk_move_type(int move)
{
    static uint64_t moves;
    static signed char type[800];       /* (one more than the type) */
    unsigned char e[0x24];
    if (move <= 0 || move >= 800) return -1;
    if (!type[move]) {
        if (!moves && bag_rom_open()) moves = bag_file("a/2/1/2");
        type[move] = moves && bag_garc(moves, move, e, sizeof e) >= 6 && e[0] < 18 ? (signed char)(e[0] + 1) : -1;
    }
    return type[move] < 0 ? -1 : type[move] - 1;
}
/* the game's table of icons, by species (16 bytes each: its icon, its female one, its forms' and female forms' lists):
   found by a few whose numbers are known */
static uint32_t pk_find_table(const unsigned char *c, uint32_t len)
{
    static const unsigned short KNOW[][2] = { { 1, 1 }, { 3, 4 }, { 6, 9 }, { 25, 29 }, { 94, 106 }, { 129, 144 },
                                              { 143, 160 }, { 448, 561 } };
    if (len < 16 * 722 + 16) return 0;
    for (uint32_t o = 0; o < len - 16 * 722 - 16; o += 4) {
        int ok = 1;
        for (int i = 0; ok && i < 8; i++) {
            const unsigned char *p = c + o + 16 * KNOW[i][0];
            ok = pk_u16(p) == KNOW[i][1] && (i > 5 || pk_u16(p + 2) == KNOW[i][1]);
        }
        if (ok) return o;
    }
    return 0;
}
static void pk_set(int k, int species, int form, const unsigned char *e)
{
    if (k <= 0 || k >= PK_ICONS || pk_who[k].species) return;
    pk_who[k].species = (unsigned short)species; pk_who[k].form = (unsigned char)form;
    pk_who[k].type[0] = e[6]; pk_who[k].type[1] = e[7]; pk_who[k].abil = e[0x18];
}
/* each icon's Pokemon, its forms' types and abilities (a/2/1/8), and the icons themselves (a/0/9/3); once */
static int pk_rom(void)
{
    static int state;
    if (state) return state > 0;
    if (!bag_rom_open()) return 0;
    state = -1;
    uint64_t pers = bag_file("a/2/1/8"), icons = bag_file("a/0/9/3");
    uint32_t len = 0;
    unsigned char *code = pk_code(&len);
    uint32_t tab = code ? pk_find_table(code, len) : 0;
    if (!pers || !icons || !tab) { lg("party: no icon table in the ROM (%d %d %u)", !!pers, !!icons, tab); free(code); return 0; }
    for (int s = 1; s <= 721; s++) {
        unsigned char e[0x60], fe[0x60];
        if (bag_garc(pers, s, e, sizeof e) < 0x22) continue;
        int forms = e[0x20], stats = (int)pk_u16(e + 0x1C);
        pk_set(pk_u16(code + tab + 16 * s), s, 0, e);
        pk_set(pk_u16(code + tab + 16 * s + 2), s, 0, e);
        for (int w = 0; w < 2; w++) {
            uint32_t list = bag_u32(code + tab + 16 * s + 4 + 4 * w) - 0x100000;
            if (list + 2 * 32 > len) continue;
            for (int f = w ? 0 : 1; f < forms && f < 32; f++) {
                int got = f && stats && bag_garc(pers, stats + f - 1, fe, sizeof fe) >= 0x22;
                pk_set(pk_u16(code + list + 2 * f), s, f, got ? fe : e);
            }
        }
    }
    free(code);
    pk_px = calloc(PK_ICONS, sizeof *pk_px);
    pk_soft = calloc(PK_ICONS, sizeof *pk_soft);
    if (!pk_px || !pk_soft) return 0;
    int got = 0;
    for (int k = 1; k < PK_ICONS; k++) {
        if (!pk_who[k].species) continue;
        static unsigned char raw[8192], d[16384];
        int n = bag_garc(icons, k, raw, sizeof raw), m = n ? bag_unlz11(raw, n, d, sizeof d) : 0;
        int nc = m > 4 ? (int)pk_u16(d + 2) : 0;
        if (nc < 1 || nc > 256 || 4 + 2 * nc + (nc <= 16 ? 1024 : 2048) > m) { pk_who[k].species = 0; continue; }
        const unsigned char *pal = d + 4, *px = d + 4 + 2 * nc;
        for (int y = 0; y < PK_IH; y++)
            for (int x = 0; x < PK_IW; x++) {
                int p = 64 * ((y / 8) * 8 + x / 8);
                for (int b = 0; b < 3; b++) p += ((x >> b & 1) << (2 * b)) | ((y >> b & 1) << (2 * b + 1));
                int i = nc <= 16 ? (px[p / 2] >> (p & 1 ? 0 : 4)) & 15 : px[p];
                unsigned v = i < nc ? pk_u16(pal + 2 * i) : 0;
                unsigned char *o = pk_px[k] + 4 * (PK_IW * y + x);
                if (!(v & 1)) continue;
                o[0] = (unsigned char)((v >> 11 & 31) * 255 / 31);
                o[1] = (unsigned char)((v >> 6 & 31) * 255 / 31);
                o[2] = (unsigned char)((v >> 1 & 31) * 255 / 31);
                o[3] = 255;
            }
        static const float K[3] = { 0.2f, 0.6f, 0.2f };
        for (int y = 0; y < PK_IH; y++)
            for (int x = 0; x < PK_IW; x++) {
                float r = 0, g = 0, b = 0, a = 0;
                for (int v = -1; v <= 1; v++)
                    for (int u = -1; u <= 1; u++) {
                        if (x + u < 0 || y + v < 0 || x + u >= PK_IW || y + v >= PK_IH) continue;
                        const unsigned char *p = pk_px[k] + 4 * (PK_IW * (y + v) + x + u);
                        float w = K[u + 1] * K[v + 1] * p[3] / 255.0f;
                        r += w * p[0]; g += w * p[1]; b += w * p[2]; a += w;
                    }
                unsigned char *o = pk_soft[k] + 4 * (PK_IW * y + x);
                o[0] = (unsigned char)(a > 0 ? r / a : 0); o[1] = (unsigned char)(a > 0 ? g / a : 0);
                o[2] = (unsigned char)(a > 0 ? b / a : 0); o[3] = (unsigned char)(a * 255);
            }
        got++;
    }
    lg("party: %d icons read from the ROM", got);
    state = 1;
    return 1;
}
/* (usum_bag.h draws them as it does the items') */
static const unsigned char *pk_icon_px(int k) { return pk_px && k > 0 && k < PK_ICONS && pk_who[k].species ? pk_px[k] : NULL; }
/* how far the screen at (x, y) is from one drawing of an icon, the mean a channel over its solid pixels (giving up
   past stop). The rows are taken spread over the icon, so that the game's arrow over its top does not end it early */
static float pk_err1(const unsigned char *icon, int x, int y, float stop)
{
    float sum = 0;
    int n = 0;
    for (int t = 0; t < PK_IH; t++) {
        int j = t * 7 % PK_IH;          /* (7 and the height share no factor: every row, once) */
        if (y + j < 0 || y + j >= 240) continue;
        for (int i = 0; i < PK_IW; i++) {
            const unsigned char *s = icon + 4 * (PK_IW * j + i);
            if (s[3] <= 230 || x + i < 0 || x + i >= 320) continue;
            const unsigned char *c = rb[y + j][x + i];
            sum += abs(c[0] - s[0]) + abs(c[1] - s[1]) + abs(c[2] - s[2]);
            n++;
        }
        if (n > 80 && sum > stop * 4.5f * n) return 1e9f;
    }
    return n > 80 ? sum / (3 * n) : 1e9f;
}
/* from icon k: as the HD pack softens it, or crisp as the game's own is (which reads a little further off) */
static float pk_err(int k, int x, int y, float stop)
{
    float a = pk_err1(pk_soft[k], x, y, stop), b = pk_err1(pk_px[k], x, y, a < stop ? a : stop);
    return a < b ? a : b;
}
/* whether icon k is drawn with its corner at about (x, y) (it bounces a little). It is the one read there last, so it
   may read further off than a new one: the game's arrow covers part of the card it is on */
static int pk_near(int x, int y, int k)
{
    if (!pk_who[k].species) return 0;
    for (int dy = -3; dy <= 3; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if (pk_err(k, x + dx, y + dy, 24) < 24) return 1;
    return 0;
}
/* the icon there, of them all, or 0 */
static int pk_match(int x, int y)
{
    if (!pk_rom()) return 0;
    int best = 0;
    float bd = 21;                      /* (the right one reads about 7, or 13 crisp, 17 under the arrow; the next
                                           nearest past 30) */
    for (int k = 1; k < PK_ICONS; k++) {
        if (!pk_who[k].species) continue;
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                float e = pk_err(k, x + dx, y + dy, bd);
                if (e < bd) { bd = e; best = k; }
            }
    }
    return best;
}

/* ================================================================== the game's memory: the party */
typedef struct {
    uint16_t species, item, max, hp, stat[5], nick[14], move[4];
    uint8_t ability, gender, form, level, pp[4];
} PkMon;
static PkMon pk_mon[6];
static int pk_nmon;
static void pk_crypt(unsigned char *p, int n, uint32_t seed)
{
    for (int i = 0; i + 1 < n; i += 2) {
        seed = seed * 0x41C64E6Du + 0x6073u;
        p[i] ^= (unsigned char)(seed >> 16);
        p[i + 1] ^= (unsigned char)(seed >> 24);
    }
}
static int pk_sum(const unsigned char *p)
{
    unsigned s = 0;
    for (int i = 0; i < 0xE0; i += 2) s += pk_u16(p + 8 + i);
    return (int)(s & 0xFFFF);
}
/* party slot i as it is in the game's memory (stored scrambled, as in a save) */
static int pk_read(int i, PkMon *m)
{
    static const char ORDER[24][5] = { "ABCD", "ABDC", "ACBD", "ACDB", "ADBC", "ADCB", "BACD", "BADC", "BCAD", "BCDA",
        "BDAC", "BDCA", "CABD", "CADB", "CBAD", "CBDA", "CDAB", "CDBA", "DABC", "DACB", "DBAC", "DBCA", "DCAB", "DCBA" };
    unsigned char e[0x158 + 0x1C], u[0xE8];
    if (!bag_raw(bag_base + 0x8CE1CF8 + 0x1E4 * (uintptr_t)i, e, sizeof e)) return 0;
    uint32_t ec = bag_u32(e);
    if (!ec) return 0;
    int want = (int)pk_u16(e + 6);
    memcpy(u, e, sizeof u);
    if (pk_sum(u) != want) {
        pk_crypt(u + 8, 0xE0, ec);
        if (pk_sum(u) != want) return 0;
        unsigned char body[0xE0];
        memcpy(body, u + 8, sizeof body);
        const char *order = ORDER[((ec >> 13) & 31) % 24];
        for (int b = 0; b < 4; b++) memcpy(u + 8 + 56 * (order[b] - 'A'), body + 56 * b, 56);
    }
    unsigned char st[0x1C];
    memcpy(st, e + 0x158, sizeof st);
    if (st[4] < 1 || st[4] > 100 || pk_u16(st + 10) > 999) pk_crypt(st, sizeof st, ec);
    if (st[4] < 1 || st[4] > 100 || pk_u16(st + 10) > 999) return 0;
    memset(m, 0, sizeof *m);
    m->species = (uint16_t)pk_u16(u + 0x08);
    m->item = (uint16_t)pk_u16(u + 0x0A);
    m->ability = u[0x14];
    m->gender = (u[0x1D] >> 1) & 3;
    m->form = u[0x1D] >> 3;
    for (int k = 0; k < 13; k++) m->nick[k] = (uint16_t)pk_u16(u + 0x40 + 2 * k);
    for (int k = 0; k < 4; k++) { m->move[k] = (uint16_t)pk_u16(u + 0x5A + 2 * k); m->pp[k] = u[0x62 + k]; }
    m->level = st[4];
    m->hp = (uint16_t)pk_u16(st + 8);
    m->max = (uint16_t)pk_u16(st + 10);
    for (int k = 0; k < 5; k++) m->stat[k] = (uint16_t)pk_u16(st + 12 + 2 * k);
    return m->species > 0 && m->species <= 721;
}
static int pk_party(void)
{
    pk_nmon = 0;
    if (!bag_find_base()) return 0;
    for (int i = 0; i < 6; i++) {
        if (!pk_read(i, &pk_mon[i])) break;
        pk_nmon++;
    }
    return pk_nmon;
}
/* the slot a card shows: its species, and among those of it, the one whose max HP and level agree */
static int pk_slot_of(int species, int max, int level, int *only)
{
    int best = -1, bs = -1, n = 0;
    for (int i = 0; i < pk_nmon; i++) {
        if (pk_mon[i].species != species) continue;
        n++;
        int s = (pk_mon[i].max == max ? 2 : 0) + (pk_mon[i].level == level ? 1 : 0);
        if (s > bs) { bs = s; best = i; }
    }
    if (only) *only = n == 1;
    return best;
}

/* ================================================================== the ROM's words (English) */
/* a text file of a/0/7/4, read once */
static const unsigned char *pk_file(int f, int *n)
{
    static struct { int f, n; unsigned char *d; } c[8];
    for (int i = 0; i < 8; i++) {
        if (c[i].d && c[i].f == f) { *n = c[i].n; return c[i].d; }
        if (c[i].d) continue;
        if (!bag_rom_open()) return NULL;
        uint64_t g = bag_file("a/0/7/4");
        unsigned char *d = g ? malloc(1 << 17) : NULL;
        int got = d ? bag_garc(g, f, d, 1 << 17) : 0;
        if (got < 16) { free(d); return NULL; }
        c[i].f = f; c[i].n = got; c[i].d = d;
        *n = got;
        return d;
    }
    return NULL;
}
/* line i of text file f, into out (at most max - 1 letters; its line ends kept as '\n'); its length */
static int pk_text(int f, int line, uint16_t *out, int max)
{
    int n = 0;
    const unsigned char *d = pk_file(f, &n);
    out[0] = 0;
    if (!d || line < 0 || line >= (int)pk_u16(d + 2)) return 0;
    uint32_t sec = bag_u32(d + 12);
    if ((uint64_t)sec + 12 + 8 * (uint64_t)line > (uint64_t)n) return 0;
    uint32_t off = bag_u32(d + sec + 4 + 8 * line);
    int len = (int)pk_u16(d + sec + 8 + 8 * line);
    if ((uint64_t)sec + off + 2 * (uint64_t)len > (uint64_t)n) return 0;
    uint16_t key = (uint16_t)(0x7C89 + 0x2983 * line);
    int o = 0, skip = 0;
    for (int j = 0; j < len && o < max - 1; j++) {
        uint16_t ch = (uint16_t)(pk_u16(d + sec + off + 2 * j) ^ key);
        key = (uint16_t)(key << 3 | key >> 13);
        if (skip > 0) { if (skip == 1000) skip = ch; else skip--; continue; }     /* (a variable: its count, its words) */
        if (!ch) break;
        if (ch == 0x10) { skip = 1000; continue; }
        out[o++] = ch == 0xA ? '\n' : ch;
    }
    out[o] = 0;
    return o;
}
enum { PK_T_MOVES = 13, PK_T_TYPES = 17, PK_T_ABILITIES = 34, PK_T_ITEMS = 96 };

/* ================================================================== what a party screen shows */
typedef struct {
    int there, red, icon, species, form, slot;  /* slot: its place in the memory's party, or -1 */
    int hp, max, level;                         /* -1: not read */
    float bar;                                  /* how full the HP bar is */
    int tag, held;                              /* a status tag (its bounds in tagbox), the held item's mark */
    float tagbox[4], name[4], sex[4];           /* the name's and the gender sign's ink */
} PkCard;
static struct {
    PkCard card[6];
    PkCard pick;                /* the choices' Pokemon */
    float msg[4];               /* the list's message */
    float label[4];             /* the choices' words: SWITCH, IN BATTLE, CANNOT BATTLE */
    int can_switch;             /* (they are SWITCH, or SHIFT) */
    int restore_off;            /* Restore is greyed */
    int last;                   /* the card the arrow was last on */
} pk_ui;

/* the bounds (x0, y0, x1, y1) of the ink in the read-back's (x0, y0)-(x1, y1), lighter (or darker) than t; all 0: none */
static void pk_ink(int x0, int y0, int x1, int y1, int light, int t, float *box)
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
/* a status tag's bounds in rows y0..y1, columns x0..x1: what differs from the same rows at column ref */
static int pk_patch(int x0, int y0, int x1, int y1, int ref, float *box)
{
    int ax = x1, ay = y1, bx = x0, by = y0;
    for (int y = y0; y < y1; y++) {
        const unsigned char *r = rb[y][ref];
        for (int x = x0; x < x1; x++) {
            if (abs(rb[y][x][0] - r[0]) + abs(rb[y][x][1] - r[1]) + abs(rb[y][x][2] - r[2]) <= 60) continue;
            if (x < ax) ax = x;
            if (x >= bx) bx = x + 1;
            if (y < ay) ay = y;
            if (y >= by) by = y + 1;
        }
    }
    if (bx - ax < 20 || by - ay < 6) { box[0] = box[1] = box[2] = box[3] = 0; return 0; }
    box[0] = (float)ax; box[1] = (float)ay; box[2] = (float)bx; box[3] = (float)by;
    return 1;
}
/* a status tag in a summary's header: its white lettering on the bar there, which is darker than that */
static int pk_header_tag(float *box)
{
    int n = 0;
    for (int y = 17; y < 25; y++)
        for (int x = 268; x < 312; x++) n += (2 * rb[y][x][0] + 5 * rb[y][x][1] + rb[y][x][2]) / 8 > 140;
    box[0] = n < 10 ? 0 : 266; box[1] = n < 10 ? 0 : 15; box[2] = n < 10 ? 0 : 315; box[3] = n < 10 ? 0 : 26;
    return n >= 10;
}
/* the icon at (x, y), matched again only when the pixels there change (k: 0 to 5 the list's, 6 the choices'). The one
   there last is looked for first; the others not again for a moment after none matched (a card being pressed) */
static int pk_seen(int k, int x, int y)
{
    static uint32_t was[7];
    static int icon[7], last[7];
    static unsigned missed[7];
    uint32_t sum = 2166136261u;
    for (int j = -3; j < PK_IH + 3; j++)
        for (int i = -1; i <= PK_IW; i++) {
            if (x + i < 0 || y + j < 0 || x + i >= 320 || y + j >= 240) continue;
            for (int c = 0; c < 3; c++) sum = (sum ^ rb[y + j][x + i][c]) * 16777619u;
        }
    if (sum == was[k] || !pk_rom()) return icon[k];
    was[k] = sum;
    if (last[k] && pk_near(x, y, last[k])) icon[k] = last[k];
    else if (!missed[k] || rb_frame - missed[k] >= 10) {
        icon[k] = pk_match(x, y);
        missed[k] = icon[k] ? 0 : rb_frame | 1;
    } else icon[k] = 0;
    if (icon[k]) last[k] = icon[k];
    return icon[k];
}
/* a card read this time over the one read before: kept as before for a moment if this time it does not make sense (as
   it is pressed, or half drawn) */
static void pk_keep(PkCard *c, const PkCard *n, int *bad)
{
    int good = n->there && n->icon && n->hp >= 0 && n->max > 0;
    if (!good && c->there && c->icon && c->hp >= 0 && ++*bad < 24) return;
    *c = *n;
    *bad = 0;
}
static void pk_look_list(void)
{
    static int bad[6];
    pk_party();
    for (int i = 0; i < 6; i++) {
        PkCard now, *c = &now;
        int ox = pk_ox(i), oy = pk_oy(i), col[3];
        memset(c, 0, sizeof *c);
        c->slot = -1; c->hp = c->max = c->level = -1;
        if (!pk_body(ox + 145, oy + 45)) { pk_keep(&pk_ui.card[i], c, &bad[i]); continue; }
        c->there = 1;
        xb_at(ox + 145, oy + 45, col);
        c->red = col[0] > col[1];
        c->icon = pk_seen(i, ox - 3, oy + 9);
        if (c->icon) { c->species = pk_who[c->icon].species; c->form = pk_who[c->icon].form; }
        c->tag = pk_tag_at(ox, oy);
        pk_numbers(ox + 60, ox + 140, oy + 41, ox + 99, &c->hp, &c->max);
        if (c->tag) c->tag = pk_patch(ox + 5, oy + 40, ox + 64, oy + 51, ox + 66, c->tagbox);
        if (!c->tag) pk_numbers(ox + 24, ox + 58, oy + 41, 0, &c->level, NULL);
        c->bar = pk_bar(ox + 70, ox + 134, oy + 34);
        c->held = pk_held_at(ox + 32, oy + 32);
        pk_ink(ox + 37, oy + 11, ox + 136, oy + 30, 0, 90, c->name);
        pk_ink(ox + 137, oy + 12, ox + 152, oy + 26, 0, 110, c->sex);
        if (c->species) c->slot = pk_slot_of(c->species, c->max, c->level, NULL);
        if (c->slot >= 0 && c->level < 0) c->level = pk_mon[c->slot].level;
        pk_keep(&pk_ui.card[i], c, &bad[i]);
    }
    pk_ink(2, 206, 252, 226, 1, 200, pk_ui.msg);
}
static void pk_look_pick(void)
{
    static int bad;
    PkCard now, *c = &now;
    pk_party();
    memset(c, 0, sizeof *c);
    c->there = 1; c->slot = -1; c->hp = c->max = c->level = -1;
    c->icon = pk_seen(6, 140, 70);
    if (c->icon) { c->species = pk_who[c->icon].species; c->form = pk_who[c->icon].form; }
    c->bar = pk_bar(134, 198, 105);
    c->held = pk_held_at(175, 93);
    c->tag = pk_patch(100, 110, 220, 122, 60, c->tagbox);
    pk_ink(60, 50, 200, 70, 0, 90, c->name);
    pk_ink(200, 50, 226, 70, 0, 110, c->sex);
    pk_ink(30, 123, 290, 140, 0, 90, pk_ui.label);
    float w = pk_ui.label[2] - pk_ui.label[0];
    pk_ui.can_switch = w > 20 && w <= 56;
    pk_ui.restore_off = !pk_green(15, 175);
    /* its HP and level: those of the card it was picked from (the screen's own here are only the bar) */
    int from = -1;
    for (int i = 0; i < 6; i++) {
        const PkCard *o = &pk_ui.card[i];
        if (!o->there || !c->icon || o->icon != c->icon || fabsf(o->bar - c->bar) > 0.05f) continue;
        if (from < 0 || i == pk_ui.last) from = i;
    }
    if (from >= 0) {
        const PkCard *o = &pk_ui.card[from];
        c->hp = o->hp; c->max = o->max; c->level = o->level; c->slot = o->slot; c->red = o->hp == 0;
    } else if (c->species) {
        c->slot = pk_slot_of(c->species, -1, -1, NULL);
        if (c->slot >= 0) { c->level = pk_mon[c->slot].level; c->max = pk_mon[c->slot].max; }
        c->red = c->bar <= 0;
    }
    if (!c->icon && pk_ui.pick.icon && ++bad < 24) return;
    pk_ui.pick = now;
    bad = 0;
}
/* ================================================================== a summary, its moves, a move's details, Restore */
static struct {
    int icon, species, form, slot;
    float name[4];              /* the name's ink */
    float tag[4];               /* a status tag in the header */
    float bar, exp;             /* how full the HP and EXP bars are */
    float lv[4], next[4], hp[4], stat[5][4], abil[4], desc[2][4], item[4];
    int grey[2];                /* the arrows to the party's others, greyed */
    int there[4];               /* the move cards */
    float mname[4][4], pp[4][4];
    int cur;                    /* the move a details screen shows */
    float dname[4], dpp[4], power[4], acc[4], cat[4], line[3][4];
} pk_sub;

/* what was read, logged when it changes */
static void pk_say(int s)
{
    static unsigned said;
    unsigned sum = 2166136261u ^ (unsigned)s;
    if (s > XB_PICK) {          /* a screen about one Pokemon */
        static unsigned was;
        unsigned h = 2166136261u ^ (unsigned)s;
        const int v[5] = { pk_sub.icon, pk_sub.slot, pk_sub.cur, pk_sub.grey[0], pk_sub.grey[1] };
        for (int k = 0; k < 5; k++) h = (h ^ (unsigned)v[k]) * 16777619u;
        if (h != was)
            lg("frame %u: party screen %d: icon %d (species %d form %d), slot %d, move %d, arrows greyed %d %d, hp %.2f exp %.2f",
               rb_frame, s, pk_sub.icon, pk_sub.species, pk_sub.form, pk_sub.slot, pk_sub.cur, pk_sub.grey[0], pk_sub.grey[1],
               pk_sub.bar, pk_sub.exp);
        was = h;
        return;
    }
    const PkCard *c = s == XB_PARTY ? pk_ui.card : &pk_ui.pick;
    int n = s == XB_PARTY ? 6 : 1;
    for (int i = 0; i < n; i++) {
        const int v[8] = { c[i].there, c[i].icon, c[i].hp, c[i].max, c[i].level, c[i].tag, c[i].held, c[i].slot };
        for (int k = 0; k < 8; k++) sum = (sum ^ (unsigned)v[k]) * 16777619u;
    }
    if (sum == said) return;
    said = sum;
    for (int i = 0; i < n; i++)
        lg("frame %u: party %s %d: there %d, icon %d (species %d form %d), hp %d/%d, level %d, tag %d, held %d, slot %d", rb_frame,
           s == XB_PARTY ? "card" : "choices", i, c[i].there, c[i].icon, c[i].species, c[i].form, c[i].hp, c[i].max, c[i].level,
           c[i].tag, c[i].held, c[i].slot);
    if (s == XB_PICK) lg("frame %u: party choices: switch %d, restore off %d", rb_frame, pk_ui.can_switch, pk_ui.restore_off);
}

/* whether the list's card of slot (if any) has about bar of its HP (bar below 0: not known) */
static int pk_bar_of(int slot, float bar)
{
    for (int i = 0; i < 6; i++) {
        const PkCard *d = &pk_ui.card[i];
        if (d->slot == slot && d->there && d->max > 0 && d->hp >= 0)
            return bar < 0 || fabsf((float)d->hp / d->max - bar) < 0.05f;
    }
    return 1;
}
/* the party slot a screen about one Pokemon shows: keep, if it can be that; else the list's card with the same icon and
   about as much HP; else the first of its species */
static int pk_slot_for(int icon, int species, float bar, int keep)
{
    if (keep >= 0 && keep < pk_nmon && pk_mon[keep].species == species && pk_bar_of(keep, bar)) return keep;
    int found = -1;
    for (int i = 0; i < 6; i++) {
        const PkCard *d = &pk_ui.card[i];
        if (d->there && d->icon == icon && d->slot >= 0 && d->max > 0 && d->hp >= 0 && (bar < 0 || fabsf((float)d->hp / d->max - bar) < 0.05f)
            && (found < 0 || i == pk_ui.last))
            found = d->slot;
    }
    return found >= 0 ? found : pk_slot_of(species, -1, -1, NULL);
}
static int pk_dim_arrow(int x, int y)
{
    int c[3];
    xb_at(x, y, c);
    return c[2] < 180;
}
static void pk_look_sub(int s)
{
    int keep = pk_sub.species ? pk_sub.slot : pk_ui.pick.slot;
    pk_party();
    if (s != XB_RESTORE) {
        int icon = pk_seen(6, 5, 5);
        if (icon) { pk_sub.icon = icon; pk_sub.species = pk_who[icon].species; pk_sub.form = pk_who[icon].form; }
    }
    if (s == XB_SUMMARY) {
        pk_sub.bar = pk_bar(245, 306, 65);
        pk_sub.exp = pk_bar(119, 198, 84);
        pk_sub.slot = pk_slot_for(pk_sub.icon, pk_sub.species, pk_sub.bar, keep);
        pk_ink(50, 10, 148, 30, 1, 170, pk_sub.name);
        pk_header_tag(pk_sub.tag);
        pk_ink(42, 41, 100, 59, 1, 160, pk_sub.lv);
        pk_ink(72, 61, 210, 79, 1, 160, pk_sub.next);
        pk_ink(242, 41, 318, 59, 1, 160, pk_sub.hp);
        for (int i = 0; i < 5; i++) pk_ink(276, 81 + 20 * i, 319, 99 + 20 * i, 1, 160, pk_sub.stat[i]);
        pk_ink(0, 97, 205, 115, 1, 160, pk_sub.abil);
        for (int i = 0; i < 2; i++) pk_ink(0, 117 + 19 * i, 208, 136 + 19 * i, 1, 160, pk_sub.desc[i]);
        pk_ink(36, 162, 184, 180, 1, 160, pk_sub.item);
        pk_sub.grey[0] = pk_dim_arrow(35, 196);
        pk_sub.grey[1] = pk_dim_arrow(95, 196);
    } else if (s == XB_PMOVES) {
        pk_sub.bar = -1;
        pk_sub.slot = pk_slot_for(pk_sub.icon, pk_sub.species, -1, keep);
        pk_ink(50, 10, 148, 30, 1, 170, pk_sub.name);
        pk_header_tag(pk_sub.tag);
        for (int k = 0; k < 4; k++) {
            int x = (k & 1) * 172, y = (k / 2) * 64;
            pk_sub.there[k] = pk_green(x + 30, y + 55);
            pk_ink(x + 6, y + 57, x + 148, y + 75, 0, 80, pk_sub.mname[k]);
            pk_ink(x + 92, y + 77, x + 145, y + 95, 0, 80, pk_sub.pp[k]);     /* (short of the card's rim) */
        }
        pk_sub.grey[0] = pk_dim_arrow(35, 196);
        pk_sub.grey[1] = pk_dim_arrow(95, 196);
    } else if (s == XB_MOVEINFO) {
        pk_sub.bar = -1;
        pk_sub.slot = pk_slot_for(pk_sub.icon, pk_sub.species, -1, keep);
        pk_ink(50, 10, 148, 30, 1, 170, pk_sub.name);
        pk_header_tag(pk_sub.tag);
        static const int PIP[4][2] = { { 135, 199 }, { 185, 199 }, { 135, 219 }, { 185, 219 } };
        int lum[4], top = 0, next = 0;
        for (int k = 0; k < 4; k++) {       /* (the one shown is lighter over all, filled or glowing round) */
            int sum = 0;
            for (int y = PIP[k][1] - 9; y <= PIP[k][1] + 9; y++)
                for (int x = PIP[k][0] - 22; x <= PIP[k][0] + 22; x++)
                    sum += (2 * rb[y][x][0] + 5 * rb[y][x][1] + rb[y][x][2]) / 8;
            lum[k] = sum / (45 * 19);
            if (lum[k] > lum[top]) top = k;
        }
        for (int k = 0; k < 4; k++) if (k != top && lum[k] > next) next = lum[k];
        if (lum[top] > next + 15) pk_sub.cur = top;
        pk_ink(30, 41, 148, 60, 1, 170, pk_sub.dname);
        pk_ink(252, 41, 312, 60, 1, 170, pk_sub.dpp);
        pk_ink(266, 71, 312, 89, 1, 170, pk_sub.power);
        pk_ink(266, 91, 312, 110, 1, 170, pk_sub.acc);
        pk_ink(58, 91, 140, 110, 1, 170, pk_sub.cat);
        for (int i = 0; i < 3; i++)      /* (the third looked for short of the arrow over the tabs) */
            pk_ink(1, 120 + 19 * i, 319, i < 2 ? 139 + 19 * i : 175, 1, 170, pk_sub.line[i]);
    } else {                                /* Restore: as the choices' card, its name light on dark */
        int icon = pk_seen(6, 140, 70);
        if (icon) { pk_sub.icon = icon; pk_sub.species = pk_who[icon].species; pk_sub.form = pk_who[icon].form; }
        pk_sub.bar = pk_bar(134, 198, 105);
        pk_sub.slot = pk_slot_for(pk_sub.icon, pk_sub.species, pk_sub.bar, keep);
        pk_ink(100, 49, 200, 71, 1, 170, pk_sub.name);
        memset(pk_sub.tag, 0, sizeof pk_sub.tag);
    }
}
