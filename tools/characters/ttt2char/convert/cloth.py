"""Cloth Tekken 7 simulates -> swinging chains of extra bones, like Lars Alexandersson's coat tails.

Tekken 7 simulates the cloth of a costume part with APEX (tekken7/apex.py: Claudio's and Katarina's coats, Leroy's
jacket, Master Raven's ribbons, Shaheen's robe and headscarf); its skinned copy, all the port drew, stays rigid on the
body. TTT2 has no cloth simulation for fighters: Lars's coat tails (lar_upb_1p_mantle) are nine chains of six extra
bones `cha:OPT110_..` hanging from MUNE2_jnt, each link along the bone's local +X (down), local Y facing away from
the body, Z = X x Y; their spring entries (flag 0x60: angle limits) and the coat's capsules round his shins and thighs
are in the part's spring file, with which bones touch which capsule and links between neighbouring chains (mop
layout below). So for each clothing asset whose vertices may move at least FREE_MIN:
* the physical mesh's vertices with max distance 0 are pinned, and so are patches of others that only wobble (a coat's
  sleeves: _swinging); the others hang from them: geodesic distance g from
  the pinned ones (along the mesh's edges) and the pinned vertex each hangs from;
* chains start along the line the cloth hangs from, SPACING apart (each free vertex belongs to the chain whose root
  is nearest the vertex it hangs from); a chain's bones sit LINK apart in g, each at the mean of its vertices there;
  chains whose vertices touch are neighbours;
* chains tilted more than FLOWING from straight down, root to tip (cloth modelled flowing: Master Raven's ribbons,
  Shaheen's headscarf, Claudio's arm band) hang HANG from straight down, kept MARGIN outside the body; the vertices
  follow (chains.drape); cloth modelled hanging (coats flaring out) keeps its shape, and so do a coat's sleeves
  ('sleeves': the arm joints, by TTT2 name, whose chains are modelled along the arm: Katarina's forearms; hung
  straight down in the T-pose they stood out sideways from her lowered arms);
* the drawn vertices are skinned like Lars's coat: two neighbouring chains by distance, the two bones of the nearest
  link along them; over BLEND below the pinned line they keep some of their own weights. Where Tekken 7 draws another
  mesh than it simulates (mesh.drawn: Noctis's jacket, seven thousand vertices on a sheet of 624), the sheet's vertices
  are skinned so and each drawn one takes theirs by its place on the sheet (mesh.MAPPING), as Tekken 7 moves it: by its
  own nearest one instead, neighbours 50 mm apart on the sheet would tear the finer mesh into steps;
* posed in the fighter's standing pose, links reaching into a thigh or shin turn outward till they hang
  SETTLE_MARGIN outside it (settle: a round starts with the cloth at rest); the vertices follow;
* the bones join the skeleton as `cha:OPT<n>_cloth<c>_<chain>_<link>` from OPT_FIRST (the first one's parent: the
  TTT2 bone the cloth's own weights near it go to) and the spring file gets an entry per bone (Lars's coat entry for
  the same link, the length its own, swinging out up to OUTWARD, close on the legs OUTWARD_TOP and OUTWARD_BELOW; in
  no further than its rest if settle draped it), capsules fitted to the fighter's hips, thighs, shins, belly and
  chest (BODY: the body's vertices nearest each piece, the ellipsoid their extents along the bone's axes span,
  CAPSULE_MARGIN round, LEG_MARGIN round the hips and legs), each as thick as reaches the nearest of its cloth bones
  at rest (TOUCH),
  one more at each knee (knees), for cloth close on the legs (close) at each buttock too (seats) and a leg's once
  more for what hangs before it and behind it, its middle on the far side (beyond), pairs (every bone below the
  chest with the hips and legs, kicks reach anywhere, a chain's top one but with the shins, and with the belly or
  chest when near; none for chains hung from an arm), and links between neighbouring chains (Lars's values).
What hangs from the hips (coats, jackets, skirts) the port itself moves, as one sheet that falls by its weight and lies on
the legs (coat.py: the title's springs can not do both). Its entries stay in the file; settle leaves it as modelled.
Tekken 8's cloth (tekken8/cloth.py: what its Catwalk Cloth lets swing, from the particles' max distances: Reina's
jacket below her chest, its cords, Azucena's sleeves' fringes) comes in as such cloths too, strands with their own
link length, shortest chain, how they hang and, hung from an arm, their own spring entries ('spring'), all hung from
body joints ('body_parent'); what of a Tekken 8 fighter's hair swings ('hair': Miary Zo's braids and back hair) has
its own spring entries too and touches no capsule: the capsules are fitted to the cloth alone (hair resting on the
back and chest would scale the chest's to twice the body's). A wide piece Tekken 8 skins to a thigh hangs from that
thigh ('leg_parent': its solver moves the cloth from where the skin puts it, and a fighter's stance turns the thigh off
the hips), its own weights kept over LEG_BLEND; cloth hung from a leg moves with it, so no capsule grows to reach it
('leg_moves', springs()).

The spring file (big-endian), as the game's files have it (1572 of its 1607 spring files read this way to the byte):
    f32 5.0, 28 zero bytes | u32 entry count, 12 zero bytes | entries of 0x60 bytes: u32 OPT number, 11 f32
    (Lars's coat: 30, 10, 70, length to the next bone in mm, angle limits about local Y +/-, about local Z (toward
    +Y = away from the body / toward -Y), 1, 1, 0.05), u32 flags at 0x30, u32 pair count at 0x34, u32 link count at
    0x38, .. | u32 capsule count, 12 zero bytes | capsules of 0x50 bytes: u32 1 (an ellipsoid), u32 bone index, f32
    0, 0, rotation x y z, 0, offset x y z (mm in the bone's frame), 0, sizes along x y z (half axes, mm), 5 x 0 | the
    entries' pairs in entry order, 16 bytes each: u32 OPT number, u32 capsule index, 8 zero bytes | the entries'
    links in entry order, 52 bytes each: u32 OPT number, u32 the other chain's OPT number, f32 0.8, f32 50/80/150,
    36 zero bytes.

Written for this project from the files themselves (no third-party code).
"""
import heapq
import re
import struct

import numpy as np

from ..tekken7 import apex
from ..tekken7.uasset import load
from ..ttt2 import animation, archive, bone
from . import chains as hanging, skeleton

OPT_FIRST = 400                 # the first cloth bone's number (hair chains 300.., the tiger 600.., weapons 800..)
OPT_END = 600
FREE_MIN = 25.0                 # cm: a cloth moving less than this only wobbles (trousers, sleeves): left skinned
PINNED = 0.5                    # cm: a vertex allowed to move no further than this is pinned to the body
SPACING = 120.0                 # mm: chains start 1/2..1 of this apart (Lars's coat: 60..140)
LINK = 150.0                    # mm between a chain's bones (Lars's: 180..270; the cloth between two bones goes
                                # through what it meets: closer bones clip less)
FLOWING = np.radians(30.0)      # a chain tilted more than this from straight down was modelled flowing: it hangs
HANG = np.radians(5.0)          # ... this far from straight down
REACH = 150.0                   # mm: shorter chains are left out (sleeve ends)
MARGIN = 15.0                   # mm the draped chains keep outside the body
BLEND = 40.0                    # mm below the pinned line over which the cloth's own skin weights give way
LOOSE = 10.0                    # cm: .. and, of Tekken 7's cloth, as far as it may leave where its skin puts it (its max
                                # distance): under a belt that is little, and there the thighs bend it (Shaheen's tunic: 7
                                # to 20 mm 40 to 80 mm below, its skin half the thighs'). All on the chains from 40 mm on,
                                # rigid on the hips, his trousers came through it from the belt down
LYING = 30.0                    # mm: cloth this near cloth that stays skinned lies on it and moves with it (_lying),
LYING_OFF = 160.0               # from this far on it hangs on its chains,
LYING_WHOLE = 0.6               # a chain's cloth lying there over this share of its length goes with it to its tip,
LYING_MOVES = 3.0               # (cm: only cloth moving no further is lain on: Eliza's skirt may move 2),
LYING_LEG, LYING_LEGS = 0.7, 0.3    # (_trousers: a vertex's weights on one leg, the share of such vertices),
LYING_NEAR = 10.0               # its weights there those of what lies at most this much further than the nearest,
LYING_EVEN = 90.0               # evened along the piece over this much (_evened), and
LYING_UP = 30.0                 # held off it by this much, both from the waist's ..
LYING_RISE = 100.0              # .. nothing over this far down
FACE = 8.0                      # mm: a lining this near the face over it hangs from where that does (_with_the_face)
FASTENED = 10.0                 # mm: a small piece no further than this from a cloth is fastened on it (_fastened) ..
FASTENED_SIZE = 80.0            # .. and no larger than this
BACK_NEAR = 40.0                # mm: what is no further under a cloth than this is held back from it (_held_back) ..
BACK_ALONG = (60.0, 200.0, 280.0)    # .. whole between these far below the pinned line, no more from the last on,
BACK_EDGE = (10.0, 50.0)        # .. and from this far on inside the cloth's open edges
UPON = 60.0                     # mm: swinging cloth in the middle no farther than this from other swinging cloth of the
UPON_OUTSIDE = 0.9              # fighter, this share of what is near it outside it, lies on that one (_upon) ..
UPON_UP = 8.0                   # .. and is held off it by this much, evenly
UPON_EVEN = 40.0                # over about as much (_down_onto)
UPON_HANG = np.radians(15.0)    # .. and hung this far from straight down, if it was modelled flowing (_turned_down)
ACROSS_WAIST = 0.3              # rig: cloth pinned above the waist with this share of it skinned below hangs from the hips
HIPS_UP, HIPS_WIDE, HIPS_DOWN = 120.0, 200.0, 400.0     # mm: a coat past the hips (_past_hips): it hangs from them from
                                # this far above them on; at least so wide there, reaching so far below (Katarina's
                                # 550; Shaheen's mantle 310: a cape, it hangs from the shoulders)
CROSSED = 0.1                   # rig: a vertex skinned to one arm or leg with at most this share of its weights on
                                # another goes on no chain hung from that other one
LEG_HANG = 0.5                  # rig 'leg_parent': a chain whose vertices' own skin weights give at least this share
                                # to one leg hangs from that leg (Tekken 8 skins Miary Zo's sarong below her hip to her
                                # left thigh alone, her hip's tassels 0.9 to her right one: hung from the hips, her
                                # stance turned the thighs into the cloth's rest, it fell between and behind the legs)
LEG_BLEND = 150.0               # mm below the pinned line over which such a chain's cloth keeps some of its own skin
                                # weights (BLEND's for the rest): they go from the hips to the thigh over its first
                                # link, and the chain's root rides the thigh: on BLEND's 40 mm the waist's edges stretched
                                # by 70 mm in her stance
MAX_BONES = 100                 # cloth bones of a fighter
SKELETON = 249                  # bones of a fighter's skeleton at most: the most a skeleton of the game's own has
NAME = 'cloth%d_%d_%d'          # the bones' names: (cloth, chain, link)
_NAMED = re.compile(r'cha:OPT(\d+)_cloth(\d+)_(\d+)_(\d+)$')

# Lars's coat tails' spring file: his `mop` pack (lar_upb_1p_mantle, pi 8); the chain at his back's centre is the
# entry template (OPT 110 its top bone .. 115)
TEMPLATE = (0x66C4E6AD, 8)
TEMPLATE_FIRST = 110
TEMPLATE_LINKS = 6
RELATION_STIFFNESS = 0.8
RELATION_VALUES = (50.0, 80.0, 150.0)       # by link: the top, the next, the rest
LIMBS = ('SAKOTSU', 'KENKO', 'KATA', 'HIJI', 'UDE', 'TE_', 'slide_')   # chains hung from an arm touch no capsule
# the body's capsules (ellipsoids) the cloth keeps out of, fitted to the fighter's own body: a bone, the joints its
# piece of the body reaches to and how far from it its vertices may be (mm: what hangs further from a leg, a coat's
# front edge, is not the leg); the body's vertices go to the nearest piece, OTHER pieces only take theirs away
BODY = [('KOSHI_jnt', ('MOMO_R_jnt', 'MOMO_L_jnt'), 250.0), ('MOMO_R_jnt', ('HIZA_R_jnt',), 150.0),
        ('MOMO_L_jnt', ('HIZA_L_jnt',), 150.0), ('HIZA_R_jnt', ('ASHI_R_jnt',), 130.0),
        ('HIZA_L_jnt', ('ASHI_L_jnt',), 130.0), ('MUNE1_jnt', ('MUNE2_jnt',), 250.0),
        ('MUNE2_jnt', ('KUBI_jnt',), 250.0)]
LEGS = 5                        # the first BODY pieces: hips, thighs, shins (kicks take them anywhere near the cloth)
LIMB = (1, 2, 3, 4)             # pieces along a limb: as long as it, as thick as its middle (LIMB_MIDDLE of its length)
LIMB_MIDDLE = (0.2, 0.9)
OTHER = [(a % s, b % s) for s in 'RL' for a, b in (('SAKOTSU_%s_jnt', 'KATA_%s_jnt'), ('KATA_%s_jnt', 'UDE_%s_jnt'),
                                                    ('UDE_%s_jnt', 'TE_%s_jnt'), ('ASHI_%s_jnt', 'TSUMASAKI_%s_jnt'))]
OTHER += [('KUBI_jnt', 'ATAMA_jnt')]
FIT = 90.0                      # the percentile of a piece's vertices along each of its bone's axes (both ways) ..
FIT_SHARE = 0.95                # .. a round piece's surface reaches this share of its radius at
CAPSULE_MARGIN = 20.0           # mm added round them (Miharu's skirt: her thighs' ~90 mm radius, capsules 110) ..
LEG_MARGIN = 30.0               # .. round the hips and legs (then scaled to touch the cloth: TOUCH below): the cloth
                                # between two bones touches nothing, and legs reach it before its bones
LEG_FULL = 98.0                 # .. and the percentile a leg's capsule never gets thinner than, with CAPSULE_MARGIN:
                                # the flaps of Noctis's pockets stand out beyond the 90th, and came through his jacket
KNEE = (1.5, 1.15, 4 / 3)       # knees(): their sizes along the shin, forward and across, by the thigh's thickness
KNEE_EVEN = 1.1                 # .. or the other's, at most this much of its own
THIGH_OVER = 1.12               # the thighs, then, by this over touching the cloth: straight between bones 18 cm apart
                                # and chains 13 cm apart it cuts 1..2 cm into a round thigh (Leroy's, in his stance);
                                # not for short cloth alone: pushed out in spikes round it Josie's skirt let more skin
                                # through (mm2 in nine poses 13400, without 11000; Akuma's jacket 67500, 66700)
SEAT = (150.0, 60.0, 100.0)     # seats(): mm of the body below, above and beside a hip joint that are its buttock ..
SEAT_SIZE = 130.0               # .. its ellipsoid's size down and across; back, what of the body stands there ..
SEAT_MARGIN = 10.0              # .. and this ..
SEAT_ROOM = 75.0                # .. and what the cloth lies nearer than this to the body: straight between its bones it
                                # comes in over a round buttock (Noctis's jacket, 55 mm off him: a patch of his trousers
                                # 7 x 5 cm through its back in a high kick; with 10 mm more it stood up in a low one)
CLOSE = 102.0                   # mm from the body's skin, the middle one of its joints CLOSE_BELOW and more below the
CLOSE_BELOW = 100.0             # hips: cloth that near may have a leg come through it (Leroy 94, Kunimitsu 84, Lidia
                                # 81, Shaheen 60, Noctis 55); wider (Clive 110, Katarina 117, Claudio 143, Eliza 155)
                                # it has room, and what follows blew Claudio's coat up in a crouch: a ball behind him,
                                # an arch before his chest
STRIP = 15.0                    # mm: a leg's capsule for a close piece's lone chain is thicker by this: a belt's end
                                # lies on other cloth, not on the leg (Geese's, 25 % of them in his hakama in his
                                # stance: 1)
SHORT = 0.4                     # of the thigh's length below its joint: cloth that ends above it is no coat round the
                                # legs: none of what follows, nor (above SKIRT) top_touches (short())
SKIRT = 0.3                     # .. and cloth that ends below this is a skirt, which lies on the thighs
ACROSS_LEG = 1.0                # beyond(): the middle this many of its thickness further off the cloth
BESIDE = 30.0                   # mm: a chain at rest no further before or behind the knees than this hangs beside them
TRUNK_REACH = 2.5               # bones within this many of a trunk capsule's own sizes touch it
# The game tests one point of a bone, its END (its joint and its length along it: the chain's next joint), against each
# capsule its entry pairs it with; a point inside goes onto the surface, along the line from the capsule's centre, and
# then the bone's limits hold (sub_03901594; Lars's narrow ones held Master Raven's ribbons inside a 300 mm sphere).
# The cloth between two joints touches nothing. Lars's coat rests on his 200..300 mm leg capsules: always touching,
# pushed as soon as a leg moves. So each capsule's thickness is scaled till its surface reaches the nearest cloth bone
# it touches at rest (TOUCH: 1 = on it), within SHRINK..GROW of the body's own
TOUCH = 1.0
SHRINK = 0.8
GROW = 3.0
# A round starts with the cloth bones at rest on their parents, the fighter standing: cloth hanging straight down
# where a thigh comes forward (Leroy's jacket) starts inside its capsule and stays there. So the chains are posed in
# the fighter's standing pose (its standing move's first frame) and each link reaching into a thigh or shin capsule
# turns outward (SETTLE_STEP at a time, up to SETTLE_MAX) till it hangs SETTLE_MARGIN outside the leg capsules (as
# fitted, before TOUCH), at its points SETTLE_ALONG it (the cloth between two bones is straight); their rest is that.
# (A cushion beyond the capsules floated Claudio's coat off him: the user disliked it.)
SETTLE_MARGIN = 0.0
SETTLE_ALONG = (1 / 3, 2 / 3, 1.0)
SETTLE_STEP = np.radians(2.0)
SETTLE_MAX = np.radians(90.0)
# how far a chain touching capsules may swing out (about local Z, toward +Y: away from the body; rad): Lars's coat's
# top links swing out 0.2..0.3, too little for a leg to push the cloth off it (Feng Wei's jacket: up to 1.6); its
# other limits stay. The top link as far as a thigh comes up in a crouch or a kick (at 1.2 Leroy's went through his
# coat there: the link stopped in the thigh and the ones below folded up out of it, a wing before his chest), those
# below only a little further than the one above. Chains hung from an arm keep Lars's
OUTWARD_TOP = 2.2
OUTWARD_BELOW = 0.25
OUTWARD = 1.2                   # .. every link of cloth not close on the legs (CLOSE) or hung from one, and of hair
# chains draped off a leg (settle) swing no further in than their rest: Lars's limits let cloth sag in (0.04..0.9 rad),
# Leroy's front panel back into his thigh standing still, and with the links from the third on free to, his hem was
# drawn in under his hips and the coat stood out like an egg. Like Feng Wei's jacket (0), for these chains only
DRAPED_INWARD = 0.0             # .. and a coat past the hips (_past_hips) from its waist to the hip joints: it lies on
                                # the belt there, and Lars's 0.04 and 0.2 rad let Katarina's cartridges through its back

MOP_COUNT, MOP_ENTRIES, MOP_ENTRY, MOP_CAPSULE, MOP_PAIR, MOP_LINK = 0x20, 0x30, 0x60, 0x50, 16, 52


SHEET_TIPS = 0.6                # a flowing sheet (_sheet): what hangs further than this share of its reach is its end,
SHEET_STRIP = 220.0             # cut into strips with ends about this far apart (mm),
SHEET_LINK = 170.0              # their links this long (mm),
SHEET_WIDE = 0.7                # hung with this share of their way sideways,
SHEET_NEAR = 45.0               # behind what lies within this many mm of them up, down and sideways,
SHEET_STIFF = 4.0               # what may move no further (cm) stays skinned (the hood round his face: 3 to 4.7; with 0.3
                                # of its weights on the strips it dented when he bent his head, his hair came through),
SHEET_MARGIN = 35.0             # by this much (mm: the cloth between two strips is straight, his mantle's back is round)


def _points(v):
    """Tekken 7 centimetres (x, y, z), Z up -> TTT2 millimetres (x, z, y)."""
    return np.stack([v[:, 0], v[:, 2], v[:, 1]], 1) * 10.0


def find(paks, k, parts, log=print):
    """The cloth of the costume's parts Tekken 7 simulates and that hangs: [{'part', 'asset' (apex.Asset),
    'vertices' (the drawn vertices in k's streams), 'moves' (_swinging), 'over' (the drawn vertices of the costume's
    cloth that only wobbles, trousers left out: _lying), 'mapped' (for those of a mesh finer than the simulation's:
    (which of 'vertices', their triangle's vertices in the asset, their shares of them: 0 where it is not simulated))}].
    parts: [(tag, path)] as load_tekken7_model had them."""
    out, skinned = [], []
    for tag, path in parts:
        sk = k['parts'].get(tag)
        if sk is None:
            continue
        sections = sk['mesh'].lods[0].sections
        if not any(s.cloth_mapping for s in sections):
            continue
        assets = apex.assets(load(paks, path).data)
        by_asset = {}
        for i in sk['mesh'].drawn():
            s = sections[i]
            copy = s if s.cloth_mapping else sections[s.cloth_section] if s.disabled and s.cloth_section >= 0 else None
            if copy is not None and 0 <= copy.cloth_asset < len(assets):
                by_asset.setdefault(copy.cloth_asset, []).append(s)
        for a, drawn in sorted(by_asset.items()):
            asset = assets[a]
            free = float(asset.max_distance.max())
            ranges = [np.arange(s.num_vertices) + s.base_vertex + sk['first'] for s in drawn]
            if free < FREE_MIN:
                log('  %s cloth %d: moves up to %.0f cm, left skinned' % (tag, a, free))
                skinned += [v for v in ranges if free <= LYING_MOVES and not _trousers(k, v)]
                continue
            found = dict(part=tag, asset=asset, name='%s cloth %d' % (tag, a), moves=FREE_MIN,
                         vertices=np.concatenate(ranges))
            at, mapped = 0, []
            for s in drawn:
                if s.cloth_mapping:
                    mapped.append((at + np.arange(s.num_vertices), *_on_triangles(s.mapping)))
                at += s.num_vertices
            if mapped:
                found['mapped'] = tuple(np.concatenate(x) for x in zip(*mapped))
            out.append(found)
    for c in out if skinned else ():
        c['over'] = np.concatenate(skinned)
    return out


def _on_triangles(mapping):
    """A cloth copy's vertices on the simulated mesh (mesh.MAPPING): their triangle's vertices (n, 3) and their shares
    of them (n, 3), summing to 1 (one beyond the triangle's edge, a fringe's end, has negative ones there: 0) or all 0
    where Tekken 7 does not simulate it."""
    triangle = mapping['triangle'].astype(np.int64)
    shares = np.clip(mapping['at'][:, :3].astype(np.float64), 0, None)
    shares /= np.maximum(shares.sum(1, keepdims=True), 1e-9)
    free = triangle[:, 3] != 0xFFFF
    return np.where(free[:, None], triangle[:, :3], 0), shares * free[:, None]


def _edges(triangles, n):
    e = np.concatenate([triangles[:, [0, 1]], triangles[:, [1, 2]], triangles[:, [2, 0]]])
    e = np.unique(np.sort(e, 1), axis=0)
    adjacency = [[] for _ in range(n)]
    for a, b in e:
        adjacency[a].append(b)
        adjacency[b].append(a)
    return e, adjacency


def _hang(points, pinned, adjacency):
    """Geodesic distance from the pinned vertices along the mesh, and the pinned vertex each vertex hangs from."""
    g = np.full(len(points), np.inf)
    source = np.full(len(points), -1, np.int64)
    heap = []
    for v in np.nonzero(pinned)[0]:
        g[v], source[v] = 0.0, v
        heap.append((0.0, int(v)))
    heapq.heapify(heap)
    while heap:
        d, v = heapq.heappop(heap)
        if d > g[v]:
            continue
        for u in adjacency[v]:
            nd = d + float(np.linalg.norm(points[u] - points[v]))
            if nd < g[u]:
                g[u], source[u] = nd, source[v]
                heapq.heappush(heap, (nd, int(u)))
    return g, source


def _patches(free, adjacency):
    """The free vertices in patches: joined by edges through free vertices -> [their indices]."""
    out, seen = [], ~free
    for v in np.nonzero(free)[0]:
        if seen[v]:
            continue
        seen[v] = True
        patch, todo = [v], [v]
        while todo:
            for u in adjacency[todo.pop()]:
                if not seen[u]:
                    seen[u] = True
                    patch.append(u)
                    todo.append(u)
        out.append(np.array(patch))
    return out


def _swinging(free, moves, adjacency, least):
    """The free vertices of a cloth whose patch of it (_patches) has one that may move at least `least` (moves: each
    vertex's max distance; the least a whole cloth must move to hang, FREE_MIN). One asset holds a coat's hanging sides
    and its sleeves, which only wobble: 20 and 50 mm of Katarina's (her sides 1514), 20 of Claudio's, 8 and 28 of
    Shaheen's. Chains made of a sleeve hung beside the arm as flat slabs, the arm bare in the gap."""
    out = np.zeros(len(free), bool)
    for patch in _patches(free, adjacency):
        out[patch] = moves[patch].max() >= least
    return out


def _sheet(sim, g, source, free, adjacency):
    """A sheet modelled flowing in the wind and fanning out from where it hangs (Shaheen's scarf: 992 mm wide from 240,
    41 degrees off straight down; of the 17 fighters' cloth the only one): (which of its strips each free vertex is in
    (n,), -1 for others; how many; the horizontal direction it flows in). None for other cloth. A chain takes the cloth
    by where it hangs from, and here the wings and the middle hang from the same 100 mm: one chain ran between them, and
    each hung straight down for itself the sheet folded up, a slab through the body."""
    if len(_patches(free, adjacency)) != 1:
        return None
    members = np.nonzero(free)[0]
    far = members[g[members] > SHEET_TIPS * g[members].max()]
    way = (sim[far] - sim[source[far]]).mean(0)
    wide, root = np.ptp(sim[far], axis=0).max(), np.ptp(sim[source[members]], axis=0).max()
    if np.arccos(np.clip(-way[1] / max(np.linalg.norm(way), 1e-9), -1, 1)) <= FLOWING or wide < max(3 * root, 500.0):
        return None
    tips = far[_spread(sim[far], SHEET_STRIP)]

    def direction(v):
        d = sim[v] - sim[source[far]].mean(0)
        return d / np.maximum(np.linalg.norm(d, axis=1, keepdims=True), 1e-9)
    strip = np.full(len(sim), -1)
    strip[members] = (direction(members) @ direction(tips).T).argmax(1)
    way[1] = 0.0
    return strip, len(tips), way / np.linalg.norm(way)


def _spread(points, spacing):
    """Indices of points at least about `spacing` apart covering them all (farthest point sampling)."""
    if not len(points):
        return []
    chosen = [int(np.lexsort(points.T[::-1])[0])]
    d = np.linalg.norm(points - points[chosen[0]], axis=1)
    while d.max() > spacing:
        chosen.append(int(d.argmax()))
        d = np.minimum(d, np.linalg.norm(points - points[chosen[-1]], axis=1))
    return chosen


def _nearest(a, b, chunk=2048):
    """For each point of a, the index of the nearest point of b and the distance."""
    index = np.empty(len(a), np.int64)
    dist = np.empty(len(a))
    for s in range(0, len(a), chunk):
        d = ((a[s:s + chunk, None, :] - b[None, :, :]) ** 2).sum(-1)
        index[s:s + chunk] = d.argmin(1)
        dist[s:s + chunk] = np.sqrt(d[np.arange(len(index[s:s + chunk])), index[s:s + chunk]])
    return index, dist


def _on_polyline(p, nodes):
    """Distance from points p to the polyline through nodes, and per point the segment and the place along it."""
    if len(nodes) == 1:
        return np.linalg.norm(p - nodes[0], axis=1), np.zeros(len(p), np.int64), np.zeros(len(p))
    best = np.full(len(p), np.inf)
    seg = np.zeros(len(p), np.int64)
    at = np.zeros(len(p))
    for i in range(len(nodes) - 1):
        a, ab = nodes[i], nodes[i + 1] - nodes[i]
        t = np.clip(((p - a) @ ab) / max(float(ab @ ab), 1e-9), 0, 1)
        d = np.linalg.norm(p - (a + t[:, None] * ab), axis=1)
        better = d < best
        best[better], seg[better], at[better] = d[better], i, t[better]
    return best, seg, at


def _anatomical(k, b):
    """The nearest of bone b and its ancestors that is a body joint (not a cloth or physics bone)."""
    names, parents = k['bones']['names'], k['bones']['parents']
    while b >= 0 and skeleton.t7_weight_target(names[b], None) is None:
        b = parents[b]
    return b


def _body(k, b):
    """The nearest of bone b and its ancestors that is no swinging bone (one TTT2 gives a spring: a bust)."""
    names, parents = k['bones']['names'], k['bones']['parents']
    while parents[b] >= 0 and (skeleton.t7_weight_target(names[b], None) or '').startswith('OPT'):
        b = parents[b]
    return b


LIMB_JOINTS = re.compile(r'^(MOMO|HIZA|SUNE|ASHI|TSUMASAKI|HIP_|slide_fukura|SAKOTSU|KENKO|KATA|UDE|TE_|slide_|'
                        r'OYA|HITO|NAKA|KUSU|KO_)')      # (TTT2's names of the legs' and arms' joints)


def _limb(k, b):
    """The arm or leg bone b is on: ('arm' or 'leg', its side) of the nearest of it and its ancestors that is a
    limb's joint (LIMB_JOINTS, by its TTT2 name), or None on the trunk and head."""
    names, parents = k['bones']['names'], k['bones']['parents']
    while b >= 0:
        target = skeleton.t7_weight_target(names[b], None) or ''
        side = re.search(r'_([LR])(_|$)', target) or re.search(r'_([lr])$', target)
        if LIMB_JOINTS.match(target) and side:
            arm = not re.match(r'(MOMO|HIZA|SUNE|ASHI|TSUMASAKI|HIP_|slide_fukura)', target)
            return ('arm' if arm else 'leg', side.group(1).upper())
        b = parents[b]
    return None


def _leg(k, vertices, joints, weights, limbs):
    """The leg bone a chain's vertices (their own skin weights: joints, weights) hang from when at least LEG_HANG of
    their weights goes to one leg (_limb; limbs: its cache): that leg's bone with the most of them (_body: not one the
    game swings); None when no leg holds them so."""
    n = len(k['bones']['names'])
    if not len(vertices):
        return None
    j = joints[vertices]
    w = weights[vertices] / np.maximum(weights[vertices].sum(1, keepdims=True), 1e-12)
    w = np.where(j < n, w, 0.0)
    for b in np.unique(j[j < n]):
        if b not in limbs:
            limbs[b] = _limb(k, int(b))
    for side in 'LR':
        on = np.array([[b < n and limbs[b] == ('leg', side) for b in row] for row in j])
        if (w * on).sum() >= LEG_HANG * len(vertices):
            most = np.bincount(j[on], w[on], minlength=n)
            return _body(k, int(most.argmax()))
    return None


def _trousers(k, vertices):
    """Whether cloth is trousers: LYING_LEGS of its vertices with LYING_LEG of their weights on one leg. What hangs over
    those swings, kept off the legs by the capsules; a skirt stands off the legs, and no capsule knows it."""
    s = k['prims'][0]
    j, w = s['joints'][vertices], s['weights'][vertices]
    limbs = {b: _limb(k, int(b)) for b in np.unique(j)}
    one = np.max([(w * np.array([[limbs[b] == ('leg', side) for b in row] for row in j])).sum(1) for side in 'LR'], 0)
    return float((one >= LYING_LEG * w.sum(1)).mean()) >= LYING_LEGS


def _past_hips(sim, line, loose, adjacency, hip):
    """Whether a cloth (loose: its vertices that swing) hung from well above the hips (line: the vertices it hangs from;
    hip: the hips' joint's height) is a coat reaching past them: a patch of it wider than HIPS_WIDE there. Tekken 7
    skins Katarina's to her chest down to the knee and leaves it to collide; its chains hung from her shoulders,
    touching no capsule, and in her stance her hips and thighs went through it. (Master Raven's ribbons are narrow.)"""
    if sim[line, 1].mean() < hip + 2 * HIPS_UP:
        return False
    for patch in _patches(loose, adjacency):
        p = sim[patch]
        there = p[np.abs(p[:, 1] - hip) < HIPS_UP / 2]
        if p[:, 1].min() < hip - HIPS_DOWN and len(there) and np.ptp(there, axis=0)[[0, 2]].max() > HIPS_WIDE:
            return True
    return False


def _without_tongues(above, adjacency):
    """The points of a sheet above the waist (rig: skinned to the chest by half and more) without those that stick out
    below it, a third of their neighbours above at most. On Noctis's left side one point of the row below the line his
    jacket hangs from had 0.5 and more (one of its six neighbours above): 50 mm nearer than the line, it had all the
    cloth from the front's edge to the seat hang from it, one chain for half the jacket, and the two beside it ended
    after 125 and 163 mm: in a high kick the thigh he stands on came through the tail between that chain and the
    vent's."""
    out = above.copy()
    for i in np.nonzero(above)[0]:
        out[i] = 3 * sum(above[j] for j in adjacency[i]) > len(adjacency[i])
    return out


def _lying(pos, joints, weights, vertices, over):
    """How a hanging cloth's vertices lie on cloth that stays skinned (over): (for each, 1 where it is within LYING mm
    of it, 0 from LYING_OFF on; its weights there: {bone: weight}, the mean of the vertices of over about as near as the
    nearest). Eliza's coat lies 4 to 32 mm over her skirt down to its hem: the skirt went with her thighs, the coat's
    tails on their chains with her hips, and the skirt came through them."""
    near, dist = _nearest(pos[vertices], pos[over])
    out = []
    for i, v in enumerate(vertices):
        acc = {}
        d = np.linalg.norm(pos[over] - pos[v], axis=1)
        by = np.nonzero(d <= dist[i] + LYING_NEAR)[0]
        for u, q in zip(over[by], 1.0 / (d[by] + 1.0)):
            for j, w in zip(joints[u], weights[u]):
                if w > 0:
                    acc[int(j)] = acc.get(int(j), 0.0) + float(w * q)
        total = sum(acc.values())
        out.append({j: w / total for j, w in acc.items()})
    return np.clip((LYING_OFF - dist) / (LYING_OFF - LYING), 0, 1), out


def _evened(pos, vertices, piece, below, hang):
    """The weights a cloth's vertices take from what they lie on (below: _lying) evened over LYING_EVEN mm of the same
    piece (piece: its number, -1 for none), from nothing at the pinned line (hang: mm below it). A skirt's weights jump
    from pleat to pleat between a thigh and the hips: Eliza's raised thigh dragged the inner edge of her coat's tail up
    and left it a blunt end, and more of the skirt came through (4.2 % of the tails' area in 14 poses, with this 1)."""
    names = sorted({j for b in below for j in b})
    column = {j: i for i, j in enumerate(names)}
    table = np.zeros((len(vertices), len(names)))
    for i, b in enumerate(below):
        for j, w in b.items():
            table[i, column[j]] = w
    p, out = pos[vertices].astype(np.float64), []
    over = LYING_EVEN * np.clip(np.where(np.isfinite(hang), hang, 0) / LYING_RISE, 0, 1)
    for i in range(len(p)):
        if over[i] <= 0 or piece[i] < 0:
            out.append(below[i])
            continue
        near = np.exp(-(np.linalg.norm(p - p[i], axis=1) / over[i]) ** 2 / 2) * (piece == piece[i])
        row = near @ table / near.sum()
        out.append({names[c]: float(row[c]) for c in np.nonzero(row > 0)[0]})
    return out


def _with_their_tips(chain, hang, adjacency):
    """The chain of each point of a cloth cut into tails (-1: none; hang: mm below the pinned line): that of the cloth
    below it, wherever its own does not go on. A point's first chain is that of the root nearest the line it hangs from,
    and a slit begins below that line: on Eliza's right the outer edge of the long tail was the strip beside it down to
    half its length and went with her skirt as a short tail does, and the inner edge was the other tail's as far down;
    both stood out as corners beside the tail that hung. (Her left tail was all one chain.)"""
    out = chain.copy()
    for i in sorted(np.nonzero((chain >= 0) & np.isfinite(hang))[0], key=lambda i: -hang[i]):
        below = [int(out[j]) for j in adjacency[i] if chain[j] >= 0 and hang[j] > hang[i]]
        if below and out[i] not in below:
            out[i] = max(sorted(set(below)), key=below.count)
    return out


def _with_the_face(pos, vertices, hang):
    """How far below the pinned line a cloth's vertices hang, a lining no further than the face it lies behind (FACE).
    A coat of two layers is pinned by its face alone: the upper edge of Eliza's lining, 4 mm behind the pinned waist,
    may move 7 to 10 mm and hangs from her sides, 81 to 95 mm away along it. Held off her skirt by that much
    (_off_what_it_lies_on) it came 24 to 29 mm forward, out through the coat: a dark ledge over her two lowest
    buttons, a black hole in ray traced light."""
    p, out = pos[vertices].astype(np.float64), np.array(hang)
    for s in range(0, len(p), 1024):
        near = ((p[s:s + 1024, None] - p[None]) ** 2).sum(-1) <= FACE ** 2
        out[s:s + 1024] = np.where(near, hang[None], np.inf).min(1)
    return out


def _off_what_it_lies_on(pos, vertices, over, lying, hang):
    """Moves a cloth's vertices outward from the middle of what they lie on (over, _lying) by LYING_UP, from none at the
    pinned line (hang: mm below it). Tekken 7 keeps the two apart by collision; with the same bones Eliza's skirt still
    came through her coat's front tails wherever a frill turned farther than the coat over it: 24 % of them behind
    it in a crouched step back, 2 % in her stance; with this 4 and 0.4."""
    out = pos[vertices][:, [0, 2]] - pos[over][:, [0, 2]].mean(0)
    out /= np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-9)
    by = LYING_UP * lying * np.clip(np.where(np.isfinite(hang), hang, 0) / LYING_RISE, 0, 1)
    pos[vertices[:, None], [0, 2]] += (out * by[:, None]).astype(pos.dtype)


def _pieces(triangles):
    """The number of the connected piece each of a mesh's triangles is in (triangles: vertex numbers, welded)."""
    parent = {int(v): int(v) for v in np.unique(triangles)}

    def top(v):
        while parent[v] != v:
            parent[v] = parent[parent[v]]
            v = parent[v]
        return v
    for a, b, c in triangles.tolist():
        parent[top(b)] = top(a)
        parent[top(c)] = top(a)
    return np.unique([top(int(v)) for v in triangles[:, 0]], return_inverse=True)[1]


def _fastened(k, cloth_vertices, vertices, part, pos):
    """The small pieces (FASTENED_SIZE) of a costume part drawn by themselves, all of them within FASTENED of a cloth of
    it: (their vertices, the cloth's three vertices round the place nearest to each, those vertices' shares of it).
    cloth_vertices: which of the streams' are any cloth's; pos: where they all were before the cloth was moved."""
    own = np.zeros(len(pos), bool)
    own[vertices] = True
    prims = [p['tris'] for p in k['prims'] if p['part'] == part]
    on = np.concatenate([t[own[t].all(1)] for t in prims])
    loose = np.concatenate([t[~cloth_vertices[t].any(1)] for t in prims])
    empty = np.zeros(0, np.int64), np.zeros((0, 3), np.int64), np.zeros((0, 3))
    if not len(on) or not len(loose):
        return empty
    low, high = pos[on.reshape(-1)].min(0) - FASTENED, pos[on.reshape(-1)].max(0) + FASTENED
    _, weld = np.unique(np.round(pos, 2), axis=0, return_inverse=True)
    piece = _pieces(weld.reshape(-1)[loose])
    out = [[], [], []]
    for number in range(piece.max() + 1):
        v = np.unique(loose[piece == number])
        p = pos[v].astype(np.float64)
        if np.ptp(p, axis=0).max() > FASTENED_SIZE or not ((p >= low) & (p <= high)).all():
            continue
        corner, share, dist = _on_mesh(p, pos[on].astype(np.float64))
        if dist.max() <= FASTENED:
            for kept, new in zip(out, (v, on[corner], share)):
                kept.append(new)
    return tuple(np.concatenate(x) for x in out) if out[0] else empty


def _on_mesh(points, triangles):
    """The nearest place on triangles ((m, 3, 3) corners) to each point: (triangle, its corners' shares, how far)."""
    a, ab, ac = triangles[:, 0], triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0]
    aa, bb, cc = (ab * ab).sum(1), (ab * ac).sum(1), (ac * ac).sum(1)
    det = np.maximum(aa * cc - bb * bb, 1e-9)
    which, shares, dist = np.zeros(len(points), np.int64), np.zeros((len(points), 3)), np.zeros(len(points))
    for i, p in enumerate(points):
        d1, d2 = ((p - a) * ab).sum(1), ((p - a) * ac).sum(1)
        v, w = (cc * d1 - bb * d2) / det, (aa * d2 - bb * d1) / det
        inside = (v >= 0) & (w >= 0) & (v + w <= 1)
        best = None
        t = np.clip(d1 / np.maximum(aa, 1e-9), 0, 1)                     # (else on an edge of it: ab, ac, bc)
        u = np.clip(d2 / np.maximum(cc, 1e-9), 0, 1)
        bc = ac - ab
        r = np.clip(((p - a - ab) * bc).sum(1) / np.maximum((bc * bc).sum(1), 1e-9), 0, 1)
        zero = np.zeros(len(a))
        for sv, sw, ok in ((v, w, inside), (t, zero, True), (zero, u, True), (1 - r, r, True)):
            d = np.where(ok, np.linalg.norm(a + sv[:, None] * ab + sw[:, None] * ac - p, axis=1), np.inf)
            j = int(d.argmin())
            if best is None or d[j] < best[0]:
                best = (d[j], j, (1 - sv[j] - sw[j], sv[j], sw[j]))
        dist[i], which[i], shares[i] = best
    return which, shares, dist


def _carry(pos, joints, weights, was, fastened):
    """Moves what is fastened on a cloth (_fastened) as far as the cloth went there from where it was (was: all the
    vertices) and skins it as the cloth is there. Eliza's two lowest buttons sit on her coat 40 mm below its waist, the
    others on the bodice, one mesh skinned to her hips and spine: the coat came 8 to 10 mm forward off her skirt and hid
    the two (30 of their 36 vertices behind it), and it goes with the skirt when she bends."""
    v, corners, shares = fastened
    went = ((pos[corners] - was[corners]) * shares[:, :, None]).sum(1)
    held = []
    for corner, share in zip(corners, shares):
        acc = {}
        for c, s in zip(corner, share):
            for j, w in zip(joints[c], weights[c]):
                if w > 0 and s > 0:
                    acc[int(j)] = acc.get(int(j), 0.0) + float(w * s)
        held.append(_largest(acc))
    for i, top in zip(v, held):
        total = sum(w for _, w in top)
        joints[i], weights[i] = 0, 0.0
        joints[i, :len(top)] = [j for j, _ in top]
        weights[i, :len(top)] = [w / total for _, w in top]
    pos[v] += went.astype(pos.dtype)


def _held_back(pos, vertices, sim, triangles, hang, back):
    """Holds the vertices (none of a cloth's) that lie under a cloth's sheet (sim, its triangles; hang: how far each
    point of it hangs below the pinned line, infinite above) `back` mm off it, inward: nothing keeps the game's cloth
    out of the clothes under it. A definition's CLOTH_BACK. -> how many moved."""
    triangles = triangles[np.isfinite(hang[triangles]).all(1) & (hang[triangles] > 0).any(1)]
    edges = np.concatenate([triangles[:, [0, 1]], triangles[:, [1, 2]], triangles[:, [2, 0]]])
    edges, count = np.unique(np.sort(edges, 1), axis=0, return_counts=True)
    open_edges = edges[(count == 1) & (hang[edges] > 0).any(1)]
    low, high = sim[triangles].min((0, 1)) - BACK_NEAR, sim[triangles].max((0, 1)) + BACK_NEAR
    v = vertices[((pos[vertices] >= low) & (pos[vertices] <= high)).all(1)]
    if not len(v) or not len(open_edges):
        return 0
    corners, middle = sim[triangles], sim[triangles].reshape(-1, 3).mean(0)
    normal = np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0])
    normal *= np.where((normal * (corners.mean(1) - middle) * (1, 0, 1)).sum(1) < 0, -1, 1)[:, None]
    smooth = np.zeros_like(sim)
    np.add.at(smooth, triangles.reshape(-1), np.repeat(normal, 3, axis=0))
    p = pos[v].astype(np.float64)
    which, share, dist = _on_mesh(p, corners)
    at = (corners[which] * share[:, :, None]).sum(1)
    out = (smooth[triangles[which]] * share[:, :, None]).sum(1)
    out /= np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-9)
    along = (hang[triangles[which]] * share).sum(1)
    inside = _on_mesh(at, sim[open_edges[:, [0, 1, 1]]])[2]
    much = np.interp(along, (0,) + BACK_ALONG, (0, 1, 1, 0)) * np.interp(inside, BACK_EDGE, (0, 1))
    much *= (dist < BACK_NEAR) & (((at - p) * out).sum(1) > -LYING_NEAR)
    pos[v] -= (out * (back * much)[:, None]).astype(pos.dtype)
    return int((much > 0).sum())


def _upon(pos, cloths):
    """{number of a cloth: that of the other swinging cloth it lies on}: UPON, UPON_OUTSIDE. Tekken 7 keeps the two
    apart by collision, which TTT2 has none of between chains: Lidia's belt ends hung straight down while the jacket's
    flap under them stood out over her thighs, and were behind it in her stance, in front of it in her taunt. (rig takes
    the strips no wider than one chain: Akuma's flap, as wide as he is, spans a slit of the one under it and would tear
    there.)"""
    free = []
    for c in cloths:
        near, _ = _nearest(pos[c['vertices']], _points(c['asset'].vertices))
        free.append(c['vertices'][c['asset'].max_distance[near] > PINNED])
    out = {}
    for i, a in enumerate(free):
        for j, b in enumerate(free):
            if i == j or j in out or not len(a) or not len(b):
                continue
            near, dist = _nearest(pos[a], pos[b])
            middle = pos[b][:, [0, 2]].mean(0)
            off = np.linalg.norm(pos[a][:, [0, 2]] - middle, axis=1) - np.linalg.norm(
                pos[b[near]][:, [0, 2]] - middle, axis=1)
            by = dist <= LYING
            if np.median(dist) <= UPON and by.any() and (off[by] > 0).mean() >= UPON_OUTSIDE:
                out[i] = j
    return out


def _turned_down(s, vertices, over, hang, flowing=FLOWING):
    """Turns a strip of cloth (vertices of the streams s: pos, nrm, tan; hang: mm below the line it hangs from) modelled
    flowing (_drape), on what it lies on (over): round the way out of that, until its tip is UPON_HANG from straight
    below its root, over its first LEG_BLEND, so that no edge folds."""
    p = s['pos'][vertices].astype(np.float64)
    root = p[hang <= hang.min() + BLEND / 2].mean(0)
    whole = p[hang >= hang.max() - BLEND / 2].mean(0) - root
    out = p.mean(0) - s['pos'][over].mean(0)
    out[1] = 0.0
    out /= max(np.linalg.norm(out), 1e-9)
    tilt = np.arctan2(whole @ np.array([-out[2], 0.0, out[0]]), -whole[1])
    if abs(tilt) <= flowing:
        return
    for i, v in enumerate(vertices):
        m = _turn(out, (tilt - np.sign(tilt) * UPON_HANG) * min(hang[i] / LEG_BLEND, 1.0))
        s['pos'][v] = root + m @ (p[i] - root)
        for key in ('nrm', 'tan'):
            s[key][v, :3] = m @ s[key][v, :3]


def _down_onto(pos, vertices, over, hang):
    """Moves a piece of cloth in or out until it lies UPON_UP off the outer side of what it lies on (over), the less the
    nearer to the line it hangs from (hang: mm below it): each vertex by the mean of what those within UPON_EVEN or so
    of it need, so that it keeps its thickness and folds. What hangs past the other's hem goes as far as its last
    piece above it."""
    p, o = pos[vertices].astype(np.float64), pos[over].astype(np.float64)
    out = p - o.mean(0)
    out[:, 1] = 0.0
    out /= np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-9)
    by = np.full(len(p), np.nan)
    for i in range(len(p)):
        d = o - p[i]
        along = d @ out[i]
        beside = np.linalg.norm(d - along[:, None] * out[i], axis=1)
        there = along[(beside < UPON_EVEN / 2) & (np.abs(along) < 2 * UPON)]
        if len(there):
            by[i] = there.max() + UPON_UP
    known = np.nonzero(np.isfinite(by))[0]
    if not len(known):
        return
    for i in range(len(p)):
        d = np.linalg.norm(p[known] - p[i], axis=1)
        near = np.exp(-((d - d.min()) / UPON_EVEN) ** 2)
        by_i = float(by[known] @ near / near.sum()) * min(hang[i] / BLEND, 1.0)
        pos[vertices[i]] += (out[i] * by_i).astype(pos.dtype)


def _above_waist(k):
    """Which bones are the trunk above the hips and what it carries (TTT2's MUNE1, MUNE2, the arms, the head)."""
    names, parents = k['bones']['names'], k['bones']['parents']
    out = np.zeros(len(names), bool)
    for i in range(len(names)):
        b = i
        while b >= 0 and not (skeleton.t7_weight_target(names[b], None) or '').startswith('MUNE'):
            b = parents[b]
        out[i] = b >= 0
    return out


def _largest(weights, most=4):
    """The `most` largest of {bone: weight} (as many as a vertex of TTT2 has) -> [(bone, weight)], those under twice the
    next one's faded to nothing at it: cut off as they are, two vertices side by side whose fourth and fifth bones
    change places come apart."""
    top = sorted(weights.items(), key=lambda x: -x[1])
    if len(top) <= most:
        return top
    less = max(top[most][1], 1e-12)
    out = [(b, w * min((w - less) / less, 1.0)) for b, w in top[:most] if w > less]
    return out or top[:most]


def _frame(x, outward):
    x = x / max(np.linalg.norm(x), 1e-9)
    y = outward - x * float(outward @ x)
    if np.linalg.norm(y) < 1e-6:
        y = np.cross(x, [0.0, 0.0, 1.0] if abs(x[2]) < 0.9 else [1.0, 0.0, 0.0])
    y = y / np.linalg.norm(y)
    return np.stack([x, y, np.cross(x, y)], 1)


def _drape(nodes, body, normals, flowing=FLOWING, down=None):
    """Link directions for the chain through nodes if it was modelled flowing (tilted more than `flowing` from
    straight down, root to tip): HANG from straight down toward where it flowed, the bones kept MARGIN outside the
    body (points, outward normals). None for a chain modelled hanging. down: another way to hang (a unit vector:
    along an arm, for a Tekken 8 strand hung from one)."""
    down = np.array([0.0, -1.0, 0.0]) if down is None else np.asarray(down, np.float64)
    whole = nodes[-1] - nodes[0]
    if float(np.arccos(np.clip(whole @ down / max(np.linalg.norm(whole), 1e-9), -1, 1))) <= flowing:
        return None
    side = whole - down * float(whole @ down)
    side = side / np.linalg.norm(side) if np.linalg.norm(side) > 1e-6 else np.array([0.0, 0.0, -1.0])
    hang = down * np.cos(HANG) + side * np.sin(HANG)
    out, dirs = [nodes[0]], []
    for i in range(len(nodes) - 1):
        length = float(np.linalg.norm(nodes[i + 1] - nodes[i]))
        d = hang
        for _ in range(4):                       # (keeping the link's length gives back some of each push)
            p = out[-1] + length * d
            q, _ = _nearest(p[None], body)
            depth = float((p - body[q[0]]) @ normals[q[0]])
            if depth >= MARGIN - 0.5:
                break
            p = p + (MARGIN - depth) * normals[q[0]]
            d = (p - out[-1]) / max(np.linalg.norm(p - out[-1]), 1e-9)
        dirs.append(d)
        out.append(out[-1] + length * d)
    return dirs


def _drape_sheet(nodes, flow, others):
    """Link directions for a chain of a flowing sheet (_sheet; flow: its direction): each link turned down to HANG in
    the plane of down and the flow, what goes sideways kept (SHEET_WIDE of it: it fans out as it was made), the first
    as it was made (it lies over the shoulders: turned down it went up beside his neck as a step), and each other
    bone SHEET_MARGIN behind whatever is there (others: the points of the body and the other cloth), along the flow alone:
    out of the nearest side, as _drape goes, a scarf's front end came out of the chest."""
    side = np.array([-flow[2], 0.0, flow[0]])
    out, dirs = [nodes[0]], []
    for i in range(len(nodes) - 1):
        link = nodes[i + 1] - nodes[i]
        length = float(np.linalg.norm(link))
        fall = np.hypot(link[1], link @ flow)
        tilt = min(np.arctan2(link @ flow, -link[1]), HANG)
        d = np.array([0.0, -fall * np.cos(tilt), 0.0]) + flow * fall * np.sin(tilt) + side * (link @ side) * SHEET_WIDE
        d = (d if i else link) / max(np.linalg.norm(d if i else link), 1e-9)
        for _ in range(4 if i else 0):           # (keeping the link's length gives back some of each push)
            p = out[-1] + length * d
            near = others[(np.abs(others[:, 1] - p[1]) < SHEET_NEAR) & (np.abs((others - p) @ side) < SHEET_NEAR)]
            short = (near @ flow).max() + SHEET_MARGIN - p @ flow if len(near) else 0.0
            if short <= 0.5:
                break
            p = p + short * flow
            d = (p - out[-1]) / max(np.linalg.norm(p - out[-1]), 1e-9)
        dirs.append(d)
        out.append(out[-1] + length * d)
    return dirs


def rig(k, cloths, log=print, spacing=SPACING, link=LINK):
    """Adds the cloth's chains to k: bones `cloth<c>_<chain>_<link>` after its Tekken 7 bones (bind frames in TTT2
    space), the drawn vertices skinned to them, the chains draped. A cloth's own 'link' and 'reach' (mm), 'flowing'
    and 'down' (_drape's; Tekken 8's strands: tekken8/cloth.py) stand for LINK, REACH, FLOWING and straight down
    (`link` scales its link as it scales LINK); its 'body_parent' hangs its chains from body joints only (_body:
    Reina's jacket is skinned to her busts where it starts to swing), its 'leg_parent' a chain from the leg its
    vertices' own weights hold (_leg), its 'spring' goes with its chains (springs()), and 'leg_moves' marks those on a
    leg (chain 'leg': its side; springs()); its 'sleeves' (TTT2 joint names) leaves its chains hung from those joints
    as modelled (no drape).
    A vertex skinned to one arm or leg stays off a chain hung from another (CROSSED).
    -> [{'part', 'bones' (k bone indices), 'neighbours' (chain numbers)}] in chain number order."""
    s0 = k['prims'][0]
    pos, nrm, joints, weights = s0['pos'], s0['nrm'], s0['joints'], s0['weights']
    names, parents = list(k['bones']['names']), list(k['bones']['parents'])
    world = list(k['bones']['world'])
    cloth_vertices = np.zeros(len(pos), bool)
    for c in cloths:
        cloth_vertices[c['vertices']] = True
    main = joints[np.arange(len(pos)), np.argmax(weights, 1)].copy()    # each vertex's own bone (before any chain)
    carried = _above_waist(k)
    hip = next((i for i, x in enumerate(names) if x.split('@')[0] == 'Hip'), 0)
    hips = world[hip][:3, 3]
    trunk = (weights * carried[joints]).sum(1) / np.maximum(weights.sum(1), 1e-9)    # (each vertex's share on them)
    limbs = {}                                       # bone -> _limb
    alike, first_of = {}, {}                         # bone -> the first one going to the same TTT2 bone
    crossed = 0
    used = np.unique(np.concatenate([p['tris'].reshape(-1) for p in k['prims']]))
    body = used[~cloth_vertices[used]]
    body_pos, body_nrm = pos[body], nrm[body]
    out, drapes, sheets = [], [], []
    upon = _upon(pos, cloths) if all(c.get('moves') for c in cloths) else {}
    for ci, c in sorted(enumerate(cloths), key=lambda x: x[0] in upon):      # (what others lie on first)
        a = c['asset']
        shortest = c.get('reach', REACH)
        step = link * c['link'] / LINK if 'link' in c else link
        sim = _points(a.vertices)
        n = len(sim)
        pinned = a.max_distance <= PINNED
        if not pinned.any():
            pinned = a.max_distance <= np.quantile(a.max_distance, 0.05)
        _, adjacency = _edges(a.triangles, n)
        # a jacket pinned on the chest and skinned to the hips from the waist down (Reina's 0.7, Noctis's): its chains
        # start where the hips take it. From the chest they carried it with that, and turned against it the hips came
        # through (her shorts, his shirt).
        above, waist, past, sewn = np.zeros(n, bool), False, False, False
        loose = _swinging(~pinned, a.max_distance, adjacency, c['moves']) if c.get('moves') else ~pinned
        line = [i for i in np.nonzero(pinned)[0] if any(loose[j] for j in adjacency[i])]     # (where it hangs from)
        if len(c['vertices']) and line:
            own = c['vertices'][_nearest(sim, pos[c['vertices']])[0]]        # (each one's drawn vertex)
            above = _without_tongues(trunk[own] >= 0.5, adjacency)
            acc = np.bincount(joints[own[line]].reshape(-1), weights[own[line]].reshape(-1), len(carried))
            waist = carried[acc.argmax()] and (~above[loose]).mean() >= ACROSS_WAIST
            if waist and c.get('moves'):         # (however far down the chest's skin goes: Noctis's hooded coat has it
                above &= sim[:, 1] > hips[1]     # to 160 mm under his legs' joints, and stiff on his back down to there
                                                 # it let his thighs through)
            # a coat's skirt pinned at the waist hangs from the hips, whatever holds the cloth just above: that of
            # Noctis's king's jacket hung from his spine and turned with it, his thighs through its front (not a jacket
            # that ends there: Akuma's)
            sewn = c.get('moves') and not carried[acc.argmax()] and sim[loose, 1].min() < hips[1] - HIPS_DOWN
        if not waist and c.get('moves') and line and _past_hips(sim, line, loose, adjacency, hips[1]):
            above, waist, past = sim[:, 1] > hips[1] + HIPS_UP, True, True
        if waist:
            pinned |= above
        g, source = _hang(sim, pinned, adjacency)
        free = ~pinned & np.isfinite(g)
        if c.get('moves'):
            free = _swinging(free, a.max_distance, adjacency, c['moves'])
        if not free.any():
            continue
        attach = np.unique(source[free])
        roots = attach[_spread(sim[attach], spacing / 2)]
        # chains: each free vertex with the root nearest the vertex it hangs from; short ones left out
        for _ in range(2):
            ri, rd = _nearest(sim[source], sim[roots])
            chain = np.where(free & (rd <= 1.5 * spacing), ri, -1)
            reach = np.array([g[chain == r].max() if (chain == r).any() else 0.0 for r in range(len(roots))])
            keep = reach >= shortest
            if keep.all() or not keep.any():
                break
            roots = roots[keep]
        blends = {}                                  # (a chain's own blend: LEG_BLEND)
        sheet = _sheet(sim, g, source, free, adjacency) if c.get('moves') else None
        if sheet is not None:
            chain, roots, step = sheet[0], range(sheet[1]), step * SHEET_LINK / LINK
            blends = {len(out) + r: SHEET_LINK for r in range(len(roots))}    # (it lies on him over its first link)
        if 'over' in c:
            chain = _with_their_tips(chain, g, adjacency)
        chains = [np.nonzero(chain == r)[0] for r in range(len(roots))]
        # the drawn vertices: where they are on the physical mesh
        drawn = c['vertices']
        near, _ = _nearest(pos[drawn], sim)
        dg = g[near]
        dchain = chain[near]
        skinned = np.arange(len(drawn))              # (the drawn vertices skinned one by one, below)
        if 'mapped' in c:                            # (a finer mesh: each where it is on its triangle)
            which, corners, shares_on = c['mapped']
            dg[which] = (np.where(np.isfinite(g), g, 0.0)[corners] * shares_on).sum(1)
            dchain[which] = np.where(shares_on.any(1), chain[corners[np.arange(len(which)), shares_on.argmax(1)]], -1)
            skinned = np.setdiff1d(skinned, which)
        lying, below, whole, fastened = np.zeros(len(drawn)), (), set(), None
        if 'over' in c:
            was = pos.copy()
            fastened = _fastened(k, cloth_vertices, drawn, c['part'], was)
            dg = _with_the_face(pos, drawn, dg)
            lying, below = _lying(pos, joints, weights, drawn, c['over'])
            piece = np.full(n, -1)
            for number, patch in enumerate(_patches(free, adjacency)):
                piece[patch] = number
            below = _evened(pos, drawn, piece[near], below, dg)
            _off_what_it_lies_on(pos, drawn, c['over'], lying, dg)
            for r in range(len(chains)):         # (a short tail lies there but for its tip: it goes with it whole)
                mine = (dchain == r) & (dg > 0)
                if (mine & (lying > 0.5)).any() and dg[mine & (lying > 0.5)].max() >= LYING_WHOLE * dg[mine].max():
                    whole.add(r)
            for r in whole:
                for i in np.nonzero((dchain == r) & (dg > 0))[0]:
                    top = _largest(below[i])
                    total = sum(w for _, w in top)
                    joints[drawn[i]], weights[drawn[i]] = 0, 0.0
                    joints[drawn[i], :len(top)] = [j for j, _ in top]
                    weights[drawn[i], :len(top)] = [w / total for _, w in top]
            log('  %s: %d of its vertices lie on cloth that stays skinned and move with it, %d chains\' whole' % (
                c['name'], (lying > 0.5).sum(), len(whole)))
        lies = ci in upon and len(chains) <= len(_patches(free, adjacency))                  # (strips: _upon)
        if lies:
            hung = np.nonzero(np.isfinite(dg) & (dg > 0))[0]
            for r in range(len(chains)):
                mine = np.nonzero((dchain == r) & np.isfinite(dg) & (dg > 0))[0]
                if len(mine):
                    _turned_down(s0, drawn[mine], cloths[upon[ci]]['vertices'], dg[mine])
            _down_onto(pos, drawn[hung], cloths[upon[ci]]['vertices'], dg[hung])
            _, below = _lying(pos, joints, weights, drawn, cloths[upon[ci]]['vertices'])
            lying, whole = np.clip(np.where(np.isfinite(dg), dg, 0) / BLEND, 0, 1), set(range(len(chains)))
            log('  %s: lies on %s and moves with it' % (c['name'], cloths[upon[ci]]['name']))
        first = len(out)
        made = []
        for r, members in enumerate(chains):
            reach = float(g[members].max()) if len(members) else 0.0
            if reach < shortest or r in whole:
                made.append(None)
                continue
            levels = list(np.arange(0.0, reach - step / 3, step)[1:]) + [reach]
            nodes = [sim[source[members]].mean(0)]
            loose = [0.0]                            # (cm each may leave where its skin puts it: Tekken 7's own)
            for j, lv in enumerate(levels):
                lo = lv - step / 2 if j + 1 < len(levels) else lv - step / 3
                band = members[(g[members] >= lo) & (g[members] <= lv + step / 2)]
                if not len(band):
                    break
                node = sim[band].mean(0)
                if np.linalg.norm(node - nodes[-1]) < 1e-6:          # (the same band again where the particles
                    continue                                         # are sparse, Azazel's bandage cards: no link)
                nodes.append(node)
                there = lying[(dchain == r) & (dg >= lo) & (dg <= lv + step / 2)]      # (what lies on skin stays with it)
                loose.append(0.0 if len(there) and there.mean() > 0.5 else float(np.median(a.max_distance[band])))
            nodes = np.array(nodes)
            if len(nodes) < 2:
                made.append(None)
                continue
            # the root's parent: the bone the drawn vertices pinned next to it are mostly skinned to
            pin = drawn[(dg <= 0) & (np.linalg.norm(pos[drawn] - nodes[0], axis=1) <= spacing)]
            if not len(pin):
                pin = drawn[np.argsort(np.linalg.norm(pos[drawn] - nodes[0], axis=1))[:8]]
            acc = np.zeros(len(names))
            np.add.at(acc, joints[pin].reshape(-1), weights[pin].reshape(-1))
            if waist:
                acc[hip] = np.inf
                blends[len(out)] = LEG_BLEND     # (the chest's share fades there: over 40 mm the pattern kinked)
            parent = int(acc[:len(k['bones']['names'])].argmax())
            if sewn and carried[parent] and nodes[0][1] < hips[1] + HIPS_UP:     # (.. where it is pinned at the waist)
                parent = hip
            if c.get('body_parent'):                 # (not a bone the game swings: a bust's)
                parent = _body(k, parent)
            if c.get('leg_parent'):                  # (skinned to a thigh: it hangs where the thigh puts it)
                leg = _leg(k, drawn[(dchain == r) & (dg > 0)], joints, weights, limbs)
                parent = parent if leg is None else leg
                if leg is not None:
                    blends[len(out)] = LEG_BLEND
            axis = world[_anatomical(k, parent)][:3, 3]
            bones = []
            for j, p in enumerate(nodes):
                x = nodes[j + 1] - p if j + 1 < len(nodes) else p - nodes[j - 1]
                outward = p - axis
                outward[1] = 0.0
                m = np.eye(4)
                m[:3, :3] = _frame(x, outward)
                m[:3, 3] = p
                bones.append(len(names))
                names.append(NAME % (ci, len(out), j))
                parents.append(parent if j == 0 else bones[-2])
                world.append(m)
            made.append((len(out), nodes, bones))
            out.append(dict(part=c['part'], bones=bones, neighbours=set(), parent=parent,
                            loose=[10.0 * x for x in loose]))
            if past:                                 # (it lies over the belt: springs())
                out[-1]['past_hips'] = True
            if c.get('spring'):                      # (its own spring entries: springs())
                out[-1]['spring'] = c['spring']
            if c.get('hair'):                        # (hair: touches no capsule, springs())
                out[-1]['hair'] = True
            on = _limb(k, parent) if c.get('leg_moves') else None
            if on is not None and on[0] == 'leg':    # (it moves with that leg: grows no capsule, springs())
                out[-1]['leg'] = on[1]
        number = {r: m[0] for r, m in enumerate(made) if m is not None}
        # neighbours: chains whose vertices share edges
        e, _ = _edges(a.triangles, n)
        ca, cb = chain[e[:, 0]], chain[e[:, 1]]
        touch = {}
        for x, y in zip(ca, cb):
            if x != y and x >= 0 and y >= 0 and x in number and y in number:
                key = (min(number[x], number[y]), max(number[x], number[y]))
                touch[key] = touch.get(key, 0) + 1
        for (x, y), count in touch.items():
            if count >= 2:
                out[x]['neighbours'].add(y)
                out[y]['neighbours'].add(x)
        # skin weights: the two nearest neighbouring chains, the two bones of the nearest link of each
        lines = {m[0]: m[1] for m in made if m is not None}
        bones_of = {m[0]: m[2] for m in made if m is not None}
        moved = 0

        def held(p, own):
            """What holds points p on the chain numbered own: (bones (n, 4), their shares (n, 4), summing to 1)."""
            d1, seg1, t1 = _on_polyline(p, lines[own])
            best2 = np.full(len(p), np.inf)
            other = np.full(len(p), -1)
            seg2, t2 = np.zeros(len(p), np.int64), np.zeros(len(p))
            for nb in out[own]['neighbours']:
                d, s_, t_ = _on_polyline(p, lines[nb])
                better = d < best2
                best2[better], other[better], seg2[better], t2[better] = d[better], nb, s_[better], t_[better]
            near2 = (other >= 0) & (best2 < 2 * spacing)
            d2 = np.where(near2, best2, 0.0)
            lateral = np.where(near2, d2 / np.maximum(d1 + d2, 1e-9), 1.0)
            other = np.where(near2, other, own)      # (no neighbour near: a share of 0)
            b1 = np.array(bones_of[own])
            b2 = np.array([[bones_of[o][s_], bones_of[o][s_ + 1]] for o, s_ in zip(other, np.where(near2, seg2, 0))])
            return (np.concatenate([b1[seg1][:, None], b1[seg1 + 1][:, None], b2.reshape(-1, 2)], 1),
                    np.stack([(1 - t1) * lateral, t1 * lateral, (1 - t2) * (1 - lateral), t2 * (1 - lateral)], 1))

        def given(hang, at, own):
            """The share the chain numbered own has of vertices hanging `hang` mm below the pinned line, their places on
            the simulated mesh its vertices `at`; the rest stays with their own bones."""
            blend = np.clip(hang / blends.get(own, BLEND), 0, 1)
            stiff = SHEET_STIFF if sheet is not None else 0.0
            return np.minimum(blend, np.clip((a.max_distance[at] - stiff) / LOOSE, 0, 1)) if c.get('moves') else blend

        def skin(i, bones, shares):
            """Skins the i-th drawn vertex to bones by their shares, no more than what of it lies on nothing (_lying),
            and to its own, and to those of what it lies on, for the rest."""
            vi, acc = drawn[i], {}
            shares = shares * min(1.0, (1.0 - lying[i]) / max(float(shares.sum()), 1e-9))
            for bb, w in zip(bones, shares):
                if w > 0:
                    acc[int(bb)] = acc.get(int(bb), 0.0) + float(w)
            rest = 1.0 - float(shares.sum())
            if rest > 1e-9:
                total = float(weights[vi].sum())
                own = [(int(j), float(w) / total * (1 - lying[i])) for j, w in zip(joints[vi], weights[vi])]
                for j, w in own + [(j, w * lying[i]) for j, w in (below[i].items() if lying[i] else ())]:
                    if w > 0:
                        if j not in alike:           # (bones TTT2 has one of are one here)
                            target = skeleton.t7_weight_target(names[j], None)
                            alike[j] = first_of.setdefault(target, int(j)) if target else int(j)
                        j = alike[j]
                        acc[j] = acc.get(j, 0.0) + w * rest
            top = _largest(acc)
            total = sum(w for _, w in top)
            joints[vi] = 0
            weights[vi] = 0.0
            for q, (j, w) in enumerate(top):
                joints[vi, q] = j
                weights[vi, q] = w / total

        for i in hung if lies else ():
            skin(i, (), np.zeros(0))
        for chain_r, own in number.items():
            sel = skinned[(dchain[skinned] == chain_r) & (dg[skinned] > 0)]
            # never onto a chain hung from another arm or leg than the one the vertex is skinned to (_limb: its own
            # bone's, with at most CROSSED of its weights on the chain's limb): it would follow the other limb's
            # chain wherever it swings, a stick across between the two (Miary Zo's ankle boards: tekken8/cloth.py had
            # matched a few to the other leg's strand); it stays skinned as it was. (A skirt's middle, skinned to
            # both thighs, follows either.)
            side = _limb(k, out[own]['parent'])
            if side is not None and len(sel):
                v = drawn[sel]
                for b in np.unique(np.concatenate([main[v], joints[v].reshape(-1)])):
                    if b not in limbs:
                        limbs[b] = _limb(k, int(b))
                on_side = np.array([[limbs[b] == side for b in row] for row in joints[v]])
                share = (weights[v] * on_side).sum(1) / np.maximum(weights[v].sum(1), 1e-12)
                wrong = np.array([limbs[b] not in (None, side) for b in main[v]]) & (share <= CROSSED)
                crossed += int(wrong.sum())
                sel = sel[~wrong]
            if not len(sel):
                continue
            v = drawn[sel]
            bones, shares = held(pos[v], own)
            shares = shares * given(dg[sel], near[sel], own)[:, None]
            for i, vi in enumerate(v):
                skin(sel[i], bones[i], shares[i])
            moved += len(v)
        if 'mapped' in c:                            # (the simulated mesh's vertices skinned, the finer one's by them)
            sim_bones, sim_shares = np.zeros((n, 4), np.int64), np.zeros((n, 4))
            for chain_r, own in number.items():
                sel = np.nonzero((chain == chain_r) & (g > 0))[0]
                if len(sel):
                    sim_bones[sel], held_by = held(sim[sel], own)
                    sim_shares[sel] = held_by * given(g[sel], sel, own)[:, None]
            v = drawn[which]
            bones = sim_bones[corners].reshape(len(v), -1)
            by_chain = (sim_shares[corners] * shares_on[:, :, None]).reshape(len(v), -1)
            # (its triangles have vertices of their own, each mapped by itself: those at one place move as one)
            _, first, one = np.unique(np.round(pos[v], 2), axis=0, return_index=True, return_inverse=True)
            for i in first:
                if by_chain[i].any():
                    skin(which[i], bones[i], by_chain[i])
            same = v[first][one.reshape(-1)]
            joints[v], weights[v] = joints[same], weights[same]
            moved += int(by_chain[first].any(1).sum())
        if fastened is not None and len(fastened[0]):
            _carry(pos, joints, weights, was, fastened)
            log('  %s: %d vertices of what is fastened on it go with it' % (c['name'], len(fastened[0])))
        if c.get('back'):                            # (a definition's CLOTH_BACK)
            log('  %s: %d vertices under it held back' % (
                c['name'], _held_back(pos, body, sim, a.triangles, g, c['back'])))
        if sheet is not None:
            sheets += [(bones_of[m[0]], m[1], sheet[2], drawn) for m in made if m is not None]
            made = []
        drapes += [(bones_of[m[0]], m[1], c.get('flowing', FLOWING), c.get('down')) for m in made if m is not None
                   and skeleton.t7_weight_target(names[out[m[0]]['parent']], None) not in c.get('sleeves', ())]
        if not number:                               # (every chain too short: nothing hangs from it)
            continue
        log('  %s: %d chains (%s bones) hang from %s; %d vertices skinned to them' % (
            c['name'], len(number), '+'.join(str(len(bones_of[x])) for x in sorted(bones_of)),
            ', '.join(sorted({names[out[x]['parent']].split('@')[0] for x in bones_of})), moved))
    if crossed:
        log('  cloth: %d vertices left skinned to their own arm or leg (nearest a chain hung from another)' % crossed)
    k['bones']['names'], k['bones']['parents'] = names, parents
    k['bones']['world'] = np.array(world)
    draped = []
    for bones, nodes, flowing, down in drapes:
        dirs = _drape(nodes, body_pos, body_nrm, flowing, down)
        if dirs is not None:
            draped.append((bones, dirs))
    for bones, nodes, flow, own in sheets:
        draped.append((bones, _drape_sheet(nodes, flow, pos[np.setdiff1d(used, own)])))
    if draped:
        moved = hanging.drape(k, draped)
        log('  cloth modelled flowing: %d chains hang (%d vertices moved)' % (len(draped), moved))
    return out


def add(k, cloths, room=MAX_BONES, log=print, most=MAX_BONES):
    """rig() with chains far enough apart that the fighter gets at most `room` (and `most`: MAX_BONES, a
    definition's CLOTH_BONES) cloth bones."""
    s0 = k['prims'][0]
    saved = ({key: list(v) if isinstance(v, list) else v.copy() for key, v in k['bones'].items()},
             {key: s0[key].copy() for key in ('pos', 'nrm', 'tan', 'joints', 'weights')})
    scale = 1.0
    while True:
        lines = []
        chains = rig(k, cloths, lines.append, SPACING * scale, LINK * min(scale, 1.5))
        count = sum(len(c['bones']) for c in chains)
        if count <= min(room, most, OPT_END - OPT_FIRST):
            break
        if scale > 4:
            log('  cloth: no room for its bones (%d, room for %d): left skinned' % (count, room))
            k['bones'] = saved[0]
            for key, v in saved[1].items():
                s0[key][...] = v
            return []
        k['bones'] = {key: list(v) if isinstance(v, list) else v.copy() for key, v in saved[0].items()}
        for key, v in saved[1].items():
            s0[key][...] = v
        scale *= 1.25
    for line in lines:
        log(line)
    if scale > 1:
        log('  cloth: chains %.0f mm apart (%d bones; room for %d)' % (SPACING * scale, count, min(room, most)))
    return chains


def _segment_distance(p, a, b):
    ab = b - a
    t = np.clip(((p - a) @ ab) / max(float(ab @ ab), 1e-9), 0, 1)
    return np.linalg.norm(p - (a + t[:, None] * ab), axis=1)


def capsules(skel, body, fit=FIT, leg_margin=LEG_MARGIN):
    """The body's capsules (BODY) fitted to its vertices (body: (n, 3) bind positions, mm; fit: their percentile):
    [(bone index, offset, sizes)] in the bone's frame (its local axes, mm)."""
    world = bone.world_matrices(skel)
    names = list(skel['names'])
    at = {n[4:]: world[i][:3, 3] for i, n in enumerate(names) if n.startswith('cha:')}
    pieces = [(at[b], np.mean([at[e] for e in ends], 0)) for b, ends, _ in BODY] + [(at[a], at[b]) for a, b in OTHER]
    d = np.stack([_segment_distance(body, a, b) for a, b in pieces], 1)
    piece = d.argmin(1)
    out = []
    for i, (b, _, reach) in enumerate(BODY):
        m = world[names.index('cha:' + b)]
        rot = m[:3, :3] / np.linalg.norm(m[:3, :3], axis=0)
        a, e = pieces[i]
        along = ((body - a) @ (e - a)) / max(float((e - a) @ (e - a)), 1e-9)
        keep = (piece == i) & (d[:, i] < reach)
        if i in LIMB:
            keep &= (along >= LIMB_MIDDLE[0]) & (along <= LIMB_MIDDLE[1])
        if keep.sum() < 20:
            continue
        local = (body[keep] - m[:3, 3]) @ rot
        lo, hi = np.percentile(local, 100 - fit, 0), np.percentile(local, fit, 0)
        margin = leg_margin if i < LEGS else CAPSULE_MARGIN
        offset, size = (lo + hi) / 2, (hi - lo) / 2 / FIT_SHARE + margin
        if i in LIMB:                            # (its length the bones'; its local X runs along it)
            ends = (np.array([0.0, 1.0])[:, None] * (e - a) + a - m[:3, 3]) @ rot
            offset[0], size[0] = ends[:, 0].mean(), abs(ends[1, 0] - ends[0, 0]) / 2 + CAPSULE_MARGIN
        out.append((names.index('cha:' + b), offset, size))
    return out


def knees(skel, caps):
    """An ellipsoid (KNEE) at each knee, by its thigh's thickness (caps: capsules()): [(bone index, offset, sizes)]. The
    thigh's and the shin's taper to two fifths of theirs where they meet, and the knee came through there. What the
    game tests, the links' ends, is up to 100 mm above or below the knee and as far beside it: a ball lets those lie
    behind a bent knee, the cloth between them in it (Leroy's coat); one tall and wide holds them all before it.
    A thigh thinner than the other counts as thick as that one, up to KNEE_EVEN of its own (Leroy's left one, 127 mm
    for 135, let that knee through where the other's kept the coat; what one thigh alone wears is no knee)."""
    names, world = list(skel['names']), bone.world_matrices(skel)
    out = []
    thick = {b: min(size[1:]) for b, _, size in caps if names[b][4:8] == 'MOMO'}
    for b, _, size in caps:
        if b in thick:
            knee = names.index(names[b].replace('MOMO', 'HIZA'))
            t = min(max(thick.values()), KNEE_EVEN * thick[b])
            along, forward, across = t * np.array(KNEE)
            sizes = np.array([along, across, across])
            sizes[_forward(world[knee])] = forward
            out.append((knee, np.zeros(3), sizes))
    return out


def seats(skel, body, more=0.0):
    """An ellipsoid at each hip joint, going with the thigh, that reaches back as far as the body there (SEAT):
    [(bone index, offset, sizes)], for the cloth behind the legs. A thigh's capsule is its middle's, the hips' is round
    the belly: Shaheen's buttocks stood 55 mm outside both and came through his tunic as a leg went back. more: mm it
    reaches further back (SEAT_ROOM)."""
    names, world = list(skel['names']), bone.world_matrices(skel)
    out = []
    for b, name in enumerate(names):
        if re.match(r'cha:MOMO_[LR]_jnt$', name):
            d = body - world[b][:3, 3]
            back = -d[(np.abs(d[:, 0]) < SEAT[2]) & (d[:, 1] > -SEAT[0]) & (d[:, 1] < SEAT[1]) & (d[:, 2] < 0), 2]
            if len(back) >= 20:
                sizes = np.full(3, SEAT_SIZE)
                sizes[_forward(world[b])] = np.percentile(back, LEG_FULL) + SEAT_MARGIN + more
                out.append((b, np.zeros(3), sizes))
    return out


def close(skel, made, chains, body):
    """The chains' bones (made: each chain's) of pieces of cloth that lie close on the legs (CLOSE) and hang from the
    trunk: {bone: mm its piece lies off the body}. One with chains hung from a thigh goes with the legs: Geese's hakama,
    97 mm off them, was pulled out in long hooks at its hem in a side step and lifted off his shin in a low one. One
    hung from the chest is no coat round the legs but a scarf's end down the back (Kunimitsu's). (Each piece by itself,
    not the costume part's together: his belt's ends hang over the hakama, and a third of them was in it.)"""
    world = bone.world_matrices(skel)
    names = list(skel['names'])
    hip = max((world[b][1, 3] for b, name in enumerate(names) if 'MOMO_' in name), default=0.0)
    parts = {}
    for bones, chain in zip(made, chains):
        parts.setdefault((chain['part'], _NAMED.match(names[bones[0]]).group(2)), []).append(bones)
    out = {}
    for pieces in parts.values():
        if any(x in names[skel['parent'][bones[0]]] for bones in pieces for x in ('MOMO', 'HIZA', 'MUNE')):
            continue
        gaps = []
        for bones in pieces:
            joints = [world[b][:3, 3] for b in bones[1:] if world[b][1, 3] < hip - CLOSE_BELOW]
            if joints:
                gaps.append(np.median([np.linalg.norm(body - p, axis=1).min() for p in joints]))
        if gaps and np.median(gaps) < CLOSE:
            out.update({b: float(np.median(gaps)) for bones in pieces for b in bones})
    return out


def short(skel, made, part):
    """The chains' bones (made: each chain's) of cloth ending above part of the thigh: Akuma's jacket 0.18, Shaheen's
    mantle 0.24, Reina's 0.27, Josie's skirt 0.34 (Noctis's jacket 0.75). A leg turns under it about its own top and
    hardly comes through; kept out of the thighs like a coat (beyond, seats, its top bones too) it stood out like a
    plate behind him and flew up over her hips in a kick. With only what it rests on, what comes through in nine
    poses went from 91 to 68 thousand mm2 for Akuma, 20 to 8 for Reina, 22 to 13 for Josie.

    A skirt (below SKIRT) lies on a thigh brought forward, though: her leading one stood 60 degrees forward through
    the side of hers as she rests. The thighs push its top bones too (springs(), top_touches): 131 to 76 thousand mm2
    in seventeen poses, 4.5 to 1.4 in her stance. The jackets stay without: Akuma's tail stood out further yet."""
    names, world = list(skel['names']), bone.world_matrices(skel)
    hip, knee = (max((world[b][1, 3] for b, n in enumerate(names) if n[4:] in ('%s_R_jnt' % x, '%s_L_jnt' % x)),
                     default=0.0) for x in ('MOMO', 'HIZA'))
    low = {}
    for bones in made:
        piece = _NAMED.match(names[bones[0]]).group(2)
        low[piece] = min([low.get(piece, np.inf)] + [world[b][1, 3] for b in bones])
    return {b for bones in made for b in bones
            if low[_NAMED.match(names[bones[0]]).group(2)] > hip - part * (hip - knee)}


def _forward(m):
    """Which of a leg bone's local axes (Y or Z; X runs along it) points forward or back."""
    return 2 if abs(m[2, 2]) > abs(m[2, 1]) else 1


def beyond(skel, cap, side):
    """A leg's capsule for the cloth hanging before the legs (side 1) or behind them (-1): its surface toward the cloth
    where it was and as curved (longer and wider by the root of what it is thicker), its middle further off
    (ACROSS_LEG). The game pushes a link's end out along the line from the middle: from the leg's own, two chains one
    on each side of it slid apart sideways and the cloth between them stayed in the leg: Leroy's left knee through his
    coat for most of a second of his taunt, his rear calf through its hem in a fight."""
    b, offset, size = cap
    m = bone.world_matrices(skel)[b]
    ahead = _forward(m)
    offset, size = np.array(offset, float), np.array(size, float)
    offset[ahead] -= side * ACROSS_LEG * size[ahead] * np.sign(m[2, ahead])
    size *= np.sqrt(1 + ACROSS_LEG)
    size[ahead] *= np.sqrt(1 + ACROSS_LEG)
    return b, offset, size


def standing(moveset):
    """The fighter's standing pose: (channel values, animation type) of the first frame of its standing move's
    animation (alias 0x8000) in a Tekken 7 moveset (tkmvst.read); None if it has none."""
    try:
        at = moveset.tables['moves'][moveset.aliases[0]]['anim']
        return animation.decode_frame(moveset.animbuf, 0, '<', at), animation.header(moveset.animbuf, '<', at)['type']
    except (IndexError, KeyError, ValueError, struct.error):
        return None


def pose(skel, still):
    """World matrices of skel posed by one animation frame (standing()): the body channels' rotations, the hips
    where channel 1 puts them; the other bones at rest on their parents."""
    values, kind = still
    channel = {b: c for c, b in enumerate(animation.BODY_BONES) if b >= 0}
    out = []
    for i, p in enumerate(skel['parent']):
        m = bone.local_matrix(skel, i)
        if i in channel and channel[i] < len(values):
            m[:3, :3] = animation.local_rotation(np.asarray(values[channel[i]], np.float64), kind)
        if i == 0:
            m[:3, 3] = np.asarray(values[1], np.float64) * (1, 1, -1)   # (the game negates the body's z)
        out.append(m if p < 0 else out[p] @ m)
    return np.array(out)


def _turn(axis, angle):
    x, y, z = axis
    c, s = np.cos(angle), np.sin(angle)
    k = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
    return np.eye(3) + s * k + (1 - c) * k @ k


def settle(k, chains, skel, parents, still, body, margin=SETTLE_MARGIN):
    """Turns the chains' links that reach into a leg in the standing pose (still: standing()) outward till they hang
    margin (a definition's CLOTH_LEGS 'settle') outside the thigh and shin capsules and the knees (skel: the fighter's skeleton without the chains,
    parents: each chain's parent in it, body: as springs()); only cloth closed round the leg (a chain with neighbours
    on both sides): a leg passes through an opening (Claudio's open coat) by its edges unseen; the vertices follow.
    Changes k's bind matrices and vertex streams in place. -> (links turned, vertices moved)."""
    names = list(skel['names'])
    bind, posed = bone.world_matrices(skel), pose(skel, still)
    limbs = [BODY[i][0] for i in LIMB]
    legs = []
    caps = capsules(skel, body)
    # (at the knees a ball: the points along a link are tested here, not its end alone)
    for b, offset, size in caps + [(b, offset, np.full(3, size.min())) for b, offset, size in knees(skel, caps)]:
        if names[b][4:] in limbs:
            m = posed[b]
            legs.append((m[:3, 3], m[:3, :3] / np.linalg.norm(m[:3, :3], axis=0), offset, size + margin))

    def deepest(pivot, link):
        """(capsule, point, where it is in it: 1 on its surface) of the leg capsule a link (its points along it:
        the cloth between two bones is straight) is deepest in."""
        best = (None, None, np.inf)
        for t in SETTLE_ALONG:
            p = pivot + t * link
            for c, (at, rot, offset, size) in enumerate(legs):
                q = float(np.linalg.norm(((p - at) @ rot - offset) / size))
                if q < best[2]:
                    best = (c, p, q)
        return best

    world = k['bones']['world']
    before = world.copy()
    turned = 0
    for chain, parent in zip(chains, parents):
        if chain.get('limb') or any(x in names[parent] for x in LIMBS) or len(chain['neighbours']) < 2:
            continue                                                 # (an opening's edge: a leg passes by it)
        to_pose = posed[parent] @ np.linalg.inv(bind[parent])        # (at rest on its parent)
        frames = [to_pose @ before[b] for b in chain['bones']]
        rest = [f[:3, 3].copy() for f in frames]
        for j in range(1, len(frames)):
            pivot = frames[j - 1][:3, 3].copy()
            link = frames[j][:3, 3] - pivot
            want = rest[j] - rest[j - 1]                             # (its own direction: below a leg it hangs again)
            c, p, q = deepest(pivot, want)
            if q < 1.0:
                at, rot, offset, size = legs[c]
                normal = rot @ (((p - at) @ rot - offset) / size ** 2)  # (outward: |q|'s gradient)
                axis = np.cross(want, normal)
                if np.linalg.norm(axis) < 1e-6:
                    axis = np.cross(want, frames[j - 1][:3, 1])      # (its own outward axis)
                axis = axis / max(np.linalg.norm(axis), 1e-9)
                for angle in np.arange(SETTLE_STEP, SETTLE_MAX + SETTLE_STEP / 2, SETTLE_STEP):
                    r = _turn(axis, angle)
                    if deepest(pivot, r @ want)[2] >= 1.0:
                        want = r @ want
                        turned += 1
                        chain['draped'] = True
                        break
                else:
                    want = link
            r = hanging.turn(link / np.linalg.norm(link), want / np.linalg.norm(want))
            for f in frames[j - 1:]:                                 # (the link's bone turns, and all below it)
                f[:3, :3] = r @ f[:3, :3]
                f[:3, 3] = pivot + r @ (f[:3, 3] - pivot)
        back = np.linalg.inv(to_pose)
        for b, f in zip(chain['bones'], frames):
            world[b] = back @ f
    changed = [b for chain in chains for b in chain['bones'] if not np.allclose(world[b], before[b])]
    return turned, hanging.follow(k, before, changed) if changed else 0


def long_cloth(chains, spec):
    """A definition's spring for its long cloth (TEKKEN8 'long_cloth': {'links': n, 'spring': a chain's own, springs()}):
    chains of at least n links without a spring of their own take it. The limits are per link: ten links at 1.2 rad
    can curl 12 (Clive's mantle: a black ball round him in his turns)."""
    for c in chains:
        if len(c['bones']) >= spec['links'] and not c.get('spring'):
            c['spring'] = spec['spring']


def long_cloth_parents(chains, parents, names, spec):
    """parents (one per chain) with a definition's long cloth hung from the bone its 'parent' names, if it names one: a
    chain hung from a collarbone turns with the arm, its tip a metre away from the others' when he raises it (Clive's
    mantle), and touches no capsule (LIMBS)."""
    if not spec.get('parent'):
        return parents
    at = list(names).index('cha:' + spec['parent'])
    return [at if len(c['bones']) >= spec['links'] and not c.get('spring') else p for c, p in zip(chains, parents)]


def hang_from(chains, parents, names, spec):
    """parents (one per chain) with a definition's chains of at least spec['links'] links hung from a bone of
    spec['from'] hung from spec['parent'] instead (CLOTH_PARENT), their bind kept: a coat's side hung from the upper
    arm's helper (KATA_0, which turns as far as the arm) turned with the arm, its tip a knee's height below; with the
    arms lowered (CUSTOMIZE's pose: 69 degrees from the T-pose, the stance 32) it crossed the body and stood out on the
    other side (Katarina). From the chest it hangs as the coat's back does; otherwise it stays as it was on the arm
    (c['limb']: not settled, no capsules, the template's limits): kept off the legs, it was held out 25 cm from them
    (the capsules grow to reach a chain at rest, springs())."""
    if not spec:
        return parents
    away = {list(names).index('cha:' + x) for x in spec['from'] if 'cha:' + x in names}
    at = list(names).index('cha:' + spec['parent'])
    out = []
    for c, p in zip(chains, parents):
        if p in away and len(c['bones']) >= spec['links']:
            c['limb'] = True
            p = at
        out.append(p)
    return out


def hair_last(chains):
    """The chains with the hair's (rig 'hair') after the others, each kind's order kept and the neighbours (chain
    numbers) renumbered; the dicts are the same. A wardrobe piece keeps every body bone up to its last extra bone, at
    the body's indices (wardrobe.piece_skeleton), and the hair stays with the body: Miary Zo's waist cloths after her
    hair's 58 bones made her lower piece list 105 extra bones and her stock outfit 255, before them 47 and 197
    (CLOTH_ORDER 'hair_last'): fewer to move each frame, and more than a fight of the port's first wardrobes loaded."""
    order = [i for i, c in enumerate(chains) if not c.get('hair')] + [i for i, c in enumerate(chains) if c.get('hair')]
    new = {old: n for n, old in enumerate(order)}
    for c in chains:
        if 'neighbours' in c:
            c['neighbours'] = {new[x] for x in c['neighbours']}
    return [chains[i] for i in order]


def _swing_limits(spring, frame, length=None):
    """A chain's spring with its limits for one link (frame: its bind matrix, world), from the spring's 'swing': {'back':
    a direction in the model, 'towards', 'against', 'across': per link, rad}: each chain may swing that far toward back,
    away from it, and to the sides of it, whichever way its own axes lie. Limits about each chain's own axes spread a sheet:
    local Y faces away from the body, so "outward" takes the chains at the sheet's edge away from each other. About Y a
    positive angle takes the link toward -Z, about Z toward +Y. With the swing's 'per' (mm) the three are per that much
    chain, the link's `length` taking its share: the cloth curls as far whatever its links' count (the bone room left
    for cloth sets their length: add())."""
    s = spring['swing']
    if s.get('per') and length:
        k = float(length) / float(s['per'])
        s = dict(s, towards=s['towards'] * k, against=s['against'] * k, across=s['across'] * k)
    rot = frame[:3, :3] / np.linalg.norm(frame[:3, :3], axis=0)
    y, z = (rot.T @ np.asarray(s['back'], np.float64))[1:]
    length = max(float(np.hypot(y, z)), 1e-9)
    y, z = y / length, z / length

    def limit(along):
        return s['across'] + max(along, 0.0) * (s['towards'] - s['across']) + max(-along, 0.0) * (s['against'] - s['across'])
    return dict(spring, limits=(limit(-z), -limit(z), limit(y), -limit(-y)))


def springs(skel, made, chains, body, rules=None):
    """The spring file's cloth part: skel the fighter's skeleton with the chains' bones (made: their indices, in
    chain order; chains: rig()'s result), body: the body's vertices without the cloth ((n, 3) bind positions, mm);
    rules: a definition's CLOTH_LEGS for its cloth close on the legs: {'outward': how far (rad) the links below the top
    one swing out in place of OUTWARD_BELOW, 'seats', 'thighs': mm these capsules are thicker behind the legs than the
    body asks for, 'chest': how many times its size the chest's ellipsoid may grow to touch the nearest link
    in place of GROW, 'wide': THIGH_OVER under cloth that is not close on the legs, 'short': SHORT, 'settle':
    settle()'s margin}.
    -> {'entries': [(OPT number, link, length, (outward, inward limit or None) or None: Lars's, or the chain's own
    'spring' {'flags', 'parameters', 'limits', 'last'})], 'capsules': [(bone index, offset, sizes)], 'pairs': [(OPT
    number, capsule)], 'links': [(OPT number, other OPT number, link)]}. The hair's chains (rig 'hair') and cords
    (chains.cords) touch no capsule: no pairs, and the capsules are not fitted to them."""
    rules = rules or {}
    world = bone.world_matrices(skel)
    names = list(skel['names'])
    chest = world[names.index('cha:MUNE2_jnt')][1, 3]
    caps = capsules(skel, body)
    bent = knees(skel, caps)
    full = {b: (offset, size) for b, offset, size in capsules(skel, body, LEG_FULL, CAPSULE_MARGIN)}

    def inside(p, c):
        """Where p is in capsule c: 1 on its surface."""
        b, offset, size = caps[c]
        m = world[b]
        rot = m[:3, :3] / np.linalg.norm(m[:3, :3], axis=0)
        return float(np.linalg.norm(((p - m[:3, 3]) @ rot - offset) / size))

    def touches(chain):
        """[(bone, capsule)] a chain's bones may touch: below the chest, all leg capsules, near ones of the trunk;
        none for a chain hung from an arm or its top bone (its joint is the belt: top_touches)."""
        if any(x in names[skel['parent'][chain[0]]] for x in LIMBS):
            return []
        out = []
        for b in chain[1:]:
            p = world[b][:3, 3]
            if p[1] > chest:
                continue
            out += [(b, c) for c in range(len(caps)) if caps[c][0] in [names.index('cha:' + x) for x, _, _ in
                                                                        BODY[:LEGS]] or inside(p, c) < TRUNK_REACH]
        return out

    def top_touches(chain):
        """The same for a chain's top bone: the capsules its next bone touches but the shins (they never come to the
        belt). What the game tests of it is that next bone's joint, 15..20 cm below the belt: with no pair of the top
        bone's, a thigh brought forward went through there (Leroy's red trousers through his coat, Lidia's thighs
        through the front of her tied jacket, Shaheen's through his tunic)."""
        return [(chain[0], c) for b, c in touches(chain) if b == chain[1] and names[caps[c][0]][4:8] != 'HIZA']

    part = rules.get('short', SHORT)
    brief, jacket = short(skel, made, part), short(skel, made, min(part, SKIRT))
    gaps = close(skel, made, chains, body)
    over = THIGH_OVER if gaps else rules.get('wide', THIGH_OVER)
    alone = [any(chain.get(x) for x in ('hair', 'limb', 'cord')) for chain in chains]
    candidates = [x for bones, by_itself in zip(made, alone) if not by_itself for x in touches(bones)]
    hung = {b: chain['leg'] for bones, chain in zip(made, chains) if chain.get('leg') for b in bones}
    below = {b for bones in made if names[skel['parent'][bones[0]]] == 'cha:KOSHI_jnt' for b in bones}
    for c in range(len(caps)):                   # thickness: touching the nearest cloth bone at rest
        b, offset, size = caps[c]
        m = world[b]
        rot = m[:3, :3] / np.linalg.norm(m[:3, :3], axis=0)
        limb = names[b][4:] in [BODY[i][0] for i in LIMB]
        side = re.search(r'_([LR])_jnt$', names[b])
        trunk = names[b][4:8] == 'MUNE'
        scales, own = [], []                     # (own: of cloth no capsule grows to reach, rig 'leg' and below)
        for bb, cc in candidates:
            if cc != c:
                continue
            q = ((world[bb][:3, 3] - m[:3, 3]) @ rot - offset) / size
            if limb:                             # (along a limb its length stays: only its thickness scales)
                if abs(q[0]) < 1.0:              # (no bone counts as nearer the end than half way: an ellipsoid that
                                                 # reaches one there is an egg in its middle, Akuma's thigh 262 for 142)
                    s = float(np.sqrt((q[1] ** 2 + q[2] ** 2) / (1.0 - min(q[0] ** 2, 0.25))))
                else:
                    continue
            else:
                s = float(np.linalg.norm(q))
            # cloth hung from a leg (Tekken 8's: Miary Zo's sarong from her thigh, her ankle boards' strands from
            # the shins) moves with it, so no capsule grows to reach it: a leg's own may shrink to it, the other
            # leg's and the trunk's are left as the body is (grown to reach her sarong's tip at the knee and the
            # other foot's strands the shins' were eggs 23 cm thick, pushing the sarong between the legs)
            # .. and neither do the belly's and the chest's to cloth hung from the hips: they turn against it. A ball
            # of 38 cm for her chest of 17 reached Katarina's coat at her waist; leaning in a high kick it threw the
            # coat's side up over her leg and arm
            if trunk and bb in below:
                own.append(s)
            elif bb not in hung:
                scales.append(s)
            elif side and hung[bb] == side.group(1):
                own.append(s)
        if scales or own:
            k = min(scales + own) if scales else min(min(own), 1.0)
            k = min(max(k / TOUCH, SHRINK), rules.get('chest', GROW) if names[b][4:] == 'MUNE1_jnt' else GROW)
            size = size * (np.array([1.0, k, k]) if limb else k)
            if limb and not own and (full[b][1][1:] > size[1:]).any():
                offset, size = full[b][0], np.maximum(size, full[b][1])
            if names[b][4:8] == 'MOMO' and not own and {bb for bb, cc in candidates if cc == c} - brief:
                size = size * np.array([1.0, over, over])
            caps[c] = (b, offset, size)
    touching = set(candidates)                   # (the top bones after the sizes: at rest their ends are the next's)
    touching |= {x for bones, by_itself in zip(made, alone) if not by_itself for x in top_touches(bones)
                 if x[0] not in jacket}
    # the knees, for every bone that keeps out of a leg, as they are: a bone resting a little inside is pushed out by
    # that little (shrunk to 0.94 to touch it, Leroy's left one came through); not for cloth hung from that leg
    limbs = [c for c, cap in enumerate(caps) if names[cap[0]][4:8] in ('MOMO', 'HIZA')]
    legs = {b for b, c in touching if c in limbs}
    for b, offset, size in bent:
        near = [bb for bb in legs if hung.get(bb) != names[b][-5]]
        if near:
            limbs.append(len(caps))
            touching |= {(bb, len(caps)) for bb in near}
            caps.append((b, offset, size))
    ahead = {b: np.mean([world[x][2, 3] for x in bones]) - np.mean([world[knee][2, 3] for knee, _, _ in bent] or [0.0])
             for bones in made for b in bones}
    # (cloth hung from a leg goes with it: Miary Zo's sarong)
    lying = set(gaps) - set(hung) - brief
    strips = {b for bones, chain in zip(made, chains) if not chain['neighbours'] for b in bones}
    rear = {b for b in legs & lying if ahead[b] < -BESIDE}
    for cap in seats(skel, body, max(SEAT_ROOM - min(gaps[b] for b in rear), 0.0)) if rear else []:
        touching |= {(b, len(caps)) for b in rear}
        b, offset, size = beyond(skel, cap, -1)
        caps.append((b, offset, size + np.array([0.0, 1.0, 1.0]) * rules.get('seats', 0.0)))
    for c in limbs:
        for side in (1, -1):
            for more in (0.0, STRIP):
                near = {(b, c) for b, cc in touching if cc == c and side * ahead[b] > BESIDE and b in lying
                        and (b in strips) == (more > 0)}
                if near:
                    touching = (touching - near) | {(b, len(caps)) for b, _ in near}
                    b, offset, size = caps[c]
                    b, offset, size = beyond(skel, (b, offset, size + np.array([0.0, more, more])), side)
                    fuller = rules.get('thighs', 0.0) if side < 0 and names[b][4:8] == 'MOMO' else 0.0
                    caps.append((b, offset, size + np.array([0.0, fuller, fuller])))
    number = {}
    for i, n in enumerate(names):
        m = _NAMED.match(n)
        if m:
            number[i] = int(m.group(1))
    entries, pairs, links = [], [], []
    hip = max((world[b][1, 3] for b, n in enumerate(names) if n[4:8] == 'MOMO'), default=0.0)
    for c, (bones, chain) in enumerate(zip(made, chains)):
        lars = chain.get('limb') or any(x in names[skel['parent'][bones[0]]] for x in LIMBS)
        for j, b in enumerate(bones):
            limits = chain.get('spring') or (None if lars else (
                OUTWARD if b not in lying else OUTWARD_TOP if not j else rules.get('outward', OUTWARD_BELOW),
                DRAPED_INWARD if chain.get('draped') or chain.get('past_hips') and world[b][1, 3] > hip else None))
            p = world[b][:3, 3]
            nxt = world[bones[j + 1]][:3, 3] if j + 1 < len(bones) else world[bones[j - 1]][:3, 3]
            length = float(np.linalg.norm(nxt - p))
            own = _swing_limits(limits, world[b], length) if isinstance(limits, dict) and 'swing' in limits else limits
            entries.append((number[b], j, length, own))
            pairs += [(number[b], cc) for cc in range(len(caps)) if (b, cc) in touching]
        for nb in sorted(chain['neighbours']):
            if nb <= c:
                continue
            for j, (a, b) in enumerate(zip(bones, made[nb])):
                links.append((number[a], number[b], j))
    order = {e[0]: i for i, e in enumerate(entries)}         # (the file lists them in entry order)
    pairs.sort(key=lambda x: order[x[0]])
    links.sort(key=lambda x: order[x[0]])
    return dict(entries=entries, capsules=caps, pairs=pairs, links=links)


def template(archives):
    """Lars's coat tails' spring file (the entries and capsules the chains copy)."""
    return archives.read(archive.member_key(*TEMPLATE))


def parse(m):
    """A spring file's (entries, capsules, pairs, links, the rest): byte strings."""
    n, = struct.unpack_from('>I', m, MOP_COUNT)
    entries = [m[MOP_ENTRIES + MOP_ENTRY * i:MOP_ENTRIES + MOP_ENTRY * (i + 1)] for i in range(n)]
    at = MOP_ENTRIES + MOP_ENTRY * n
    nc, = struct.unpack_from('>I', m, at)
    capsules = [m[at + 16 + MOP_CAPSULE * i:at + 16 + MOP_CAPSULE * (i + 1)] for i in range(nc)]
    at += 16 + MOP_CAPSULE * nc
    npairs = sum(struct.unpack_from('>I', e, 0x34)[0] for e in entries)
    nlinks = sum(struct.unpack_from('>I', e, 0x38)[0] for e in entries)
    pairs = m[at:at + MOP_PAIR * npairs]
    links = m[at + MOP_PAIR * npairs:at + MOP_PAIR * npairs + MOP_LINK * nlinks]
    return entries, capsules, pairs, links, m[at + MOP_PAIR * npairs + MOP_LINK * nlinks:]


def spring_file(mop, template_mop, cloth):
    """mop with the cloth's entries (Lars's coat's for each link), capsules, pairs and links after its own
    (springs()'s result), then the port's own block for the coats it moves itself ('coat': coat.py)."""
    entries, capsules, old_pairs, old_links, rest = parse(mop)
    t_entries = parse(template_mop)[0]
    by_number = {struct.unpack_from('>I', e)[0]: e for e in t_entries}
    first_capsule = len(capsules)
    npairs, nlinks = {}, {}
    for number, _ in cloth['pairs']:
        npairs[number] = npairs.get(number, 0) + 1
    for number, _, _ in cloth['links']:
        nlinks[number] = nlinks.get(number, 0) + 1
    out = list(entries)
    for number, j, length, limits in cloth['entries']:
        e = bytearray(by_number[TEMPLATE_FIRST + min(j, TEMPLATE_LINKS - 1)])
        struct.pack_into('>I', e, 0, number)
        struct.pack_into('>f', e, 16, length)
        if isinstance(limits, dict):             # (a chain's own spring: flags, the three parameters, the limits
            struct.pack_into('>I', e, 0x30, limits['flags'])                    # about Y and Z, the last one)
            struct.pack_into('>3f', e, 4, *limits['parameters'])
            struct.pack_into('>4f', e, 20, *limits['limits'])
            struct.pack_into('>f', e, 44, limits['last'])
        elif limits is not None:                 # (about local Z: out at 28, in at 32, stored negative)
            struct.pack_into('>f', e, 28, limits[0])
            if limits[1] is not None:
                struct.pack_into('>f', e, 32, -limits[1])
        struct.pack_into('>II', e, 0x34, npairs.get(number, 0), nlinks.get(number, 0))
        out.append(bytes(e))
    pairs = b''.join(struct.pack('>II8x', number, first_capsule + capsule) for number, capsule in cloth['pairs'])
    links = b''.join(struct.pack('>IIff36x', a, b, RELATION_STIFFNESS, RELATION_VALUES[min(j, 2)])
                     for a, b, j in cloth['links'])
    capsules = capsules + [struct.pack('>II2f3ff3ff3f5f', 1, b, 0, 0, 0, 0, 0, 0, *offset, 0, *size, 0, 0, 0, 0, 0)
                           for b, offset, size in cloth['capsules']]
    return (mop[:MOP_COUNT] + struct.pack('>I', len(out)) + bytes(12) + b''.join(out)
            + struct.pack('>I', len(capsules)) + bytes(12) + b''.join(capsules) + old_pairs + pairs + old_links + links
            + cloth.get('coat', b'') + rest)
