"""Where the worn items sit on an added fighter: the donor's places (Offsets) moved from the donor's body to its own.

A common worn item (itemdb.py: glasses, things on the back, at the hips and in the hands) is a rigid model, or one with
a small skeleton of its own, that an Offset of the item database puts on a joint: a translation in mm, a rotation and
a scale (the translation's too: `Part`) in the joint's axes. The title has every Offset by hand for each of its 59
fighters. An added fighter starts with its donor's, made for the donor's body in the donor's default costume, and in
those places the items sat up to 230 mm off its clothes or 190 mm inside them, and glasses 15..30 mm under a man's
eyes. What the title's own places keep from fighter to fighter was measured over its human-sized ones, and is what is
kept here:

  * On the trunk (back, chest, hips), the gap between the item and what is worn there: seen from outside, along the
    direction in which the item lies against the donor, the item's inner surface over the clothes' outer one
    (`Relief`). Of its percentiles the 10th varies least between the title's fighters (by 15..25 mm: a thing touches
    its wearer in a few places and stands clear of the rest), so an item is moved along that direction until its 10th
    percentile is the donor's.
  * On the forearm (shields) the same against the arm.
  * Glasses: the temples pass the head at a constant gap (half of them within 4.5 +- 2.3 mm), the lenses' height is the
    eyes', and the front keeps its gap from brows and nose; so the scale follows the head's width, and the place the
    eyes and the nose (`_glasses`).
  * Other things on the head: their place from the eyes; the halo's from the top of the hair.
  * Both on the bone the head is skinned to: Gon's head hangs on another than everybody else's (`Body.head_joint`).
  * A fighter whose chest leans further forward than its head as it stands has the back of its head where things on the
    back are in the bind pose. The title's Alex stands with 31 degrees between them and none of his things comes near
    his head; Gon (30, no neck, a head as large as his body; the others 16 at most) had flags, bats and wings go
    through his: they lean back by those degrees (`Fitting.in_head`).
  * An aura has nothing to sit on, but a size: the title's fighters with trunks of 440 to 640 mm have one that comes out
    of a region as large as a person (it was all inside Azazel), its Jacks (750 to 790) and bears a larger one and
    Ogre (970) the largest. A fighter gets those of the nearest trunk among its donor's, Jack's and Ogre's (`_auras`).
  * In the hands the grip's distance from the wrist grows as the square root of the hand's length, and the thing's size
    not at all, until a body is a giant's or a dwarf's: then as the third root of its trunk's height (`size_of`:
    1.00 for trunks of 0.93..1.13 of Lars's, 1.15 for Jack's 1.45, 1.21 for Ogre's 1.78).

Two places for one item. The clothes over the trunk are the fighter's own outfit or a garment of its wardrobe, which was
cut for the donor and fitted to the fighter's joints: on that the donor's Offset is right as it is, thickness and all
(its second part, OffsetB, too: the title takes it while a garment marked bulky is worn). The own outfit is another
thing: a coat, a bare back, a sash. The title has a way to say it: an Instance's second Model section (B) is the one
loaded while an Instance named in its ModelBConditions is worn (its own use: Kunimitsu's kunai over a hakama). So an
item of a body in pieces gets a section B, the same Groups with places measured on the own outfit, under the condition
of the own piece it lies on; a body in one piece has nothing else to wear, and its items' places are the measured ones.

An item's place is its own (`<the donor's Offset>／<item index>`): items share the donor's Offsets, but a halberd across
the back and a battery between the shoulders touch the same outfit in different places.
"""
import copy

import numpy as np

from ..ttt2 import animation, bone as bonefile, bxml, motbin, motion, nud as nudfile
from ..ttt2.archive import member_key
from . import headwear, itemdb

COMMON_MODELS = 0x48E3B8EA          # the pack of the common items' models
MODELS = ('mci', 'mi')              # a Group's model: a member of that pack, of the donor's own
CELL = 6.0                          # mm: the grid a relief is taken on
TOUCH = 10                          # the percentile of an item's gap that is kept (see above)
CELLS = 20                          # an item over fewer cells of the body than this is not measured
SEEN = 0.25                         # ... and not in a direction that shows less than this share of the most cells
INSIDE = 4                          # a mm inside the clothes counts as this many outside, looking for a thing's side
BACK, HIPS, ARM, HAND, HEAD = 'back', 'hips', 'arm', 'hand', 'head'
PARTS = (('MUNE', BACK), ('KOSHI', HIPS), ('UDE_', ARM), ('TE_', HAND), ('ATAMA', HEAD))   # an Offset's joint -> where
NOTHING = 0.01                      # an Offset with a scale under this one hides its thing
SLANT = 0.5 ** 0.5
# The directions an item may lie in: from the chest back, left, right and front; round the hips the ones between, too
# (things hang at every angle there, and skirts flare); round an arm, which the bind pose holds out sideways
AROUND = {BACK: ((0, 0, -1), (1, 0, 0), (-1, 0, 0), (0, 0, 1)),
          HIPS: ((0, 0, -1), (1, 0, 0), (-1, 0, 0), (0, 0, 1), (SLANT, 0, -SLANT), (-SLANT, 0, -SLANT),
                 (SLANT, 0, SLANT), (-SLANT, 0, SLANT)),
          ARM: ((0, 1, 0), (0, 0, 1), (0, 0, -1), (0, -1, 0))}
CLOTHES = {BACK: 'trunk', HIPS: 'trunk', ARM: 'arm'}    # ... and which of the body it is held against
NECK_BONE, HEAD_BONE, HEAD_ASSIST, FACE_ROOT = 'KUBI_jnt', 'ATAMA_jnt', 'ATAMA_jnt_assist', 'ATAMA_Joint'
HEAD_ROOTS = ('KUBI_jnt', 'KUBI_jnt_assist')
ARM_ROOTS = ('SAKOTSU_R_jnt', 'SAKOTSU_L_jnt', 'KATA_R_jnt', 'KATA_L_jnt')
OWN_CLOTHES = ('_bdu', '_bdl', '_bdf', '_dep')      # the meshes of an imported outfit (model.py's names)
HAIR = ('_har', '_fah', '_hed', '_hef')             # ... of its hair and what it wears on it
FACE, FACE_MESH = '_fac', 'cha:kao_O_OBJ'           # ... its face, and the title's face mesh
GIANT = 1.15                        # a trunk this much taller or shorter than the donor's makes items larger or smaller
SIZE_POWER, HAND_POWER = 1 / 3, 1 / 2
TRUNK = 'KUBI_jnt', 'MOMO_L_jnt'    # the joints its height is between
BIG = 'jac', 'ogr'                  # the title's fighters whose auras are made for larger bodies
DUMMY = 'Save'                      # how the Offsets of what an item's move puts on the OPPONENT are named (not worn)
HALO = 60.0                         # mm over the eyes from which a thing on the head hovers over the hair
EYES = ('L_Eye_Joint', 'R_Eye_Joint')
LENS = 48.0                         # mm to each side of the nose in which glasses are held against the face
LENS_TOUCH = 2                      # ... by this percentile of their gap (they rest on the nose: next to the least)
TEMPLES = (-95.0, -15.0)            # mm before the eyes: where their temples are held against the head (by the median)
FINE = 2.0                          # mm: the grid's cells there
FACE_STEPS = 6                      # times their scale and their place before the face are set in turn
FACE_SPAN = 1.15                    # they get this much wider or narrower than on the donor at most (horns beside a
                                    # head are not its width; the title's own: 0.88 to 1.22)
PERSON = (3.0, 2.5)                 # the gaps of glasses before the face and beside the head of Lars, for a donor whose
                                    # head is no person's: Alex's sit half way down his snout, before no face
HEAD_BACK = 20.0                    # degrees a head is turned back against the chest as its fighter stands, from which
                                    # what is worn on the back is kept out of it
HEAD_ROOM = 150.0                   # ... and the mm it needs behind it there (it moves: a pole with 90 was in it)
LEANS = 1.0, 1.5                    # ... by leaning back this many times the head's turn, the first that clears it,
LOWER = 30.0                        # ... else (a small thing between the shoulders) by sitting this many mm lower
STANDING, PACKED = 1, 0x4000        # the moveset's alias of the standing move; an animation number of the motion pack
NECK, HEAD_TURN = 7, 8              # a body animation's channels of the neck and the head (animation.py)
LENS_AT, LENS_FAR = 12.0, 70.0      # glasses of the fighter's own have a lens within so many mm round an eye's middle,
                                    # and so many before it


def _names(bon):
    return [n.split(':')[-1] for n in bon['names']]


def _joint(names, text):
    """The bone an Offset's Joint text means: the first whose name contains it."""
    return next((i for i, n in enumerate(names) if text in n), None)


def _under(bon, roots):
    """Per bone (and one more: a number past the skeleton), whether it is one of `roots` or hangs from one."""
    names, out = _names(bon), np.zeros(len(bon['names']) + 1, bool)
    for i in range(len(names)):
        j = i
        while j >= 0 and names[j] not in roots:
            j = bon['parent'][j]
        out[i] = j >= 0
    return out


def _share(verts, on):
    """Per vertex, the share of its weights on the bones `on`."""
    w = verts['w'].astype(np.float64)
    return (w * on[np.minimum(verts['bones'].astype(np.int64), len(on) - 1)]).sum(1) / np.maximum(w.sum(1), 1e-9)


def _tris(poly):
    return np.asarray(nudfile.strip_to_tris(poly['indices'].tolist()), np.int64).reshape(-1, 3)


def samples(points, tris, cell=CELL):
    """Points all over the triangles, no further apart than `cell`."""
    corners = points[tris]
    if not len(corners):
        return np.zeros((0, 3))
    longest = np.sqrt(((corners - np.roll(corners, 1, 1)) ** 2).sum(2).max(1))
    steps = np.minimum(np.ceil(longest / cell).astype(int) + 1, 200)
    out = []
    for n in np.unique(steps):
        a, b = np.meshgrid(np.arange(n + 1), np.arange(n + 1), indexing='ij')
        a, b = a[a + b <= n] / n, b[a + b <= n] / n
        weights = np.stack([a, b, 1 - a - b], 1)
        out.append((weights @ corners[steps == n]).reshape(-1, 3))
    out = np.concatenate(out)
    _, first = np.unique(np.floor(out / (cell / 4)).astype(np.int64) @ (1, 1 << 20, 1 << 40), return_index=True)
    return out[first]               # (one of those closer than a fraction of that: small triangles give many)


class Relief:
    """The outermost surface of some points, seen along `direction` from outside: its height on a grid of cells."""
    HALF = 400                      # cells from the middle to the grid's edge

    def __init__(self, points, direction, cell=CELL):
        d = np.asarray(direction, np.float64)
        up = np.array([0.0, 1.0, 0.0]) if abs(d[1]) < 0.9 else np.array([0.0, 0.0, 1.0])
        self.axes, self.cell = np.stack([np.cross(up, d), up, d]), cell
        self.grid = np.full((2 * self.HALF, 2 * self.HALF), -np.inf)
        self._draw(points)

    def cells(self, points):
        """The cells of points inside the grid, and those points' heights: (n x 2, n)."""
        q = points @ self.axes.T
        ij = np.floor(q[:, :2] / self.cell).astype(np.int64) + (self.HALF, self.HALF - self.middle)
        ok = (ij[:, 0] >= 0) & (ij[:, 1] >= 0) & (ij[:, 0] < 2 * self.HALF) & (ij[:, 1] < 2 * self.HALF)
        return ij[ok], q[ok, 2]

    def _draw(self, points):
        self.middle = int(np.median(points @ self.axes[1]) // self.cell) if len(points) else 0
        ij, h = self.cells(points)
        np.maximum.at(self.grid, (ij[:, 0], ij[:, 1]), h)

    def gap(self, points, columns=None):
        """How far the inner side of `points` lies outside this surface, per cell both cover (inside: negative);
        columns: only between these two places across the view (mm)."""
        ij, h = self.cells(points)
        if not len(ij):
            return np.zeros(0)
        low = ij.min(0)
        size = ij.max(0) - low + 1
        inner = np.full(size, np.inf)
        np.minimum.at(inner, tuple((ij - low).T), h)
        under = self.grid[low[0]:low[0] + size[0], low[1]:low[1] + size[1]]
        both = np.isfinite(inner) & np.isfinite(under)
        if columns is not None:
            across = (np.arange(size[0]) + low[0] - self.HALF + 0.5) * self.cell
            both &= ((across >= columns[0]) & (across <= columns[1]))[:, None]
        return inner[both] - under[both]


class Body:
    """A body in its bind pose as the items see it: joints, clothes, arms and head as points on their surfaces.

    bon: its skeleton; base: its body model; pieces: {EquipPos: [models worn there]} of its default costume (empty: the
    body model is dressed); eyes: where its left eye is drawn when that is not at its joint (a definition's EYES);
    head_back: how many degrees its head is turned back against its chest as it stands (`head_back`)."""

    def __init__(self, bon, base, pieces=None, eyes=None, head_back=0.0):
        self.bon, self.names = bon, _names(bon)
        self.drawn_eyes, self.head_back = eyes, head_back
        self.world = bonefile.world_matrices(bon)
        head, arms = _under(bon, HEAD_ROOTS), _under(bon, ARM_ROOTS)
        clothes = {pos: [m for model in models for m in model['meshes']] for pos, models in (pieces or {}).items()}
        if not clothes:
            code = [m for m in base['meshes'] if any(s in m['name'] for s in OWN_CLOTHES)]
            clothes = {None: code or list(base['meshes'])}
        self.clothes = {part: {} for part in CLOTHES.values()}
        for pos, meshes in clothes.items():
            self.clothes[CLOTHES[BACK]][pos] = self._points(
                meshes, lambda v: (_share(v, arms) < 0.7) & (_share(v, head) < 0.5))
            self.clothes[CLOTHES[ARM]][pos] = self._points(meshes, lambda v: _share(v, arms) > 0.5)
        self.eyewear = [m['name'] for m in base['meshes'] if self._over_eyes(m, head)]
        faces = [m for m in base['meshes'] if m['name'] == FACE_MESH] or \
            [m for m in base['meshes'] if m['name'] not in self.eyewear and not any(s in m['name'] for s in HAIR)]
        self.head = self._points(faces, lambda v: _share(v, head) > 0.5, FINE)
        self.crown = self._points(base['meshes'] + [m for p in clothes.values() for m in p],
                                  lambda v: _share(v, head) > 0.5)
        self._reliefs, self._tops, self.face = {}, {}, None         # (taken when asked for)

    def _over_eyes(self, mesh, head):
        """Whether a mesh is something of the fighter's own worn before both eyes: glasses, a mask."""
        name, eyes = mesh['name'], self.eyes()
        if eyes is None or name == FACE_MESH or name.endswith(FACE) or any(s in name for s in HAIR + OWN_CLOTHES):
            return False
        if any((_share(p['verts'], head) < 0.5).any() for p in mesh['polys'] if 'bones' in p['verts'].dtype.names):
            return False                            # (a body in one mesh)
        points = self._points([mesh], lambda v: _share(v, head) > 0.5) - eyes[0]
        points = points[(points[:, 2] > 0) & (points[:, 2] < LENS_FAR)]
        return all((np.abs(points[:, :2] - [side * eyes[1], 0]).max(1) < LENS_AT).any() for side in (-1, 1))

    @staticmethod
    def _points(meshes, keep, cell=CELL):
        out = [np.zeros((0, 3))]
        for m in meshes:
            for p in m['polys']:
                v = p['verts']
                if 'bones' not in (v.dtype.names or ()):
                    continue
                on = keep(v)
                t = _tris(p)
                out.append(samples(v['pos'].astype(np.float64), t[on[t].all(1)], cell))
        return np.concatenate(out)

    def relief(self, part, direction):
        """The outer surface of the clothes on `part` along `direction`, all of them together."""
        key = part, tuple(direction)
        if key not in self._reliefs:
            self._reliefs[key] = Relief(np.concatenate(list(self.clothes[part].values())), direction)
        return self._reliefs[key]

    def outermost(self, part, direction, points):
        """The EquipPos of the clothes that are the outer surface under most of `points`."""
        whole, key = self.relief(part, direction), (part, tuple(direction))
        if key not in self._tops:
            tops = []
            for cloth in self.clothes[part].values():
                ij, h = whole.cells(cloth)
                top = h > whole.grid[ij[:, 0], ij[:, 1]] - 0.01
                seen = np.zeros(whole.grid.shape, bool)
                seen[ij[top, 0], ij[top, 1]] = True
                tops.append(seen)
            self._tops[key] = tops
        ij, _ = whole.cells(points)
        over = np.zeros(whole.grid.shape, bool)
        over[ij[:, 0], ij[:, 1]] = True
        under = [int((top & over).sum()) for top in self._tops[key]]
        return list(self.clothes[part])[int(np.argmax(under))]

    def place(self, joint, t, q, s):
        """The 4x4 matrix that puts an item's model where an Offset says (mm in the joint's axes: a joint's own scale
        is not an Offset's)."""
        m = np.eye(4)
        m[:3, :3] = quaternion(q) * np.asarray(s, np.float64)
        m[:3, 3] = t
        return self.world[joint] @ m

    def head_joint(self, joint):
        """The bone an Offset on the head's assist joint has to name: the one the face's joints hang on. That is the
        assist joint, or the head's bone itself for a head skinned to that (Gon's: face3.reroot; the game does not
        turn the assist joint with it, and his glasses hung in the air before his forehead)."""
        assist, face = _joint(self.names, HEAD_ASSIST), _joint(self.names, FACE_ROOT)
        if joint is None or joint != assist or face is None:
            return joint
        other = self.bon['parent'][face]
        same = other >= 0 and np.allclose(self.world[other][:3, :3], self.world[joint][:3, :3], atol=0.01)
        return other if same and _joint(self.names, self.names[other]) == other else joint

    def reach_down(self, where):
        """How far below its place a thing is looked for (mm; more than 0): down the back, not at all elsewhere."""
        length = self.length(*TRUNK) if where == BACK else None
        return length or LOWER

    def renamed(self, text, joint):
        """The Joint text for an Offset that said `text` and is now on this joint; None: the same as it was."""
        return None if joint == _joint(self.names, text) else self.names[joint]

    def bowed_head(self):
        """The head as it stands turned back against the chest (head_back), in the chest's bind place: points."""
        neck = self.world[_joint(self.names, HEAD_BONE)][:3, 3]
        return (self.crown - neck) @ _tilt(self.head_back).T + neck

    def eyes(self):
        """The middle between the eyes, and half their distance; None for a head without eye joints."""
        if self.drawn_eyes is not None:
            return np.array([0.0, *self.drawn_eyes[1:]]), float(self.drawn_eyes[0])
        found = [_joint(self.names, n) for n in EYES]
        if None in found:
            return None
        left, right = (self.world[i][:3, 3] for i in found)
        return (left + right) / 2, float(np.linalg.norm(left - right) / 2)

    def length(self, a, b):
        """The distance between two joints; None when either is missing."""
        i, j = _joint(self.names, a), _joint(self.names, b)
        return None if None in (i, j) else float(np.linalg.norm(self.world[i][:3, 3] - self.world[j][:3, 3]))


def _tilt(degrees):
    """The rotation about the body's left-right axis that leans what stands upright back by so many degrees."""
    c, s = np.cos(np.radians(degrees)), np.sin(np.radians(degrees))
    return np.array([[1.0, 0, 0], [0, c, s], [0, -s, c]])


def quaternion(q):
    x, y, z, w = np.asarray(q, np.float64) / max(np.linalg.norm(q), 1e-9)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def leant(world, q, degrees):
    """The rotation q of an item on a joint (its world matrix) leant back with the body's up (`_tilt`)."""
    half = -np.radians(degrees) / 2
    x, w = world[0, :3] / np.linalg.norm(world[0, :3]) * np.sin(half), np.cos(half)     # (the left-right axis there)
    return np.append(w * q[:3] + q[3] * x + np.cross(x, q[:3]), w * q[3] - x @ q[:3])


def _ratio(own, donor, power, over=1.0):
    """(own / donor) ** power, 1 where it cannot be measured or is within `over` of the donor's."""
    if not own or not donor or max(own / donor, donor / own) < over:
        return 1.0
    return (own / donor) ** power


def size_of(own, donor):
    """How much larger than the donor's an item is made for a body."""
    return _ratio(own.length(*TRUNK), donor.length(*TRUNK), SIZE_POWER, GIANT)


class Part:
    """One part (OffsetA, OffsetB) of an Offset: joint, translation, rotation, scale.

    The scale is the translation's too: the title puts an item at tx ty tz times sx sy sz from the joint. (Measured on
    its own Offsets: so read, its glasses are 36..45 mm before the eyes of Jun, Lars, Bob, Ganryu and Xiaoyu, and as
    the numbers stand 30..50; its back items scaled by 0.90..0.97 and by 1.03..1.12 lie 0 and 14 mm off those with a
    scale of 1, else 16 and 50. And seen: with a scale of 1.91 Gon's glasses hung in the air before his forehead.)
    `t` and write() are the place itself, in mm."""

    def __init__(self, element):
        self.element = element
        a = [v for _, v in element['attrs']]
        self.q, self.s = np.array([float(v) for v in a[4:8]]), np.array([float(v) for v in a[8:11]])
        self.joint, self.t = a[0], np.array([float(v) for v in a[1:4]]) * self.s

    @property
    def hidden(self):
        """Whether it is the title's way to hide a thing (the other one of two hands' models, a blade that is out only
        in the move): a scale of a thousandth."""
        return bool(np.abs(self.s).max() < NOTHING)

    @property
    def where(self):
        return next((part for text, part in PARTS if text in self.joint), None)

    def write(self, t, s, q=None, joint=None):
        turn = [None] * 4 if q is None else ['%.7g' % v for v in q]
        t = ['%g' % round(float(v), 2) for v in np.divide(t, np.where(s, s, 1))]      # a thing that vanishes: scale 0
        values = [joint] + t + turn + ['%g' % round(float(v), 4) for v in s]
        self.element['attrs'] = [(k, v if n is None else n) for (k, v), n in zip(self.element['attrs'], values)]


def _parts(offset):
    return [Part(c) for c in offset['children']]


def _key(element):
    a = dict(element['attrs'])
    return a.get('Name'), a.get('Path')


def _named(offset, name):
    """The Offset under another name."""
    out = copy.deepcopy(offset)
    out['attrs'] = [(k, name if k == 'Name' else v) for k, v in out['attrs']]
    return out


def placed(inst):
    """Whether an Instance is a thing whose models are all put on a joint by an Offset: the common items, and the few of
    a donor's own that its added fighters keep (its umbrella, its sword). A garment is modelled on the body instead."""
    models = [g for g in itemdb.groups(inst) if any(name in MODELS for name, _ in g['attrs'])]
    return bool(models) and all(any(c['tag'] == 'Offset' for c in g['children']) for g in models)


class Fitting:
    """The places of one donor's worn items, moved to bodies of fighters made from it."""

    def __init__(self, donor, models, auras=()):
        """donor: its Body in its default costume; models: (MODELS name, item model number) -> model (read()); auras:
        [(the height of a trunk, the effect files of auras for it: itemdb.auras)] of the title's big fighters."""
        self.donor, self.models, self.auras = donor, models, list(auras)
        self._points, self._touch = {}, {}

    def points(self, name, number):
        """An item model's surface as points, in its own axes."""
        if (name, number) not in self._points:
            model = self.models(name, number)
            self._points[name, number] = np.concatenate([np.zeros((0, 3))] + [
                samples(p['verts']['pos'].astype(np.float64), _tris(p)) for m in model['meshes'] for p in m['polys']])
        return self._points[name, number]

    def _worn(self, inst, offsets):
        """The models of an item as worn (not during its move): [(points, key of the Offset, its first part)]."""
        out = []
        for g in itemdb.groups(inst):
            model = next(((name, int(v)) for name, v in g['attrs'] if name in MODELS), None)
            for o in g['children']:
                if o['tag'] == 'Offset' and dict(o['attrs']).get('Condition') == 'Normal' and _key(o) in offsets:
                    part = _parts(offsets[_key(o)])[0]
                    if model is not None and not part.hidden:
                        out.append((self.points(*model), _key(o), part))
        return out

    def _put(self, body, worn, t=None, size=1.0, lean=0.0):
        """An item's points on a body; t: {Offset key: translation}, size: times the Offset's scale, lean: degrees it
        is leant back."""
        out = [np.zeros((0, 3))]
        for points, key, part in worn:
            joint = _joint(body.names, part.joint)
            if joint is not None:
                turn = leant(body.world[joint], part.q, lean) if lean else part.q
                m = body.place(joint, part.t if t is None else t[key], turn, part.s * size)
                out.append(points @ m[:3, :3].T + m[:3, 3])
        return np.concatenate(out)

    @staticmethod
    def lying(body, where, placed):
        """(the direction in which points lie against a body, their gap there): of those from which enough of them is
        seen over it the one with the least gap, and the least inside the clothes before any gap (INSIDE)."""
        gaps = [(body.relief(CLOTHES[where], d).gap(placed), d) for d in AROUND[where]]
        most = max(len(g) for g, _ in gaps)
        touch = [(np.percentile(g, TOUCH), d) for g, d in gaps if len(g) >= max(CELLS, most * SEEN)]
        if not touch:
            return None
        gap, direction = min(touch, key=lambda t: t[0] if t[0] >= 0 else -INSIDE * t[0])
        return np.array(direction, np.float64), gap

    @staticmethod
    def in_head(body, placed, room=0.0):
        """Whether an item on the back stands in the head as the fighter stands (its head turned back against its chest
        by more than others': HEAD_BACK), or less than `room` mm behind it."""
        if body.head_back < HEAD_BACK:
            return False
        return (Relief(body.bowed_head(), (0, 0, -1)).gap(placed) < room).sum() >= CELLS

    def surface(self, own, inst, offsets):
        """The place of an item on the trunk or the arm of a body: ({Offset key: (translation, scale, rotation or None
        for the donor's)}, the EquipPos of the clothes it lies on), or None when there is nothing to measure."""
        worn = self._worn(inst, offsets)
        wheres = {part.where for _, _, part in worn}
        if len(wheres) != 1 or not wheres <= set(AROUND) or any(key[0].startswith(DUMMY) for _, key, _ in worn):
            return None
        where = wheres.pop()
        cloth = CLOTHES[where]
        index = dict(inst['attrs']).get('index')
        if index not in self._touch:                # (the same for each of a fighter's bodies)
            self._touch[index] = self.lying(self.donor, where, self._put(self.donor, worn))
        if self._touch[index] is None:
            return None
        direction, touch = self._touch[index]
        size = size_of(own, self.donor)
        trunk = _ratio(own.length(*TRUNK), self.donor.length(*TRUNK), 1.0, GIANT)
        joints = {key: _joint(own.names, part.joint) for _, key, part in worn}

        def seat(lean, lower=0.0):
            """(the translations, the item's points) against the clothes, or as they are with nothing under it."""
            for down in np.arange(lower, own.reach_down(where), LOWER):
                t = {key: part.t * trunk - own.world[joints[key]][1, :3] * down for _, key, part in worn}
                placed = self._put(own, worn, t, size, lean)
                gap = own.relief(cloth, direction).gap(placed)
                if len(gap) >= CELLS:
                    shift = direction * (touch * size - np.percentile(gap, TOUCH))      # (a sword, its scabbard: one)
                    return {key: v + np.linalg.solve(own.world[joints[key]][:3, :3], shift)
                            for key, v in t.items()}, placed + shift
            t = {key: part.t * trunk for _, key, part in worn}
            return t, self._put(own, worn, t, size, lean)
        lean, (t, placed) = 0.0, seat(0.0)
        if where == BACK and self.in_head(own, placed, HEAD_ROOM):
            lower = np.arange(LOWER, own.reach_down(where), LOWER)
            for times, down in [(times, 0.0) for times in LEANS] + [(1.0, down) for down in lower]:
                lean = times * own.head_back
                t, placed = seat(lean, down)
                if not self.in_head(own, placed):
                    break
        turns = {key: leant(own.world[joints[key]], part.q, lean) if lean else None for _, key, part in worn}
        return {key: (t[key], part.s * size, turns[key]) for _, key, part in worn}, \
            own.outermost(cloth, direction, placed)


def fitted(db, own, fitting, pieces):
    """The item database with the places of its worn items for the body `own` (a Body). fitting: its donor's Fitting;
    pieces: {EquipPos: label of the Instance} of the own outfit's pieces (empty: a body in one piece)."""
    info, table = bxml.parse(db)[:2]
    offsets = {_key(o): o for o in table['children']}
    used, glasses = set(), set()
    added = {}
    for inst in info['children']:
        if itemdb.data_of(inst).get('EquipType') == itemdb.DEFAULT_COSTUME or not placed(inst):
            continue
        if itemdb.data_of(inst).get('EquipPos') in headwear.PLACES:
            continue                    # (on the head: headwear.py put it on this fighter's hair already)
        used |= itemdb.offsets_named(inst)
        if itemdb.data_of(inst).get('EquipPos') == itemdb.GLASSES:
            glasses |= itemdb.offsets_named(inst)
            continue
        found = fitting.surface(own, inst, offsets)
        if found is None:
            continue
        places, on = found
        names = {}
        for key, (t, s, q) in places.items():
            names[key] = '%s／%s' % (key[0], dict(inst['attrs']).get('index'))
            new = _named(offsets[key], names[key])
            for part in _parts(new):
                part.write(t, s, q)
            added[names[key], key[1]] = new
        label = pieces.get(on) or next(iter(pieces.values()), None)
        _with_places(inst, names, label)
    for key in used - glasses:
        if key in offsets:
            _in_place(offsets[key], own, fitting)
    _glasses(info, offsets, own, fitting)
    _auras(info, own, fitting)
    named = set().union(*(itemdb.offsets_named(i) for i in info['children']))
    table['children'] = [o for o in table['children'] if _key(o) in named] + list(added.values())
    return bxml.write([info, table])


def _at_face(body, points):
    """How glasses sit on a head: ([gap before nose and brows, gap beside the head], how far out their temples are)."""
    middle = body.eyes()[0]
    gaps, out = [], []
    if body.face is None:
        body.face = {d: Relief(body.head, d, FINE) for d in ((0, 0, 1), (1, 0, 0), (-1, 0, 0))}
    front = body.face[0, 0, 1].gap(points, (-LENS, LENS))
    for side in (1, -1):
        relief = body.face[side, 0, 0]
        ends = sorted(relief.axes[0][2] * (middle[2] + z) for z in TEMPLES)
        half = points[points[:, 0] * side > LENS / 2]
        gaps.append(relief.gap(half, ends))
        z = half[:, 2] - middle[2]
        out.append(np.abs(half[(z > TEMPLES[0]) & (z < TEMPLES[1]), 0]))
    side, out = np.concatenate(gaps), np.concatenate(out)
    if len(front) < CELLS or len(side) < CELLS:
        return None
    return np.array([np.percentile(front, LENS_TOUCH), np.median(side)]), float(np.median(out))


def _glasses(info, offsets, own, fitting):
    """Moves the Offsets of the glasses to the fighter's face: as high over its eyes as over the donor's, as far before
    nose and brows and as close to the temples, all glasses that share an Offset together. The fighter's own glasses
    are not drawn under them (Hides: the meshes whose name holds a text)."""
    donor, sharing = fitting.donor, {}
    for inst in info['children']:
        if itemdb.data_of(inst).get('EquipPos') == itemdb.GLASSES and placed(inst):
            for points, key, _ in fitting._worn(inst, offsets):
                sharing.setdefault(key, []).append(points)
            if own.eyewear:
                _hide(inst, own.eyewear)
    if own.eyes() is None or donor.eyes() is None:
        return
    for key, models in sharing.items():
        for part in _parts(offsets[key]):
            here, there = own.head_joint(_joint(own.names, part.joint)), _joint(donor.names, part.joint)

            def sit(body, joint, t, s):
                m = body.place(joint, t, part.q, s)
                found = [_at_face(body, points @ m[:3, :3].T + m[:3, 3]) for points in models]
                found = [f for f in found if f is not None]
                return None if not found else (np.mean([f[0] for f in found], 0), np.mean([f[1] for f in found]))
            goal = sit(donor, there, part.t, part.s)
            m = donor.world[there]
            place, scale = own.eyes()[0] + m[:3, :3] @ part.t + m[:3, 3] - donor.eyes()[0], part.s
            if goal is None:
                goal, place = (np.array(PERSON), None), own.eyes()[0]
            turned, wide = own.world[here], max(1.0, own.eyes()[1] / donor.eyes()[1])
            for _ in range(FACE_STEPS):
                now = sit(own, here, np.linalg.solve(turned[:3, :3], place - turned[:3, 3]), scale)
                if now is None:
                    break
                front, side = goal[0] - now[0]
                scale = np.clip(scale * (1 + side / now[1]), part.s / FACE_SPAN, part.s * FACE_SPAN * wide)
                place = place + [0, 0, front]
            part.write(np.linalg.solve(turned[:3, :3], place - turned[:3, 3]), scale,
                       joint=own.renamed(part.joint, here))


def _auras(info, own, fitting):
    """Gives a giant the auras of the title's fighter with the nearest trunk; most keep their donor's."""
    trunk, theirs = own.length(*TRUNK), fitting.donor.length(*TRUNK)
    if trunk and theirs:
        _, files = min([(theirs, None)] + fitting.auras, key=lambda a: abs(a[0] - trunk))
        if files is not None:
            itemdb.with_auras(info, files)


def _hide(inst, meshes):
    """Has the title leave out the meshes whose name holds one of these texts while the item is worn."""
    hides = next((c for c in inst['children'] if c['tag'] == 'Hides'), None)
    if hides is None:
        hides = dict(tag='Hides', attrs=[], children=[])
        at = max(n for n, c in enumerate(inst['children']) if c['tag'] in ('Data', 'Model')) + 1
        inst['children'].insert(at, hides)
    hides['children'] += [dict(tag='Hide', attrs=[('ObjectName', name)], children=[]) for name in meshes]


def _with_places(inst, names, label):
    """Gives an item its places on the own outfit: names = {key of the Offset it names: the name of its own}. label:
    the own piece's Instance, under which they hold as a second Model section; None: always."""
    sections = {dict(c['attrs']).get('section'): c for c in inst['children'] if c['tag'] == 'Model'}
    target = sections['A']
    if label is not None:
        target = sections.get('B')
        if target is None:
            target = dict(tag='Model', attrs=[('section', 'B')], children=[])
            inst['children'].insert(inst['children'].index(sections['A']) + 1, target)
        target['children'] = copy.deepcopy(sections['A']['children'])
        at = max(n for n, c in enumerate(inst['children']) if c['tag'] in ('Data', 'Model', 'Hides')) + 1
        inst['children'].insert(at, dict(tag='ModelBConditions', attrs=[], children=[
            dict(tag='ModelBCondition', attrs=[('Name', label)], children=[])]))
    for g in target['children']:
        for o in g['children']:
            if o['tag'] == 'Offset' and _key(o) in names:
                o['attrs'] = [(k, names[_key(o)] if k == 'Name' else v) for k, v in o['attrs']]


def _in_place(offset, own, fitting):
    """Moves an Offset that holds in any clothes: in the hands, on the head, and a giant's or dwarf's trunk's."""
    donor, size = fitting.donor, size_of(own, fitting.donor)
    hand = _ratio(own.length('TE_L_jnt', 'NAKA3_L'), donor.length('TE_L_jnt', 'NAKA3_L'), HAND_POWER)
    trunk = size ** (1 / SIZE_POWER)
    for part in _parts(offset):
        if part.hidden or part.where is None:
            continue
        if part.where == HAND:
            part.write(part.t * hand, part.s * size)
        elif part.where == HEAD:
            joint, base = own.head_joint(_joint(own.names, part.joint)), _joint(donor.names, part.joint)
            eyes, theirs = own.eyes(), donor.eyes()
            if None in (joint, base) or eyes is None or theirs is None:
                continue
            large = _ratio(eyes[1], theirs[1], 1.0, GIANT)
            m, d = own.world[joint], donor.world[base]
            point = d[:3, :3] @ part.t + d[:3, 3]
            if point[1] - theirs[0][1] > HALO:       # (over the head: from its top, hair and all)
                new = eyes[0] + large * (point - theirs[0])
                new[1] = own.crown[:, 1].max() + large * (point[1] - donor.crown[:, 1].max())
            else:
                new = eyes[0] + large * (point - theirs[0])
            part.write(np.linalg.solve(m[:3, :3], new - m[:3, 3]), part.s * large, joint=own.renamed(part.joint, joint))
        elif size != 1.0:
            part.write(part.t * trunk, part.s * size)


def for_pack(archives, d, contents, outfit_codes=(), log=print):
    """The places of the worn items on every body of a fighter's pack: its own and each preset outfit's (a complete body
    under another code, with a database of its own). d: the definition; contents: the pack's files {suffix or name:
    bytes}, after the wardrobe took the outfits apart. -> {suffix or name: bytes} to replace."""
    fitting = fitting_of(archives, d.DONOR)
    if fitting is None:
        log('places: %s\'s models are not in the game: the worn items keep its places' % d.DONOR)
        return {}
    out = {}
    for code in ('',) + tuple(outfit_codes):
        db = contents[code + '.xml']
        labels, models = {}, {}
        for inst in bxml.parse(db)[0]['children']:
            data = itemdb.data_of(inst)
            numbers = [dict(g['attrs']).get('mi') for g in itemdb.groups(inst)]
            if data.get('EquipType') == itemdb.DEFAULT_COSTUME and numbers:
                labels[data['EquipPos']] = dict(inst['attrs'])['label']
                models[data['EquipPos']] = [nudfile.read(contents['parts/model/%s.nud' % n]) for n in numbers]
        bon = bonefile.read(contents[code + '.bon'])
        own = Body(bon, nudfile.read(contents[code + '.nud']), models,
                   getattr(d, 'EYES', None), head_back(contents, bon))
        out[code + '.xml'] = fitted(db, own, fitting, labels)
    return out


def head_back(contents, bon):
    """How many degrees a fighter's head is turned back against its chest (nose up: positive) in the first frame of
    its standing move; 0 for a pack without a moveset."""
    names, world = _names(bon), bonefile.world_matrices(bon)
    neck, head = _joint(names, NECK_BONE), _joint(names, HEAD_BONE)
    if '.moveset' not in contents or '.motion' not in contents or None in (neck, head):
        return 0.0
    moves, pack = motbin.read(contents['.moveset']), contents['.motion']
    number = moves.tables['moves'][moves.aliases[STANDING]]['anim']
    start = motion.pack_items(pack)[0][0]
    order, clips = motion.mota_offsets(pack, start)
    if not number & PACKED or number - PACKED >= len(clips):
        return 0.0
    at = start + clips[number - PACKED]
    values = np.asarray(animation.decode_frame(pack, 0, order, at), np.float64)
    turns = animation.local_rotation(values[[NECK, HEAD_TURN]], animation.header(pack, order, at)['type'])
    chest = world[bon['parent'][neck]][:3, :3]
    nose = chest @ turns[0] @ turns[1] @ world[head][:3, :3].T @ (0.0, 0.0, 1.0)
    return float(np.degrees(np.arctan2(nose[1], nose[2])))


def fitting_of(archives, donor):
    """The Fitting of a fighter of the game: its body in its default costume, and the game's common item models."""
    from . import wardrobe
    db = bxml.parse(archives.read_name(donor + '.xml'))
    bon, base = bonefile.read(archives.read_name(donor + '.bon')), nudfile.read(archives.read_name(donor + '.nud'))
    pack = wardrobe.source_packs(archives, db[0], bon)[0]
    if pack is None:
        return None
    pieces = {}
    for inst in db[0]['children']:
        data = itemdb.data_of(inst)
        if data.get('EquipType') == itemdb.DEFAULT_COSTUME and data.get('EquipPos') in (wardrobe.UPPER, wardrobe.LOWER):
            pieces[data['EquipPos']] = [nudfile.read(archives.read(member_key(pack, int(dict(g['attrs'])['mi']))))
                                        for g in itemdb.groups(inst) if 'mi' in dict(g['attrs'])]
    packs = {'mci': COMMON_MODELS, 'mi': pack}
    auras = [(Body(bonefile.read(archives.read_name(big + '.bon')), dict(meshes=[])).length(*TRUNK),
              itemdb.auras(bxml.parse(archives.read_name(big + '.xml'))[0])) for big in BIG]
    return Fitting(Body(bon, base, pieces), lambda name, n: nudfile.read(archives.read(member_key(packs[name], n))),
                   auras)
