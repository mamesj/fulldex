/* usum_bag.h: the battle Bag in X Legacy and Y Legacy, included by usumfix.c.
 *
 * The game's Bag screens in a battle (the pockets, a pocket's list, an item's USE screen) are known by points of their
 * pictures, and the pocket and page shown by points of their lettering. What is in the Bag comes from the game's
 * memory; what each item is and its picture come from the player's own ROM as it runs. None of the game's art is kept
 * here or in the repository. */
#ifndef _WIN32
#include <fcntl.h>
#endif

/* ================================================================== which screen */
/* the four pocket buttons, by the colours of their pictures' corners */
static int bag_is_pockets(void)
{
    int a[3], b[3], c[3], d[3];
    xb_at(14, 24, a); xb_at(174, 24, b); xb_at(14, 110, c); xb_at(174, 110, d);
    return a[2] > 150 && a[0] < 70 && a[1] > 80 && a[1] < 180               /* HP/PP's blue */
        && b[0] > 170 && b[1] < 90 && b[2] < 60                             /* the Poke Balls' red */
        && c[1] > 130 && c[0] < 80 && c[2] < 140                            /* Status's green */
        && d[2] > 160 && d[0] > 100 && d[0] < 210 && d[1] < 120;            /* the Battle Items' purple */
}
static int bag_grey_at(int x, int y, int lo, int hi)
{
    int c[3];
    xb_at(x, y, c);
    return abs(c[0] - c[1]) <= 12 && abs(c[0] - c[2]) <= 12 && c[0] >= lo && c[0] <= hi;
}
/* a pocket's list: its filled places (the lit orange pills), bit i the i-th of six; 0 if this is not the list */
static int bag_list_pills(void)
{
    if (!bag_grey_at(130, 192, 40, 80)) return 0;           /* the header's dark band */
    int m = 0;
    for (int i = 0; i < 6; i++) {
        int c[3];
        xb_at(i & 1 ? 168 : 8, 29 + 60 * (i / 2), c);
        if (c[0] > 235 && c[1] > 165 && c[2] < 100) m |= 1 << i;      /* (darker without HD textures) */
    }
    return m;
}
/* an item's screen: its grey panel and the orange USE bar */
static int bag_is_use(void)
{
    int a[3], b[3];
    xb_at(24, 215, a); xb_at(220, 215, b);
    return a[0] > 220 && a[1] > 170 && a[2] < 110 && b[0] > 220 && b[1] > 170 && b[2] < 110
        && bag_grey_at(10, 60, 80, 125) && bag_grey_at(310, 60, 80, 125);
}

/* ================================================================== which pocket, which page */
typedef struct { short x, y; unsigned char on, off; } BagPt;    /* a point; the classes it is white for, dark for */
static const BagPt BAG_DIGIT[24] = {    /* (the page numbers' digits 1 to 6, their cell at x 220) */
    { 2, 209, 0x38, 0x7 }, { 3, 204, 0x36, 0x9 }, { 7, 212, 0x3c, 0x3 }, { 1, 211, 0x28, 0x17 }, { 7, 207, 0x6, 0x39 }, { 1, 208, 0x30, 0xf },
    { 7, 205, 0x22, 0x19 }, { 2, 212, 0xa, 0x15 }, { 4, 206, 0x9, 0x36 }, { 1, 204, 0x10, 0x2f }, { 2, 214, 0x36, 0x9 }, { 3, 211, 0x2, 0x35 },
    { 3, 215, 0x36, 0x9 }, { 3, 208, 0x18, 0x3 }, { 2, 205, 0x36, 0x8 }, { 6, 204, 0x36, 0x1 }, { 6, 206, 0x8, 0x31 }, { 6, 209, 0x36, 0x1 },
    { 4, 212, 0x8, 0x36 }, { 5, 213, 0x8, 0x36 }, { 7, 210, 0x20, 0xb }, { 6, 211, 0x8, 0x23 }, { 7, 214, 0x24, 0x9 }, { 4, 210, 0x2, 0x38 },
};
static const BagPt BAG_HEAD[16] = {     /* (the pockets' names in the list's header: HP/PP, Balls, Status, Battle) */
    { 157, 195, 0x5, 0xa }, { 146, 204, 0xc, 0x3 }, { 169, 204, 0x9, 0x6 }, { 165, 195, 0x5, 0xa }, { 167, 204, 0xc, 0x3 }, { 173, 204, 0x6, 0x9 },
    { 175, 195, 0x5, 0xa }, { 192, 204, 0xc, 0x3 }, { 149, 206, 0x6, 0x9 }, { 184, 195, 0x5, 0xa }, { 175, 205, 0x3, 0xc }, { 180, 206, 0x6, 0x9 },
    { 151, 196, 0x5, 0xa }, { 189, 206, 0xc, 0x3 }, { 178, 196, 0x5, 0xa }, { 157, 197, 0x5, 0xa },
};
/* the class (of n) whose points at (x0 + .., ..) read best, if all but a few do; else -1 */
static int bag_classify(const BagPt *p, int np, int x0, int n)
{
    int best = -1, bm = 0, bt = 1;
    for (int k = 0; k < n; k++) {
        int m = 0, t = 0;
        for (int i = 0; i < np; i++) {
            int on = p[i].on >> k & 1, off = p[i].off >> k & 1;
            if (!on && !off) continue;
            const unsigned char *c = rb[p[i].y][x0 + p[i].x];
            int lit = 2 * c[0] + 5 * c[1] + c[2] > 8 * 143;
            t++;
            m += lit == on;
        }
        if (t && m * bt > bm * t) { bm = m; bt = t; best = k; }
    }
    return bm * 10 >= bt * 9 ? best : -1;
}
static int bag_pocket_shown(void) { return bag_classify(BAG_HEAD, 16, 0, 4); }
/* a page digit at x0 (220: the page, 240: the pages): 1 to 6, or 0 */
static int bag_digit(int x0) { return bag_classify(BAG_DIGIT, 24, x0, 6) + 1; }

/* ================================================================== the game's memory */
/* The program keeps the game's memory in one block of its own, laid out so that a game address is at the block's base
   plus the address. The base is the one at which the party in play (0x8CE1CF8) reads as a Pokemon whose checksum holds. */
static uintptr_t bag_base;
static int bag_raw(uintptr_t a, void *out, size_t n)
{
#ifdef _WIN32
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (const void *)a, out, n, &got) && got == n;
#else
    static int fd = -1;
    if (fd < 0) fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
    return fd >= 0 && pread(fd, out, n, (off_t)a) == (ssize_t)n;
#endif
}
static int bag_party_ok(uintptr_t base)
{
    unsigned char core[0xE8];
    if (!bag_raw(base + 0x8CE1CF8, core, sizeof core)) return 0;
    uint32_t ec = (uint32_t)core[0] | (uint32_t)core[1] << 8 | (uint32_t)core[2] << 16 | (uint32_t)core[3] << 24;
    if (!ec) return 0;
    uint16_t want = (uint16_t)(core[6] | core[7] << 8), plain = 0, sum = 0;
    uint32_t seed = ec;
    for (int i = 8; i < 0xE8; i += 2) {       /* (scrambled with its own key, or just then unscrambled) */
        unsigned v = core[i] | core[i + 1] << 8;
        seed = seed * 0x41C64E6Du + 0x6073u;
        plain = (uint16_t)(plain + v);
        sum = (uint16_t)(sum + (v ^ (seed >> 16)));
    }
    return want && (sum == want || plain == want);
}
static int bag_find_base(void)
{
    if (bag_base && bag_party_ok(bag_base)) return 1;
    static unsigned tried;
    if (tried && frame - tried < 120) return 0;
    tried = frame | 1;
    bag_base = 0;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION mbi;
    for (char *a = 0; VirtualQuery(a, &mbi, sizeof mbi) == sizeof mbi; a = (char *)mbi.BaseAddress + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || mbi.BaseAddress != mbi.AllocationBase) continue;
        uintptr_t base = (uintptr_t)mbi.AllocationBase - 0x100000;
        if (bag_party_ok(base)) { bag_base = base; break; }
    }
#else
    FILE *f = fopen("/proc/self/maps", "r");
    char line[512];
    while (f && fgets(line, sizeof line, f)) {
        unsigned long a, b, o;
        if (!strstr(line, "zakuro-physical") || sscanf(line, "%lx-%lx %*s %lx", &a, &b, &o) != 3 || o) continue;
        if (bag_party_ok(a - 0x100000)) { bag_base = a - 0x100000; break; }
    }
    if (f) fclose(f);
#endif
    lg("bag: the game's memory %s", bag_base ? "found" : "not found");
    return bag_base != 0;
}

/* ================================================================== the ROM: items and their pictures */
static FILE *bag_rom;
static uint64_t bag_ncch;                               /* the ROM's program part (NCCH) */
static uint64_t bag_l3, bag_files;                      /* the ROM's file system: its header, its files' data */
static unsigned char *bag_dirs, *bag_names;             /* its tables of folders and of files */
static uint32_t bag_dirs_n, bag_names_n;
static uint64_t bag_icons_at;                           /* the item pictures' file (a/0/9/4) */
#define BAG_IDS 1024
static uint16_t bag_flags[BAG_IDS];                     /* each item's flags: 0x800 ball, 0x1000 battle, 0x2000 HP/PP, 0x4000 status */
static unsigned char bag_kind[BAG_IDS];                 /* its 16th byte: 0xFF for the Apricorn balls, kept out in battle */
static uint32_t bag_u32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t bag_u64(const unsigned char *p) { return bag_u32(p) | (uint64_t)bag_u32(p + 4) << 32; }
static int bag_at(uint64_t off, void *out, size_t n)
{
#ifdef _WIN32
    if (_fseeki64(bag_rom, (__int64)off, SEEK_SET)) return 0;
#else
    if (fseeko(bag_rom, (off_t)off, SEEK_SET)) return 0;
#endif
    return fread(out, 1, n, bag_rom) == n;
}
static int bag_name_is(const unsigned char *utf16, uint32_t len, const char *s)
{
    uint32_t n = (uint32_t)strlen(s);
    if (len != 2 * n) return 0;
    for (uint32_t i = 0; i < n; i++) if (utf16[2 * i] != (unsigned char)s[i] || utf16[2 * i + 1]) return 0;
    return 1;
}
/* where a file of the ROM's file system is ("a/0/9/4"), or 0 */
static uint64_t bag_file(const char *path)
{
    char part[16];
    uint32_t dir = 0;                                   /* (the root folder) */
    for (;;) {
        const char *end = strchr(path, '/');
        size_t n = end ? (size_t)(end - path) : strlen(path);
        if (n >= sizeof part) return 0;
        memcpy(part, path, n); part[n] = 0;
        if (dir + 0x18 > bag_dirs_n) return 0;
        uint32_t at = bag_u32(bag_dirs + dir + (end ? 8 : 12));       /* its first folder, or file */
        for (int guard = 0; at != 0xFFFFFFFFu && guard < 4096; guard++) {
            if (end) {
                if (at + 0x18 > bag_dirs_n) return 0;
                uint32_t len = bag_u32(bag_dirs + at + 0x14);
                if (at + 0x18 + len <= bag_dirs_n && bag_name_is(bag_dirs + at + 0x18, len, part)) break;
                at = bag_u32(bag_dirs + at + 4);
            } else {
                if (at + 0x20 > bag_names_n) return 0;
                uint32_t len = bag_u32(bag_names + at + 0x1C);
                if (at + 0x20 + len <= bag_names_n && bag_name_is(bag_names + at + 0x20, len, part))
                    return bag_files + bag_u64(bag_names + at + 8);
                at = bag_u32(bag_names + at + 4);
            }
        }
        if (!end || at == 0xFFFFFFFFu) return 0;
        dir = at;
        path = end + 1;
    }
}
/* 0x11 LZ (as the game packs its pictures): the bytes written, or 0 */
static int bag_unlz11(const unsigned char *d, int n, unsigned char *out, int max)
{
    if (n < 4 || d[0] != 0x11) return 0;
    uint32_t size = (uint32_t)d[1] | (uint32_t)d[2] << 8 | (uint32_t)d[3] << 16;
    int pos = 4, o = 0;
    if (!size) { if (n < 8) return 0; size = bag_u32(d + 4); pos = 8; }
    if (size > (uint32_t)max) return 0;
    while (o < (int)size) {
        if (pos >= n) return 0;
        int fl = d[pos++];
        for (int i = 0; i < 8 && o < (int)size; i++) {
            if (!(fl & (0x80 >> i))) { if (pos >= n) return 0; out[o++] = d[pos++]; continue; }
            if (pos + 1 >= n) return 0;
            int ind = d[pos] >> 4, len, disp;
            if (ind == 0) {
                if (pos + 2 >= n) return 0;
                len = ((d[pos] & 0xF) << 4 | d[pos + 1] >> 4) + 0x11; disp = ((d[pos + 1] & 0xF) << 8 | d[pos + 2]) + 1; pos += 3;
            } else if (ind == 1) {
                if (pos + 3 >= n) return 0;
                len = ((d[pos] & 0xF) << 12 | d[pos + 1] << 4 | d[pos + 2] >> 4) + 0x111; disp = ((d[pos + 2] & 0xF) << 8 | d[pos + 3]) + 1;
                pos += 4;
            } else { len = ind + 1; disp = ((d[pos] & 0xF) << 8 | d[pos + 1]) + 1; pos += 2; }
            if (disp > o) return 0;
            for (int k = 0; k < len && o < (int)size; k++, o++) out[o] = out[o - disp];
        }
    }
    return o;
}
/* file i of the GARC at garc: its first part, into out; its size, or 0 */
static int bag_garc(uint64_t garc, int i, unsigned char *out, int max)
{
    unsigned char h[0x1C], f[12], e[16];
    if (!bag_at(garc, h, sizeof h) || memcmp(h, "CRAG", 4)) return 0;
    uint64_t fato = garc + bag_u32(h + 4);
    if (!bag_at(fato, f, sizeof f) || memcmp(f, "OTAF", 4)) return 0;
    int count = f[8] | f[9] << 8;
    if (i < 0 || i >= count) return 0;
    uint64_t fatb = fato + bag_u32(f + 4);
    unsigned char o[4];
    if (!bag_at(fato + 12 + 4 * (uint64_t)i, o, 4)) return 0;
    if (!bag_at(fatb + 12 + bag_u32(o), e, sizeof e) || !bag_u32(e)) return 0;
    uint32_t start = bag_u32(e + 4), len = bag_u32(e + 12);
    if (len > (uint32_t)max || !bag_at(garc + bag_u32(h + 0x10) + start, out, len)) return 0;
    return (int)len;
}
/* the ROM, opened once: the folder's rom.txt names it, else game.3ds; the items' flags read */
static int bag_rom_open(void)
{
    static int state;
    if (state) return state > 0;
    state = -1;
    FILE *t = fopen(path_here("rom.txt"), "r");
    char p[1024] = "";
    if (t) { if (!fgets(p, sizeof p, t)) p[0] = 0; fclose(t); }
    p[strcspn(p, "\r\n")] = 0;
    bag_rom = p[0] ? fopen(p, "rb") : NULL;
    if (!bag_rom) bag_rom = fopen(path_here("game.3ds"), "rb");
    if (!bag_rom) { lg("bag: no ROM to take the items' pictures from"); return 0; }
    unsigned char h[0x200], iv[0x60], l[0x28];
    uint64_t ncch = 0;
    if (!bag_at(0, h, sizeof h)) return 0;
    if (!memcmp(h + 0x100, "NCSD", 4)) ncch = (uint64_t)bag_u32(h + 0x120) * 0x200;
    if (!bag_at(ncch, h, sizeof h) || memcmp(h + 0x100, "NCCH", 4) || !(h[0x18F] & 4)) { lg("bag: the ROM is not a decrypted one"); return 0; }
    bag_ncch = ncch;
    uint64_t romfs = ncch + (uint64_t)bag_u32(h + 0x1B0) * 0x200;
    if (!bag_at(romfs, iv, sizeof iv) || memcmp(iv, "IVFC", 4) || bag_u32(iv + 0x4C) > 24) return 0;
    uint64_t block = 1u << bag_u32(iv + 0x4C);
    bag_l3 = romfs + (0x60 + bag_u32(iv + 8) + block - 1) / block * block;
    if (!bag_at(bag_l3, l, sizeof l) || bag_u32(l) != 0x28) return 0;
    bag_dirs_n = bag_u32(l + 16); bag_names_n = bag_u32(l + 32);
    if (bag_dirs_n > 1 << 22 || bag_names_n > 1 << 24) return 0;
    bag_dirs = malloc(bag_dirs_n ? bag_dirs_n : 1); bag_names = malloc(bag_names_n ? bag_names_n : 1);
    if (!bag_dirs || !bag_names || !bag_at(bag_l3 + bag_u32(l + 12), bag_dirs, bag_dirs_n)
        || !bag_at(bag_l3 + bag_u32(l + 28), bag_names, bag_names_n)) return 0;
    bag_files = bag_l3 + bag_u32(l + 36);
    uint64_t items = bag_file("a/2/2/0");
    bag_icons_at = bag_file("a/0/9/4");
    if (!items || !bag_icons_at) { lg("bag: the items are not where X and Y have them"); return 0; }
    int got = 0;
    for (int i = 1; i < BAG_IDS; i++) {
        unsigned char d[64];
        if (bag_garc(items, i, d, sizeof d) < 16) continue;
        bag_flags[i] = (uint16_t)(d[8] | d[9] << 8);
        bag_kind[i] = d[15];
        got++;
    }
    if (!got) return 0;
    lg("bag: %d items read from the ROM", got);
    state = 1;
    return 1;
}
/* an item's picture, 30 x 30, RGBA: the game's own, from the ROM */
static const unsigned char *bag_icon30(int item)
{
    static unsigned char cache[BAG_IDS][30 * 30 * 4];
    static signed char have[BAG_IDS];
    if (item <= 0 || item >= BAG_IDS || !bag_rom_open()) return NULL;
    if (have[item]) return have[item] > 0 ? cache[item] : NULL;
    have[item] = -1;
    static unsigned char raw[4096], d[8192];
    int n = bag_garc(bag_icons_at, item - 1, raw, sizeof raw);
    int m = n ? bag_unlz11(raw, n, d, sizeof d) : 0;
    if (m < 4 + 512 + 0x28) return NULL;
    int nc = d[2] | d[3] << 8;
    if (nc < 1 || nc > 256 || 4 + 2 * nc + (nc <= 16 ? 512 : 1024) + 0x28 > m) return NULL;
    const unsigned char *pal = d + 4, *px = d + 4 + 2 * nc;
    for (int y = 0; y < 30; y++)
        for (int x = 0; x < 30; x++) {
            int tile = (y / 8) * 4 + x / 8, z = 0;              /* (8 x 8 tiles, in Morton order within) */
            for (int b = 0; b < 3; b++) z |= ((x >> b) & 1) << (2 * b) | ((y >> b) & 1) << (2 * b + 1);
            int p = 64 * tile + z;
            int k = nc <= 16 ? (px[p / 2] >> (p & 1 ? 0 : 4)) & 15 : px[p];
            unsigned v = k < nc ? pal[2 * k] | pal[2 * k + 1] << 8 : 0;
            unsigned char *o = cache[item] + 4 * (30 * y + x);
            o[0] = (unsigned char)((v >> 11 & 31) * 255 / 31);
            o[1] = (unsigned char)((v >> 6 & 31) * 255 / 31);
            o[2] = (unsigned char)((v >> 1 & 31) * 255 / 31);
            o[3] = v & 1 ? 255 : 0;
            if (!o[3]) o[0] = o[1] = o[2] = 0;
        }
    have[item] = 1;
    return cache[item];
}

/* ================================================================== the pockets */
#define BAG_N 32            /* (the game's own lists stop here) */
typedef struct { uint16_t id, n; } BagItem;
static BagItem bag_list[4][BAG_N];      /* HP/PP, Poke Balls, Status, Battle Items: as the game lists them */
static int bag_len[4];
static int bag_battle_item(int id)
{
    return id > 0 && id < BAG_IDS && (bag_flags[id] & 0x7800) && !((bag_flags[id] & 0x800) && bag_kind[id] == 0xFF);
}
static void bag_add(const unsigned char *p, int slots, int pocket, unsigned flag)
{
    for (int i = 0; i < slots && bag_len[pocket] < BAG_N; i++) {
        int id = p[4 * i] | p[4 * i + 1] << 8, n = p[4 * i + 2] | p[4 * i + 3] << 8;
        if (!bag_battle_item(id) || !n || !(bag_flags[id] & flag)) continue;
        bag_list[pocket][bag_len[pocket]].id = (uint16_t)id;
        bag_list[pocket][bag_len[pocket]++].n = (uint16_t)n;
    }
}
/* the player's pockets, from the game's memory: 1 if read */
static int bag_pouches(void)
{
    static unsigned char items[400 * 4], med[64 * 4], berry[72 * 4];
    if (!bag_rom_open() || !bag_find_base()) return 0;
    if (!bag_raw(bag_base + 0x8C67564, items, sizeof items) || !bag_raw(bag_base + 0x8C67564 + 0x968, med, sizeof med)
        || !bag_raw(bag_base + 0x8C67564 + 0xA68, berry, sizeof berry)) return 0;
    memset(bag_len, 0, sizeof bag_len);
    bag_add(med, 64, 0, 0x2000); bag_add(berry, 72, 0, 0x2000);
    bag_add(items, 400, 1, 0x800);
    bag_add(med, 64, 2, 0x4000); bag_add(berry, 72, 2, 0x4000);
    bag_add(items, 400, 3, 0x1000);
    return 1;
}

/* ================================================================== the item drawn on screen */
/* the item whose picture the bottom screen shows with its corner at (x, y) (the game draws it a little soft), or 0. ids:
   the n it can be (NULL: any battle item). Filtered or upscaled textures are drawn less like the ROM's picture, so one
   not near outright still counts when it is clearly the nearest */
static int bag_match(int x, int y, const int *ids, int n)
{
    static unsigned char soft[BAG_IDS][30 * 30 * 4];
    static signed char have[BAG_IDS];
    int best = 0;
    float bd = 45, next = 60;       /* (drawn plainly, the right one reads about 4 apart, the next nearest about 20) */
    for (int k = 0; k < (ids ? n : BAG_IDS - 1); k++) {
        int it = ids ? ids[k] : k + 1;
        if (it <= 0 || it >= BAG_IDS || it == best || !bag_battle_item(it)) continue;
        if (!have[it]) {
            const unsigned char *ic = bag_icon30(it);
            have[it] = -1;
            if (!ic) continue;
            static const float K[3] = { 0.2f, 0.6f, 0.2f };
            for (int j = 0; j < 30; j++)
                for (int i = 0; i < 30; i++) {
                    float r = 0, g = 0, b = 0, a = 0;
                    for (int v = -1; v <= 1; v++)
                        for (int u = -1; u <= 1; u++) {
                            int sx = i + u, sy = j + v;
                            if (sx < 0 || sy < 0 || sx >= 30 || sy >= 30) continue;
                            const unsigned char *p = ic + 4 * (30 * sy + sx);
                            float w = K[u + 1] * K[v + 1] * p[3] / 255.0f;
                            r += w * p[0]; g += w * p[1]; b += w * p[2]; a += w;
                        }
                    unsigned char *o = soft[it] + 4 * (30 * j + i);
                    o[0] = (unsigned char)(a > 0 ? r / a : 0); o[1] = (unsigned char)(a > 0 ? g / a : 0);
                    o[2] = (unsigned char)(a > 0 ? b / a : 0); o[3] = (unsigned char)(a * 255);
                }
            have[it] = 1;
        }
        if (have[it] < 0) continue;
        float d = next;             /* (this one's nearest, given up on once past the second's) */
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                float sum = 0;
                int m = 0;
                for (int j = 0; j < 30 && sum <= d * 3 * 900; j++)
                    for (int i = 0; i < 30; i++) {
                        const unsigned char *s = soft[it] + 4 * (30 * j + i);
                        if (s[3] <= 230) continue;
                        const unsigned char *c = rb[y + dy + j][x + dx + i];
                        sum += abs(c[0] - s[0]) + abs(c[1] - s[1]) + abs(c[2] - s[2]);
                        m++;
                    }
                if (m > 100 && sum / (3 * m) < d) d = sum / (3 * m);
            }
        if (d < bd) { next = bd; bd = d; best = it; }
        else if (d < next) next = d;
    }
    return bd < 14 || bd < 0.7f * next ? best : 0;
}

/* the pockets' pictures, the speech bubbles of the game's own pockets screen: 42 x 42, RGBA, from that screen's
   layout (entry 12 of a/0/0/5, an archive of its textures) */
#define BAG_ART 42
static const unsigned char *bag_pocket_art(int k)
{
    static const char *const NAME[4] = { "category_hp.bclim", "category_ball.bclim", "category_status.bclim",
                                         "category_battle.bclim" };
    static unsigned char art[4][BAG_ART * BAG_ART * 4];
    static int state;
    if (state) return state > 0 ? art[k] : NULL;
    if (!bag_rom_open()) return NULL;
    state = -1;
    const int MAX = 1 << 20;
    uint64_t garc = bag_file("a/0/0/5");
    unsigned char *raw = malloc(MAX), *d = malloc(MAX);
    int n = raw && d && garc ? bag_garc(garc, 12, raw, MAX) : 0;
    const unsigned char *a = raw;       /* (kept as it is in X and Y; unpacked if it is not) */
    if (n > 4 && raw[0] == 0x11) {
        int m = bag_unlz11(raw, n, d, MAX);
        if (m) a = d, n = m;
    }
    int at = 0, got = 0;
    while (at + 0x1C < n && memcmp(a + at, "darc", 4)) at++;
    uint32_t table = at + 0x1C < n ? bag_u32(a + at + 0x10) : 0;
    if (table && (uint64_t)at + table + 12 < (uint64_t)n) {
        const unsigned char *t = a + at + table;
        uint32_t files = bag_u32(t + 8);
        uint64_t names = (uint64_t)at + table + 12 * (uint64_t)files;
        for (uint32_t i = 1; i < files && names < (uint64_t)n; i++) {
            const unsigned char *e = t + 12 * i;
            uint64_t name = names + (bag_u32(e) & 0xFFFFFF), from = (uint64_t)at + bag_u32(e + 4);
            uint32_t size = bag_u32(e + 8);
            for (int w = 0; w < 4; w++) {
                uint32_t len = (uint32_t)strlen(NAME[w]);
                if (name + 2 * len + 2 > (uint64_t)n || !bag_name_is(a + name, 2 * len, NAME[w])
                    || a[name + 2 * len] || a[name + 2 * len + 1]) continue;
                /* 42 x 42 RGBA4 in 8 x 8 tiles (of 64 x 64), its sizes in the footer */
                if (from + size > (uint64_t)n || size < 64 * 64 * 2 + 0x28) continue;
                const unsigned char *f = a + from + size - 0x28;
                if (memcmp(f, "CLIM", 4) || (f[0x1C] | f[0x1D] << 8) != BAG_ART || (f[0x1E] | f[0x1F] << 8) != BAG_ART
                    || bag_u32(f + 0x20) != 8) continue;
                for (int y = 0; y < BAG_ART; y++)
                    for (int x = 0; x < BAG_ART; x++) {
                        int m = 0;
                        for (int b = 0; b < 3; b++) m |= (x >> b & 1) << 2 * b | (y >> b & 1) << (2 * b + 1);
                        const unsigned char *px = a + from + 2 * (((y / 8) * 8 + x / 8) * 64 + m);
                        int v = px[0] | px[1] << 8;
                        unsigned char *o = art[w] + 4 * (BAG_ART * y + x);
                        o[0] = (unsigned char)((v >> 12) * 17); o[1] = (unsigned char)((v >> 8 & 15) * 17);
                        o[2] = (unsigned char)((v >> 4 & 15) * 17); o[3] = (unsigned char)((v & 15) * 17);
                    }
                got |= 1 << w;
            }
        }
    }
    free(raw); free(d);
    if (got != 15) { lg("bag: no pocket pictures in the ROM (%d)", got); return NULL; }
    state = 1;
    return art[k];
}

/* ================================================================== the pictures, enlarged */
/* A cell for each place an icon is drawn (the list's six, the item's screen, the last used) in a texture of our own,
   each holding its item's picture at the size it is drawn: smoothed up eight times (Scale2x, three times over), then
   averaged down to that size. */
#define BAG_TW 1024
#define BAG_TH 768
#define BAG_CELL 256
enum { BAG_SLOT_USE = 6, BAG_SLOT_LAST, BAG_SLOT_HEAD, BAG_SLOTS };
#define PK_ITEM 10000       /* (item PK_ITEM + k: Pokemon icon k of usum_party.h; PK_ITEM * 2 + k: the same, greyed) */
static const unsigned char *pk_icon_px(int k);          /* its picture, 40 x 30 RGBA */
static unsigned char bag_tex[BAG_TH][BAG_TW][4];
static int bag_tex_dirty = 1;               /* (written whole when a picture in it changes: rarely) */
static void bag_scale2x(const uint32_t *s, int w, uint32_t *d)     /* w x w into 2w x 2w */
{
    for (int y = 0; y < w; y++)
        for (int x = 0; x < w; x++) {
            uint32_t e = s[y * w + x], b = y ? s[(y - 1) * w + x] : e, h = y < w - 1 ? s[(y + 1) * w + x] : e;
            uint32_t l = x ? s[y * w + x - 1] : e, r = x < w - 1 ? s[y * w + x + 1] : e;
            uint32_t e0 = e, e1 = e, e2 = e, e3 = e;
            if (b != h && l != r) {
                if (l == b) e0 = l;
                if (b == r) e1 = r;
                if (l == h) e2 = l;
                if (h == r) e3 = r;
            }
            d[2 * y * 2 * w + 2 * x] = e0; d[2 * y * 2 * w + 2 * x + 1] = e1;
            d[(2 * y + 1) * 2 * w + 2 * x] = e2; d[(2 * y + 1) * 2 * w + 2 * x + 1] = e3;
        }
}
/* item's picture, its content squared and made size px across, into the slot's cell: the cell's top left, or NULL.
   Below 0 a pocket's: -1 - pocket its symbol in a disc of its colour, -5 - pocket its whole bubble */
static int bag_cell(int slot, int item, int size, float *cx, float *cy)
{
    static int held[BAG_SLOTS], at[BAG_SLOTS];
    int ox = (slot % 4) * BAG_CELL + 2, oy = (slot / 4) * BAG_CELL + 2;
    *cx = (float)ox; *cy = (float)oy;
    if (size < 8) size = 8;
    if (size > BAG_CELL - 4) size = BAG_CELL - 4;
    if (held[slot] == item && at[slot] == size) return 1;
    static uint32_t a[320 * 320], b[320 * 320];
    const uint32_t *big;            /* the picture enlarged, w across, up times its own size */
    int w, up;
    float sx, sy, side;             /* the square of it shown, in its own pixels */
    if (item < 0) {
        const unsigned char *art = bag_pocket_art((-item - 1) & 3);
        if (!art) return 0;
        for (int i = 0; i < BAG_ART * BAG_ART; i++)
            a[i] = (uint32_t)art[4 * i] | (uint32_t)art[4 * i + 1] << 8 | (uint32_t)art[4 * i + 2] << 16 | (uint32_t)art[4 * i + 3] << 24;
        bag_scale2x(a, BAG_ART, b);
        bag_scale2x(b, 2 * BAG_ART, a);
        big = a; up = 4; w = 4 * BAG_ART;
        if (item > -5) {            /* the disc inside the bubble's rim: the symbol, its middle (19.5, 20) */
            for (int v = 0; v < w; v++)
                for (int u = 0; u < w; u++) {
                    float dx = (u + 0.5f) / up - 19.5f, dy = (v + 0.5f) / up - 20;
                    if (dx * dx + dy * dy > 13.2f * 13.2f) a[v * w + u] &= 0x00ffffffu;
                }
            side = 27; sx = 6; sy = 6.5f;
        } else {                    /* the bubble, tail and all */
            side = 36; sx = 1.5f; sy = 4.5f;
        }
    } else if (item >= PK_ITEM) {
        const unsigned char *ic = pk_icon_px(item % PK_ITEM);
        if (!ic) return 0;
        /* its drawing, cut from the 40 x 30 and squared, then smoothed up eight times as an item's is */
        int x0 = 40, y0 = 30, x1 = 0, y1 = 0;
        for (int y = 0; y < 30; y++)
            for (int x = 0; x < 40; x++)
                if (ic[4 * (40 * y + x) + 3]) { if (x < x0) x0 = x; if (x + 1 > x1) x1 = x + 1; if (y < y0) y0 = y; if (y + 1 > y1) y1 = y + 1; }
        if (x1 <= x0) return 0;
        int n = x1 - x0 > y1 - y0 ? x1 - x0 : y1 - y0;
        if (n > 40) n = 40;
        int ox0 = x0 - (n - (x1 - x0)) / 2, oy0 = y0 - (n - (y1 - y0)) / 2;
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                int sx = ox0 + x, sy = oy0 + y;
                uint32_t v = 0;
                if (sx >= 0 && sy >= 0 && sx < 40 && sy < 30) {
                    const unsigned char *q = ic + 4 * (40 * sy + sx);
                    unsigned r = q[0], g = q[1], bl = q[2];
                    if (item >= 2 * PK_ITEM) {
                        unsigned l = (2 * r + 5 * g + bl) / 8;
                        r = (r + 3 * l) / 4; g = (g + 3 * l) / 4; bl = (bl + 3 * l) / 4;
                    }
                    if (q[3]) v = r | g << 8 | bl << 16 | (uint32_t)q[3] << 24;
                }
                a[y * n + x] = v;
            }
        bag_scale2x(a, n, b);
        bag_scale2x(b, 2 * n, a);
        bag_scale2x(a, 4 * n, b);
        big = b; up = 8; w = 8 * n;
        side = (float)n; sx = 0; sy = 0;
    } else {
        const unsigned char *ic = bag_icon30(item);
        if (!ic) return 0;
        for (int i = 0; i < 900; i++) a[i] = (uint32_t)ic[4 * i] | (uint32_t)ic[4 * i + 1] << 8 | (uint32_t)ic[4 * i + 2] << 16 | (uint32_t)ic[4 * i + 3] << 24;
        bag_scale2x(a, 30, b);
        bag_scale2x(b, 60, a);
        bag_scale2x(a, 120, b);
        big = b; up = 8; w = 240;
        /* the picture's content, in a square at least 22 px across, so small ones (the balls) are not blown up as far */
        int x0 = 30, y0 = 30, x1 = 0, y1 = 0;
        for (int y = 0; y < 30; y++)
            for (int x = 0; x < 30; x++)
                if (ic[4 * (30 * y + x) + 3]) { if (x < x0) x0 = x; if (x + 1 > x1) x1 = x + 1; if (y < y0) y0 = y; if (y + 1 > y1) y1 = y + 1; }
        if (x1 <= x0) return 0;
        side = (float)(x1 - x0 > y1 - y0 ? x1 - x0 : y1 - y0);
        if (side < 22) side = 22;
        sx = (x0 + x1) / 2.0f - side / 2; sy = (y0 + y1) / 2.0f - side / 2;
    }
    float step = side * up / size;
    for (int j = -2; j < size + 2; j++)
        for (int i = -2; i < size + 2; i++) {
            unsigned char *o = bag_tex[oy + j][ox + i];
            if (i < 0 || j < 0 || i >= size || j >= size) { memset(o, 0, 4); continue; }
            float u0 = sx * up + i * step, u1 = u0 + step, v0 = sy * up + j * step, v1 = v0 + step;
            float r = 0, g = 0, bl = 0, al = 0;
            for (int v = (int)floorf(v0); v < v1; v++) {
                float wy = fminf(v + 1, v1) - fmaxf(v, v0);
                if (v < 0 || v >= w || wy <= 0) continue;
                for (int u = (int)floorf(u0); u < u1; u++) {
                    float wt = wy * (fminf(u + 1, u1) - fmaxf(u, u0));
                    if (u < 0 || u >= w || wt <= 0) continue;
                    uint32_t p = big[v * w + u];
                    float pa = (p >> 24) * wt;
                    r += (p & 255) * pa; g += (p >> 8 & 255) * pa; bl += (p >> 16 & 255) * pa; al += pa;
                }
            }
            o[0] = (unsigned char)(al > 0 ? r / al + 0.5f : 0);
            o[1] = (unsigned char)(al > 0 ? g / al + 0.5f : 0);
            o[2] = (unsigned char)(al > 0 ? bl / al + 0.5f : 0);
            float av = al / (step * step) + 0.5f;
            o[3] = (unsigned char)(av > 255 ? 255 : av);
        }
    /* clear pixels beside the picture take its colour, so blending at its edge does not darken it */
    for (int j = -1; j < size + 1; j++)
        for (int i = -1; i < size + 1; i++) {
            unsigned char *o = bag_tex[oy + j][ox + i];
            if (o[3]) continue;
            int r = 0, g = 0, bl = 0, n = 0;
            for (int v = -1; v <= 1; v++)
                for (int u = -1; u <= 1; u++) {
                    const unsigned char *q = bag_tex[oy + j + v][ox + i + u];
                    if (q[3]) { r += q[0]; g += q[1]; bl += q[2]; n++; }
                }
            if (n) { o[0] = (unsigned char)(r / n); o[1] = (unsigned char)(g / n); o[2] = (unsigned char)(bl / n); }
        }
    held[slot] = item;
    at[slot] = size;
    bag_tex_dirty = 1;
    return 1;
}
