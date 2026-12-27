"""Builds the 3D view of the finder: models.js (every part in place) for sft-3d.html.

    python3 cad/print/viewer/build_viewer.py

The printed parts are the print files themselves (../sft-*.stl, the owner's final set, 27 Dec 2026), moved into place here.
The caps and the insert stand front face down in their files, so they are turned to face forward.
The board, camera, lens and film are simple stand-ins, placed by eye. Units mm; z up; the finder looks along +y;
0 is the middle of the case's width, its back face, and the bottom of its foot.
"""
import json, struct
from pathlib import Path

HERE = Path(__file__).resolve().parent
AXIS_X, AXIS_Z = -12.42, 46.09        # the lens axis (middle of the square boss)
SCREW_Y = 29.92                       # the recess on top of the boss that the cap's M3 bolt goes into
FOOT_X, FOOT_FRONT = -11.92, 16.71    # the foot: its middle, and the face that meets the riser


def load(name):
    b = (HERE.parent / name).read_bytes(); n = struct.unpack('<I', b[80:84])[0]
    return [struct.unpack('<9f', b[84 + 50 * i + 12:84 + 50 * i + 48]) for i in range(n)]


def moved(tris, d): return [tuple(v + d[i % 3] for i, v in enumerate(t)) for t in tris]


def forward(tris, front):   # from front face down to facing forward, with its front at y = front
    return [tuple(c for k in range(3) for c in (AXIS_X + t[3 * k], front - t[3 * k + 2], AXIS_Z + t[3 * k + 1])) for t in tris]


def riser(name, height):    # its ledge (20 mm below the top) under the foot, its upright against the foot's front
    return moved(load(name), (FOOT_X, FOOT_FRONT + 5.29, -(height - 20)))


def index(tris):
    vid, verts, idx = {}, [], []
    for t in tris:
        q = [tuple(round(v, 2) for v in t[3 * k:3 * k + 3]) for k in range(3)]
        if len(set(q)) < 3: continue
        for p in q:
            if p not in vid: vid[p] = len(verts) // 3; verts.extend(p)
            idx.append(vid[p])
    return verts, idx


# A cap's bolt hole is 5 mm from its open back, so its front is at the bolt's place plus the rest of its length.
CAP_FRONT, MOON_FRONT = SCREW_Y + 27 - 5.01, SCREW_Y + 41 - 5.01
FILM_Y = CAP_FRONT - 3.72             # the inside of the solar cap's front

PRINTED = [  # key, triangles, name, colour, explode step (along the axis, in assembly order), note, more
    ('lid', moved(load('sft-case-lid.stl'), (0, -2.995, 24.09)), 'Case lid', '#e6e6e0', -1, 'Screws onto the open back of the case with four M3 × 6 mm screws.', {}),
    ('body', moved(load('sft-case-body.stl'), (0, 18.06, 0)), 'Case body', '#f6f6f3', 0,
     'The case, with the square boss the caps slide onto, and the foot underneath that bolts to a riser.', {}),
    ('insert', forward(load('sft-filter-insert.stl'), FILM_Y - 0.1), 'Filter insert', '#f4a764', 2,
     'Presses the square of solar film against the inside of the cap, and fits round the lens to keep it straight.', {}),
    ('cap', forward(load('sft-filter-cap.stl'), CAP_FRONT), 'Solar filter cap', '#ffffff', 4,
     'White, with a 1 mm hole in the front. Holds the certified ISO 12312-2 solar film over the lens. Never take it off while the finder faces the Sun.', {}),
    ('moon_cap', forward(load('sft-moon-cap.stl'), MOON_FRONT), 'Black cap, Moon and planets', '#3a3d42', 4,
     'Goes on in place of the solar film cap for the Moon and planets, once the Sun has set. It is not a solar filter.',
     dict(hidden=True, swap=['cap', 'film', 'insert'])),
    ('riser_small', riser('sft-riser-small.stl', 46), 'Riser, small', '#c9a27a', 0,
     '46 mm tall. Fits the scope\'s finder shoe; the finder\'s foot bolts to it with two M3 × 20 mm screws. Use this one or the large one.', dict(drop=2)),
    ('riser_large', riser('sft-riser-large.stl', 96), 'Riser, large', '#b8875a', 0,
     '96 mm tall. The same as the small riser but taller, to lift the finder above a big front solar filter.', dict(drop=2, hidden=True)),
]
STANDINS = [  # key, name, kind, centre (x, y, z), size (box: x, y, z; cyl: radius, length along y), colour, explode step, note
    ('film', 'Solar film', 'box', (AXIS_X, FILM_Y, AXIS_Z), (33, 0.3, 33), '#1b2129', 3,
     'A 32–34 mm square of certified ISO 12312-2 solar film, between the insert and the cap.'),
    ('lens', '16 mm M12 lens', 'cyl', (AXIS_X, 35.0, AXIS_Z), (7.0, 14.0), '#2a2e35', 0,
     'The 16 mm M12 lens (about 13° × 10° of sky) in the camera\'s lens holder.'),
    ('camera', 'OV2640 camera', 'box', (AXIS_X, 20.6, AXIS_Z), (14, 6, 14), '#3b4048', 0,
     'The OV2640 camera, on a ribbon to the board. Two M1.5 × 6 mm screws hold it in the case.'),
    ('board', 'ESP32-S3 camera board', 'box', (0, 8.4, 46.2), (50.7, 1.6, 28.5), '#1e6b42', 0,
     'ESP32-S3 camera board with PSRAM. Its RGB light is the status light, and its USB-C powers the finder.'),
]

if __name__ == '__main__':
    out = []
    for key, tris, name, col, step, note, more in PRINTED:
        v, i = index(tris); out.append(dict(key=key, name=name, colour=col, step=step, note=note, v=v, i=i, **more))
    for key, name, kind, at, size, col, step, note in STANDINS:
        out.append(dict(key=key, name=name, kind=kind, at=list(at), size=list(size), colour=col, step=step, note=note, standin=True))
    (HERE / 'models.js').write_text('// The finder\'s parts in place, made by build_viewer.py: don\'t edit by hand.\nwindow.SFT_PARTS='
                                   + json.dumps(out, separators=(',', ':')) + ';\n')
    print('models.js:', round((HERE / 'models.js').stat().st_size / 1024), 'KB,', len(out), 'parts')
