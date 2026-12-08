"""Xenos (Xbox 360) tiled DXT1/DXT5 texture helpers, pure Python (stdlib only).

Tiling formula and DXT1 block codec follow Build-SbsSettingsOverlay.py (sbs-preview-r1 VENOM title
patch); DXT5 alpha blocks added here. All data is 8in16 (16-bit word byte swap) as stored in XPR2.
"""
import struct
import zlib


def t2d(x, y, pitch, l):
    """Byte offset of block (x, y) in a tiled surface; pitch in blocks, l = log2(bytes per block)."""
    macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (l + 7)
    micro = ((x & 7) + ((y & 0xE) << 2)) << l
    off = macro + ((micro & ~0xF) << 1) + (micro & 0xF) + ((y & 1) << 4)
    return (((off & ~0x1FF) << 3) + ((y & 16) << 7) + ((off & 0x1C0) << 2)
            + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (off & 0x3F))


def swap16(b):
    return bytes(b[i ^ 1] for i in range(len(b)))


def unpack565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def pack565(c):
    r, g, b = (min(255, max(0, int(v + 0.5))) for v in c)
    return ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)


def decode_color(b8, four=False):
    c0, c1, bits = struct.unpack('<HHI', b8)
    a, d = unpack565(c0), unpack565(c1)
    if c0 > c1 or four:
        pal = [a, d, tuple((2 * x + y) / 3 for x, y in zip(a, d)), tuple((x + 2 * y) / 3 for x, y in zip(a, d))]
        alpha = [255] * 4
    else:
        pal = [a, d, tuple((x + y) / 2 for x, y in zip(a, d)), (0, 0, 0)]
        alpha = [255, 255, 255, 0]
    return [(pal[(bits >> (2 * i)) & 3], alpha[(bits >> (2 * i)) & 3]) for i in range(16)]


def decode_alpha(b8):
    a0, a1 = b8[0], b8[1]
    bits = int.from_bytes(b8[2:8], 'little')
    if a0 > a1:
        pal = [a0, a1] + [((7 - k) * a0 + k * a1) / 7 for k in range(1, 7)]
    else:
        pal = [a0, a1] + [((5 - k) * a0 + k * a1) / 5 for k in range(1, 5)] + [0, 255]
    return [pal[(bits >> (3 * i)) & 7] for i in range(16)]


def encode_alpha(al):
    lo, hi = min(al), max(al)
    a0, a1 = int(round(hi)), int(round(lo))
    if a0 == a1:
        return bytes([a0, a1]) + bytes(6)
    pal = [a0, a1] + [((7 - k) * a0 + k * a1) / 7 for k in range(1, 7)]
    bits = 0
    for i, a in enumerate(al):
        best = min(range(8), key=lambda k: abs(a - pal[k]))
        bits |= best << (3 * i)
    return bytes([a0, a1]) + bits.to_bytes(6, 'little')


def encode_color(px, weights=None):
    """BC1 4-colour block (endpoints along the dominant axis); weights favour visible texels."""
    w = weights or [1.0] * 16
    tw = sum(w) or 1.0
    mean = [sum(p[k] * wi for p, wi in zip(px, w)) / tw for k in range(3)]
    cov = [[sum((p[i] - mean[i]) * (p[j] - mean[j]) * wi for p, wi in zip(px, w)) for j in range(3)]
           for i in range(3)]
    v = [1.0, 1.0, 1.0]
    for _ in range(8):
        v = [sum(cov[i][j] * v[j] for j in range(3)) for i in range(3)]
        n = max(abs(x) for x in v) or 1.0
        v = [x / n for x in v]
    vis = [i for i in range(16) if w[i] > 0] or list(range(16))
    proj = {i: sum((px[i][k] - mean[k]) * v[k] for k in range(3)) for i in vis}
    lo = px[min(proj, key=proj.get)]
    hi = px[max(proj, key=proj.get)]
    c0, c1 = pack565(hi), pack565(lo)
    if c0 < c1:
        c0, c1 = c1, c0
    if c0 == c1:
        if c0 == 0:
            c0 = 1
        else:
            c1 = c0 - 1
    a, d = unpack565(c0), unpack565(c1)
    pal = [a, d, tuple((2 * x + y) / 3 for x, y in zip(a, d)), tuple((x + 2 * y) / 3 for x, y in zip(a, d))]
    bits = 0
    for i, p in enumerate(px):
        best = min(range(4), key=lambda k: sum((p[j] - pal[k][j]) ** 2 for j in range(3)))
        bits |= best << (2 * i)
    return struct.pack('<HHI', c0, c1, bits)


class Xpr2Texture:
    """Single-texture XPR2 resource (TX2D), DXT1 or DXT5, tiled, 8in16."""

    def __init__(self, raw):
        assert raw[:4] == b'XPR2', 'not XPR2'
        self.raw = bytearray(raw)
        self.hdr = struct.unpack('>I', raw[4:8])[0]
        self.base = 12 + self.hdr
        n = struct.unpack('>I', raw[12:16])[0]
        assert n == 1 and raw[16:20] == b'TX2D', (n, raw[16:20])
        fc = struct.unpack('>6I', raw[0x48:0x60])
        self.fc = fc
        self.fmt = fc[1] & 0x3F
        assert (fc[1] >> 6) & 3 == 1, 'expected 8in16'
        assert fc[0] >> 31, 'expected tiled'
        assert self.fmt in (0x12, 0x14), f'unsupported format {self.fmt:#x}'
        self.w = (fc[2] & 0x1FFF) + 1
        self.h = ((fc[2] >> 13) & 0x1FFF) + 1
        self.pitch_blocks = ((fc[0] >> 22) & 0x1FF) * 32 // 4
        self.bpb = 16 if self.fmt == 0x14 else 8
        self.l = 4 if self.bpb == 16 else 3

    def block_offset(self, bx, by):
        return self.base + t2d(bx, by, self.pitch_blocks, self.l)

    def decode(self):
        """RGBA rows (list of [r,g,b,a] lists), self.w x self.h."""
        img = [[None] * self.w for _ in range(self.h)]
        for by in range((self.h + 3) // 4):
            for bx in range((self.w + 3) // 4):
                o = self.block_offset(bx, by)
                blk = swap16(self.raw[o:o + self.bpb])
                if self.bpb == 16:
                    alpha = decode_alpha(blk[:8])
                    col = decode_color(blk[8:], four=True)
                    texels = [(c, a) for (c, _), a in zip(col, alpha)]
                else:
                    texels = decode_color(blk)
                for i, (c, a) in enumerate(texels):
                    x, y = bx * 4 + (i & 3), by * 4 + (i >> 2)
                    if x < self.w and y < self.h:
                        img[y][x] = [c[0], c[1], c[2], a]
        return img

    def encode(self, img):
        """Write RGBA rows (self.w x self.h) back; texels outside the image become transparent."""
        assert self.bpb == 16, 'replacement glyphs need DXT5'
        for by in range((self.h + 3) // 4):
            for bx in range((self.w + 3) // 4):
                px, al = [], []
                for i in range(16):
                    x, y = bx * 4 + (i & 3), by * 4 + (i >> 2)
                    p = img[y][x] if x < self.w and y < self.h else [0, 0, 0, 0]
                    px.append(p[:3]); al.append(p[3])
                blk = encode_alpha(al) + encode_color(px, [a / 255.0 for a in al])
                o = self.block_offset(bx, by)
                self.raw[o:o + 16] = swap16(blk)
        return bytes(self.raw)


def write_png(path, img):
    h, w = len(img), len(img[0])
    rows = b''.join(b'\0' + bytes(min(255, max(0, int(v + 0.5))) for p in row for v in p) for row in img)

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xFFFFFFFF)
    data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) \
        + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b'')
    open(path, 'wb').write(data)
