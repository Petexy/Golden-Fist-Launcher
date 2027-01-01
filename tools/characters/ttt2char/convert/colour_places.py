"""The colour registers of an added fighter's own outfit, by the piece that is coloured: as the title numbers them.

A material's two palette colours are registers 26 to 95, five to a group (colours.py: NU_vReg_04.w / 07.w = 500 +
register), and CUSTOMIZE mode knows by a register's number what it colours: 31-35 the head, 36-50 what is worn on it,
51-65 the upper body, 66-80 the lower, 81-95 what is worn over those. A garment of the shop has its colours in its
slot's registers, a slot's record sets those, and the swatches of CHANGE COLOR are the ones of the item's slot
(the port's title/customize_colours.h). model.py numbers a fighter's colours from 51 on in the order its materials come
in: a top of the shop painted the fighter's own trousers in its colours (the lower pieces of 11 of 24 fighters began at
51), and "Default Bottom" had nothing to change.

So once the outfit is in its pieces (wardrobe.py) each piece's colours get numbers of its slot, the one on the most
surface first (the mode has room for seven to an item). A colour on two pieces becomes one of each. What the body keeps
is not taken off with a garment, so its colours must be none a garment can set (the 46 to 370 rows of each of the
title's 59 fighters read: 31 of the 70 registers are in none): weapons', wings' and the rest's are in REST, and a head's
begin at 35, which is in none; 34 is in a row of two fighters, 33 in one of seventeen, 31 and 32 are most hats'.

A hat of the shop has copies of the fighter's own hair and of what it wears on its head (headwear.py): they get the
numbers the meshes they are made from get."""
import json

from . import headwear, wardrobe
from .colours import ID_BASE
from .item_views import strip_triangles
from ..improved import FOLDER, body_of
from ..ttt2 import nud as nudfile

import numpy as np

FILE = 'colours.json'
PROPS = ('NU_vReg_04', 'NU_vReg_07')
REST = (30, 39, 40, 43, 44, 45, 50, 83, 84, 85, 89, 90, 93, 94, 95)
UPPER, LOWER, HEAD, BODY = range(4)
REGISTERS = {UPPER: tuple(range(51, 66)), LOWER: tuple(range(66, 81)), HEAD: (35, 34, 33), BODY: ()}
# a mesh that stayed in the body, by what follows the code in its name (model.py): an outfit that is not in two pieces
# is the upper body's ("Default Top"), but for a part that is a lower one by name
TAGS = (('_bdl', LOWER), ('_bdu', UPPER), ('_bdf', UPPER), ('_dep', UPPER),
        ('_hed', HEAD), ('_hef', HEAD), ('_hai', HEAD), ('_fac', HEAD))


def place_of(name, mesh, code):
    """Which piece mesh `mesh` of the model file `name` (without improved/) is of."""
    stem = name.rpartition('/')[2].partition('.')[0]
    if '/' in name:
        return LOWER if (int(stem) - wardrobe.OWN_FIRST) % wardrobe.OWN_STEP else UPPER
    return next((place for tag, place in TAGS if mesh.startswith(code + tag)), BODY)


def registers_of(material):
    """The registers a material takes its colours from."""
    return [int(round(v[3])) - ID_BASE for n, v in material['props'] if n in PROPS and len(v) > 3 and v[3] >= ID_BASE]


def _surface(poly):
    corners = poly['verts']['pos'][strip_triangles(poly['indices'])].astype(np.float64)
    if not len(corners):
        return 0.0
    return float(np.linalg.norm(np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0]), axis=1).sum() / 2)


def numbers(surface):
    """{(piece, register now): register} of `surface` ({(piece, register now): mm2}), or None when there are more
    colours than registers."""
    out, rest = {}, list(REST)
    for place, free in REGISTERS.items():
        mine = sorted((key for key in surface if key[0] == place), key=lambda key: (-surface[key], key[1]))
        for key, register in zip(mine, free):
            out[key] = register
        for key in mine[len(free):]:            # (more than its slot has: no garment sets them, no swatch shows them)
            if not rest:
                return None
            out[key] = rest.pop(0)
    return out


def _under_hats(contents, code, new):
    """The part models that hold copies of the fighter's own meshes, as by_piece keeps them: {file name: (model, [(piece,
    polygon, material)])}. A copy's name is its mesh's with headwear.OWN_COPY put in (headwear.renamed)."""
    copied, out = code + headwear.OWN_COPY, {}
    for name, data in contents.items():
        if not name.startswith('parts/model/') or not data or copied.encode() not in data:
            continue
        model = nudfile.read(data)
        used = [(place_of('.nud', mesh['name'].replace(copied, code + '_', 1), code), poly, material)
                for mesh in model['meshes'] if mesh['name'].startswith(copied)
                for poly in mesh['polys'] for material in poly['materials']]
        used = [u for u in used if registers_of(u[2]) and all((u[0], r) in new for r in registers_of(u[2]))]
        if used:
            out[name] = model, used
    return out


def by_piece(contents, code, outfit_codes=(), log=print):
    """The files of `contents` (a pack's: {suffix or name: bytes}, its outfit in pieces) that change: the bodies' and
    their own pieces' models, plain and improved, and colours.json."""
    if FILE not in contents:
        return {}
    bodies, models, surface = [code, *outfit_codes], {}, {}
    for name, data in contents.items():
        plain = name[len(FOLDER):] if name.startswith(FOLDER) else name
        plain = code + plain if plain.startswith('.') else plain
        if not plain.endswith('.nud') or not data or body_of(plain, bodies) is None:
            continue
        model = nudfile.read(data)
        used = [(place_of(plain, mesh['name'], code), poly, material) for mesh in model['meshes']
                for poly in mesh['polys'] for material in poly['materials']]
        used = [(place, poly, material) for place, poly, material in used if registers_of(material)]
        if not used:
            continue
        models[name] = model, used
        for place, poly, material in used:
            for register in set(registers_of(material)):    # (the plain and the improved model's surfaces are alike)
                surface[place, register] = surface.get((place, register), 0.0) + _surface(poly)
    new = numbers(surface)
    if new is None:
        log('colours: more than the title has registers for: they keep their numbers')
        return {}
    models.update(_under_hats(contents, code, new))
    for _, used in models.values():
        for place, _, material in used:
            material['props'] = [(n, [*v[:3], float(ID_BASE + new[place, int(round(v[3])) - ID_BASE]), *v[4:]])
                                 if n in PROPS and len(v) > 3 and v[3] >= ID_BASE else (n, v)
                                 for n, v in material['props']]
    old = json.loads(contents[FILE])
    values = {register: old[str(was)] for (_, was), register in new.items() if str(was) in old}
    out = {name: nudfile.write(model) for name, (model, _) in models.items()}
    out[FILE] = json.dumps({str(n): v for n, v in sorted(values.items())}).encode('utf-8')
    log('colours: %s' % ', '.join('%d of the %s' % (n, what) for n, what in (
        (sum(key[0] == place for key in new), what) for place, what in (
            (UPPER, 'upper body'), (LOWER, 'lower body'), (HEAD, 'head'), (BODY, 'rest'))) if n))
    return out
