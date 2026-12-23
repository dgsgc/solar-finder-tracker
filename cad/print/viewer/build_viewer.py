"""Builds the 3D view of the finder: models.js (every part in place) for sft-3d.html.

    python3 solar-finder/cad/print/viewer/build_viewer.py

assembled/*.stl are the owner's print files exported from Tinkercad in their assembled places (13 Dec 2026).
The board, camera, lens and film are simple stand-ins, placed by eye. Units mm; z up; the finder looks along +y.
"""
import json, struct
from pathlib import Path

HERE = Path(__file__).resolve().parent
AXIS_X, AXIS_Z = 294.65, 34.6        # the lens axis (middle of the cap)
ORIGIN = (307.05, 291.3, 0.0)        # moved to 0: middle of the body's width, its back face, the bottom of the foot

def load(name, folder='assembled'):
    b = (HERE / folder / name).read_bytes(); n = struct.unpack('<I', b[80:84])[0]
    return [struct.unpack('<9f', b[84 + 50 * i + 12:84 + 50 * i + 48]) for i in range(n)]

def index(tris, shift=(0, 0, 0)):
    vid, verts, idx = {}, [], []
    for t in tris:
        for k in range(3):
            p = tuple(round(v + d - o, 2) for v, d, o in zip(t[3 * k:3 * k + 3], shift, ORIGIN))
            if p not in vid: vid[p] = len(verts) // 3; verts.extend(p)
            idx.append(vid[p])
    return verts, idx

PRINTED = [  # key, file, name, colour, explode step (along the axis, in assembly order), note
    ('lid', 'lid.stl', 'Case lid', '#e6e6e0', -1, 'Screws onto the open back of the case. The holes are the speaker grille.'),
    ('body', 'body.stl', 'Case body', '#f6f6f3', 0, 'The case, with the finder-shoe foot underneath and the square boss the filter cap slides onto.'),
    ('holder', 'holder.stl', 'Lens holder', '#8fcbff', 1, 'Goes into the filter cap behind the filter ring, and fits round the lens to keep it straight.'),
    ('ring', 'ring.stl', 'Filter ring', '#f4a764', 2, 'Presses the square of solar film against the inside of the cap.'),
    ('cap', 'cap.stl', 'Solar filter cap', '#ffffff', 4, 'Holds the certified ISO 12312-2 solar film over the lens. Never take it off while the finder faces the Sun.'),
]
STANDINS = [  # key, name, kind, centre (x, y, z), size (box: x, y, z; cyl: radius, length along y), colour, explode step, note
    ('film', 'Solar film', 'box', (AXIS_X, 355.45, AXIS_Z), (33, 0.3, 33), '#1b2129', 3,
     'A 32–34 mm square of certified ISO 12312-2 solar film, between the ring and the cap.'),
    ('lens', '16 mm M12 lens', 'cyl', (AXIS_X, 329.7, AXIS_Z), (7.0, 14.0), '#2a2e35', 0,
     'The 16 mm M12 lens (about 13° × 10° of sky) in the camera\'s lens holder.'),
    ('camera', 'OV2640 camera', 'box', (AXIS_X, 319.7, AXIS_Z), (14, 6, 14), '#3b4048', 0,
     'The OV2640 camera, on a ribbon to the board.'),
    ('board', 'ESP32-S3 camera board', 'box', (307.05, 315.9, 39.5), (50.7, 1.6, 28.5), '#1e6b42', 0,
     'ESP32-S3 camera board with PSRAM. Its RGB light is the status light, and its USB-C powers the finder.'),
    # The board's USB-C lines up with the opening in the right-hand wall (y 315-321.7, z 33.8-47.8).
    # Between the board and the lid (case tests, 11 Dec 2026): the speaker behind the lid's grille, the player beside it.
    ('speaker', 'Speaker', 'box', (292.0, 295.6, 35.0), (28, 8, 20), '#4a4f58', -0.5,
     'Optional, for the voice: a small boxed speaker (3 W or less, 4 or 8 Ω) behind the grille in the lid.'),
    ('dfplayer', 'DFPlayer Mini', 'box', (320.0, 295.0, 35.0), (20.7, 6, 20.7), '#2b5aa8', -0.5,
     'Optional, for the voice: the DFPlayer Mini, with the phrases on its microSD card. The board tells it what to say.'),
]

# The optional risers (owner, 14 Dec 2026) are the print files themselves, not assembled exports: each is moved so the
# finder's foot sits in the shoe on its top. The foot is 30.2 mm wide (x 279.5-309.7, y 291.3-333) and 12.6 mm deep;
# the riser's shoe is 11.7 mm deep, so the foot's bottom sits on the shoe's floor (rim top minus 11.7).
FOOT_X, FOOT_Y, SHOE_DEPTH = 294.6, 312.15, 11.7
RISERS = [  # key, file, name, colour, note
    ('riser_small', 'sft-riser-small.stl', 'Riser, small (optional)', '#c9a27a',
     'Optional, 68 mm: fits the scope\'s finder shoe and lifts the finder above a big front solar filter. '
     'An M4 bolt holds the finder\'s foot in it.'),
    ('riser_large', 'sft-riser-large.stl', 'Riser, large (optional)', '#b8875a',
     'Optional, 96 mm: the same as the small riser, taller, for a bigger filter. An M4 bolt holds the finder\'s foot in it.'),
]

def riser_shift(tris):
    pts = [t[3 * k:3 * k + 3] for t in tris for k in range(3)]
    top = max(p[2] for p in pts); rim = [p for p in pts if p[2] > top - 0.5]
    cx = (min(p[0] for p in rim) + max(p[0] for p in rim)) / 2
    cy = (min(p[1] for p in pts) + max(p[1] for p in pts)) / 2
    return (FOOT_X - cx, FOOT_Y - cy, -(top - SHOE_DEPTH))

out = []
for key, f, name, col, step, note in PRINTED:
    v, i = index(load(f)); out.append(dict(key=key, name=name, colour=col, step=step, note=note, v=v, i=i))
for key, f, name, col, note in RISERS:  # hidden until ticked, one at a time; pulled apart downwards
    t = load(f, '..'); v, i = index(t, riser_shift(t))
    out.append(dict(key=key, name=name, colour=col, step=0, drop=2, hidden=True, note=note, v=v, i=i))
for key, name, kind, c, size, col, step, note in STANDINS:
    out.append(dict(key=key, name=name, kind=kind, at=[a - o for a, o in zip(c, ORIGIN)], size=list(size),
                    colour=col, step=step, note=note, standin=True))
(HERE / 'models.js').write_text('// The finder\'s parts in place, made by build_viewer.py: don\'t edit by hand.\nwindow.SFT_PARTS='
                               + json.dumps(out, separators=(',', ':')) + ';\n')
print('models.js:', round((HERE / 'models.js').stat().st_size / 1024), 'KB,', len(out), 'parts')
