"""Draws the print files: two views of each part (sft-*.png) and all of them on one sheet (sft-print-parts.png).

    python3 cad/print/draw_parts.py     (needs numpy and Pillow)
"""
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
W, H, SS = 420, 440, 3
BG, ORANGE = (247, 247, 243), np.array([240, 122, 46])
B, F = (-1.0, -1.25, 0.8), (1.0, 1.25, 0.8)          # from behind and from the front, as the finder stands
UP, OPEN = (-1.0, -1.25, 1.1), (-1.0, -1.25, -1.1)   # the caps and insert stand front face down
SIDE = (1.0, -1.25, 1.1)   # the storage case, from the side with the bulge
PARTS = [  # file, title, the two directions looked from
    ('sft-case-body', 'Case body', (B, F)),
    ('sft-case-lid', 'Case lid (screws on)', (B, F)),
    ('sft-filter-cap', 'Solar filter cap (white)', (UP, OPEN)),
    ('sft-filter-insert', 'Filter insert (holds the film, fits round the lens)', (UP, OPEN)),
    ('sft-moon-cap', 'Black cap for the Moon and planets (not a solar filter)', (UP, OPEN)),
    ('sft-riser-small', 'Riser, small (46 mm)', (B, F)),
    ('sft-riser-large', 'Riser, large (96 mm)', (B, F)),
    ('sft-cap-case-base', 'Storage case for the solar cap: base', (SIDE, UP)),
    ('sft-cap-case-lid', 'Storage case for the solar cap: lid (upside down, as it prints)', (SIDE, UP)),
]


def load(name):
    b = (HERE / (name + '.stl')).read_bytes()
    n = struct.unpack('<I', b[80:84])[0]
    return np.frombuffer(b[84:], dtype=[('f', '<f4', (4, 3)), ('a', '<u2')], count=n)['f'][:, 1:].astype(float)


def view(tris, eye):
    d = np.array(eye) / np.linalg.norm(eye)
    r = np.cross([0, 0, 1], d)
    r /= np.linalg.norm(r)
    u = np.cross(d, r)
    n = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
    light = r * -0.35 + u * 0.75 + d * 0.55
    light /= np.linalg.norm(light)
    shade = 0.42 + 0.58 * np.clip(n @ light, 0, 1)
    p = np.stack([tris @ r, tris @ u, tris @ d], -1)
    lo, hi = p.reshape(-1, 3).min(0), p.reshape(-1, 3).max(0)
    w, h = W * SS, H * SS
    k = 0.86 * min(w / (hi[0] - lo[0]), h / (hi[1] - lo[1]))
    x = (p[..., 0] - (lo[0] + hi[0]) / 2) * k + w / 2
    y = h / 2 - (p[..., 1] - (lo[1] + hi[1]) / 2) * k
    z = p[..., 2]
    img = np.empty((h, w, 3))
    img[:] = BG
    depth = np.full((h, w), -1e9)
    for t in np.nonzero(n @ d > 1e-6)[0]:
        X, Y, Z = x[t], y[t], z[t]
        x0, x1 = max(int(X.min()), 0), min(int(X.max()) + 2, w)
        y0, y1 = max(int(Y.min()), 0), min(int(Y.max()) + 2, h)
        area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0])
        if abs(area) < 1e-9:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1) + .5, np.arange(y0, y1) + .5)
        a = ((X[1] - gx) * (Y[2] - gy) - (X[2] - gx) * (Y[1] - gy)) / area
        b = ((X[2] - gx) * (Y[0] - gy) - (X[0] - gx) * (Y[2] - gy)) / area
        c = 1 - a - b
        zz = a * Z[0] + b * Z[1] + c * Z[2]
        hit = (a >= -1e-3) & (b >= -1e-3) & (c >= -1e-3) & (zz > depth[y0:y1, x0:x1])
        depth[y0:y1, x0:x1][hit] = zz[hit]
        img[y0:y1, x0:x1][hit] = ORANGE * shade[t]
    return Image.fromarray(img.astype('uint8')).resize((W, H), Image.LANCZOS)


if __name__ == '__main__':
    font = ImageFont.load_default()
    sheet = Image.new('RGB', (2 * W, 456 * len(PARTS)), BG)
    for i, (name, title, eyes) in enumerate(PARTS):
        tris = load(name)
        pic = Image.new('RGB', (2 * W, 456), BG)
        for k, eye in enumerate(eyes):
            pic.paste(view(tris, eye), (k * W, 16))
        ImageDraw.Draw(pic).text((14, 8), title, fill=(50, 50, 50), font=font)
        pic.save(HERE / (name + '.png'), optimize=True)
        sheet.paste(pic, (0, 456 * i))
    sheet.save(HERE / 'sft-print-parts.png', optimize=True)
    print('drew', len(PARTS), 'parts')
