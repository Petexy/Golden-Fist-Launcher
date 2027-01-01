"""Pictures of the title's hats and garments on an added fighter, for CUSTOMIZE mode's item lists (art.item_files).

The title has one picture (128 x 128) for each item of each of its fighters. Most show the item alone, but those of the
fighter's own models (its hats, its coats and trousers) show that fighter: an added fighter's list showed Jun or Lars
under every hat. What such an item looks like on the added fighter is in its pack by then (its part models, its place on
the head), so the same picture can be drawn: the fighter's body and default outfit, the item in the places it takes, and
what it hides left out, seen as the title's pictures are: hats from a little to one side and above, garments from the
front with the arms down.

Drawn here in plain numpy (players have no compiler, and the import has no use of a GPU): the triangles are cut into
sizes by their boxes on the picture, each size is looked at as one array of pixels (hit), and the nearest hit of a pixel
stays. SAMPLES x SAMPLES pixels make one of the picture's. A material's colours come from the title's own mixing of a
texture with two colours (colours.py), those a shop row starts with or the fighter's own.
"""
import json
import re

import numpy as np

from ..ttt2 import bone as bonefile, bxml, nud, nut
from ..ttt2.archive import member_key
from . import itemdb, wardrobe

SAMPLES = 3                     # the picture is drawn this many times as large each way and averaged
PITCH = 8.0                     # degrees: the camera looks down by this much
HEAD_YAW, BODY_YAW = 38.0, 18.0 # .. and stands this far to the fighter's left, for hats and for garments
ARMS = 62.0                     # degrees: the arms, level in a model's own pose, are let down by this for garments
SHOULDER = (-40.0, 60.0)        # mm past the shoulder's joint: a point turns with the arm not at all, and wholly
LIGHT = (-0.35, 0.55, 0.76)     # the direction to the light, in the camera's axes (x right, y up, z to the camera)
SHADE, LIT = 0.36, 0.76         # brightness of what the light does not reach, and what it adds where it falls straight
GLOSS, SHARP = 0.10, 6          # .. and the light everything throws back there itself (black hats keep a shape)
HAIR = 'ヘアカスタマイズ'            # the EquipType of the title's hairstyles
HEAD_JOINT = 'ATAMA_jnt_assist' # the head's joint, between the ears
NUMBERED = re.compile(r'OPT(\d+)')      # an extra bone's number, in its name
WAIST_JOINT, NECK_JOINT = 'MUNE1_jnt', 'KUBI_jnt'
# What a garment's picture shows, from .. to (a joint, None = the ground; mm over it), by its label's kind: the hips to
# the nose for a top, the feet to under the chest for trousers and skirts, the feet to the chin for a whole outfit
GARMENTS = {'upb': ((WAIST_JOINT, -110.0), (HEAD_JOINT, 10.0)), 'lob': ((None, -40.0), (WAIST_JOINT, 200.0)),
            'opi': ((None, -40.0), (NECK_JOINT, 110.0))}
KINDS_SHOWN = ('hed', 'meg', *GARMENTS)     # .. and the kinds whose pictures of the title show the fighter
BELOW, ABOVE = 130.0, 90.0      # mm: the picture shows at least this much under and over it (the collar, the forehead)
ROOM = 1.08                     # .. and is this much larger than what it shows
LEAST = 300.0                   # mm: the least it shows (a head with a small hat is not drawn larger than the others)
CUT = 0.4                       # hair's texels under this alpha are not drawn
TEXELS = 512                    # textures larger than this are read from their first smaller level
SHOP_COLOURS, SHOP_GRID = 0x1E64A61B, 0x05ADD6D5        # the shop's colours by number (x, y, s), and the colour grid
KINDS = 100                     # NU_vReg_04.w / 07.w: a colour's register, and the kind of its shading in hundreds
BACK = 1029                     # a material's `cull` that leaves out the triangles turned away
CHUNK = 1 << 22                 # pixels looked at together


def strip_triangles(indices):
    """A polygon's triangle strips (cut by 0xFFFF) as (n, 3) triangles."""
    out = []
    indices = np.asarray(indices, np.int64)
    for run in np.split(indices, np.nonzero(indices == 0xFFFF)[0]):
        run = run[run != 0xFFFF]
        if len(run) >= 3:
            t = np.stack([run[:-2], run[1:-1], run[2:]], 1)
            out.append(t[(t[:, 0] != t[:, 1]) & (t[:, 1] != t[:, 2]) & (t[:, 0] != t[:, 2])])
    return np.concatenate(out) if out else np.zeros((0, 3), np.int64)


class Canvas:
    """A square picture drawn front to back: colour (premultiplied by nothing: a pixel is hit or not) and depth."""

    def __init__(self, size):
        self.size = size
        self.depth = np.full(size * size, -np.inf, np.float32)
        self.colour = np.zeros((size * size, 4), np.float32)

    def draw(self, points, normals, uvs, triangles, image, cut):
        """Triangles at `points` (x, y in pixels, z towards the camera) with `image` (h, w, 4 floats) on them, lit;
        texels under `cut` alpha are holes."""
        corners = points[triangles].astype(np.float32)
        low = np.floor(corners[..., :2].min(1)).astype(np.int64)
        high = np.ceil(corners[..., :2].max(1)).astype(np.int64)
        seen = (high >= 0).all(1) & (low < self.size).all(1)
        side = np.maximum((high - low).max(1), 1)
        for size in (2, 4, 8, 16, 32, 64, 128, 256, 512):
            of = np.nonzero(seen & (side <= size) & (side > size // 2 if size > 2 else True))[0]
            for part in np.array_split(of, len(of) * size * size // CHUNK + 1) if len(of) else ():
                self._draw(corners[part], normals[triangles[part]], uvs[triangles[part]], low[part], size, image, cut)

    def _draw(self, corners, normals, uvs, low, size, image, cut):
        y, x = np.mgrid[0:size, 0:size]
        px, py = low[:, :1] + x.ravel(), low[:, 1:] + y.ravel()                 # (triangles, pixels)
        a, b, c = corners[:, 0], corners[:, 1], corners[:, 2]
        area = (b[:, 1] - c[:, 1]) * (a[:, 0] - c[:, 0]) + (c[:, 0] - b[:, 0]) * (a[:, 1] - c[:, 1])
        area = np.where(np.abs(area) < 1e-9, np.inf, area)[:, None]
        dx, dy = (px - c[:, :1] + 0.5).astype(np.float32), (py - c[:, 1:2] + 0.5).astype(np.float32)
        first = ((b[:, 1] - c[:, 1])[:, None] * dx + (c[:, 0] - b[:, 0])[:, None] * dy) / area
        second = ((c[:, 1] - a[:, 1])[:, None] * dx + (a[:, 0] - c[:, 0])[:, None] * dy) / area
        third = 1 - first - second
        t, p = np.nonzero((first >= 0) & (second >= 0) & (third >= 0) & (px >= 0) & (py >= 0) & (px < self.size) &
                          (py < self.size))
        share = np.stack([first[t, p], second[t, p], third[t, p]], 1)
        at, depth = py[t, p] * self.size + px[t, p], (share * corners[t, :, 2]).sum(1).astype(np.float32)
        near = depth > self.depth[at]
        t, at, depth, share = t[near], at[near], depth[near], share[near, :, None]
        uv = (share * uvs[t]).sum(1)
        h, w = image.shape[:2]
        colour = image[np.floor(uv[:, 1] * h).astype(np.int64) % h, np.floor(uv[:, 0] * w).astype(np.int64) % w]
        solid = colour[:, 3] >= cut
        t, at, depth, share, colour = t[solid], at[solid], depth[solid], share[solid], colour[solid].copy()
        normal = (share * normals[t]).sum(1)
        length = np.linalg.norm(normal, axis=1) * np.linalg.norm(LIGHT)
        light = np.abs(normal @ np.array(LIGHT)) / np.maximum(length, 1e-6)
        colour[:, :3] = colour[:, :3] * (SHADE + LIT * light)[:, None] + GLOSS * light[:, None] ** SHARP
        colour[:, 3] = 1
        order = np.argsort(depth, kind='stable')                                # (the nearest is written last)
        self.depth[at[order]] = depth[order]
        self.colour[at[order]] = colour[order]

    def picture(self):
        """The picture (size / SAMPLES square, 4 floats, straight alpha)."""
        n = self.size // SAMPLES
        cells = self.colour.reshape(n, SAMPLES, n, SAMPLES, 4)
        alpha = cells[..., 3].mean((1, 3))
        colour = cells[..., :3].sum((1, 3)) / np.maximum(cells[..., 3:].sum((1, 3)), 1)
        return np.dstack([np.clip(colour, 0, 1), alpha]).astype(np.float32)


# ------------------------------------------------------------------------------------------------ colours
def shop_colours(archives):
    """The colours a player can give an item, by their numbers (from 1): [(colour, offset)], 0..1 (see colours.py for
    what the offset does). A colour is a cell of the grid (x, y), s + 1 tenths of the way from its grey."""
    if not archives.has(SHOP_COLOURS) or not archives.has(SHOP_GRID):
        return []
    grid = np.frombuffer(archives.read(SHOP_GRID), '>f4').reshape(32, 64, 3, 3).astype(np.float64)
    out = []
    for line in re.findall(rb'<Color [^>]*>', archives.read(SHOP_COLOURS)):
        x, y, s = (int(v) for v in re.findall(rb'"(-?\d+)"', line)[:3])
        colour = grid[y - 1, x - 1, 0]
        out.append((colour.max() + (colour - colour.max()) * (s + 1) / 10, grid[y - 1, x - 1, 2]))
    return out


def row_colours(row, colours):
    """{register: (colour, offset)} a shop row starts with: its `colorgara` `group_entry_x_colour_s|..`, the item's
    own colours (group 0) in the registers from 31 on, the hair's (group 1) in those from 26."""
    out = {}
    for part in row.get('colorgara', '').split('|'):
        f = [int(v) for v in part.split('_') if v.lstrip('-').isdigit()]
        if len(f) >= 4 and 0 < f[3] <= len(colours):
            out[{0: 31, 1: 26}.get(f[0], 26 + 5 * f[0]) + f[1]] = colours[f[3] - 1]
    return out


def coloured(texture, mask, props, colours):
    """A material's texture (h, w, 4 floats) as the title draws it: mixed with its two colours by its mask where it has
    any (colours.py), else as it is. `colours`: {register: (colour, offset)}."""
    props = dict(props)
    first, second = props.get('NU_vReg_04'), props.get('NU_vReg_07')
    if mask is None or first is None or first[3] < KINDS:
        return texture
    shades = []
    for value, offset in ((first, 'NU_vReg_05'), (second or first, 'NU_vReg_08')):
        colour, add = colours.get(int(value[3]) % KINDS, (value[:3], props.get(offset, (0, 0, 0))[:3]))
        shades.append(np.clip(texture[..., :1] + np.asarray(add, np.float32), 0, 1) * np.asarray(colour, np.float32))
    ys = np.arange(texture.shape[0]) * mask.shape[0] // texture.shape[0]
    xs = np.arange(texture.shape[1]) * mask.shape[1] // texture.shape[1]
    mask = mask[ys][:, xs]
    out = shades[0] + (shades[1] - shades[0]) * mask[..., 2:3]
    out = out + (texture[..., :3] - out) * mask[..., 1:2]
    return np.dstack([out, texture[..., 3]]).astype(np.float32)


# ------------------------------------------------------------------------------------------------ the models
def _attrs(element):
    return dict(element['attrs'])


class Textures:
    """Decoded textures by their ids, from texture files (bytes), each decoded once."""

    def __init__(self, *files):
        self.by_id = {t['gidx']: t for f in files for t in nut.read(f)['textures']}
        self.made = {}

    def image(self, number):
        if number not in self.by_id:
            return None
        if number not in self.made:
            t = self.by_id[number]
            level = 0
            while max(t['w'], t['h']) >> level > TEXELS and level + 1 < len(t['mips']):
                level += 1
            if level:
                t = dict(t, w=t['w'] >> level, h=t['h'] >> level, mips=t['mips'][level:])
            self.made[number] = nut.decode(t).astype(np.float32) / 255
        return self.made[number]


def pieces(model, textures, colours, place=None, stowed=()):
    """A model's polygons: [(mesh name, closed, what Canvas.draw takes: points, normals, uvs, triangles, image, cut)],
    opaque ones first; closed: its triangles' other side is never seen. place: a 4 x 4 matrix the model stands in;
    stowed: the bones of things not out (their triangles are left out)."""
    out, stowed = [], np.array(sorted(stowed), np.int64)
    for mesh in model['meshes']:
        for poly in mesh['polys']:
            verts, triangles = poly['verts'], strip_triangles(poly['indices'])
            if len(stowed) and 'bones' in verts.dtype.names:
                main = np.take_along_axis(verts['bones'], verts['w'].argmax(1)[:, None], 1)[:, 0]
                triangles = triangles[~np.isin(main, stowed)[triangles].all(1)]
            material = poly['materials'][0]
            layers = [textures.image(t['id']) for t in material['textures']]
            if not len(triangles) or not layers or layers[0] is None or 'nrm' not in verts.dtype.names:
                continue
            points, normals = verts['pos'].astype(np.float64), verts['nrm'][:, :3].astype(np.float64)
            if place is not None:
                points = points @ place[:3, :3].T + place[:3, 3]
                normals = normals @ np.linalg.inv(place[:3, :3])
            blended = bool(material['src'] or material['dst'])
            mask = layers[3] if len(layers) > 3 else None
            uvs, image = verts['uv'][:, 0].astype(np.float64), coloured(layers[0], mask, material['props'], colours)
            out.append((blended, mesh['name'], material['cull'] == BACK, (
                points, normals, uvs, triangles, image, CUT if blended or material['alpha_test'] else 0.0)))
    return [tuple(piece) for _, *piece in sorted(out, key=lambda item: item[0])]


def placed(offset, skeleton):
    """The matrix an Offset puts an item's model in (its first side: the joint, a move, a turn and a size), or None.
    The title's size counts for the move, too: an item moved by 100 mm at a size of 1.5 stands 150 mm off."""
    for side in offset['children']:
        a = _attrs(side)
        joint = next((i for i, n in enumerate(skeleton['names']) if a.get('Joint') and a['Joint'] in n), None)
        if joint is None:
            return None
        x, y, z, w = (float(a[k]) for k in ('rx', 'ry', 'rz', 'rw'))
        turn = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
        out = np.eye(4)
        out[:3, :3] = turn * [float(a[k]) for k in ('sx', 'sy', 'sz')]
        out[:3, 3] = [float(a[t]) * float(a[s]) for t, s in (('tx', 'sx'), ('ty', 'sy'), ('tz', 'sz'))]
        return bonefile.world_matrices(skeleton)[joint] @ out
    return None


def common_packs(archives, donor):
    """The keys of the title's packs of models and of textures that all fighters share, None for one not found: found
    as wardrobe.find_pack finds the fighters' own, by what the database `donor` (bxml.parse) of one of the title's
    fighters names in them: its hairstyles, whose files hold a mesh of their own name, and what these draw."""
    names, textures, hair = {}, {}, set()
    for instance in donor[0]['children']:
        kinds = [_attrs(c).get('EquipType') for c in instance['children'] if c['tag'] == 'Data']
        for a in map(_attrs, itemdb.groups(instance)):
            if 'mci' in a:
                names[int(a['mci'])] = a.get('Filename', '').rsplit('/', 1)[-1].replace('.nud', '')
                if HAIR in kinds:
                    hair.add(int(a['mci']))
                    if 'tci' in a:
                        textures.setdefault(int(a['tci']), int(a['mci']))
    if not hair or not textures:
        return None, None

    def is_model(index, data):
        return data[:4] == b'NDP3' and any(m['name'].split(':')[-1] == names[index] for m in nud.read(data)['meshes'])
    models = wardrobe.find_pack(archives, names, is_model, sorted(hair)[:wardrobe.TEXTURE_CHECKS])
    if models is None:
        return None, None

    def is_textures(index, data):
        drawn = wardrobe.texture_ids(nud.read(archives.read(member_key(models, textures[index]))))
        return len(drawn & {t['gidx'] for t in nut.read(data)['textures']}) * 2 > len(drawn)
    return models, wardrobe.find_pack(archives, textures, is_textures, sorted(textures)[:wardrobe.TEXTURE_CHECKS])


def arms_down(points, normals, joints):
    """A model's points and normals with the arms, stretched to the sides in every model's own pose, let down by ARMS
    degrees about the shoulders' joints, eased in over SHOULDER. joints: name -> position (joint_of). By where a point
    is and not by its bones: a garment and the arm in it have different ones, and nothing but the arms is out there
    over the waist."""
    points, normals = points.copy(), normals.copy()
    for side in 'RL':
        joint = joints('KATA_%s_jnt' % side)
        out = np.sign(joint[0])
        part = np.clip(((points[:, 0] - joint[0]) * out - SHOULDER[0]) / (SHOULDER[1] - SHOULDER[0]), 0, 1)
        part = (part * part * (3 - 2 * part) * (points[:, 1] > joints(WAIST_JOINT)[1]))[:, None]
        a = -np.radians(ARMS) * out
        turn = np.array([[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]])
        points = points * (1 - part) + ((points - joint) @ turn.T + joint) * part
        normals = normals * (1 - part) + normals @ turn.T * part
    return points, normals


def camera(yaw, pitch=PITCH):
    """The turn into the camera's axes (x right, y up, z to the camera) from the fighter's (z to the front)."""
    y, p = np.radians(yaw), np.radians(pitch)
    return np.array([[1, 0, 0], [0, np.cos(p), -np.sin(p)], [0, np.sin(p), np.cos(p)]]) @ \
        np.array([[np.cos(y), 0, -np.sin(y)], [0, 1, 0], [np.sin(y), 0, np.cos(y)]])


def views(archives, files, donor, labels, size, held=(), log=None):
    """The pictures of hats and garments on the fighter: {label: (size, size, 4 floats)} for the rows `labels` of its
    shop list, drawn from its pack's `files` ({name: bytes}, the body's without its code: '.nud'). donor: the database
    (bytes) of the title's fighter that list is of; held: the numbers of the bones that hold what its moves take out
    (weapons.of_skeleton), which is not in the pictures. A row is left out when a model or texture of it is not
    there."""
    db, shop = bxml.parse(files['.xml']), bxml.parse(files[wardrobe.SHOP_FILE])
    common = dict(zip(('mci', 'tci'), common_packs(archives, bxml.parse(donor))))
    instances = {_attrs(i)['index']: i for i in db[0]['children'] if i['tag'] == 'Instance'}
    offsets = {(_attrs(o).get('Path'), _attrs(o).get('Name')): o for o in db[1]['children']}
    rows = [_attrs(item) for f in shop for e in f['children'] for item in e['children']]
    colours = shop_colours(archives)
    own = {int(n): (value[0], np.zeros(3)) for n, value in json.loads(files.get('colours.json', b'{}')).items()}
    skeleton = bonefile.read(files['.bon'])
    world = bonefile.world_matrices(skeleton)
    stowed = set()
    for i, (name, parent) in enumerate(zip(skeleton['names'], skeleton['parent'])):
        number = NUMBERED.search(name)
        if parent in stowed or number and int(number[1]) in held:
            stowed.add(i)
    parts = {}

    def joint(name):
        return next(m[:3, 3] for n, m in zip(skeleton['names'], world) if n.split(':')[-1] == name)

    def file_of(attrs, mine, shared, name):
        """The bytes of a Group's member: the pack's own (`mine`), or one all fighters share; None: not there."""
        if mine in attrs:
            return files.get(name % attrs[mine])
        key = member_key(common[shared], int(attrs[shared])) if shared in attrs and common[shared] is not None else None
        return archives.read(key) if key is not None and archives.has(key) else None

    def part(attrs):
        """A Group's (model, textures), or None."""
        key = tuple(attrs.get(k) for k in ('mi', 'mci', 'ti', 'tci'))
        if key not in parts:
            model = file_of(attrs, 'mi', 'mci', 'parts/model/%s.nud')
            textures = file_of(attrs, 'ti', 'tci', 'parts/texture/%s.nut')
            parts[key] = None if model is None or textures is None else (nud.read(model), Textures(textures))
        return parts[key]

    def worn(number, shades, stowed=()):
        """(its models' pieces, a list for each, and the names it hides) of an Instance; None when a part of it is not
        there."""
        out, hidden = [], []
        if number not in instances:
            return None
        children = instances[number]['children']
        for child in children:
            if child['tag'] == 'Hides':
                hidden += [_attrs(h)['ObjectName'] for h in child['children']]
        # (the second Model is the one worn with the Instances its conditions name: a place on the own outfit)
        models = [c for c in children if c['tag'] == 'Model']
        second = any(_attrs(n).get('Name') in own_labels for c in children if c['tag'] == 'ModelBConditions'
                     for n in c['children'])
        for group in models[1 if second and len(models) > 1 else 0]['children'] if models else ():
            attrs = _attrs(group)
            if group['tag'] != 'Group' or not ('mi' in attrs or 'mci' in attrs):
                continue
            here = [_attrs(o) for o in group['children'] if o['tag'] == 'Offset' and
                    _attrs(o).get('Condition', 'Normal') == 'Normal']
            if group['children'] and not here:
                continue                                    # (only there in a move: the cake after the throw)
            offset = offsets.get((here[0].get('Path'), here[0].get('Name'))) if here else None
            found, place = part(attrs), placed(offset, skeleton) if offset else None
            if found is None or here and place is None:
                return None
            if place is None or abs(np.linalg.det(place)) > 1e-6:       # (size 0: put away until a move takes it out)
                out.append(pieces(found[0], found[1], shades, place, stowed))
        return out, hidden

    def places(row):
        """The places on the body a row takes, each with its Instance."""
        return dict(item.split('_')[:2] for item in row['instances'].split('|'))

    # (the body's cuts of bare skin are shown with garments of the shared packs alone, which these are not: wardrobe)
    body = [p for p in pieces(nud.read(files['.nud']), Textures(files['.nut']), own, stowed=stowed)
            if not wardrobe.is_cut(p[0])]
    default = {place: number for row in rows if row.get('defitem') == 'True' for place, number in places(row).items()}
    own_labels = {_attrs(instances[number])['label'] for number in default.values() if number in instances}
    outfit = {place: worn(number, own, stowed) or ([], []) for place, number in default.items()}
    head = joint(HEAD_JOINT)
    out = {}
    for row in rows:
        if row['label'] not in labels:
            continue
        shades = {**own, **row_colours(row, colours)}
        item = {place: worn(number, shades) for place, number in places(row).items()}
        models = [m for w in item.values() if w for m in w[0]]
        if None in item.values() or not models:
            if log:
                log('no picture of %s: a part of it is not there' % row['label'])
            continue
        garment = GARMENTS.get(row['label'].split('_')[2])
        turn = camera(BODY_YAW if garment else HEAD_YAW)
        if garment:
            low, high = ((joint(name)[1] if name else 0.0) + more for name, more in garment)
            span = high - low
            corner = np.array([-span / 2, low])
        else:
            # (the first model is the hat; one after it is the fighter's hair under it, which may reach its back)
            shown = np.concatenate([p[0] for _, _, p in models[0]] +
                                   [head + [[0, ABOVE, 0], [0, -BELOW, 0]]]) @ turn.T
            low, high = shown.min(0), shown.max(0)
            low[1] = (turn @ head)[1] - BELOW
            span = max(LEAST, ROOM * (high[1] - low[1]), ROOM * (high[0] - low[0]))
            corner = np.array([(low[0] + high[0] - span) / 2, low[1]])
        canvas = Canvas(size * SAMPLES)
        dressed = {**outfit, **item}
        hidden = [name for _, names in dressed.values() for name in names]
        for name, closed, (points, normals, uvs, triangles, image, cut) in \
                body + [piece for w in dressed.values() for m in w[0] for piece in m]:
            if any(h in name for h in hidden):
                continue
            if garment:
                points, normals = arms_down(points, normals, joint)
            if closed:
                triangles = triangles[normals[triangles].sum(1) @ turn[2] > 0]
            at = points @ turn.T
            at[:, :2] = (at[:, :2] - corner) * (size * SAMPLES / span)
            at[:, 1] = size * SAMPLES - at[:, 1]
            canvas.draw(at, normals @ turn.T, uvs, triangles, image, cut)
        out[row['label']] = canvas.picture()
    return out
