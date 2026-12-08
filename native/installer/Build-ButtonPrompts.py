"""Build Venom replacement button-prompt art (PlayStation and Keyboard styles) from STOCK glyph files.

The game draws every button prompt (menu button bars, in-fight tutorials, HUD hints) by importing small
Apt movies from data/xenon/fe/external/ion_sports07/platform/{proxy,xenon}/art/<name>.big. Each holds one
(two for lbrb/ltrt, two for controllers) XPR2 texture: DXT5, tiled, 8in16, glyph in the top-left
W x H of a 128x128 surface. This tool keeps every file byte-for-byte except those textures, which it
replaces with procedurally drawn art (own shapes and an own 5x7 / 3x5 pixel font; no third-party art).

Output (<out> must not exist or be empty):
  playstation/<name>.big    cross/circle/square/triangle, L1 R1 L2 R2, L/R sticks, d-pad, START/SELECT, PS
  keyboard/<name>.big       key caps labelled from keyboard.txt (default layout when not given),
                            WASD / IJKL / arrow-key clusters for the sticks and d-pad
  preview-playstation.png, preview-keyboard.png, preview-stock.png   (4x contact sheets)
  button-prompts.json       receipt (inputs, outputs, hashes)
controllers.big (the controller picture) is not replaced.

The runtime serves these when --venom_button_prompts=1 (playstation) or 2 (keyboard), from
--venom_button_prompts_root=<out> (or <venom_settings_ui_root>/prompts). Restart to apply.

Usage:
  python -I -B Build-ButtonPrompts.py --apt-tools <dir> --art <stock ...\\platform\\proxy\\art> --out <dir>
         [--keyboard <keyboard.txt>]
Pure Python 3 standard library.
"""
from argparse import ArgumentParser
from hashlib import file_digest, sha256
import json
from pathlib import Path
import sys

# v0.1.9 installer: xenos_dxt.py sits next to this script in the launcher folder (tools/ in the
# research copy).
sys.path.insert(0, str(Path(__file__).resolve().parent / 'tools'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from xenos_dxt import Xpr2Texture, write_png  # noqa: E402

TOOLS_SHA256 = {
    'aptpatch_display.py': '596d698c46de67a0c3c86f12fcedb720d705c8655d8e507bf1b61646e8f2fdfd',
    'refpack.py': '548468db5b136ebb2443d82560c9e9bd08632314605039e13646e99b5cddd540',
    'refpack_enc.py': 'c9ff4171d0d4d91e398222e02776bcce43f1e9ccd2e4a7433f03b56592002677',
}
EXPECTED_FILES = [
    'a', 'a_noswap', 'b', 'b_noswap', 'controllers', 'dpad', 'dpad_all', 'dpad_d', 'dpad_l', 'dpad_lr',
    'dpad_lrd', 'dpad_r', 'dpad_u', 'dpad_ud', 'hud', 'l3', 'las', 'las_all', 'las_d', 'las_l', 'las_lr',
    'las_none', 'las_r', 'las_u', 'las_ud', 'lb', 'lbrb', 'lt', 'ltrt', 'r3', 'ras', 'ras_all', 'ras_d',
    'ras_l', 'ras_lr', 'ras_none', 'ras_r', 'ras_u', 'ras_ud', 'rb', 'rt', 'select', 'start', 'x', 'y']
SKIP = {'controllers'}

# ------------------------------------------------------------------ own pixel fonts
FONT5x7 = {
    'A': ['01110', '10001', '10001', '11111', '10001', '10001', '10001'],
    'B': ['11110', '10001', '10001', '11110', '10001', '10001', '11110'],
    'C': ['01111', '10000', '10000', '10000', '10000', '10000', '01111'],
    'D': ['11110', '10001', '10001', '10001', '10001', '10001', '11110'],
    'E': ['11111', '10000', '10000', '11110', '10000', '10000', '11111'],
    'F': ['11111', '10000', '10000', '11110', '10000', '10000', '10000'],
    'G': ['01111', '10000', '10000', '10011', '10001', '10001', '01111'],
    'H': ['10001', '10001', '10001', '11111', '10001', '10001', '10001'],
    'I': ['11111', '00100', '00100', '00100', '00100', '00100', '11111'],
    'J': ['00111', '00010', '00010', '00010', '00010', '10010', '01100'],
    'K': ['10001', '10010', '10100', '11000', '10100', '10010', '10001'],
    'L': ['10000', '10000', '10000', '10000', '10000', '10000', '11111'],
    'M': ['10001', '11011', '10101', '10101', '10001', '10001', '10001'],
    'N': ['10001', '11001', '10101', '10011', '10001', '10001', '10001'],
    'O': ['01110', '10001', '10001', '10001', '10001', '10001', '01110'],
    'P': ['11110', '10001', '10001', '11110', '10000', '10000', '10000'],
    'Q': ['01110', '10001', '10001', '10001', '10101', '10010', '01101'],
    'R': ['11110', '10001', '10001', '11110', '10100', '10010', '10001'],
    'S': ['01111', '10000', '10000', '01110', '00001', '00001', '11110'],
    'T': ['11111', '00100', '00100', '00100', '00100', '00100', '00100'],
    'U': ['10001', '10001', '10001', '10001', '10001', '10001', '01110'],
    'V': ['10001', '10001', '10001', '10001', '10001', '01010', '00100'],
    'W': ['10001', '10001', '10001', '10101', '10101', '10101', '01010'],
    'X': ['10001', '10001', '01010', '00100', '01010', '10001', '10001'],
    'Y': ['10001', '10001', '01010', '00100', '00100', '00100', '00100'],
    'Z': ['11111', '00001', '00010', '00100', '01000', '10000', '11111'],
    '0': ['01110', '10011', '10101', '10101', '11001', '10001', '01110'],
    '1': ['00100', '01100', '00100', '00100', '00100', '00100', '01110'],
    '2': ['01110', '10001', '00001', '00110', '01000', '10000', '11111'],
    '3': ['11110', '00001', '00001', '01110', '00001', '00001', '11110'],
    '4': ['00010', '00110', '01010', '10010', '11111', '00010', '00010'],
    '5': ['11111', '10000', '11110', '00001', '00001', '10001', '01110'],
    '6': ['00110', '01000', '10000', '11110', '10001', '10001', '01110'],
    '7': ['11111', '00001', '00010', '00100', '01000', '01000', '01000'],
    '8': ['01110', '10001', '10001', '01110', '10001', '10001', '01110'],
    '9': ['01110', '10001', '10001', '01111', '00001', '00010', '01100'],
    '-': ['00000', '00000', '00000', '11111', '00000', '00000', '00000'],
    '+': ['00000', '00100', '00100', '11111', '00100', '00100', '00000'],
    '/': ['00001', '00010', '00010', '00100', '01000', '01000', '10000'],
    '.': ['00000', '00000', '00000', '00000', '00000', '01100', '01100'],
    ',': ['00000', '00000', '00000', '00000', '01100', '00100', '01000'],
    ';': ['00000', '01100', '01100', '00000', '01100', '00100', '01000'],
    "'": ['00100', '00100', '01000', '00000', '00000', '00000', '00000'],
    '`': ['01000', '00100', '00010', '00000', '00000', '00000', '00000'],
    '[': ['01110', '01000', '01000', '01000', '01000', '01000', '01110'],
    ']': ['01110', '00010', '00010', '00010', '00010', '00010', '01110'],
    '\\': ['10000', '01000', '01000', '00100', '00010', '00010', '00001'],
}
FONT3x5 = {
    'A': ['010', '101', '111', '101', '101'], 'B': ['110', '101', '110', '101', '110'],
    'C': ['011', '100', '100', '100', '011'], 'D': ['110', '101', '101', '101', '110'],
    'E': ['111', '100', '110', '100', '111'], 'F': ['111', '100', '110', '100', '100'],
    'G': ['011', '100', '101', '101', '011'], 'H': ['101', '101', '111', '101', '101'],
    'I': ['111', '010', '010', '010', '111'], 'J': ['001', '001', '001', '101', '010'],
    'K': ['101', '101', '110', '101', '101'], 'L': ['100', '100', '100', '100', '111'],
    'M': ['101', '111', '111', '101', '101'], 'N': ['110', '101', '101', '101', '101'],
    'O': ['010', '101', '101', '101', '010'], 'P': ['110', '101', '110', '100', '100'],
    'Q': ['010', '101', '101', '110', '011'], 'R': ['110', '101', '110', '101', '101'],
    'S': ['011', '100', '010', '001', '110'], 'T': ['111', '010', '010', '010', '010'],
    'U': ['101', '101', '101', '101', '111'], 'V': ['101', '101', '101', '101', '010'],
    'W': ['101', '101', '111', '111', '101'], 'X': ['101', '101', '010', '101', '101'],
    'Y': ['101', '101', '010', '010', '010'], 'Z': ['111', '001', '010', '100', '111'],
    '0': ['111', '101', '101', '101', '111'], '1': ['010', '110', '010', '010', '111'],
    '2': ['110', '001', '010', '100', '111'], '3': ['110', '001', '010', '001', '110'],
    '4': ['101', '101', '111', '001', '001'], '5': ['111', '100', '110', '001', '110'],
    '6': ['011', '100', '111', '101', '111'], '7': ['111', '001', '010', '010', '010'],
    '8': ['111', '101', '111', '101', '111'], '9': ['111', '101', '111', '001', '110'],
}


# ------------------------------------------------------------------ tiny anti-aliased rasteriser
class Canvas:
    SS = 4

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = [[[0.0, 0.0, 0.0, 0.0] for _ in range(w)] for _ in range(h)]

    def fill(self, inside, color, bbox=None):
        """Composite colour (r,g,b,a 0..255) over pixels by supersampled coverage of inside(x,y)."""
        x0, y0, x1, y1 = bbox or (0, 0, self.w, self.h)
        x0, y0 = max(0, int(x0) - 1), max(0, int(y0) - 1)
        x1, y1 = min(self.w, int(x1) + 2), min(self.h, int(y1) + 2)
        s = self.SS
        for y in range(y0, y1):
            for x in range(x0, x1):
                n = 0
                for j in range(s):
                    for i in range(s):
                        if inside(x + (i + 0.5) / s, y + (j + 0.5) / s):
                            n += 1
                if n:
                    self.blend(x, y, color, n / (s * s))

    def blend(self, x, y, color, cov):
        r, g, b, a = color
        sa = (a / 255.0) * cov
        d = self.px[y][x]
        da = d[3] / 255.0
        oa = sa + da * (1 - sa)
        if oa <= 0:
            return
        for k, c in enumerate((r, g, b)):
            d[k] = (c * sa + d[k] * da * (1 - sa)) / oa
        d[3] = oa * 255.0


def circle(cx, cy, r):
    return lambda x, y: (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def ring(cx, cy, ro, ri):
    return lambda x, y: ri * ri <= (x - cx) ** 2 + (y - cy) ** 2 <= ro * ro


def rrect(x0, y0, x1, y1, r):
    def inside(x, y):
        if not (x0 <= x <= x1 and y0 <= y <= y1):
            return False
        cx = min(max(x, x0 + r), x1 - r)
        cy = min(max(y, y0 + r), y1 - r)
        return (x - cx) ** 2 + (y - cy) ** 2 <= r * r
    return inside


def poly(pts):
    def inside(x, y):
        c = False
        j = len(pts) - 1
        for i in range(len(pts)):
            xi, yi = pts[i]
            xj, yj = pts[j]
            if (yi > y) != (yj > y) and x < (xj - xi) * (y - yi) / (yj - yi) + xi:
                c = not c
            j = i
        return c
    return inside


def capsule(ax, ay, bx, by, hw):
    dx, dy = bx - ax, by - ay
    ll = dx * dx + dy * dy

    def inside(x, y):
        t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / ll))
        px, py = ax + t * dx - x, ay + t * dy - y
        return px * px + py * py <= hw * hw
    return inside


def minus(a, b):
    return lambda x, y: a(x, y) and not b(x, y)


def union(*fs):
    return lambda x, y: any(f(x, y) for f in fs)


def text_shape(label, cx, cy, scale=1.0, font=None):
    """Inside-test for a pixel-font label centred at (cx, cy); returns (inside, width, height)."""
    font = font or (FONT5x7 if all(c in FONT5x7 for c in label) else FONT3x5)
    cw, ch = len(next(iter(font.values()))[0]), len(next(iter(font.values())))
    gap = 1
    w = (len(label) * (cw + gap) - gap) * scale
    h = ch * scale
    x0, y0 = cx - w / 2, cy - h / 2
    cells = set()
    for k, c in enumerate(label):
        rows = font.get(c)
        if not rows:
            continue
        for j, row in enumerate(rows):
            for i, bit in enumerate(row):
                if bit == '1':
                    cells.add((k * (cw + gap) + i, j))

    def inside(x, y):
        return (int((x - x0) // scale), int((y - y0) // scale)) in cells if x >= x0 and y >= y0 else False
    return inside, w, h


def fit_text(label, cx, cy, max_w, max_h):
    """Largest readable rendering of label that fits max_w x max_h (5x7 preferred, then 3x5)."""
    best = None
    for font in (FONT5x7, FONT3x5):
        if not all(c in font for c in label):
            continue
        cw, ch = len(font['A'][0]), len(font['A'])
        for scale in (2.0, 1.0):
            w = (len(label) * (cw + 1) - 1) * scale
            if w <= max_w and ch * scale <= max_h:
                best = text_shape(label, cx, cy, scale, font)
                break
        if best:
            break
    return best or text_shape(label[:4], cx, cy, 1.0, FONT3x5)


def arrow(cx, cy, direction, size):
    """Filled triangle pointing up/down/left/right centred at (cx, cy)."""
    s = size
    pts = {'u': [(cx, cy - s), (cx + s * 1.1, cy + s * 0.6), (cx - s * 1.1, cy + s * 0.6)],
           'd': [(cx, cy + s), (cx + s * 1.1, cy - s * 0.6), (cx - s * 1.1, cy - s * 0.6)],
           'l': [(cx - s, cy), (cx + s * 0.6, cy - s * 1.1), (cx + s * 0.6, cy + s * 1.1)],
           'r': [(cx + s, cy), (cx - s * 0.6, cy - s * 1.1), (cx - s * 0.6, cy + s * 1.1)]}[direction]
    return poly(pts)


# ------------------------------------------------------------------ palette
SHADOW = (0, 0, 0, 110)
DARK = (28, 29, 33, 255)
EDGE = (196, 198, 204, 255)
WHITE = (242, 242, 240, 255)
PS_COLORS = {'cross': (120, 170, 240, 255), 'circle': (240, 96, 96, 255),
             'square': (226, 120, 206, 255), 'triangle': (70, 210, 160, 255)}
CAP_FACE = (226, 227, 230, 255)
CAP_SIDE = (120, 122, 130, 255)
CAP_TEXT = (26, 27, 32, 255)
CAP_HOT = (255, 206, 64, 255)


def shadowed(c, shape_fn, color, dx=1.0, dy=1.5):
    c.fill(lambda x, y: shape_fn(x - dx, y - dy), SHADOW)
    c.fill(shape_fn, color)


# ------------------------------------------------------------------ PlayStation art
def ps_face(c, kind):
    cx, cy, r = 15.0, 15.0, 13.5
    shadowed(c, circle(cx, cy, r), EDGE)
    c.fill(circle(cx, cy, r - 1.6), DARK)
    col = PS_COLORS[kind]
    if kind == 'cross':
        c.fill(union(capsule(cx - 5.5, cy - 5.5, cx + 5.5, cy + 5.5, 1.7),
                     capsule(cx - 5.5, cy + 5.5, cx + 5.5, cy - 5.5, 1.7)), col)
    elif kind == 'circle':
        c.fill(ring(cx, cy, 7.0, 4.3), col)
    elif kind == 'square':
        c.fill(minus(rrect(cx - 6.2, cy - 6.2, cx + 6.2, cy + 6.2, 0.8),
                     rrect(cx - 3.9, cy - 3.9, cx + 3.9, cy + 3.9, 0.3)), col)
    elif kind == 'triangle':
        outer = [(cx, cy - 7.6), (cx + 7.4, cy + 5.2), (cx - 7.4, cy + 5.2)]
        inner = [(cx, cy - 3.3), (cx + 3.7, cy + 3.0), (cx - 3.7, cy + 3.0)]
        c.fill(minus(poly(outer), poly(inner)), col)


def ps_shoulder(c, label, trigger):
    w, h = c.w, c.h
    x0, x1 = 1.0, w - 3.0
    y0, y1 = (2.0, h - 4.0) if trigger else (6.0, h - 6.0)
    shape = rrect(x0, y0, x1, y1, 6.0 if trigger else 7.0)
    shadowed(c, shape, EDGE)
    c.fill(rrect(x0 + 1.6, y0 + 1.6, x1 - 1.6, y1 - 1.6, 5.0), DARK)
    inside, _, _ = fit_text(label, (x0 + x1) / 2, (y0 + y1) / 2, x1 - x0 - 6, y1 - y0 - 6)
    c.fill(inside, WHITE)


def ps_small_pill(c, label):
    shape = rrect(1.0, 9.0, c.w - 3.0, c.h - 11.0, 5.0)
    shadowed(c, shape, EDGE)
    c.fill(rrect(2.4, 10.4, c.w - 4.4, c.h - 12.4, 3.8), DARK)
    inside, _, _ = text_shape(label, (c.w - 2) / 2, (c.h - 2) / 2, 1.0, FONT3x5)
    c.fill(inside, WHITE)


def ps_home(c):
    ps_face_base(c)
    inside, _, _ = text_shape('PS', 15.0, 15.0, 1.6, FONT5x7)
    c.fill(inside, WHITE)


def ps_face_base(c):
    shadowed(c, circle(15.0, 15.0, 13.5), EDGE)
    c.fill(circle(15.0, 15.0, 11.9), DARK)


def layout_cluster(w, h, dirs):
    """Centre of the main disc and arrow anchor points for a stick / d-pad glyph of size w x h."""
    has = {d: d in dirs for d in 'udlr'}
    cx = w / 2 - 1
    cy = h / 2 - 1
    if w > 34 and has['l'] and not has['r']:
        cx = w - 17
    if w > 34 and has['r'] and not has['l']:
        cx = 15
    if h > 34 and has['u'] and not has['d']:
        cy = h - 17
    if h > 34 and has['d'] and not has['u']:
        cy = 15
    return cx, cy


def parse_dirs(suffix):
    return {'': '', 'none': '', 'all': 'udlr', 'u': 'u', 'd': 'd', 'l': 'l', 'r': 'r',
            'ud': 'ud', 'lr': 'lr', 'lrd': 'lrd'}[suffix]


def ps_stick(c, side, dirs, press=False):
    cx, cy = layout_cluster(c.w, c.h, dirs)
    r = 11.5
    shadowed(c, circle(cx, cy, r), EDGE)
    c.fill(circle(cx, cy, r - 1.6), DARK)
    c.fill(ring(cx, cy, r - 3.2, r - 4.2), (90, 92, 100, 255))
    label = side + ('3' if press else '')
    inside, _, _ = fit_text(label, cx, cy, 2 * r - 8, 2 * r - 8)
    c.fill(inside, WHITE)
    for d in dirs:
        ax = cx + {'l': -(r + 5.5), 'r': r + 5.5}.get(d, 0)
        ay = cy + {'u': -(r + 5.5), 'd': r + 5.5}.get(d, 0)
        shadowed(c, arrow(ax, ay, d, 4.2), WHITE)
    if press:  # press marker: small arrow pointing down onto the stick
        pass


def dpad_pad(cx, cy, d, inner=2.2, outer=13.0, half=4.6):
    """One PlayStation-style d-pad arm: a pentagon pointing away from the centre."""
    tip = inner + 0.6
    base = [(-half, -tip - half * 0.7), (-half, -outer), (half, -outer), (half, -tip - half * 0.7), (0.0, -tip)]
    rot = {'u': lambda x, y: (x, y), 'd': lambda x, y: (-x, -y),
           'l': lambda x, y: (y, -x), 'r': lambda x, y: (-y, x)}[d]
    return poly([(cx + rx, cy + ry) for rx, ry in (rot(x, y) for x, y in base)])


def ps_dpad(c, dirs):
    cx, cy = c.w / 2 - 1, c.h / 2 - 1
    plain = dirs in ('', 'udlr')
    for d in 'udlr':
        hot = plain or d in dirs
        colour = WHITE if plain else (CAP_HOT if hot else (112, 114, 122, 255))
        shadowed(c, dpad_pad(cx, cy, d), colour)


# ------------------------------------------------------------------ keyboard art
KEY_LABELS = {'return': 'ENTER', 'enter': 'ENTER', 'numpadenter': 'ENTER', 'backspace': 'BKSP',
              'bksp': 'BKSP', 'escape': 'ESC', 'esc': 'ESC', 'space': 'SPACE', 'spacebar': 'SPACE',
              'shift': 'SHIFT', 'lshift': 'SHIFT', 'rshift': 'SHIFT', 'leftshift': 'SHIFT',
              'rightshift': 'SHIFT', 'control': 'CTRL', 'ctrl': 'CTRL', 'lctrl': 'CTRL', 'rctrl': 'CTRL',
              'alt': 'ALT', 'lalt': 'ALT', 'ralt': 'ALT', 'tab': 'TAB', 'delete': 'DEL', 'del': 'DEL',
              'insert': 'INS', 'ins': 'INS', 'home': 'HOME', 'end': 'END', 'pageup': 'PGUP',
              'pgup': 'PGUP', 'pagedown': 'PGDN', 'pgdn': 'PGDN', 'capslock': 'CAPS', 'minus': '-',
              'plus': '+', 'equals': '+', 'comma': ',', 'period': '.', 'semicolon': ';', 'slash': '/',
              'backslash': '\\', 'lbracket': '[', 'rbracket': ']', 'quote': "'", 'apostrophe': "'",
              'backtick': '`', 'grave': '`', 'lmb': 'LMB', 'rmb': 'RMB', 'mmb': 'MMB',
              'numpadplus': 'NUM+', 'numpadminus': 'NUM-', 'numpadstar': 'NUM*', 'numpadslash': 'NUM/',
              'printscreen': 'PRTSC', 'pause': 'PAUSE', 'numlock': 'NUMLK', 'scrolllock': 'SCRLK',
              'none': '-'}
ARROW_KEYS = {'up': 'u', 'down': 'd', 'left': 'l', 'right': 'r', 'arrowup': 'u', 'arrowdown': 'd',
              'arrowleft': 'l', 'arrowright': 'r'}

CONTROLS_DEFAULT = {
    'a': 'Enter', 'b': 'Backspace', 'x': 'R', 'y': 'F', 'lb': 'Q', 'rb': 'E', 'lt': 'Shift', 'rt': 'Space',
    'start': 'Esc', 'back': 'Tab', 'guide': 'none', 'ls_press': 'C', 'rs_press': 'V',
    'dpad_up': 'Up', 'dpad_down': 'Down', 'dpad_left': 'Left', 'dpad_right': 'Right',
    'ls_up': 'W', 'ls_down': 'S', 'ls_left': 'A', 'ls_right': 'D',
    'rs_up': 'I', 'rs_down': 'K', 'rs_left': 'J', 'rs_right': 'L',
}


ICON_KEYS = {'return': 'enter', 'enter': 'enter', 'numpadenter': 'enter', 'backspace': 'backspace',
             'bksp': 'backspace', 'shift': 'shift', 'lshift': 'shift', 'rshift': 'shift', 'leftshift': 'shift',
             'rightshift': 'shift', 'space': 'space', 'spacebar': 'space'}


def key_label(name):
    n = name.strip().lower()
    if n in ICON_KEYS:
        return ('icon', ICON_KEYS[n])
    if n in ARROW_KEYS:
        return ('arrow', ARROW_KEYS[n])
    if n in KEY_LABELS:
        return ('text', KEY_LABELS[n])
    if n.startswith('numpad') and len(n) == 7:
        return ('text', 'NUM' + n[6])
    return ('text', n.upper()[:5])


def read_keyboard_map(path):
    m = dict(CONTROLS_DEFAULT)
    if path and Path(path).exists():
        for line in Path(path).read_text(encoding='utf-8', errors='replace').splitlines():
            line = line.split('#', 1)[0].strip()
            if '=' not in line:
                continue
            k, v = (s.strip() for s in line.split('=', 1))
            if k.lower() in m:
                first = v.split(',')[0].strip() or 'none'
                m[k.lower()] = first
    return m


def keycap(c, x0, y0, x1, y1, label, hot=False, shadow=True):
    r = min(3.0, (x1 - x0) / 4)
    if shadow:
        c.fill(rrect(x0 + 1, y0 + 1.5, x1 + 1, y1 + 1.5, r), SHADOW)
    c.fill(rrect(x0, y0, x1, y1, r), CAP_SIDE)
    face = CAP_HOT if hot else CAP_FACE
    c.fill(rrect(x0 + 1.0, y0 + 0.8, x1 - 1.0, y1 - 2.4, max(1.0, r - 1)), face)
    kind, value = label
    fx0, fy0, fx1, fy1 = x0 + 1.0, y0 + 0.8, x1 - 1.0, y1 - 2.4
    cx, cy = (fx0 + fx1) / 2, (fy0 + fy1) / 2
    if kind == 'arrow':
        c.fill(arrow(cx, cy, value, min(fx1 - fx0, fy1 - fy0) * 0.28), CAP_TEXT)
    elif kind == 'icon':
        k = min(fx1 - fx0, fy1 - fy0) / 22.0
        if value == 'enter':      # hooked return arrow
            c.fill(union(capsule(cx + 6 * k, cy - 6 * k, cx + 6 * k, cy + 2 * k, 1.5 * k),
                         capsule(cx + 6 * k, cy + 2 * k, cx - 3 * k, cy + 2 * k, 1.5 * k),
                         arrow(cx - 5 * k, cy + 2 * k, 'l', 4.2 * k)), CAP_TEXT)
        elif value == 'backspace':  # long left arrow
            c.fill(union(capsule(cx - 2 * k, cy, cx + 8 * k, cy, 1.5 * k), arrow(cx - 4.5 * k, cy, 'l', 4.6 * k)),
                   CAP_TEXT)
        elif value == 'shift':    # hollow up arrow
            outer = [(cx, cy - 8 * k), (cx + 7.5 * k, cy), (cx + 3.5 * k, cy), (cx + 3.5 * k, cy + 7 * k),
                     (cx - 3.5 * k, cy + 7 * k), (cx - 3.5 * k, cy), (cx - 7.5 * k, cy)]
            inner = [(cx, cy - 5.2 * k), (cx + 4.6 * k, cy - 1.4 * k), (cx + 2.0 * k, cy - 1.4 * k),
                     (cx + 2.0 * k, cy + 5.4 * k), (cx - 2.0 * k, cy + 5.4 * k), (cx - 2.0 * k, cy - 1.4 * k),
                     (cx - 4.6 * k, cy - 1.4 * k)]
            c.fill(minus(poly(outer), poly(inner)), CAP_TEXT)
        elif value == 'space':    # open bracket
            c.fill(union(capsule(cx - 8 * k, cy + 4 * k, cx + 8 * k, cy + 4 * k, 1.4 * k),
                         capsule(cx - 8 * k, cy + 4 * k, cx - 8 * k, cy - 1 * k, 1.4 * k),
                         capsule(cx + 8 * k, cy + 4 * k, cx + 8 * k, cy - 1 * k, 1.4 * k)), CAP_TEXT)
    else:
        inside, _, _ = fit_text(value, cx, cy, fx1 - fx0 - 2, fy1 - fy0 - 2)
        c.fill(inside, CAP_TEXT)


def kb_single(c, label):
    keycap(c, 1.0, 2.0, c.w - 3.0, c.h - 3.0, label)


def kb_cluster(c, labels, dirs):
    """Inverted-T of four key caps (up / left down right); caps in dirs are highlighted."""
    w, h = c.w, c.h
    s = min((w - 3) / 3.0, (h - 3) / 2.0)
    s = min(s, 16.0)
    x0 = (w - 3 - 3 * s) / 2 + 0.5
    y0 = (h - 3 - 2 * s) / 2 + 0.5
    pos = {'u': (x0 + s, y0), 'l': (x0, y0 + s), 'd': (x0 + s, y0 + s), 'r': (x0 + 2 * s, y0 + s)}
    for d in 'ulrd':
        px, py = pos[d]
        keycap(c, px + 0.3, py + 0.3, px + s - 0.3, py + s - 0.3, labels[d], hot=d in dirs)


# ------------------------------------------------------------------ per-file drawing
def draw(style, name, index, w, h, kmap):
    c = Canvas(w, h)
    base, _, suffix = name.partition('_')
    if name in ('a_noswap', 'b_noswap'):
        base, suffix = name[0], ''
    if style == 'playstation':
        if base in ('a', 'b', 'x', 'y'):
            ps_face(c, {'a': 'cross', 'b': 'circle', 'x': 'square', 'y': 'triangle'}[base])
        elif name in ('lb', 'rb'):
            ps_shoulder(c, 'L1' if name == 'lb' else 'R1', False)
        elif name in ('lt', 'rt'):
            ps_shoulder(c, 'L2' if name == 'lt' else 'R2', True)
        elif name == 'lbrb':
            ps_shoulder(c, ['L1', 'R1'][index], False)
        elif name == 'ltrt':
            ps_shoulder(c, ['L2', 'R2'][index], True)
        elif name == 'start':
            ps_small_pill(c, 'START')
        elif name == 'select':
            ps_small_pill(c, 'SELECT')
        elif name == 'hud':
            ps_home(c)
        elif name in ('l3', 'r3'):
            ps_stick(c, 'L' if name == 'l3' else 'R', '', press=True)
        elif base in ('las', 'ras'):
            ps_stick(c, 'L' if base == 'las' else 'R', parse_dirs(suffix))
        elif base == 'dpad':
            ps_dpad(c, parse_dirs(suffix))
        else:
            raise AssertionError(name)
    else:
        lab = lambda ctl: key_label(kmap[ctl])  # noqa: E731
        single = {'a': 'a', 'b': 'b', 'x': 'x', 'y': 'y', 'lb': 'lb', 'rb': 'rb', 'lt': 'lt', 'rt': 'rt',
                  'start': 'start', 'select': 'back', 'hud': 'guide', 'l3': 'ls_press', 'r3': 'rs_press'}
        if name in ('a_noswap', 'b_noswap'):
            kb_single(c, lab(name[0]))
        elif name in single:
            kb_single(c, lab(single[name]))
        elif name == 'lbrb':
            kb_single(c, lab(['lb', 'rb'][index]))
        elif name == 'ltrt':
            kb_single(c, lab(['lt', 'rt'][index]))
        elif base in ('las', 'ras', 'dpad'):
            pre = {'las': 'ls_', 'ras': 'rs_', 'dpad': 'dpad_'}[base]
            labels = {d: lab(pre + full) for d, full in (('u', 'up'), ('d', 'down'), ('l', 'left'), ('r', 'right'))}
            dirs = parse_dirs(suffix)
            kb_cluster(c, labels, dirs if dirs != 'udlr' or base != 'dpad' else 'udlr')
        else:
            raise AssertionError(name)
    return [[list(p) for p in row] for row in c.px]


# ------------------------------------------------------------------ files
def sha_file(path):
    with Path(path).open('rb') as f:
        return file_digest(f, 'sha256').hexdigest()


def load_tools(root):
    for name, digest in TOOLS_SHA256.items():
        got = sha_file(root / name)
        assert got == digest, f'{name}: unexpected tool hash {got}'
    sys.path.insert(0, str(root))
    import aptpatch_display as pack  # noqa: E402  (bigf / refpack helpers; nothing runs on import)
    return pack


def rebuild(pack, payload, style, name, kmap, sheets):
    members, footer = pack.bigf_read(payload)
    index = 0
    textures = []
    for m in members:
        if not m[1]:
            continue
        try:
            raw = pack.unrefpack(m[1])
        except Exception:
            continue
        if raw[:4] != b'XPR2':
            continue
        tex = Xpr2Texture(raw)
        assert tex.fmt == 0x14 and tex.pitch_blocks == 32, (name, hex(tex.fmt), tex.pitch_blocks)
        stock_img = tex.decode()
        img = draw(style, name, index, tex.w, tex.h, kmap)
        new = tex.encode(img)
        assert len(new) == len(raw) and new[:tex.base] == raw[:tex.base]  # header untouched
        m[1] = pack.refpack(new)
        assert pack.unrefpack(m[1]) == new
        assert len(m[1]) < len(new), 'member must fit the in-place decompression buffer'
        check = Xpr2Texture(new).decode()
        sheets.setdefault(style, []).append((f'{name}#{index}', check))
        sheets.setdefault('stock', []).append((f'{name}#{index}', stock_img))
        textures.append(dict(Member=m[0], Width=tex.w, Height=tex.h))
        index += 1
    assert textures, f'{name}: no texture'
    packed = pack.bigf_write(members, footer)
    again, again_footer = pack.bigf_read(packed)
    assert again == members and again_footer == footer
    return packed, textures


def contact_sheet(path, tiles, scale=4, cols=8):
    cell = 56 * scale
    rows = (len(tiles) + cols - 1) // cols
    W, H = cols * cell, rows * cell
    bg = [70, 72, 80, 255]
    img = [[list(bg) for _ in range(W)] for _ in range(H)]
    for k, (_, t) in enumerate(tiles):
        ox, oy = (k % cols) * cell + 4, (k // cols) * cell + 4
        for y, row in enumerate(t):
            for x, p in enumerate(row):
                a = p[3] / 255.0
                if a <= 0:
                    continue
                for j in range(scale):
                    for i in range(scale):
                        d = img[oy + y * scale + j][ox + x * scale + i]
                        for q in range(3):
                            d[q] = p[q] * a + d[q] * (1 - a)
    write_png(path, img)


def main():
    ap = ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--apt-tools', type=Path, required=True)
    ap.add_argument('--art', type=Path, required=True, help='stock ...\\ion_sports07\\platform\\proxy\\art')
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--keyboard', type=Path, help='keyboard.txt to label the key caps (default layout if absent)')
    ap.add_argument('--no-preview', action='store_true')
    a = ap.parse_args()
    out = a.out
    if out.exists():
        assert out.is_dir() and not any(out.iterdir()), f'{out} exists and is not empty'
    pack = load_tools(a.apt_tools.resolve())
    present = sorted(p.stem.lower() for p in a.art.glob('*.big'))
    assert present == sorted(EXPECTED_FILES), f'unexpected stock art set: {present}'
    kmap = read_keyboard_map(a.keyboard)
    receipt = dict(Status='BUILT', Tool='Build-ButtonPrompts.py', Inputs=dict(Art=str(a.art), Files={},
                   Keyboard=str(a.keyboard) if a.keyboard else None, KeyboardMap=kmap,
                   AptTools=TOOLS_SHA256), Outputs={})
    sheets = {}
    for style in ('playstation', 'keyboard'):
        (out / style).mkdir(parents=True, exist_ok=True)
    for name in EXPECTED_FILES:
        if name in SKIP:
            continue
        src = a.art / f'{name}.big'
        payload = src.read_bytes()
        receipt['Inputs']['Files'][name] = sha256(payload).hexdigest()
        for style in ('playstation', 'keyboard'):
            packed, tex = rebuild(pack, payload, style, name, kmap, sheets)
            dst = out / style / f'{name}.big'
            dst.write_bytes(packed)
            receipt['Outputs'][f'{style}/{name}.big'] = dict(Size=len(packed), Sha256=sha256(packed).hexdigest(),
                                                             Textures=tex)
    for name in EXPECTED_FILES:  # inputs untouched
        if name not in SKIP:
            assert sha256((a.art / f'{name}.big').read_bytes()).hexdigest() == receipt['Inputs']['Files'][name]
    if not a.no_preview:
        for style, tiles in sheets.items():
            seen, uniq = set(), []
            for n, t in tiles:
                if n not in seen:
                    seen.add(n)
                    uniq.append((n, t))
            contact_sheet(out / f'preview-{style}.png', uniq)
    receipt['KeyboardMapIsDefault'] = kmap == read_keyboard_map(None)
    receipt['LiveTested'] = False
    (out / 'button-prompts.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(f'built {len(receipt["Outputs"])} files in {out}')


if __name__ == '__main__':
    main()
