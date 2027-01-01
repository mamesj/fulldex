# Writes usum_labels.h: the words on X Legacy and Y Legacy's corner battle buttons (FIGHT, BAG, RUN, POKEMON), the back arrow
# that takes RUN's place, and single letters for other text, as signed distance fields (8 steps a texel, 128 on the edge, less inside), so their fill
# and their outline stay sharp at any window size.
#   python3 gen_labels.py [Roboto[wdth,wght].ttf] > usum_labels.h
# The lettering is Roboto Condensed Bold (SIL Open Font License), as FullDex's corner buttons draw theirs.
import os, sys
import numpy as np
import cv2
from PIL import Image, ImageDraw, ImageFont

FONT = sys.argv[1] if len(sys.argv) > 1 else '/usr/share/fonts/truetype/google-fonts/ofl/roboto/Roboto[wdth,wght].ttf'
S = 4                      # pixels drawn a texel
SIZE = 40                  # the font size in texels
PAD = 10                   # texels round the ink (room for the outline and its softening)
STEPS = 8.0
WORDS = ['FIGHT', 'BAG', 'RUN', 'POKÉMON', '<back>',   # (<back>: the arrow)
         'HP/PP', 'RESTORE', 'POKÉ', 'BALLS', 'STATUS', 'BATTLE', 'ITEMS', 'USE',   # (the battle Bag's)
         'LAST USED ITEM', 'YES', 'NO']                          # (and a battle's question)

font = ImageFont.truetype(FONT, SIZE * S)
font.set_variation_by_axes([700, 75])          # weight, width: bold condensed


def capitals():
    """the capitals' top and foot (texels from the drawing origin), for placing every word by the middle of its capitals"""
    bb = font.getbbox('HIE')
    return bb[1] / S, bb[3] / S


def arrow():
    """the game's U-turn arrow (back), as tall as the capitals: its mask at S pixels a texel, with PAD texels round
    it"""
    top, foot = capitals()
    cap = foot - top
    uw, uh = 23.0, 20.0              # the units of the shape below
    k = cap / uh
    w, h = int(np.ceil(uw * k)) + 2 * PAD, int(np.ceil(uh * k)) + 2 * PAD
    yy, xx = np.mgrid[0:h * S, 0:w * S].astype(np.float32)
    u = ((xx + 0.5) / S - PAD) / k
    v = ((yy + 0.5) / S - PAD) / k

    def near(pts, half):
        d = np.full(u.shape, 1e9, np.float32)
        for (ax, ay), (bx, by) in zip(pts[:-1], pts[1:]):
            ex, ey = bx - ax, by - ay
            t = np.clip(((u - ax) * ex + (v - ay) * ey) / max(ex * ex + ey * ey, 1e-9), 0, 1)
            d = np.minimum(d, np.hypot(u - ax - t * ex, v - ay - t * ey))
        return d <= half

    def tri(a, b, c):
        def side(p, q):
            return (q[0] - p[0]) * (v - p[1]) - (q[1] - p[1]) * (u - p[0])
        s0, s1, s2 = side(a, b), side(b, c), side(c, a)
        return ((s0 >= 0) & (s1 >= 0) & (s2 >= 0)) | ((s0 <= 0) & (s1 <= 0) & (s2 <= 0))

    def arc(cx, cy, r, a0, a1, n=24):
        return [(cx + r * np.cos(np.radians(a)), cy + r * np.sin(np.radians(a))) for a in np.linspace(a0, a1, n)]

    # the top bar running right into the head, round the left, the foot's bar back to the right
    path = [(16.5, 5.3)] + arc(7.0, 9.8, 4.5, 270, 180) + arc(7.0, 13.2, 4.5, 180, 90) + [(20.6, 17.7)]
    a = near(path, 2.3) | tri((15.4, 0.0), (23.0, 5.4), (15.4, 10.8))
    capmid = PAD + cap / 2
    return w, h, capmid, a.astype(np.uint8)


def field(word):
    if word.startswith('<'):
        w, h, capmid, a = arrow()
        return sdf(w, h, capmid, a)
    bb = font.getbbox(word)
    w = int(np.ceil((bb[2] - bb[0]) / S)) + 2 * PAD
    top, foot = capitals()
    t0 = min(bb[1] / S, top) - PAD
    h = int(np.ceil(max(bb[3] / S, foot) - t0)) + PAD
    im = Image.new('L', (w * S, h * S), 0)
    ImageDraw.Draw(im).text((PAD * S - bb[0], -t0 * S), word, fill=255, font=font)
    a = (np.asarray(im) > 127).astype(np.uint8)
    capmid = (top + foot) / 2 - t0                                 # the capitals' middle, texels down the tile
    return sdf(w, h, capmid, a)


def sdf(w, h, capmid, a):
    out = cv2.distanceTransform(1 - a, cv2.DIST_L2, cv2.DIST_MASK_PRECISE)
    inside = cv2.distanceTransform(a, cv2.DIST_L2, cv2.DIST_MASK_PRECISE)
    sd = np.where(a > 0, -(inside - 0.5), out - 0.5) / S           # texels, less than 0 inside
    # each texel: the mean of the field over its 4 x 4 pixels (the field is smooth, so this is its middle's value)
    sd = sd.reshape(h, S, w, S).mean(axis=(1, 3))
    q = np.clip(np.round(128 + sd * STEPS), 0, 255).astype(np.uint8)
    return w, h, capmid, q


# single letters for text of any words (names, abilities, items), smaller, each placed by its baseline: its tile's left
# from the pen (left), the capitals' middle down the tile (mid) and how far the pen moves (adv)
TX_SIZE = 32
TX_PAD = 7
TX_CHARS = ''.join(chr(c) for c in range(33, 127)) + 'éÉ’‘“”…×♂♀'
SYMBOLS = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'     # (Roboto has no ♂ ♀; Bitstream Vera licence)
txfont = ImageFont.truetype(FONT, TX_SIZE * S)
txfont.set_variation_by_axes([700, 75])
symfont = ImageFont.truetype(SYMBOLS, TX_SIZE * S)
TX_CAPS = -txfont.getbbox('H', anchor='ls')[1] / S


def glyph(ch):
    f = symfont if ch in '♂♀' else txfont
    l, t, r, b = f.getbbox(ch, anchor='ls')
    left, right = int(np.floor(l / S)) - TX_PAD, int(np.ceil(r / S)) + TX_PAD
    top, bottom = int(np.floor(min(t / S, -TX_CAPS))) - TX_PAD, int(np.ceil(max(b / S, 0))) + TX_PAD
    w, h = right - left, bottom - top
    im = Image.new('L', (w * S, h * S), 0)
    ImageDraw.Draw(im).text((-left * S, -top * S), ch, fill=255, font=f, anchor='ls')
    a = (np.asarray(im) > 127).astype(np.uint8)
    q = sdf(w, h, 0, a)[3]
    return w, h, q, left, -top - TX_CAPS / 2, f.getlength(ch) / S


fields = [field(word) for word in WORDS]
glyphs = [glyph(ch) for ch in TX_CHARS]
# packed into rows of a 512-wide sheet, left to right
AW = 512
x = y = rowh = 0
at = []
for w, h in [(w, h) for w, h, c, q in fields] + [(g[0], g[1]) for g in glyphs]:
    if x + w > AW:
        x, y, rowh = 0, y + rowh + 1, 0
    at.append((x, y))
    x += w + 1
    rowh = max(rowh, h)
AH = y + rowh
cap_top, cap_foot = capitals()

print('/* usum_labels.h: made by gen_labels.py from %s. The corner battle buttons\' words as signed distance fields' %
      os.path.basename(FONT))
print('   (%g steps a texel, 128 on the edge, less inside), drawn at a font size of %d texels.' % (STEPS, SIZE))
print('   Roboto: Copyright 2011 The Roboto Project Authors (https://github.com/googlefonts/roboto-classic), under the SIL Open')
print('   Font License 1.1 (frontend/fonts/FONT-LICENSES.txt). The two gender signs are DejaVu Sans Bold\'s. */')
print('#define LB_W %d' % AW)
print('#define LB_H %d' % AH)
print('#define LB_SIZE %d.0f' % SIZE)
print('#define LB_STEPS %.1ff' % STEPS)
print('#define LB_CAP %.2ff   /* the capitals\' height, texels */' % (cap_foot - cap_top))
names = {'<back>': 'BACK'}
print('enum { %s, LB_N };' % ', '.join('LB_' + ''.join(ch if ch.isalnum() else '_' for ch in names.get(w, w).replace('É', 'E')) for w in WORDS))
print('/* each word\'s tile (x, y, w, h) and the middle of its capitals, down the tile */')
print('static const struct { short x, y, w, h; float mid; } LB[LB_N] = {')
for (w, h, c, q), (ax, ay), word in zip(fields, at, WORDS):
    print('    { %d, %d, %d, %d, %.2ff },   /* %s */' % (ax, ay, w, h, c, word.replace('É', 'E')))
print('};')
print('#define TX_CAP %.2ff' % TX_CAPS)
print('#define TX_SPACE %.2ff' % (txfont.getlength(' ') / S))
print('#define TX_N %d' % len(TX_CHARS))
print('/* each letter, by its code: its tile (x, y, w, h), its left from the pen, the capitals\' middle down it, the pen\'s step */')
print('static const struct { unsigned short c; short x, y, w, h; float left, mid, adv; } TX[TX_N] = {')
for ch, (w, h, q, left, mid, adv), (ax, ay) in sorted(zip(TX_CHARS, glyphs, at[len(fields):]), key=lambda t: ord(t[0])):
    print('    { 0x%04x, %d, %d, %d, %d, %.1ff, %.2ff, %.2ff },' % (ord(ch), ax, ay, w, h, left, mid, adv))
print('};')
sheet = np.full((AH, AW), 255, np.uint8)
for (w, h, c, q), (ax, ay) in zip(fields, at):
    sheet[ay:ay + h, ax:ax + w] = q
for (w, h, q, left, mid, adv), (ax, ay) in zip(glyphs, at[len(fields):]):
    sheet[ay:ay + h, ax:ax + w] = q
# the sheet is smooth: kept as the change from the texel before (rows end to end), run-length encoded (count, change)
flat = sheet.reshape(-1).astype(np.int32)
delta = np.diff(flat, prepend=255) & 255
runs = []
i = 0
while i < len(delta):
    j = i + 1
    while j < len(delta) and delta[j] == delta[i] and j - i < 255:
        j += 1
    runs += [j - i, int(delta[i])]
    i = j
print('static const unsigned char LB_RLE[%d] = {   /* (count, change from the texel before), from 255 */' % len(runs))
for k in range(0, len(runs), 40):
    print('    ' + ','.join(str(v) for v in runs[k:k + 40]) + ',')
print('};')
