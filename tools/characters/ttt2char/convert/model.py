"""A Tekken 7 or Tekken 8 fighter's default costume -> the added fighter's body files: model (.nud), textures (.nut)
and skeleton (.bon). Everything goes into the body files, no costume parts.

1. Tekken 7 side: the costume's skeletal meshes are read from the paks and merged into one skinned mesh with a union
   skeleton. Coordinates go to TTT2's: Y and Z swapped, centimetres -> millimetres, by way of metres in float32 (the
   precision the converted files have always had). Each material's colour is baked into one albedo texture with the
   costume's colours (the formulas of Tekken 7's character shaders, recovered from their compiled pixel shaders).
2. TTT2 side: the donor's skeleton gets the Tekken 7 joint positions (skeleton.py); skin weights go to TTT2 bones
   (four per vertex); triangles become strips; each material is a copy of one of the donor's materials (flags,
   shader properties, texture slots) with new textures: the baked albedo, the normal map, and flat textures of the
   template's own average colour for the other slots.
Textures are at most 512 texels on a side, a cloth's 1024 where its surface asks for them (sizes.py), with at most 3
mip levels (longer chains make the game bind garbage).

A Tekken 8 fighter's side comes from its source (source.py, tekken8/: the same model dict, effective materials and
bakes): its costume's meshes have one level of detail of ~78k vertices, reduced to the budget (decimate.py, the
face's and hair's parts giving up less than the body: PART_WEIGHTS; the body's skin and large pieces keeping a share
of their vertices, its small pieces few: PART_CLASSES; the hair's cards reduced as strands: HAIR_CLASSES; the
skin's folds at elbows, knees, ... kept for
skeleton.bend_poses' test poses; the target from what the 2P colour layers, trimmed to the triangles they draw,
really take: convert decimates a second time when it was far off), and are bound in an A-pose, turned to the
donor's T-pose first (skeleton.repose: skeleton.build keeps the donor's rotations and moves positions only). Its hair
is drawn as TTT2 draws hair: TTT2's hair shader reads the template's second texture (ramps from the cards' roots at
v = 0 along v, the highlights' noise; the same in every TTT2 hair) and Tekken 8 has nothing like it, so the
template's own texture fills that slot, and the hair's cards, which Tekken 8 lays from their tips at v = 0, are
turned over (UVs and texture: tips_first); its narrow cards' texture is halved last when the textures are over
budget. Textures that bake alike are one (Reina's eyebrows and lashes).

An Improved fighter (improved.py; convert's `improved`) is the same model again with its clothes' textures finer
(sizes.py's FINER_*, within IMPROVED_TEXTURES) and, where the model was reduced, with more of its own vertices
(IMPROVED_VERTICES). Everything the materials are made into is made once: a texture keeps how it is made at another size
(TextureBank.finer), and the colours of player 2 are the ones fitted for the plain model, for the game has one palette
for both. It is bound to the plain model's skeleton: the pack has one, with one spring file and one set of motions.
"""
import collections
import copy
import hashlib
import re
import time
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image, ImageFilter

from .. import source as sources
from ..tekken7 import mesh as t7mesh
from ..tekken7.material import short_ref, tell_apart
from ..tekken7.staticmesh import StaticMesh
from ..tekken7.texture import Texture2D
from ..tekken7.uasset import export_properties, load
from ..ttt2 import bone, nud, nut
from ..ttt2.archive import key_of
from . import backs, chains as hanging, cloth, cloth_like, coat, colours as colours2p, creases, eyes, fabric, hair7
from . import lashes, lids, mouths, occlusion, pendants, plates, sizes, skeleton, skin, skinmaps, strips, summonfade
from . import tiger, tintblocks
from . import weapons as weapons_mod
from .covered import hair_under
from .srgb import hue_turn, linear_to_srgb, srgb_to_linear

GIDX_BASE = 0x10408000          # texture ids above every id the game's own textures use (0x10404fac at most)
SLOT_GIDX = 0x1000              # each place's added fighter its own range of texture ids (they meet in fights)
MAX_TEX = 512                   # longest side of a converted texture (a cloth's: sizes.py)
EYE_TEX = 256                   # .. of an eye's (the title's own have 128-256)
CLEAR = 32                      # an alpha texture's texel under this alpha has no colour of its own (TextureBank.image)
MIPS = 3                        # mip levels per texture (the game's own fighter textures have 3 or 1)
ENCODE_THREADS = 4              # TextureBank: the threads the textures are encoded on
# The bytes of a fighter's textures a fight loads, at most (TextureBank.total; the title's own have 3.4-4.7 MB). A
# fight's stage, models, textures and skinning buffers share one heap of the title's, 384 MiB, and what does not fit is
# silently not drawn. With the four heaviest fighters of 9 MiB (Miary Zo, Azazel, Clive, Angel Jin) the fullest stage
# (Dusk after the Rain) leaves 23 MiB of it, 10 at the end of its loading, which takes 13 more for a while; at 20 MiB
# each (16 MB of textures, those of both halves of a costume twice) Germany stood without its houses.
TEXTURE_BUDGET = 9 << 20
# .. and an Improved fighter's, for which the port makes that heap 160 MiB larger (title/graphics_room.h): with four of
# 24 MiB and 80,000 vertices 73 MiB of it stay free on the same stage; the vertices' own buffers are four times the
# title's then (80,000 x 80 bytes x 4 fighters in a match's first frame: 24.4 of their 28 MiB). (23: the bare skin the
# wardrobe copies into a body is one more)
IMPROVED_TEXTURES = 23 << 20
IMPROVED_VERTICES = 80000
BONE_SHIFT = 50.0               # mm a joint of an Improved fighter's model may lie from the plain model's of its name,
                                # by whose skeleton it is drawn (other_bones; those of its clothes: cloth_like.py)
M_TO_MM = 1000.0


# ------------------------------------------------------------------------------------------------ Tekken 7 side
def _ue_to_ttt2_points(p):
    """UE centimetres (x, y, z) -> (x, z, y) metres in float32 (multiply by M_TO_MM for TTT2)."""
    p = np.asarray(p, np.float32)
    return np.stack([p[..., 0], p[..., 2], p[..., 1]], axis=-1) * 0.01


def _ue_to_ttt2_dirs(d):
    d = np.asarray(d, np.float32)
    return np.stack([d[..., 0], d[..., 2], d[..., 1]], axis=-1)


_SWAP = np.array([[1, 0, 0, 0], [0, 0, 1, 0], [0, 1, 0, 0], [0, 0, 0, 1]], np.float64)


def _ue_to_ttt2_matrix(m):
    out = (_SWAP @ m @ _SWAP).copy()
    out[..., :3, 3] *= 0.01
    return out


def merge_skeletons(parts):
    """Union skeleton of several meshes by bone name (names are case-insensitive). parts: [(tag, mesh, weighted
    bone set)] with the owners first (face joints from the face mesh, body joints from the body meshes).

    A part's bone maps to a merged bone of the same name and parent if their bind matrices agree (0.05 cm, 1e-3)
    or if nothing is skinned to it; a weighted bone that disagrees becomes a copy '<name>@<tag>'. Other bones keep
    their part's bind matrix under the (shared) parent. Generic cloth bone names (transform9, Hair_OPT001, ...) are
    reused by different items under different parents, hence the parent test.
    Returns ({'names', 'parents', 'pose' (float32)}, {tag: part bone -> merged bone})."""
    names, parents, poses, by_name, glob = [], [], [], {}, []
    remaps = {}
    for tag, m, weighted in parts:
        sk = m.skeleton
        g = t7mesh.global_matrices(sk['pose'], sk['parents'])
        remap = np.zeros(len(sk['names']), np.int32)
        for i, nm in enumerate(sk['names']):
            par = sk['parents'][i]
            par_new = int(remap[par]) if par >= 0 else -1
            j = by_name.get(nm.lower())
            if j is not None:
                same = (np.abs(glob[j][:3, 3] - g[i][:3, 3]).max() < 0.05 and
                        np.abs(glob[j][:3, :3] - g[i][:3, :3]).max() < 1e-3)
                if parents[j] == par_new and (same or i not in weighted):
                    remap[i] = j
                    continue
                nm = '%s@%s' % (nm, tag)
                pose = t7mesh.matrix_to_pose(np.linalg.inv(glob[par_new]) @ g[i] if par_new >= 0 else g[i])
            elif par_new >= 0:
                pose = t7mesh.matrix_to_pose(np.linalg.inv(glob[par_new]) @ g[i])
            else:
                pose = sk['pose'][i]
            by_name[nm.lower()] = len(names)
            remap[i] = len(names)
            names.append(nm)
            parents.append(par_new)
            poses.append(np.asarray(pose, np.float32))
            gl = t7mesh.local_matrices(np.asarray(pose)[None])[0]
            glob.append(glob[par_new] @ gl if par_new >= 0 else gl)
        remaps[tag] = remap
    return {'names': names, 'parents': parents, 'pose': np.array(poses)}, remaps


def costume_ccis(paks, set_path, follow=True):
    """The CustomizeCharacterItem paths of a costume set: its items and (follow) the items they depend on
    (DependencyItems: worn with them, as Noctis's trousers and boots with his jacket)."""
    cs = export_properties(load(paks, set_path))[0][1] or {}
    out = []
    todo = [short_ref(ref).split('.')[0] for ref in cs.get('CustomCharacterItems', []) if short_ref(ref)]
    while todo:
        path = todo.pop(0)
        if path in out:
            continue
        out.append(path)
        cci = export_properties(load(paks, path))[0][1] or {}
        if follow:
            todo += [short_ref(ref).split('.')[0] for ref in cci.get('DependencyItems') or [] if short_ref(ref)]
    return out


def costume_items(paks, set_path, follow=False):
    """The CharacterItem properties of each item of a costume set (follow: with the items they depend on)."""
    out = []
    for path in costume_ccis(paks, set_path, follow):
        cci = export_properties(load(paks, path))[0][1] or {}
        if short_ref(cci.get('CharacterItem')):
            out.append(export_properties(load(paks, short_ref(cci['CharacterItem']).split('.')[0]))[0][1] or {})
    return out


def dependency_parts(items, parts):
    """[(tag, skeletal mesh)] of the costume's items its definition's parts do not list (items another depends on:
    Noctis's trousers and boots), tagged dep0, dep1, ..."""
    listed = {path.lower() for _, path in parts}
    meshes = [short_ref(ci.get('SourceSkeletalMesh')).split('.')[0] for ci in items
              if ci.get('MeshType') == 'SkeletalMeshAnim' and short_ref(ci.get('SourceSkeletalMesh'))]
    return [('dep%d' % n, path) for n, path in enumerate(m for m in meshes if m.lower() not in listed)]


def dependency_meshes(items):
    """The DependencyMesh of each costume item: the variant of another item's mesh (in that mesh's folder) that
    Tekken 7 draws instead of it while this item is worn, cut to fit under it (Shaheen's hair inside his scarf,
    Josie's under her hair band)."""
    return [short_ref(ci['DependencyMesh']).split('.')[0] for ci in items if short_ref(ci.get('DependencyMesh'))]


def socket_items(items, blueprint=lambda path: None):
    """The costume's static meshes worn on a socket (Leroy's sunglasses): [(static mesh path, ItemOffsets)]. Items
    without a SocketPosition sit on the head: Tekken 7 models them in its body axes about the Head joint (glasses
    without offsets are modelled 12 cm in front of it), the offsets (UE transform: scale, rotation, translation) in
    those axes. blueprint(path) -> the mesh of an item that names a blueprint instead of a mesh (blueprint_mesh:
    Katarina's sunglasses)."""
    out = []
    for ci in items:
        if ci.get('MeshType') != 'StaticMeshSocket' or ci.get('SocketPosition', 'UNSET_SOCKET') != 'UNSET_SOCKET':
            continue
        mesh = short_ref(ci.get('SourceStaticMesh')) or (
            short_ref(ci.get('ItemBlueprint')) and blueprint(short_ref(ci['ItemBlueprint']).split('.')[0]))
        if mesh:
            out.append((mesh.split('.')[0], ci.get('ItemOffsets') or {}))
    return out


def blueprint_mesh(paks, path):
    """The static mesh (object path) an item's blueprint starts with, from its StaticMeshComponent; None without."""
    return next((short_ref(p['StaticMesh']) for _, p in export_properties(load(paks, path))
                 if p and short_ref(p.get('StaticMesh'))), None)


def worn_parts(parts, dependencies):
    """parts [(tag, mesh path)] with each mesh that has a dependency mesh in its folder replaced by it (folders
    compared ignoring case: the game's references and the definitions spell them differently)."""
    by_folder = {p.rsplit('/', 1)[0].lower(): p for p in dependencies}
    return [(tag, by_folder.get(path.rsplit('/', 1)[0].lower(), path)) for tag, path in parts]


def in_front(points, cover, cell=2.0, margin=2.0):
    """Which points (n, 3) lie in front of (+z, the fighter's front) the front surface of the triangles cover (m, 3, 3),
    or less than margin behind it, where it is seen from the front: its largest z on a grid of cell mm squares."""
    lo = cover[..., :2].reshape(-1, 2).min(0)
    size = np.ceil((cover[..., :2].reshape(-1, 2).max(0) - lo) / cell).astype(int) + 1
    front = np.full(size, -np.inf)
    for t in cover:
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = t
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-9:                            # seen edge-on
            continue
        i0, j0 = np.floor((t[:, :2].min(0) - lo) / cell).astype(int)
        i1, j1 = np.floor((t[:, :2].max(0) - lo) / cell).astype(int) + 1
        x, y = np.meshgrid(lo[0] + (np.arange(i0, i1) + 0.5) * cell, lo[1] + (np.arange(j0, j1) + 0.5) * cell,
                           indexing='ij')
        l1 = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / d
        l2 = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / d
        l3 = 1 - l1 - l2
        z = np.where((l1 >= 0) & (l2 >= 0) & (l3 >= 0), l1 * az + l2 * bz + l3 * cz, -np.inf)
        front[i0:i1, j0:j1] = np.maximum(front[i0:i1, j0:j1], z)
    ij = np.floor((points[:, :2] - lo) / cell).astype(int)
    inside = ((ij >= 0) & (ij < size)).all(1)
    z = np.full(len(points), -np.inf)
    z[inside] = front[ij[inside, 0], ij[inside, 1]]
    return np.isfinite(z) & (points[:, 2] > z - margin)


def load_tekken7_model(paks, parts, merge_order):
    """The costume's meshes as one skinned mesh in TTT2 space.
    parts: [(tag, skeletal mesh path)] in mesh order; merge_order: the tags in skeleton-merge order.
    Returns {'bones': {'names', 'parents', 'world' (n, 4, 4) bind matrices, mm}, 'prims': [{'part', 'material',
    'pos' (mm), 'nrm', 'tan', 'uv', 'joints' (n, 8), 'weights' (n, 8), 'tris'}] (prims share the vertex arrays),
    'parts': {tag: {'names', 'parents', 'remap' (part bone -> merged bone), 'mesh' (its SkeletalMesh), 'first' (its
    first vertex in the streams)}}}."""
    loaded = []
    for tag, path in parts:
        m = t7mesh.SkeletalMesh(load(paks, path))
        m.skeleton['names'] = [skeleton.canonical(n) for n in m.skeleton['names']]
        loaded.append((tag, m, m.geometry(0)))
    by_tag = {tag: (m, geo) for tag, m, geo in loaded}
    merged, remaps = merge_skeletons(
        [(t, by_tag[t][0], set(np.unique(by_tag[t][1]['joints'][by_tag[t][1]['weights'] > 0]).tolist()))
         for t in merge_order])
    pos, nrm, tan, uvs, jnt, wts, sections = [], [], [], [], [], [], []
    base, first = 0, {}
    for tag, m, geo in loaded:
        n = len(geo['positions'])
        first[tag] = base
        pos.append(geo['positions'])
        nrm.append(geo['normals'])
        tan.append(geo['tangents'])
        uv = geo['uvs'][:, 0].copy()
        for s in m.lods[0].sections:             # (a cloth copy's lie up to two tiles off: halves, a NUD's uvs, have
            if s.cloth_mapping:                  # a texel of 1024 between two numbers there)
                own = slice(s.base_vertex, s.base_vertex + s.num_vertices)
                uv[own] -= np.floor(np.median(uv[own], 0))
        uvs.append(uv)
        j, w = remaps[tag][geo['joints']], geo['weights']
        if w.shape[1] == 4:
            j = np.concatenate([j, np.zeros_like(j)], 1)
            w = np.concatenate([w, np.zeros_like(w)], 1)
        jnt.append(j)
        wts.append(w)
        for si in m.drawn():                     # (cloth: the mesh Tekken 7 draws, not its simulation's)
            ref = short_ref(m.materials[m.lods[0].sections[si].material_index]['material'] or '') or None
            sections.append((tag, ref, geo['triangles'][si] + base))
        base += n
    # the precision of the vertex streams: float32 metres, normalised float32 weights
    p = _ue_to_ttt2_points(np.concatenate(pos)).astype(np.float64) * M_TO_MM
    nr = _ue_to_ttt2_dirs(np.concatenate(nrm)).astype(np.float32).astype(np.float64)
    tg = np.concatenate(tan).astype(np.float32).copy()
    tg[:, :3] = _ue_to_ttt2_dirs(tg[:, :3])
    tg[:, 3] = -tg[:, 3]                         # the axis swap is a reflection: the bitangent sign flips
    uv = np.concatenate(uvs).astype(np.float32).astype(np.float64)
    weights = np.concatenate(wts).astype(np.float32)
    weights = weights / np.maximum(weights.sum(1, keepdims=True), 1e-8)
    joints = np.where(weights > 0, np.concatenate(jnt), 0).astype(np.uint16).astype(np.int64)
    streams = dict(pos=p, nrm=nr, tan=tg.astype(np.float64), uv=uv, joints=joints, weights=weights.astype(np.float64))
    prims = [dict(part=tag, material=ref.split('.')[-1] if ref else 'None', ref=ref,
                  tris=tri.astype(np.uint32)[:, [0, 2, 1]].astype(np.int64), **streams) for tag, ref, tri in sections]
    # bind matrices: the inverse bind matrices are kept in float32
    g = t7mesh.global_matrices(merged['pose'], merged['parents'])
    ibm = np.linalg.inv(_ue_to_ttt2_matrix(g)).astype(np.float32)
    world = np.linalg.inv(ibm.astype(np.float64))
    world[:, :3, 3] *= M_TO_MM
    skeletons = {tag: dict(names=m.skeleton['names'], parents=m.skeleton['parents'], remap=remaps[tag],
                           mesh=m, first=first[tag])
                 for tag, m, _ in loaded}
    return {'bones': dict(names=merged['names'], parents=merged['parents'], world=world), 'prims': prims,
            'parts': skeletons}


def load_socket_item(paks, model, tag, path, offsets):
    """A static mesh worn on the head (socket_items) as prims of the model, rigid on its Head joint: placed by the
    item's offsets in Tekken 7's body axes about the joint, scaled with it (its bind scale, 0.98 for Leroy)."""
    sm = StaticMesh(load(paks, path))
    names = model['bones']['names']
    head = names.index('Head')
    world = model['bones']['world'][head]
    scale = float(np.linalg.norm(world[:3, 0]))
    pose = np.array([list(offsets.get('Rotation', (0, 0, 0, 1))) + list(offsets.get('Translation', (0, 0, 0))) +
                     list(offsets.get('Scale3D', (1, 1, 1)))], np.float64)
    m = t7mesh.local_matrices(pose)[0]
    lin = m[:3, :3]
    p = sm.positions.astype(np.float64) @ lin.T + m[:3, 3]           # UE centimetres about the joint
    pos = world[:3, 3] + scale * _ue_to_ttt2_points(p).astype(np.float64) * M_TO_MM
    nrm = _ue_to_ttt2_dirs(sm.normals.astype(np.float64) @ np.linalg.inv(lin))      # (inverse transpose)
    nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
    tan = np.concatenate([_ue_to_ttt2_dirs(sm.tangents[:, :3].astype(np.float64) @ lin.T),
                          -sm.tangents[:, 3:].astype(np.float64)], 1)  # (the axis swap flips the bitangent sign)
    tan[:, :3] /= np.maximum(np.linalg.norm(tan[:, :3], axis=1, keepdims=True), 1e-9)
    n = len(pos)
    joints = np.zeros((n, 8), np.int64)
    joints[:, 0] = head
    weights = np.zeros((n, 8))
    weights[:, 0] = 1.0
    streams = dict(pos=pos, nrm=nrm, tan=tan, uv=sm.uvs[:, 0].astype(np.float64), joints=joints, weights=weights)
    return [dict(part=tag, material=short_ref(sm.materials[slot]).split('.')[-1] if sm.materials[slot] else 'None',
                 tris=tri.astype(np.int64)[:, [0, 2, 1]], **streams) for slot, tri in sm.triangles() if len(tri)]


# ------------------------------------------------------------------------------------------------ albedo baking
MASK_MATERIALS = ('M_CH_Aniso', 'M_CH_aniso', 'M_CH_Base', 'M_CH_Base_mask', 'M_CH_Aniso_machieru',
                  'M_CH_Base_machieru')


class Textures:
    """Tekken 7 textures by object path, decoded once; a path with a window (Materials.windows) is that part of one."""

    def __init__(self, paks):
        self.paks = paks
        self._cache = {}

    def exists(self, path):
        return bool(path) and self.paks.find(path.partition('@')[0]) is not None

    def size(self, path, most=None):
        """The (w, h) of a texture (most: Tekken 8's, which reads the mip it needs)."""
        return self.get(path)[0].shape[1::-1]

    def get(self, path, most=None):
        """-> (RGBA uint8 array, sRGB flag)"""
        whole, _, window = path.partition('@')
        if window:
            image, srgb = self.get(whole)
            return sizes.part(image, [int(x) for x in window.split(',')]), srgb
        if path not in self._cache:
            t = Texture2D(load(self.paks, path))
            self._cache[path] = (t.decode(), t.srgb)
        return self._cache[path]

    def linear(self, path):
        """-> (linear RGB float32, alpha float32)"""
        img, srgb = self.get(path)
        a = img.astype(np.float32) / 255.0
        return (srgb_to_linear(a[..., :3]) if srgb else a[..., :3]), a[..., 3]


def _col(v):
    return np.array([v['r'], v['g'], v['b']], np.float32)


def _resize_to(a, shape):
    if a.shape[:2] == shape:
        return a
    if a.ndim == 2:
        return np.asarray(Image.fromarray(a.astype(np.float32)).resize((shape[1], shape[0]), Image.BILINEAR))
    return np.stack([_resize_to(a[..., c], shape) for c in range(a.shape[-1])], -1)


# a helmet's lamps (Gigas's six): their colour, Color04 (1 0.17 0, linear), x GLOW x the glow map. TTT2 has no glow
# round them: the map with HALO of itself, spread over HALO_WIDTH of the texture. After fabric.light an amber of
# 237 189 0 with an orange rim, in his pictures 255 200 20 to 255 160 30; at 8, the middle was clipped to a plain yellow
GLOW, HALO, HALO_WIDTH = 2.1, 0.6, 14 / 1024
BLUE_GREY = np.array([0.80, 1.0, 1.22], np.float32)    # linear: with Noctis's own colours (0.061, 0.059, 0.07) his
                                                      # shirt's 51 59 68 and 47 49 59 (sRGB) in his two pictures


def hair_colour(eff, textures, shape):
    """What a Tekken 7 hair's colour texture of `shape` (H, W) is multiplied by -> (its colours, how much of each texel
    (H, W) is of another than Color01), or (Color01, None) for a hair of one colour. The *_mask hair shaders have up to
    four, by a mask as the colour-customisable materials: Kunimitsu's hair is black (Color01) with violet and crimson
    ends (Color02, Color03), her tail's half crimson."""
    v = eff['vectors']
    one = _col(v['Color01'])
    if not eff['base'].endswith('_mask') or not textures.exists(eff['textures'].get('MaskMap')):
        return one, None
    M = _resize_to(textures.linear(eff['textures']['MaskMap'])[0], shape)
    C = _col(v['Color02'])[None, None] + M[..., 0:1] * (one - _col(v['Color02']))
    own = M[..., 0]
    for i, name in ((1, 'Color03'), (2, 'Color04')):
        C = C + M[..., i:i + 1] * (_col(v[name]) - C)
        own = own * (1 - M[..., i])
    C = C * np.maximum(1.0, 1.0 + 20.0 * (C.max(-1, keepdims=True) - 0.9))
    apart = np.abs(C - one).max(-1)
    if apart.max() < 0.02:
        return one, None
    return C, (1 - own) * np.clip(apart / 0.1, 0, 1)          # (two of its colours can be one: Leroy's)


def bake_albedo(eff, textures, grey=False):
    """Linear albedo (H, W, 3) and alpha (H, W) of a material instance with its parameters in effect, or (None,
    None) without a colour texture.

    Colour-customisable materials (MF_CH_ColorCustomize):
        C = lerp(lerp(lerp(Color02, Color01, M.r), Color03, M.g), Color04, M.b)    (M = mask texture)
        k = max(1, 1 + 20 (max(C.r, C.g, C.b) - 0.9))
        albedo = D (1 - M.a) + k D C M.a          (the pattern layer is empty in default costumes)
      The *_machieru ones also multiply by Multiply * lerp(DetalDiffuse(uv * Detail_Normal_Scale), 1,
      detail_diffuse_pow). M_CH_Base_machieru_face (Gigas's helmet) calls D its Diffuse, and its glow map, a grey
      mask, lights it: + GLOW Color04 (Emissive + its halo) (his amber eyes; without the colours the dark helmet was a
      white one).
    Hair (pass 1): lo = sat(BaseLowerContrast); s = (min(Up, 0) + min(Lo, 0) + 1) / (1 - (sat(Up) + sat(Lo)));
        albedo = sat((T - lo) s - min(Lo, 0)) * Color01 (hair_colour: of the *_mask ones, up to four colours).
        Noctis's (HairTipsAdd, a fixed gradient texture G): his shader adds HairTipsAdd G to the light, which TTT2's
        hair has no place for: here sat(T + HairTipsAdd G) * Color01. Not for a beard or a brow (Metallic 0: Negan's,
        with 5 there), whose base colour it is not.
    Skin (every M_CH_skin_wet* base): D turned about grey by Hue (of a full turn), lerp(D, luma(D), Desaturation) *
        Multiply * Specular.b (its folds' shade; the _ao base has another map there); the view-dependent terms left
        out. Multiply is how Tekken 7 makes a skin dark on a light texture (Leroy's 0.18, Akuma's 0.4). A negative
        Desaturation goes no further than skin.desaturation lets it.
    Eyes (M_CH_Eye_IN and its kin): eyes.tekken7_colour.
    Brows, lashes, stubble (M_CH_trans, M_CH_simple_trans): D * Color01.
    Anything else: its colour texture as it is.
    grey: a colour-customisable material's colour texture taken by its brightness alone (D's luma), its colours and
    BLUE_GREY giving the hue (a definition's GREY: Noctis's outfit, blue-grey in Tekken 7 where its textures are
    mauve)."""
    base = eff['base']
    t, v, s = eff['textures'], eff['vectors'], eff['scalars']
    colour = t.get('DiffuseMap') or t.get('Diffuse')
    masked = base in MASK_MATERIALS or (not base.startswith('M_CH_AnisoHair') and colour
                                        and t.get('MaskMap') and 'Color01' in v and 'Color02' in v)
    if masked:                               # (M_CH_Aniso_mask, M_CH_Base_machieru_mask and the like too)
        D, Da = textures.linear(colour)
        if grey:
            D = (D * np.array([0.2126, 0.7152, 0.0722], np.float32)).sum(-1, keepdims=True) * BLUE_GREY
        M, Ma = textures.linear(t['MaskMap'])
        M, Ma = _resize_to(M, D.shape[:2]), _resize_to(Ma, D.shape[:2])
        C = _col(v['Color02'])[None, None] + M[..., 0:1] * (_col(v['Color01']) - _col(v['Color02']))
        C = C + M[..., 1:2] * (_col(v['Color03']) - C)
        C = C + M[..., 2:3] * (_col(v['Color04']) - C)
        k = np.maximum(1.0, 1.0 + 20.0 * (C.max(-1, keepdims=True) - 0.9))
        out = D * (1 - Ma[..., None]) + k * D * C * Ma[..., None]
        if 'machieru' in base and t.get('DetalDiffuse'):
            det, _ = textures.linear(t['DetalDiffuse'])
            scale = s.get('Detail_Normal_Scale', 1.0)
            h, w = D.shape[:2]
            yy = ((np.arange(h) + 0.5) / h * scale * det.shape[0]).astype(np.int64) % det.shape[0]
            xx = ((np.arange(w) + 0.5) / w * scale * det.shape[1]).astype(np.int64) % det.shape[1]
            dt = det[yy][:, xx]
            p = s.get('detail_diffuse_pow', 0.0)
            out = out * s.get('Multiply', 1.0) * (dt + p * (1 - dt))
        if 'machieru' in base and textures.exists(t.get('Emissive')):
            lamps = _resize_to(textures.linear(t['Emissive'])[0], D.shape[:2])
            spread = Image.fromarray((lamps[..., 0] * 255 + 0.5).astype(np.uint8)).filter(
                ImageFilter.GaussianBlur(HALO_WIDTH * D.shape[1]))
            out = out + GLOW * _col(v['Color04']) * (lamps + HALO / 255 * np.asarray(spread, np.float32)[..., None])
        return np.clip(out, 0, 1), Da
    if base.startswith('M_CH_AnisoHair'):
        T, Ta = textures.linear(t['ColorTexture'])
        lo_, up_ = s.get('BaseLowerContrast', 0.0), s.get('BaseUpperContrast', 0.0)
        lo = np.clip(lo_, 0, 1)
        sc = (min(up_, 0) + min(lo_, 0) + 1) / (1 - (np.clip(up_, 0, 1) + np.clip(lo_, 0, 1)))
        T = np.clip((T - lo) * sc - min(lo_, 0), 0, 1)
        tips = [x for x in eff.get('fixed', []) if textures.exists(x)]
        if s.get('HairTipsAdd') and tips and s.get('Metallic', 1.0) > 0:     # lighter tips: a gradient along them
            G, _ = textures.linear(tips[0])
            T = np.clip(T + s['HairTipsAdd'] * _resize_to(G, T.shape[:2]), 0, 1)
        return np.clip(T * hair_colour(eff, textures, T.shape[:2])[0], 0, 1).astype(np.float32), Ta
    if base.startswith('M_CH_skin_wet'):
        D, Da = textures.linear(t['Diffuse'])
        if s.get('Hue'):
            D = hue_turn(D, np.float32(2 * np.pi * s['Hue']))
        luma = (D * np.array([0.3, 0.59, 0.11], np.float32)).sum(-1, keepdims=True)
        grey = skin.desaturation(D, s.get('Desaturation', 0.0))
        out = (D + grey * (luma - D)) * s.get('Multiply', 1.0)
        if '_ao' not in base and textures.exists(t.get('Specular')):
            out = out * _resize_to(textures.linear(t['Specular'])[0][..., 2], D.shape[:2])[..., None]
        return np.clip(out, 0, 1), Da
    if eyes.is_tekken7(eff) and textures.exists(t.get('Diffuse')):
        return eyes.tekken7_colour(eff, textures)
    if base in ('M_CH_trans', 'M_CH_simple_trans') and textures.exists(t.get('Diffuse')) and 'Color01' in v:
        D, Da = textures.linear(t['Diffuse'])
        return np.clip(D * _col(v['Color01']), 0, 1), Da
    for slot in ('DiffuseMap', 'Diffuse', 'Diffuse_Map', 'Color', 'ColorTexture'):    # (Diffuse_Map: M_CH_Prop's)
        if textures.exists(t.get(slot)):
            return textures.linear(t[slot])
    for name in sorted(v):                       # no texture but a glow: its colour (Akuma's eyes)
        if 'emissive' in name.lower():
            return np.clip(np.full((32, 32, 3), _col(v[name]), np.float32), 0, 1), None
    return None, None


def albedo_image(rgb, alpha, power=None):
    """The baked albedo as an 8-bit image (RGBA only where some texel is not opaque), encoded as sRGB or, with a
    power, as linear ** power."""
    a = linear_to_srgb(rgb) if power is None else np.clip(rgb, 0, 1) ** power
    a = (a * 255 + 0.5).astype(np.uint8)
    if alpha is not None and (alpha < 1).any():
        a = np.concatenate([a, (np.clip(alpha, 0, 1) * 255 + 0.5).astype(np.uint8)[..., None]], -1)
    return Image.fromarray(a)


# ------------------------------------------------------------------------------------------------ TTT2 side
def pow2_size(w, h, cap=MAX_TEX):
    def p2(x):
        return 1 << max(2, int(round(np.log2(max(4, x)))))
    s = min(1.0, cap / max(w, h))
    return min(cap, p2(w * s)), min(cap, p2(h * s))


class TextureBank:
    """The new textures, numbered from `first` in the order they are made; requests of one key and of the same texels
    share one. They are encoded once they are read (`textures`), on ENCODE_THREADS threads: what fit() halves is encoded
    at the size it ends with only."""

    def __init__(self, first=GIDX_BASE):
        self.first, self.by_key = first, {}
        self.sources, self.formats = [], []             # each texture's image and its block format (nut.py)
        self.reliefs = set()                            # the normal, shine and light maps' indices
        self.kept = set()                               # the indices of textures fit() halves after all others
        self.solid = {}                                 # index -> make_texture's solid (image(): bright hair)
        self.surface = {}                               # index -> mm2 of the body it is drawn on (drawn_on)
        self.pairs = {}                                 # index -> the indices fit() halves with it (together)
        self.copies = {}                                # index -> how often a fight loads it (load_copies; else once)
        self.tints = {}                                 # a tint's colour's index -> its mask's, its palette colours
        self.finer = {}                                 # index -> ((w, h), what makes it): finer_at
        self.encoded, self.same = {}, {}                # index -> its texture; texels -> index
        self.known = {}                                 # what was encoded -> its textures (the bank's copies share it)

    def add(self, key, rgba, fmt, solid=None):
        if key not in self.by_key:
            image = np.ascontiguousarray(np.asarray(rgba, np.uint8))
            relief = key[0] in ('nrm', 'shine', 'light')
            texels = (fmt, relief, solid, image.shape, hashlib.sha1(image).digest())
            if texels not in self.same:
                self.same[texels] = len(self.sources)
                if relief:
                    self.reliefs.add(len(self.sources))
                if solid is not None:
                    self.solid[len(self.sources)] = solid
                self.sources.append(image)
                self.formats.append(fmt)
            self.by_key[key] = self.first + self.same[texels]
        return self.by_key[key]

    def tint(self, name, colour, second, ends):
        """A tint's colour texture (the texture id `colour`, player 1's colours) and its mask -> their ids. second:
        player 2's colours (H, W, 3) uint8, of its size; ends: the two palette colours (colours.tint). Until they are
        encoded, together (tintblocks.py), the mask's texels are player 2's colours, which fit() halves as 1's."""
        i = colour - self.first
        first = self.sources[i]
        second = np.concatenate([second, np.full(second.shape[:2] + (1,), 255, np.uint8)], -1)
        texels = ('tint', self.formats[i], np.asarray(ends).tobytes(), hashlib.sha1(first).digest(),
                  hashlib.sha1(np.ascontiguousarray(second)).digest())
        if texels not in self.same:                     # (its own copy: another material may draw player 1's as it is)
            self.same[texels] = len(self.sources)
            self.tints[len(self.sources)] = len(self.sources) + 1, ends
            self.sources += [first.copy(), second]
            self.formats += [self.formats[i], 0]
        i = self.first + self.same[texels]
        self.by_key[('tint-colour', name)], self.by_key[('tint', name)] = i, i + 1
        return i, i + 1

    @property
    def textures(self):
        """The textures as nut.write takes them."""
        masks = {mask for mask, _ in self.tints.values()}

        def encode(i):
            if i in self.tints:
                mask, ends = self.tints[i]
                return tintblocks.textures(self.sources[i], self.sources[mask], *ends, self.formats[i], 0, 0, MIPS)
            return nut.make_texture(self.sources[i], 0, self.formats[i], mips=MIPS, solid=self.solid.get(i),
                                    fine=i not in self.reliefs),

        def made(i):
            mask, ends = self.tints.get(i, (None, ()))
            texels = [np.ascontiguousarray(self.sources[k]) for k in (i, mask) if k is not None]
            key = (self.formats[i], self.solid.get(i), i in self.reliefs, np.asarray(ends).tobytes(),
                   *((a.shape, hashlib.sha1(a).digest()) for a in texels))
            if key not in self.known:           # (an Improved fighter's face and hair are the plain one's)
                self.known[key] = encode(i)
            return [dict(t, gidx=self.first + k) for t, k in zip(self.known[key], (i, mask))]
        todo = [i for i in range(len(self.sources)) if i not in self.encoded and i not in masks]
        todo.sort(key=lambda i: (i not in self.tints, -self.sources[i].size))       # (what takes longest first)
        if len(todo) > 1:                               # (the encoder's numpy arithmetic lets go of the interpreter)
            with ThreadPoolExecutor(ENCODE_THREADS, thread_name_prefix='encode') as pool:
                done = list(pool.map(made, todo))
        else:
            done = [made(i) for i in todo]
        self.encoded.update({t['gidx'] - self.first: t for made_one in done for t in made_one})
        return [self.encoded[i] for i in range(len(self.sources))]

    def finer_at(self, gid, size, make):
        """The texture id `gid` may have `size` (w, h) texels in an Improved fighter, when that is more than it has:
        make(size) -> them (h, w, 4) at that size or a half, a quarter .. of it, a tint's -> its colour's and its player
        2's. Of several (one texture on two materials) the largest."""
        i = gid - self.first
        now = self.finer[i][0] if i in self.finer else self.sources[i].shape[1::-1]
        if size[0] * size[1] > now[0] * now[1]:
            self.finer[i] = size, make

    def finest(self):
        """A copy of the bank whose textures are as large as finer_at says, only their shapes yet (fit(dry)'s)."""
        out = copy.copy(self)
        out.sources, out.encoded = list(self.sources), {}
        for i, ((w, h), _) in self.finer.items():
            for k in (i, *(self.tints[i][:1] if i in self.tints else ())):
                out.sources[k] = np.broadcast_to(np.uint8(0), (h, w, 4))
        return out

    def improved(self, budget):
        """A copy of the bank with the textures of an Improved fighter, `budget` bytes at most: finest, halved as fit()
        halves them, and only then made."""
        out = self.finest()
        times = out.given_back(out.fit(budget, dry=True), budget)
        made = {}
        for i, ((w, h), make) in self.finer.items():
            size = w >> times.get(i, 0), h >> times.get(i, 0)
            of = (i, self.tints[i][0]) if i in self.tints else (i,)
            if size == self.sources[i].shape[1::-1]:            # (no larger than it was)
                made.update((k, self.sources[k]) for k in of)
            else:
                made.update(zip(of, make(size) if i in self.tints else (make(size),)))
        out.sources = [made[i] if i in made else self.halved(i, times.get(i, 0)) for i in range(len(self.sources))]
        return out

    def drawn_on(self, ids, surface):
        """The textures `ids` are drawn on `surface` mm2 of the body (one on several materials: the most of them)."""
        for i in ids:
            self.surface[i - self.first] = max(surface, self.surface.get(i - self.first, 0.0))

    def size(self, i, times=0):
        """Texture i's bytes with its mips, halved `times` times."""
        h, w = (n >> times for n in self.sources[i].shape[:2])
        return sum(nut.mip_size(self.formats[i], max(1, w >> k), max(1, h >> k)) for k in range(MIPS)
                   if k == 0 or min(w, h) >> (k - 1) > 1)

    def together(self, ids):
        """The textures `ids` are read as one (a colour and the mask that says how it is mixed): fit() halves them
        together."""
        group = {i - self.first for i in ids}
        group |= {j for i in group for j in self.pairs.get(i, ())}
        for i in group:
            self.pairs[i] = group

    def load_copies(self, files):
        """What a fight loads: `files`, the sets of texture ids its files hold. A texture in several of them is loaded
        once for each (a part of a model finds its textures in its own file only: wardrobe.py)."""
        self.copies = collections.Counter(i - self.first for ids in files for i in ids)

    def total(self):
        """The bytes of the textures a fight loads."""
        return sum(self.size(i) * self.copies.get(i, 1) for i in range(len(self.sources)))

    def forget(self, key):
        """The next image asked for under `key` is another (a model's next try: image() would give the last one's)."""
        self.by_key = {k: v for k, v in self.by_key.items() if k[:2] != ('img', key)}

    def keep(self, ids):
        """Keeps only the textures `ids` (numbered again from `first`, in their order) -> {old id: new id}."""
        order = sorted(set(ids))
        new = {old: self.first + i for i, old in enumerate(order)}
        at = {old - self.first: i for i, old in enumerate(order)}
        self.sources = [self.sources[i] for i in at]
        self.formats = [self.formats[i] for i in at]
        self.reliefs = {at[i] for i in self.reliefs if i in at}
        self.kept = {at[i] for i in self.kept if i in at}
        self.solid = {at[i]: v for i, v in self.solid.items() if i in at}
        self.surface = {at[i]: v for i, v in self.surface.items() if i in at}
        self.pairs = {at[i]: {at[j] for j in v if j in at} for i, v in self.pairs.items() if i in at}
        self.copies = {at[i]: v for i, v in self.copies.items() if i in at}
        self.tints = {at[i]: (at[mask], ends) for i, (mask, ends) in self.tints.items() if i in at}
        self.finer = {at[i]: v for i, v in self.finer.items() if i in at}
        self.encoded = {at[i]: dict(t, gidx=self.first + at[i]) for i, t in self.encoded.items() if i in at}
        self.same = {k: at[i] for k, i in self.same.items() if i in at}
        self.by_key = {key: new[v] for key, v in self.by_key.items() if v in new}
        return new

    def fit(self, budget, dry=False):
        """Halves textures until what a fight loads of them (total) fits in `budget` bytes, each time the one with the
        most bytes for each mm2 of the body it is drawn on (drawn_on; a normal or shine map counts twice: a colour's
        edges are seen before a fold's; the kept ones last), with those read with it (together) -> how many were
        halved; dry: none, only {index: how many times fit would halve it}."""
        sizes = {i: self.size(i) * self.copies.get(i, 1) for i in range(len(self.sources))}
        sides = {i: min(a.shape[:2]) for i, a in enumerate(self.sources)}
        groups = {i: self.pairs.get(i) or {i} for i in sides}
        total, times = sum(sizes.values()), collections.Counter()

        def spent(i):
            return (i not in self.kept, sum(sizes[j] for j in groups[i]) * (2 if i in self.reliefs else 1) /
                    self.surface.get(i, 1.0), i)
        while total > budget:
            big = [i for i in sides if sides[i] > 64]
            if not big:
                break
            for i in groups[max(big, key=spent)]:
                if sides[i] <= 64:
                    continue
                times[i] += 1
                total -= sizes[i]
                sizes[i], sides[i] = self.size(i, times[i]) * self.copies.get(i, 1), sides[i] // 2
                total += sizes[i]
        if dry:
            return dict(times)
        self.sources = [self.halved(i, times[i]) if i in times else a for i, a in enumerate(self.sources)]
        self.encoded = {i: t for i, t in self.encoded.items() if i not in times}
        return sum(times.values())

    def given_back(self, times, budget):
        """fit's halvings `times` less the ones `budget` has room to take back: the last texture it halves may be one of
        6 MiB when 1 was too much (Victor ended with 19 of the 23 MiB). Each time the group with the fewest bytes
        for its surface then."""
        times = collections.Counter(times)
        total = sum(self.size(i, times[i]) * self.copies.get(i, 1) for i in range(len(self.sources)))
        while True:
            fits = []
            for i in [i for i in times if times[i]]:
                group = [j for j in self.pairs.get(i) or {i} if times[j]]
                larger = sum(self.size(j, times[j] - 1) * self.copies.get(j, 1) for j in group)
                more = larger - sum(self.size(j, times[j]) * self.copies.get(j, 1) for j in group)
                if total + more <= budget:
                    fits.append((larger * (2 if i in self.reliefs else 1) / self.surface.get(i, 1.0), i, more, group))
            if not fits:
                return dict(times)
            _, _, more, group = min(fits, key=lambda f: f[:2])
            total += more
            times.subtract(group)

    def halved(self, i, times):
        """Texture i's image (h, w, 4) halved `times` times as fit() halves it (each texel the mean of four)."""
        out = self.sources[i]
        for _ in range(times):
            h, w = out.shape[:2]
            out = (out.reshape(h // 2, 2, w // 2, 2, 4).astype(np.float32).mean((1, 3)) + 0.5).astype(np.uint8)
        return out

    def constant(self, rgba, fmt, size=32):
        img = np.zeros((size, size, 4), np.uint8)
        img[:] = rgba
        return self.add(('const', tuple(int(x) for x in rgba), fmt), img, fmt)

    def image(self, key, im, fmt, alpha, solid=None, cap=MAX_TEX, apart=False):
        """solid: the alpha test's reference of an image with its colours filled in under its alpha (bright hair: bake.
        fill_under): colour and alpha resized apart (an RGBA resize weighs colours by alpha: black where it is 0), its
        mips kept opaque (nut.make_texture); apart: resized apart alone (a definition's fill_under: at the bank's size
        one texel in ten round Angel Jin's feathers came out black, grey dashes along their edges); cap: its longest
        side at most. The others' clear texels take the drawn ones' colour beside them after the resize, as TTT2's own
        textures hold it (Nina's hair 167 in its gaps, 166 beside them; ours 20 beside 51: the filter between two texels
        and the mips drew a dark rim round every strand, hole and lash)."""
        if ('img', key, fmt, alpha) not in self.by_key:
            self.add(('img', key, fmt, alpha), self.sized(im, alpha, solid is not None or apart, cap), fmt, solid=solid)
        return self.by_key[('img', key, fmt, alpha)]

    @staticmethod
    def sized(im, alpha, apart=False, cap=MAX_TEX, size=None):
        """image()'s texels (H, W, 4) uint8; size: their (w, h), not cap's."""
        im = im.convert('RGBA')
        size = size or pow2_size(*im.size, cap=cap)
        if not apart:
            a = np.array(im.resize(size, Image.LANCZOS))
            if alpha and (a[..., 3] < CLEAR).any():
                from ..tekken8 import bake as bake8
                a[..., :3] = bake8.fill_under(a[..., :3].astype(np.float32), a[..., 3] >= CLEAR) + 0.5
        else:
            a = np.array(Image.merge('RGBA', [c.resize(size, Image.LANCZOS) for c in im.split()]))
        if not alpha:
            a[..., 3] = 255
        return a

    def normal(self, key, im, cap=MAX_TEX):
        """A Tekken 7 normal map (R = X, G = Y towards +v) -> TTT2's BC3 layout (A = X, G = Y towards -v), its longest
        side cap at most."""
        if ('nrm', key, cap) in self.by_key:
            return self.by_key[('nrm', key, cap)]
        return self.add(('nrm', key, cap), self.relief(im, pow2_size(*im.size, cap=cap)), 2)

    @staticmethod
    def relief(im, size):
        """normal()'s texels (h, w, 4) at `size` (w, h)."""
        a = np.array(im.convert('RGB').resize(size, Image.LANCZOS))
        out = np.zeros((*size[::-1], 4), np.uint8)
        out[..., 3] = a[..., 0]
        out[..., 1] = 255 - a[..., 1]
        return out


def other_bones(plain, own):
    """Why a model of skeleton `own` cannot be drawn by the skeleton `plain` of the same fighter's plain model, or None:
    the chains of its clothes are found on the vertices it has, and another number of them would be other bones under
    the same numbers. (Where those lie and what they hang from, as one of Clive's shoulder plate does from another bone
    of the body, is no matter: its clothes are skinned to the plain one's, cloth_like.give.)"""
    if list(plain['names']) != list(own['names']) or list(plain['opt']) != list(own['opt']):
        return 'its bones are others than the plain model\'s (%d for %d)' % (len(own['names']), len(plain['names']))
    a, b = (bone.world_matrices(s)[:, :3, 3] for s in (plain, own))
    number = [int((re.search(r'OPT(\d+)', name) or [0, 0])[1]) for name in own['names']]
    clothes = [cloth.OPT_FIRST <= n < cloth.OPT_END for n in number]
    far = np.where(clothes, 0.0, np.linalg.norm(a - b, axis=1))
    i = int(far.argmax())
    return 'its bone %s is %.0f mm from the plain model\'s' % (own['names'][i], far[i]) if far[i] > BONE_SHIFT else None


def outfit_halves(meshes, d, bon):
    """The upper and lower half a body's costume is parted in (wardrobe.own_pieces), or {}: it stays whole."""
    from . import wardrobe
    if wardrobe.source_of(d) is None:
        return {}
    return wardrobe.own_pieces(dict(meshes=meshes), d.CODE, bon, wardrobe.splits(d))


def texture_files(meshes, d, bon, pieces):
    """The sets of texture ids in the files a body's textures end in: the body's own, and its costume's upper and lower
    half's where it is parted in two (`pieces`: outfit_halves; what both halves draw is in both files)."""
    from . import wardrobe
    worn = {id(m) for m in wardrobe.outfit_meshes(dict(meshes=meshes), d.CODE, bon)} if pieces else set()
    parts = [[m for m in meshes if id(m) not in worn]] + list(pieces.values())
    return [wardrobe.texture_ids(dict(meshes=p)) for p in parts]


def find_mesh(model, name):
    for m in model['meshes']:
        if m['name'] == name:
            return m
    raise ValueError('the donor model has no mesh %s' % name)


def load_templates(archives, templates, texture_sources):
    """Material templates from the donor's files. templates: {kind: (entry name or key, mesh name, polygon)};
    texture_sources: NUTs (names or keys) holding the templates' textures (a later one wins).
    -> {kind: (material, vertex type, slots [{'fmt', 'mean' RGBA or None, 'texture' (its NUT texture) or None}])}"""
    def read(ref):
        return archives.read(key_of(ref) if isinstance(ref, str) else ref)
    found = {}
    for src in texture_sources:
        for t in nut.read(read(src))['textures']:
            found[t['gidx']] = t
    models, out = {}, {}
    for kind, (src, mesh_name, poly_index) in templates.items():
        if src not in models:
            models[src] = nud.read(read(src))
        poly = find_mesh(models[src], mesh_name)['polys'][poly_index]
        slots = []
        for t in poly['materials'][0]['textures']:
            tex = found.get(t['id'])
            mean = nut.decode(tex).reshape(-1, 4).mean(0).round().astype(int) if tex is not None else None
            slots.append(dict(fmt=tex['fmt'] if tex is not None else 0, mean=mean, texture=tex))
        out[kind] = (copy.deepcopy(poly['materials'][0]), poly['vtype'], slots)
    return out


# draw order in a mesh ('glow_add': a summon added to the picture, 'glow_blend': one blended over it, 'glow_cut': an
# unlit alpha-tested one, a lace model's pictures: lace8.py)
ORDER = {'mouth': 0, 'skin': 0, 'cloth': 0, 'glow': 0, 'glow_cut': 0, 'colour': 0.5, 'eye': 1, 'hair': 2,
         'shade': 2.5, 'overlay': 3, 'lash': 3, 'lens': 3, 'glow_add': 3, 'glow_blend': 3}
# TTT2's own blended layers of a face, Jun's: the dark over the top of the eyes and the lashes (drawn on both sides,
# where a definition's 'overlay', her brow, is drawn from the front alone: closing lids turn their lashes over)
FACE_LAYERS = {'shade': ('jun.nud', 'cha:kao_O_OBJ', 4), 'lash': ('jun.nud', 'cha:kao_O_OBJ', 5)}
WRAP_REPEAT = 1                 # a NUD texture's wrap mode that repeats (the templates' 3 clamps)
HOLES = 0.002                   # cloth cut by its alpha has holes from this share of its colour texture on (lace;
                                # Kazumi's belt medal: 0.015)


def normal_slot(slot):
    """Whether a template's texture slot (load_templates) holds a normal map: any BC3 texture with R and B empty, G and
    A near a flat normal's (TTT2's layout: R = 0, G = Y, B = 0, A = X; Jun's jacket's, the cloth template's, averages G
    117)."""
    m = slot['mean']
    if m is None:
        return False
    return slot['fmt'] == 2 and m[0] < 8 and m[2] < 8 and abs(m[1] - 128) < 32 and abs(m[3] - 128) < 32


def outer_sheet(prim):
    """A lens's section without the triangles that face the eye. Tekken 7's glasses are two sheets 0.4 mm apart (Leroy);
    the inner one is never seen from in front, and in ray traced light the lamps' rays from the outer one hit it here
    and there: dark specks all over the glass."""
    outwards = prim['nrm'][prim['tris']][..., 2].sum(1) > 0
    return dict(prim, tris=prim['tris'][outwards]) if outwards.any() else prim


def tips_first(prim):
    """Whether a hair's cards run from their tips at v = 0 to their roots (v rising with the vertices' height), as
    Tekken 8's do; TTT2's hair runs from its roots at v = 0 (its hair shader's second texture ramps down v)."""
    used = np.unique(prim['tris'])
    v, y = prim['uv'][used, 1], prim['pos'][used, 1]
    return bool(v.std() > 0 and y.std() > 0 and np.corrcoef(v, y)[0, 1] > 0)


def classify(name, base, alpha):
    """What a Tekken 7 material becomes when the definition's MATERIALS does not say: (template kind, normal map?,
    alpha-tested?) or None (left out), from its parent material `base` and its name; alpha: its colour texture's
    alpha (None: opaque, or the game does not cut the material by it)."""
    n = name.lower()
    if base in ('M_CH_Eye_ADD', 'M_CH_tear', 'M_CH_lip') or 'tear' in n.split('_') or n.endswith('_add'):
        return None                                   # reflections and wet layers over the eyes, the lips' gloss (its
                                                      # shader only adds light: drawn as a blended layer it hid the
                                                      # lips painted on the face under a flat grey sheet)
    if base.startswith('M_CH_Eye_IN') or n.endswith(('_eyes', '_eye')) or '_eyes_' in n:
        return ('eye', False, False)
    if 'teeth' in n:
        return ('mouth', False, False)
    if 'mouth' in n or 'tongue' in n:
        return ('mouth', True, False)
    if base.startswith('M_CH_skin_wet') or '_skin_' in n:      # (Kunimitsu II's face: MI_CH_knm_knm_face)
        return ('skin', True, False)
    if base in ('M_CH_trans', 'M_CH_simple_trans', 'M_CH_trans_mrz'):
        return ('overlay', False, True)                # eyebrows, lashes, shadow: blended over the face
    if base.startswith('M_CH_AnisoHair'):              # (Negan's lashes too)
        return ('overlay' if 'lash' in n else 'hair', False, True)
    holes = alpha is not None and float((alpha < 0.5).mean()) > HOLES
    return ('cloth', True, holes)
VERTEX_BUDGET = 42000           # vertices of a fighter's model the game skins: each frame it streams the skinned
                                # vertices of the fighters on screen (and some stages' animals) into a stream-out
                                # buffer, 80 bytes each, and in a match's first frame those of all four (the port
                                # makes the buffers 28 MiB: roster.cpp; its own fighters have 20-34k): over it, added
                                # 2P colour layers are left out, the largest first (a definition's VERTEX_BUDGET: its
                                # own, Noctis's with his weapons; its DECIMATE: a Tekken 7 model decimated to fit)
ADD_BLEND = (1, 2)              # (src, dst) of an added 2P colour layer: added to the picture (the game's own lit
                                # additive parts: uju_upb_boss, the mozi letters)
ADD_NORMAL = (0.0, 1.0, 0.0)    # the normal an added 2P colour layer is lit by (the model's up; skinned, it turns with
                                # its bones): stages light from above, and lit by its sheets' own normals Angel Jin's
                                # near wing (its side away from the light) stayed gold in player 2's colours
ADD_OFFSET = 0.25               # mm: how far an added 2P colour layer sits off the polygon it covers (a sheet seen at
                                # an angle shows its layers that much aside: at 1 mm Angel Jin's P2 feathers had a gold
                                # line along one edge, where the layer missed its feather, and a lilac one along the
                                # other, where it added to the feather under it)
# a Tekken 8 part's share of the vertices it gives up to the budget against the body's 1 (decimate.decimate's
# part_weights; by the tag's first three letters, a definition's TEKKEN8['part_weights'] first): the face's eyes,
# lips and nose keep their shapes at 0.3, the hair's cards their strands at 0.7 (Reina 77.8k -> 26.9k: body 10.4k,
# face 8.2k, hair 8.3k), a beard's its few at 0.2 (Victor's 4.3k cards as a body part: 2k with holes)
PART_WEIGHTS = {'fac': 0.3, 'har': 0.7, 'fah': 0.2}
# the classes of a Tekken 8 costume's other parts (not the face, the hair or the weapons: decimate.decimate's
# classes; a definition's TEKKEN8['part_classes'] over them): each skin material keeps at least 0.4 of its vertices
# and each large piece (a bikini top, a sarong, a jacket) 0.25 while anything else can give, each small piece (a
# bead, a stud, a buckle) 6 + 0.5 per mm of its length. Without them the errors took the smooth skin first (the
# cheapest to take) and the small pieces' locks held: Miary Zo's skin 10.5k -> 680 vertices (a see-through chest,
# faceted limbs); Reina's hands 2406 -> 267. A point of a piece lying on the skin or another piece moves by at most
# 'lying' times its height over it (her straps under the bust and the band's lower edge had sunk into the skin,
# hidden) and any point of a piece not small by 'reach' mm, of the skin by 'skin_reach' mm (a floor says how many
# vertices, not where: her bikini top's bounded points had taken its floor and its cups flattened by 14 mm). The face
# and the hair pay for what the body needs past its floors: Reina's and Azucena's keep what they had at these; a
# definition whose costume is most of what is seen can hold it closer (Miary Zo's 'reach'), or reduce its wires as
# whole rings ('tubes': decimate.py's Wires; Miary Zo's necklace)
PART_CLASSES = {'skin': 0.4, 'big': 0.25, 'small': 0.5, 'lying': 1.0, 'reach': 4.0, 'skin_reach': 1.0}
TRIMMINGS = 100                 # (a Tekken 7 costume's: 'few')
# the classes of a Tekken 8 costume's hair (decimate.decimate's; a definition's TEKKEN8['hair_classes'] over them): its
# cards' strips are reduced as strands (decimate.py's Hair strands), their rows within 5 mm of the bends (centre
# parting, curved fringe, crown) while anything else can give. Collapsed like any surface, Miary Zo's 440 strips
# kept 3..23 vertices each (her 38996 -> 5099, 2060 of them tufts hidden at the back): straight planks from root to
# tip, a fringe lock over her right eye, chords through the skull (the scalp showing at the crown)
HAIR_CLASSES = {'strands': 5.0}
HAIR_SOLID_REF = 85             # bright hair's alpha test reference when its material names none (Tekken 8's 1/3)


def clear_of_dissolve(ref):
    """An alpha test reference the converter writes, kept off a dissolving material's (lace8.DISSOLVE_REF, which the
    runtime raises while that summon fades: title/summon_fade.h): a step under it (Tekken 7's 0.42 -> 107)."""
    from . import lace8
    return ref - 1 if ref == lace8.DISSOLVE_REF else ref
LAYER_MARGIN = 2                # texels round the texels a 2P colour layer draws (its alpha test) whose triangles it
                                # keeps: its next mip level reaches so far (at fighting distance a texel is about a
                                # pixel at 1440p, 2 at 720p; a level further down only a thin rim could differ)
MOST_TRIANGLES = 16000          # a NUD polygon's strip holds 65535 indices (4 a triangle at worst: 3 and a restart):
                                # a section with more triangles is drawn as several polygons (bands)
LAYER_SLACK = 200               # vertices: a Tekken 8 model this far under the budget or over it (its layers trimmed:
                                # convert) is decimated again to fit it


def bands(prims):
    """The prims, each with more than MOST_TRIANGLES triangles split into bands of its triangles by height (their
    centres' Y, as many bands as it takes; the vertex arrays shared): Angel Jin's body is one material of 35k
    vertices, whose strip ran past 65535 indices."""
    for prim in prims:
        tris = prim['tris']
        if len(tris) <= MOST_TRIANGLES:
            yield prim
            continue
        order = np.argsort(prim['pos'][tris].mean(1)[:, 1], kind='stable')
        for part in np.array_split(order, -(-len(tris) // MOST_TRIANGLES)):
            yield dict(prim, tris=tris[np.sort(part)])


CARD_FLAT = 0.4                 # a card (cross_cards): its points' spread along its normal at most this share of its
                                # width
CROSS_NEAR = 120.0              # mm: another piece's point this near a card's plane (and over it) lies over it
                                # (cross_cards)
CROSS_MARGIN = 20.0             # mm: ... or this far past its side edges
CROSS_TAPER = 150.0             # mm: a crossed card's copy grows from nothing at the edge of what lies over it to its
                                # width


def flat_cards(prim, min_length):
    """The cards of a prim of at least `min_length` mm: its pieces (its triangles' connected sets, points at one place
    joined) whose points lie in a plane (CARD_FLAT) -> [(vertex indices, centre, long axis, normal)]."""
    tris = np.asarray(prim['tris'], np.int64)
    used = np.unique(tris)
    parent = {int(v): int(v) for v in used}

    def root(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    def join(a, b):
        ra, rb = root(int(a)), root(int(b))
        if ra != rb:
            parent[ra] = rb
    at = {}
    for v in used:                               # (Tekken's sections split a card's vertices at its UV seams)
        key = tuple(np.round(prim['pos'][v], 2))
        if key in at:
            join(v, at[key])
        else:
            at[key] = int(v)
    for a, b, c in tris:
        join(a, b)
        join(b, c)
    groups = collections.defaultdict(list)
    for v in used:
        groups[root(int(v))].append(int(v))
    out = []
    for members in groups.values():
        sel = np.array(sorted(members), np.int64)
        q = prim['pos'][sel].astype(np.float64)
        centre = q.mean(0)
        _, _, axes = np.linalg.svd(q - centre, full_matrices=False)
        if len(axes) < 3:
            continue
        spread = np.ptp((q - centre) @ axes.T, axis=0)
        if spread[0] >= min_length and spread[2] <= CARD_FLAT * spread[1]:
            out.append((sel, centre, axes[0], axes[2]))
    return out


def _covered(prim, sel, centre, along, normal, others):
    """Where a card (flat_cards) lies under the prim's other pieces: the stretch of its long axis (from its centre, in
    mm) that points of `others` (vertex indices) lie over (within its width + CROSS_MARGIN across it and CROSS_NEAR of
    its plane) -> (lowest, highest) or None."""
    across = np.cross(normal, along)
    q = prim['pos'][sel][:, :3].astype(np.float64) - centre
    s, a = q @ along, q @ across
    d = prim['pos'][others][:, :3].astype(np.float64) - centre
    os_, oa, on = d @ along, d @ across, d @ normal
    over = ((np.abs(oa) <= np.ptp(a) / 2 + CROSS_MARGIN) & (np.abs(on) <= CROSS_NEAR)
            & (os_ >= s.min()) & (os_ <= s.max()))
    return (float(os_[over].min()), float(os_[over].max())) if over.any() else None


def cross_cards(prim, min_length, log=None):
    """A prim whose cards (flat_cards) of at least `min_length` mm each get a copy turned a right angle about their long
    axes (through their centres) where they hang free of the prim's other pieces (_covered): a crossed card, seen from
    any side at least half as wide as it is, its edge-on half a line along the other's middle (hidden in it). Where
    the other pieces lie over it the card is left alone (turned there, a copy stood out through them: lines above the
    folded wing, planks across its coverts); the copy grows from nothing at their edge to the card's whole width
    CROSS_TAPER on (no straight edge across a feather). A definition's TEKKEN8['cross_cards']: Angel Jin's longest wing
    feathers lay edge-on to the camera in his stance (his folded wings' cards face 38 degrees off his left-right axis),
    long thin straight lines on the screen below his coverts; turned alone, they went edge-on in other poses and moves.
    The prim's vertex arrays are copied, the copies' vertices added after its own (a part's prims share their vertex
    arrays)."""
    n = len(prim['pos'])
    cards = flat_cards(prim, min_length)
    if not cards:
        if log is not None:
            log('  material %s: no card of %d mm or more to cross' % (prim['material'], min_length))
        return prim
    keys = [k for k, v in prim.items() if k != 'tris' and isinstance(v, np.ndarray) and len(v) == n]
    extra = {k: [] for k in keys}
    tris = [np.asarray(prim['tris'], np.int64)]
    in_card = np.zeros(n, bool)
    for sel, _, _, _ in cards:
        in_card[sel] = True
    others = np.setdiff1d(np.unique(tris[0]), np.flatnonzero(in_card))
    first, crossed = n, 0
    for sel, centre, along, normal in cards:
        q = prim['pos'][sel][:, :3].astype(np.float64) - centre
        s = q @ along
        cover = _covered(prim, sel, centre, along, normal, others)
        if cover is None:                            # (free all along: crossed whole)
            grow = np.ones(len(sel))
        elif s.max() - cover[1] >= cover[0] - s.min():   # (its free end the one further along its axis)
            grow = np.clip((s - cover[1]) / CROSS_TAPER, 0.0, 1.0)
        else:
            grow = np.clip((cover[0] - s) / CROSS_TAPER, 0.0, 1.0)
        local = np.full(n, -1, np.int64)
        local[sel] = np.arange(len(sel))
        mine = tris[0][np.isin(tris[0][:, 0], sel)]     # (a piece's triangles: all three corners in it)
        mine = mine[(grow[local[mine]] > 0).any(1)]     # (those with some width)
        if not len(mine):
            continue
        used = np.unique(mine)
        part = local[used]
        k = np.array([[0.0, -along[2], along[1]], [along[2], 0.0, -along[0]], [-along[1], along[0], 0.0]])
        rot = np.eye(3) + k + k @ k                  # (a right angle about `along`: Rodrigues' rotation)
        for key in keys:
            a = prim[key][used].copy()
            if key == 'pos':
                d = q[part]
                lengthwise = np.outer(d @ along, along)
                a[:, :3] = centre + lengthwise + ((d - lengthwise) * grow[part, None]) @ rot.T
            elif key in ('nrm', 'tan'):
                a[:, :3] = a[:, :3].astype(np.float64) @ rot.T
            extra[key].append(a)
        to = np.full(n, -1, np.int64)
        to[used] = first + np.arange(len(used))
        tris.append(to[mine])
        first += len(used)
        crossed += 1
    if not crossed:
        return prim
    out = dict(prim, tris=np.concatenate(tris))
    for key in keys:
        out[key] = np.concatenate([prim[key]] + extra[key])
    if log is not None:
        log('  material %s: %d cards of %d mm or more crossed where nothing lies over them (%d vertices added)' % (
            prim['material'], crossed, min_length, first - n))
    return out


def layer_rows_gain(rows, height):
    """A definition's TEKKEN8['layer_rows'] for one material, ((row, gain), ...) with row 0 the top of its texture and
    1 its bottom: each texel row's gain on the material's added layer (linear between the rows given, the nearest
    one's beyond them), for a texture `height` texels high -> (height,) floats."""
    at = (np.arange(height) + 0.5) / height
    return np.interp(at, [float(r) for r, _ in rows], [float(g) for _, g in rows])


def flat_normals(verts, normal):
    """One normal (and a tangent frame round it) for every vertex of a NUD vertex array (in place): a material lit
    alike all over by what its normals take (an unlit sheet's cards facing every way took TTT2's hit light one card
    at a time: Angel Jin's wings striped salmon and sage in hits)."""
    up = np.asarray(normal, np.float64)
    up = up / np.linalg.norm(up)
    across = np.cross([0.0, 0.0, 1.0], up) if abs(up[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
    across /= np.linalg.norm(across)
    verts['nrm'][:, :3] = up
    verts['nrm'][:, 3] = 1.0
    if 'tan' in verts.dtype.names:
        verts['tan'][:, :3] = across
        verts['tan'][:, 3] = 1.0
        verts['bitan'][:, :3] = np.cross(up, across)
        verts['bitan'][:, 3] = 1.0


def layer_sides(pos, nrm, tris):
    """The triangles of an added layer's two sides (model(): each a hair off its side of a two-sided sheet, along the
    vertex normals and against them) -> (front, back), each wound to face the way its side lies: a triangle wound
    against its corners' normals (a curled sliver at a feather's edge) turned on the front, the others on the back.
    (Wound as the base, such a triangle's layer was drawn only where its side faced away, a hair behind the base: his
    P2 wings' feathers showed gold hairlines along their edges.)"""
    p = np.asarray(pos, np.float64)[:, :3]
    face = np.cross(p[tris[:, 1]] - p[tris[:, 0]], p[tris[:, 2]] - p[tris[:, 0]])
    against = (face * np.asarray(nrm, np.float64)[:, :3][tris].sum(1)).sum(1) < 0
    turned = tris[:, [0, 2, 1]]
    return np.where(against[:, None], turned, tris), np.where(against[:, None], tris, turned)


def drawn_elsewhere(d, parts, armed):
    """The tags of the costume's parts (tag, mesh path) that are drawn otherwise: a weapons' mesh (armed: weapon_parts';
    Victor's ex0) or a prefab's (convert/prefabs8.py: Angel Jin's wings, on their own rig)."""
    from . import prefabs8
    elsewhere = {p.lower() for _, p in armed} | {m['mesh'].lower() for m in prefabs8.models(d)}
    return {tag for tag, path in parts if path.lower() in elsewhere}


def weapon_parts(weapons):
    """[(tag, mesh path)] of a Tekken 8 fighter's weapon meshes (its WEAPONS' 'mesh', each once, in order): parts
    'wpn0', 'wpn1', ... of its model (tekken8_model), re-posed and decimated with the costume."""
    out = []
    for w in weapons:
        if w.get('mesh') and w['mesh'] not in [p for _, p in out]:
            out.append(('wpn%d' % len(out), w['mesh']))
    return out


def colours_over(colours, overrides):
    """A costume's colours object (either game's material.costume_colours) with a definition's {material name:
    {parameter: value}} put over it (TEKKEN8['colours_2p'], TEKKEN7['colours']), the costume's own left as it is."""
    out = {k: dict(v) if isinstance(v, dict) else v for k, v in (colours or {}).items()}
    for name, params in overrides.items():
        out.setdefault(name, {}).update(params)
    return out


def tekken8_model(source, d, donor, log=print, weapons=(), cache=None, fill=None, improved=False):
    """A Tekken 8 fighter's costume (d.TEKKEN8: its 'costume' and 'costume_2p', tekken8.costume's names, or 'parts'
    and 'merge_order'; 'colours_2p': its own of player 2's colours, colours_over) as the model dict
    (load_tekken7_model's shape), with its weapons' meshes (weapon_parts), reduced to the vertex budget (leaving room
    for the 2P colour layers: decimate.vertex_target) and posed like the donor's skeleton (skeleton.repose) -> (model,
    parts [(tag, mesh path)], player 1's colours, player 2's or None).
    cache: a dict keeping the model as loaded for a second call (convert's), with `fill` (_fill_target) or for another
    vertex budget (improved: IMPROVED_VERTICES)."""
    from . import decimate, rims
    spec = d.TEKKEN8

    def target_of(k):
        """The vertices the parts are decimated to, and the budget they come from: without what comes after them."""
        from . import prefabs8, snakes8          # (her snakes' meshes; its summoned creatures')
        budget = IMPROVED_VERTICES if improved else getattr(d, 'VERTEX_BUDGET', VERTEX_BUDGET)
        budget -= snakes8.vertices(d) + prefabs8.vertices(d)
        return decimate.vertex_target(k, spec.get('layer_add', ()), budget=budget), budget
    if cache is not None and 'tekken8' in cache:
        k, parts, colours, colours_2p, weights, target, poses, source_index = cache['tekken8']
        if improved:                             # (the whole model may be within it: Angel Jin's)
            target = min(target_of(k)[0], decimate.count(k))
            cache['target'] = target
        return _tekken8_decimated(k, d, donor, log, weights, target, poses, source_index, fill,
                                  cache['measured']), parts, colours, colours_2p
    worn = {}
    if spec.get('parts'):
        parts, merge_order = list(spec['parts']), list(spec.get('merge_order') or [t for t, _ in spec['parts']])
        colours = source.costume(d, spec['costume'])['colours'] if spec.get('costume') else None
    else:
        costume = source.costume(d, spec.get('costume', '1p'))
        parts, merge_order, colours = list(costume['parts']), list(costume['merge_order']), costume['colours']
        for tag, path in costume.get('static') or []:
            if tag in d.MESHES:
                worn[tag] = costume['scales'][tag]
                parts.append((tag, path))
                merge_order.append(tag)
            else:
                log('  %s (%s): a rigid item of the costume, left out (the definition\'s MESHES do not name it)' % (
                    path.split('/')[-1], tag))
    colours_2p = source.costume(d, spec['costume_2p'])['colours'] if spec.get('costume_2p') else None
    if spec.get('colours_2p'):      # (the definition's: over player 1's where Tekken 8 has none, else over player 2's)
        colours_2p = colours_over(colours_2p or colours, spec['colours_2p'])
    armed = weapon_parts(weapons)                # (bound to other rigs: re-bound to the costume's as its parts)
    twice = drawn_elsewhere(d, parts, armed)
    parts = [p for p in parts if p[0] not in twice]
    merge_order = [tag for tag in merge_order if tag not in twice]
    parts, merge_order = parts + armed, merge_order + [tag for tag, _ in armed]
    k = source.load_model(parts, merge_order, log=log, worn=worn)
    # the materials the definition leaves out (MATERIALS None: the tear lines, the eyes' shadow shells) go before
    # decimating: model.py drops them, and the vertices the decimation left them were lost (Miary Zo's 210)
    left = {name for name, kind in getattr(d, 'MATERIALS', {}).items() if kind is None}
    if any(p['material'] in left for p in k['prims']):
        k = dict(k, prims=[p for p in k['prims'] if p['material'] not in left])
    k = rims.close(k, log)
    log('  Tekken 8 model: %d bones, %d sections, %d vertices (%s)' % (
        len(k['bones']['names']), len(k['prims']), decimate.count(k),
        ', '.join('%s %d' % (tag, decimate.count({'prims': [p for p in k['prims'] if p['part'] == tag]}))
                  for tag, _ in parts)))
    own = spec.get('part_weights', {})
    weights = {tag: own.get(tag, PART_WEIGHTS.get(tag[:3], 1.0)) for tag, _ in parts}
    target, budget = target_of(k)
    log('  vertex target %d (the budget %d less room for 2P colour layers; part weights %s)' % (
        target, budget, ', '.join('%s %.1f' % (tag, weights[tag]) for tag, _ in parts)))
    # a small part the passes would leave a sliver of (each pass takes up to decimate.MOST_REMOVED of every part not
    # yet stuck, whatever its weight: Miary Zo's horn, 2213 -> 75): decimated alone to its TEKKEN8['part_vertices']
    # count first, then kept as it is (the vertices it keeps over the sliver come from the parts still free in the
    # last passes: her face)
    # bent test poses (elbows, knees, ... turned: skeleton.bend_poses): the decimator keeps the vertices where the
    # skin folds when they bend (without them a bent elbow or knee is a flat plank from the shoulder or hip)
    poses = skeleton.bend_poses(k['bones'])
    sources_of = source
    source = None
    for tag, n in sorted((spec.get('part_vertices') or {}).items()):
        if tag not in weights:
            continue
        for _ in range(4):                       # (a first pass also welds the other parts' equal wedges, which
            size = decimate.count({'prims': [p for p in k['prims'] if p['part'] == tag]})   # count to its target)
            if size <= n:
                break
            k = decimate.decimate(k, decimate.count(k) - (size - int(n)),
                                  {t: 1.0 if t == tag else 0.0 for t in weights}, log=log, poses=poses)
            source = k['source'] if source is None else source[k['source']]
        weights[tag] = 0.0
    if spec.get('covered'):                      # (the surfaces under a costume's own plates: covered.py)
        from . import covered
        paths_, materials_, textures_ = sources_of.material_paths(parts), sources_of.materials(), sources_of.textures()

        def luma(name):
            rgb, _ = sources_of.bake_albedo(materials_.effective(paths_[name], colours), textures_)
            return linear_to_srgb(np.clip(rgb, 0, 1)) @ np.array((0.3, 0.6, 0.1), np.float32)
        k, shown = covered.mark(k, spec['covered'], poses, luma, log=log)
        if cache is not None:
            cache['shown'] = shown
    if spec.get('skin_occlusion') and cache is not None:     # (skin the costume shades: occlusion.py)
        cache['occlusion'] = occlusion.mark(k, spec['skin_occlusion'], log=log)
    if cache is not None:
        cache['tekken8'] = (k, parts, colours, colours_2p, weights, target, poses, source)
        cache['target'] = target
    measured = cache.setdefault('measured', {}) if cache is not None else None
    return (_tekken8_decimated(k, d, donor, log, weights, target, poses, source, known=measured), parts, colours,
            colours_2p)


def _counts(k):
    """The vertices of each material of model dict k (decimate.count's)."""
    out = collections.Counter()
    for p in k['prims']:
        out[p['material']] += len(np.unique(p['tris']))
    return out


def _fill_target(decimated, target, fill, log):
    """convert's second try: the decimation of target `target` (decimated(target) -> model dict) whose model with its
    2P colour layers comes within LAYER_SLACK / 2 of fill['budget'], by the last try's measures (fill: its 'target',
    'total' (vertices in the end), 'counts' (_counts of its decimated model) and 'layers' (each layered material's
    trimmed layer vertices)): a material's layer takes the share of its vertices it took then -> the model dict
    (fill['used']: the target it was decimated to)."""
    share = {m: n / float(max(fill['counts'].get(m, 0), 1)) for m, n in fill['layers'].items()}

    def total(k):                                # (what the model would end with)
        now = _counts(k)
        return fill['total'] + sum((now[m] - fill['counts'].get(m, 0)) * (1.0 + share.get(m, 0.0))
                                   for m in set(now) | set(fill['counts']))
    goal = fill['budget'] - LAYER_SLACK // 2
    seen = [(fill['target'], fill['total'])]
    for _ in range(3):
        k = decimated(target)
        fill['used'] = target
        got = total(k)
        log('  vertex target %d: the model ends with about %d vertices of the budget %d (the 2P colour layers '
            'trimmed)' % (target, got, fill['budget']))
        if abs(got - goal) <= LAYER_SLACK // 2:
            break
        (t0, n0), seen = seen[-1], seen + [(target, got)]
        slope = (got - n0) / float(target - t0) if target != t0 else 1.0
        target = int(round(target + (goal - got) / min(max(slope, 1.0), 2.0)))
    return k


def _tekken8_decimated(k, d, donor, log, weights, target, poses, source, fill=None, known=None):
    """tekken8_model's loaded model k decimated to `target` (the costume's parts but the face, the hair and the
    weapons with PART_CLASSES, the face with the definition's TEKKEN8['face_classes'] if any, the hair with
    HAIR_CLASSES; with `fill` to the target _fill_target finds) and re-posed; source: its vertices' numbers as loaded,
    or None when they are k's; known: decimate's."""
    from . import decimate
    spec = d.TEKKEN8
    own = dict(PART_CLASSES, **spec['part_classes']) if 'part_classes' in spec else PART_CLASSES
    classes = {tag: own for tag in weights if tag[:3] not in PART_WEIGHTS and not tag.startswith('wpn')}
    if 'face_classes' in spec:
        classes.update((tag, spec['face_classes']) for tag in weights if tag[:3] == 'fac')
    hair = dict(HAIR_CLASSES, **spec['hair_classes']) if 'hair_classes' in spec else HAIR_CLASSES
    classes.update((tag, hair) for tag in weights if tag[:3] in ('har', 'fah'))

    def decimated(t):
        out = decimate.decimate(k, t, weights, log=log, poses=poses, classes=classes, known=known)
        if 'free' in k and out is not k:         # (a definition's TEKKEN8['covered'])
            from . import covered
            out = covered.trim(out, k['free'], k.get('under'))
        return out
    if fill is None:
        out = decimated(target)
    else:
        out = _fill_target(decimated, fill['target'] + fill['room'], fill, log)
    if out is k:                                 # (within the target already: k, whose own parts stay as they are for
        out = dict(k, prims=copy.deepcopy(k['prims']))      # .. another call: the importer changes a model's in place)
        if source is not None:
            out['source'] = source
    elif source is not None:                     # (the vertices' numbers as loaded: tekken8/cloth.py)
        out['source'] = source[out['source']]
    return skeleton.repose(out, donor, log=log)


def weapon_bones(weapons):
    """The extra bones a Tekken 8 fighter's weapons take: a bone and its points each."""
    return sum(1 + len(w.get('points', {})) for w in weapons)


def weapon_point(k, skel, w, where, world, weights):
    """The model-space position (mm) of a Tekken 8 weapon's point (convert/summons8.py): 'origin' (the weapon
    bone's), 'tip' (its mesh's vertex farthest from it: Miary Zo's horn), {'along': (bone, bone), 'cm': x} (x cm past
    the second TTT2 bone on the line from the first), {'offset': (x, y, z)} (mm in the weapon's frame: its Tekken 8
    joint's, as the fighter's hit boxes give them: Victor's)."""
    if where == 'origin':
        return world[:3, 3]
    if isinstance(where, dict) and 'offset' in where:
        return world[:3, 3] + world[:3, :3] @ np.asarray(where['offset'], np.float64)
    if where == 'tip':
        s0 = k['prims'][0]
        tris = np.concatenate([p['tris'].reshape(-1) for p in k['prims'] if p['part'] == w['tag']])
        joints = s0['joints'][tris]
        mine = np.isin(joints, weights) & (s0['weights'][tris] > 0)
        pos = s0['pos'][tris[mine.any(1)]]
        if not len(pos):
            raise ValueError('weapon %s has no vertices for its tip point' % w['bone'])
        return pos[np.argmax(np.linalg.norm(pos - world[:3, 3], axis=1))]
    if isinstance(where, dict) and 'along' in where:
        hw = bone.world_matrices(skel)
        names = [n[4:] if n.startswith('cha:') else n for n in skel['names']]
        a, b = (hw[names.index(x)][:3, 3] for x in where['along'])
        return b + (b - a) / np.linalg.norm(b - a) * float(where['cm']) * 10.0
    raise ValueError('weapon %s: a point %r is none Tekken 8 weapons take' % (w['bone'], where))


def tekken8_weapons(skel, k, d, weapons, weight_maps, mesh_order, log=print):
    """A Tekken 8 fighter's weapons (convert/summons8.py) appended to its skeleton: each one's bone at its Tekken 8
    joint's frame ('joint', default 'bone': weapons.joint_frame of the re-posed model) or, hit-only, at its lead
    joints' most forward ('lead'), its parent's ('origin' only points), or a root point's bind ('root':
    summons8.ROOT_BIND); its mesh's vertices (the part of its 'mesh': weapon_parts) skinned to it from its 'weights'
    joints (default its joint); its points {code: (where, slot)} (weapon_point). -> the skeleton."""
    from . import summons8
    tags = dict((p, t) for t, p in weapon_parts(weapons))
    kidx = {n: i for i, n in enumerate(k['bones']['names'])}
    drawn = collections.Counter()
    for n, w in enumerate(weapons):
        w = dict(w, tag=tags.get(w.get('mesh')))
        joint = w.get('joint', w['bone'])
        if w.get('root') is not None:
            world = np.eye(4)
            world[:3, 3] = summons8.ROOT_BIND[w['root']]
        elif w.get('ground'):                    # (the scene's origin a fighter's prefabs play at: convert/prefabs8.py)
            world = np.eye(4)
        elif w.get('place') is not None:
            world = np.eye(4)
            world[:3, 3] = w['place']
        elif w.get('lead'):
            at = [weapons_frame(k, j)[:3, 3] for j in w['lead']]
            world = np.eye(4)
            world[:3, 3] = max(at, key=lambda p: p[2])
        elif joint in kidx:
            world = weapons_frame(k, joint)
        else:                                    # (a hit-only weapon at its parent, or its 'at' point there)
            hw = bone.world_matrices(skel)
            world = hw[weapons_mod.parent_index(skel, w['parent'])].copy()
            if w.get('at'):                      # (Miary Zo's snakes' heads: 1.2 m along her forearm at rest)
                world[:3, 3] = weapon_point(k, skel, w, w['at'], world, [])
        weights = [kidx[j] for j in w.get('weights', (joint,)) if j in kidx]
        if w.get('pair') is None and w['tag'] and weights:     # (a still mesh: its own frame, for its fade's ramp)
            world = summonfade.still_frame(summonfade.part_points(k, w['tag'], weights), world[:3, 3])
        points = [(code, slot, weapon_point(k, skel, w, where, world, weights))
                  for code, (where, slot) in sorted(w.get('points', {}).items())]
        skel, index, number, used = weapons_mod.append_tekken8(skel, w, world, points)
        if w['tag']:
            weight_maps[w['tag']][weights] = index
            if not drawn[w['tag']]:             # (the mesh's parent: its first weapon's)
                up = skel['names'][skel['parent'][index]]
                mesh_order[w['tag']] = ('%s_%s' % (d.CODE, w['tag']), up[4:] if up.startswith('cha:') else up,
                                         100 + int(w['tag'][3:]))
            drawn[w['tag']] += 1
        log('  weapon %s: OPT %d under %s (%s%s), hit points OPT %s%s' % (
            w['bone'], number, w['parent'], 'pair %d' % w['pair'] if w.get('pair') is not None else 'still',
            ', summon %d' % w['summon'] if w.get('summon') is not None else '', used,
            ', drawn: %s' % w['tag'] if w['tag'] else ''))
    for tag in drawn:
        tris = np.concatenate([p['tris'].reshape(-1) for p in k['prims'] if p['part'] == tag])
        log('  weapon mesh %s: %d vertices, %d bones' % (tag, len(np.unique(tris)), drawn[tag]))
    return skel


def weapons_frame(k, joint):
    return weapons_mod.joint_frame(k['bones'], joint)


def convert(source, archives, d, slot=0, log=print, standing=None, weapons=None, stance8=None,
            texture_bytes=TEXTURE_BUDGET, improved=None, improved_bytes=IMPROVED_TEXTURES):
    """_convert. A Tekken 8 fighter's target leaves room for its 2P colour layers by an estimate (vertex_target: as if
    they took all the vertices of their materials); trimmed to the triangles they draw they take less (Miary Zo: 10k
    of 16.4k), so when the model ends more than LAYER_SLACK under the budget (or over it) it is made again, its loaded
    model kept (tekken8_model's cache), decimated to the target whose model with its layers fills the budget by the
    first try's measures (_fill_target). Those measures miss by a few hundred (what a layer draws changes with the
    triangles), so a second try over the budget (it would lose a layer: _convert) is made once more by its own
    measures; only the last try's log is shown.
    improved: a dict that gets the Improved fighter's '.nud' and '.nut' (the module notes; at most improved_bytes of
    textures), or None: without them."""
    source = sources.of(source)
    cache = {}

    def made(texture_bytes, **more):
        lines, t0 = [], time.time()
        out = _convert(source, archives, d, slot, lines.append, standing, weapons, cache, stance8=stance8,
                       texture_bytes=texture_bytes, **more)
        tries = 0
        while isinstance(out, dict):
            log('  %smodel: %d vertices of the budget %d with the 2P colour layers trimmed to what they draw (%d of '
                'them; target %d, %.0f s): made again to fill it' % (
                    'improved:  ' if 'improved' in more else '', out['total'], out['budget'],
                    sum(out['layers'].values()), out['target'], time.time() - t0))
            tries += 1
            out['last'] = tries == 2
            lines = []
            out = _convert(source, archives, d, slot, lines.append, standing, weapons, cache, out, stance8,
                           texture_bytes=texture_bytes, **more)
        return out, lines
    out, lines = made(texture_bytes)
    for line in lines:
        log(line)
    if improved is None:
        return out
    better = None
    if source.game == 'tekken8' or getattr(d, 'DECIMATE', None):    # (a model that gave vertices up)
        better, lines = made(improved_bytes, improved=True)
        for line in lines if better is None else [x for x in lines if re.match(r' *(model:|textures:|cloth: .* skinned)',
                                                                               x)]:
            log('  improved:' + line)
    if better is None:
        bank = cache['bank'].improved(improved_bytes)
        log('  improved:  textures: %d, %d KB' % (len(bank.sources), bank.total() // 1024))
        better = out[0], nut.write(bank.textures)
    improved['.nud'], improved['.nut'] = better
    return out


def _convert(source, archives, d, slot=0, log=print, standing=None, weapons=None, cache=None, fill=None,
             stance8=None, texture_bytes=TEXTURE_BUDGET, improved=False):
    """source: the fighter's game (source.py; Tekken 7's paks as such too: outfits.py's), d: the character definition,
    slot: its number (pack.place), standing: the fighter's standing pose (cloth.standing; the cloth rests outside its
    legs there), weapons: its weapons (None: the definition's WEAPONS; a Tekken 8 fighter's with its root points:
    summons8.weapons). -> (nud bytes, nut bytes, bon bytes, colours, cloth): colours = None without 2P colour layers
    (colours.py), else {palette number: (player 1's rgb, player 2's rgb)} (shared.py puts them in the colour grid);
    cloth = None, else the cloth's spring entries (cloth.springs), with the capsules hanging chains keep out of
    ('body': the importer's spring_file). cache (convert's: a Tekken 8 fighter's loaded
    model): a Tekken 8 model more than LAYER_SLACK off the budget returns its measures instead (fill None: the first
    try), or is decimated to fill it by them (fill: those measures), returning its own when it ends over the budget
    (unless fill['last']). stance8: a Tekken 8 fighter's stance (tekken8/cloth.py stance), when its definition's
    dynamic-bone chains lie on the floor in it. texture_bytes: its textures' bytes at most. improved (after a call
    without it, with the same cache): the model of an Improved fighter -> (nud bytes, nut bytes), or None when its bones
    would not be the plain model's (the cloth's chains are found on the vertices there are).
    A Tekken 8 fighter (tekken8_model) has none of what only Tekken 7's reading makes: costume items worn with
    others, socket items, hanging chains or a tiger; its cloth is the strands its source finds, its weapons
    (tekken8_weapons) the meshes of its definition's WEAPONS, made parts of its model, and hit-only points."""
    source = sources.of(source)
    donor = bone.read(archives.read_name(d.DONOR + '.bon'))
    weapons = list(getattr(d, 'WEAPONS', []) if weapons is None else weapons)
    armed = []                                   # (Tekken 8: the weapons' meshes, parts of its model)
    bone_chains = []                             # (chains of its own joints: cords; Tekken 8's dynamic bones)
    if source.game == 'tekken8':
        k, worn, colours, colours_2p = tekken8_model(source, d, donor, log, weapons, cache, fill, improved)
        counted = _counts(k)                     # (convert's second try: _fill_target)
        armed = [tag for tag, _ in weapon_parts(weapons)]
        paks, items, extra, chains = None, [], [], []
        # the strands Tekken 8 simulates (cords, strap ends: tekken8/cloth.py), as cloth.find gives Tekken 7's cloth
        # (a definition's TEKKEN8['drawn_cloth']: the simulation meshes that are drawn sections themselves, swinging)
        drawn_sims = (getattr(d, 'TEKKEN8', None) or {}).get('drawn_cloth')
        cloths = source.cloth(k, [p for p in worn if p[0] not in armed], log, **(
            {'drawn_sims': drawn_sims} if drawn_sims else {})) if getattr(d, 'CLOTH', True) else []
        # chains of the costume's own joints Tekken 8 swings with dynamic bones (Azazel's tail): a definition's
        # TEKKEN8['bone_chains'] (tekken8/cloth.py bone_chains), springing as the cloth's chains do
        if (getattr(d, 'TEKKEN8', None) or {}).get('bone_chains'):
            from ..tekken8 import cloth as cloth8
            bone_chains = cloth8.bone_chains(k, d.TEKKEN8['bone_chains'], log)
    else:
        paks = source.paks
        t7 = d.TEKKEN7
        follow = getattr(d, 'DEPENDENCY_ITEMS', False)     # (a definition's: items worn with others, Noctis's trousers)
        items = getattr(d, 'PRESET_ITEMS', None)
        if items is None:
            items = costume_items(paks, t7['costume'], follow)
        extra = dependency_parts(items, t7['parts']) if follow else []
        for tag, path in extra:
            log('  %s: worn with the costume (an item another depends on)' % path.split('/')[-1])
        worn = worn_parts(list(t7['parts']) + extra, dependency_meshes(items))
        for (_, path), (_, now) in zip(t7['parts'], worn):
            if now != path:
                log('  %s: drawn as %s (worn under the costume\'s other items)' % (path.split('/')[-1],
                                                                                   now.split('/')[-1]))
        k = load_tekken7_model(paks, worn, list(t7['merge_order']) + [tag for tag, _ in extra])
        log('  Tekken 7 model: %d bones, %d sections' % (len(k['bones']['names']), len(k['prims'])))
        hair_under(k, log)
        for tail in getattr(d, 'FULLER', ()):    # (a tail of two tubes without a step between them: Chloe's)
            hanging.fuller(k, *tail)
        chains = [(part, hanging.find(k, part, root, renamed=True), directions)
                  for part, root, directions in getattr(d, 'CHAINS', [])]
        chains += [(part, bones, None) for part, bones in hanging.locks(k, [bones for _, bones, _ in chains])]
        if chains:                               # hair and tails Tekken 7 simulates: posed hanging (chains.py)
            hanging.align(k, [bones for _, bones, _ in chains])
            hung = hanging.drape(k, [(bones, directions) for _, bones, directions in chains])
        bone_chains = hanging.cords(k, [bones for _, bones, _ in chains])
        for c in bone_chains:
            log('  %s: a cord of %d bones hangs from the hips (%d vertices)' % (c['name'], len(c['bones']), len(
                c['vertices'])))
        # cloth Tekken 7 simulates: chains of bones like Lars's coat tails (cloth.py); a definition's CLOTH = False:
        # none
        cloths = cloth.find(paks, k, worn, log) if getattr(d, 'CLOTH', True) else []
        for c in cloths if getattr(d, 'CLOTH_SLEEVES', ()) else ():
            c['sleeves'] = tuple(d.CLOTH_SLEEVES)    # (a coat's sleeves along these arm joints: not draped, cloth.rig)
        for c in cloths if getattr(d, 'CLOTH_BACK', 0) else ():
            c['back'] = d.CLOTH_BACK                 # (mm what is under it is held back from it: cloth.rig)
    if cloths:                                   # (the room the other extra bones leave: weapons up to 4 each)
        from . import snakes8, prefabs8          # (a definition's own SKELETON_BONES: Miary Zo's, with her snakes')
        room = getattr(d, 'SKELETON_BONES', cloth.SKELETON) - len(donor['names']) - sum(
            len(bones) for _, bones, _ in chains) - (
            4 * len(weapons) if source.game == 'tekken7' else weapon_bones(weapons)) - (
            len(t7mesh.SkeletalMesh(load(paks, d.TIGER['mesh'])).skeleton['names'])
            if getattr(d, 'TIGER', None) else 0) - (snakes8.bone_count(d) if source.game == 'tekken8' else 0) - (
            prefabs8.bone_count(d) if source.game == 'tekken8' else 0) - sum(len(c['bones']) for c in bone_chains)
        spare = (getattr(d, 'TEKKEN8', {}) or {}).get('cloth_spare') if source.game == 'tekken8' else None
        if spare and room < cloth.MAX_BONES:     # (weapons take bones the cloth would have: these pieces go first)
            kept = [c for c in cloths if not re.search(spare, c.get('name', ''))]
            log('  cloth: %d pieces left out for the weapons\' bones (%s; room for %d)' % (
                len(cloths) - len(kept), spare, room))
            cloths = kept
        cloth_chains = cloth.add(k, cloths, room, log, most=getattr(d, 'CLOTH_BONES', cloth.MAX_BONES))
    else:
        cloth_chains = []
    cloth_chains = cloth_chains + bone_chains
    if getattr(d, 'CLOTH_ORDER', None) == 'hair_last':
        cloth_chains = cloth.hair_last(cloth_chains)
    skel = skeleton.build(k['bones'], donor)
    weight_maps = {tag: skeleton.weight_map(k['bones'], skel['names'], lambda i, tag=tag: tag)[0]
                   for tag, _ in worn}
    dangling = []
    if source.game == 'tekken7':                 # what else hangs on the costume: pendants, cords, belt ends
        falling = pendants.joints(paks, k, worn)
        taken = [b for _, bones, _ in chains for b in bones] + [
            b for part, root in getattr(d, 'HIDE', None) or () for b in hanging.find(k, part, root)] + [
            b for c in cloth_chains for b in [c['parent']] + list(c['bones'])]
        dangling = pendants.find(k, falling, taken)      # (what a cloth hangs from stays: Master Raven's ribbons' ends)
    if dangling:
        from . import wardrobe
        after = sum(len(bones) for _, bones, _ in chains) + weapon_bones(weapons) + (
            len(t7mesh.SkeletalMesh(load(paks, d.TIGER['mesh'])).skeleton['names']) if getattr(d, 'TIGER', None) else 0)
        room = cloth.SKELETON - len(skel['names']) - after - sum(
            len(c['bones']) for c in cloth_chains)
        dangling, order, left = pendants.placed(k, falling, dangling, cloth_chains, len(skel['opt']), after, room,
                                                wardrobe.source_of(d))
        if left:
            log('  hanging pieces left as they are modelled, for want of bones: %s' % ', '.join(
                k['bones']['names'][c[0]].split('@')[0] for c in left))
    cloth_springs = None
    if chains:                                   # (what they keep out of: the body without them, in its clothes)
        s0 = k['prims'][0]
        body = np.zeros(len(s0['pos']), bool)
        body[np.concatenate([p['tris'].reshape(-1) for p in k['prims']])] = True
        hair = [b for _, bones, _ in chains for b in bones]
        body[(np.isin(s0['joints'], hair) & (s0['weights'] > 0)).any(1)] = False
        cloth_springs = dict(entries=[], capsules=[], pairs=[], links=[], body=cloth.capsules(skel, s0['pos'][body]))
    if cloth_chains:                             # ... and the cloth's extra bones
        parents = [int(weight_maps[c['part']][c['parent']]) for c in cloth_chains]
        if (getattr(d, 'TEKKEN8', None) or {}).get('long_cloth'):
            parents = cloth.long_cloth_parents(cloth_chains, parents, skel['names'], d.TEKKEN8['long_cloth'])
        parents = cloth.hang_from(cloth_chains, parents, skel['names'], getattr(d, 'CLOTH_PARENT', None))
        s0 = k['prims'][0]
        body = np.zeros(len(s0['pos']), bool)
        body[np.concatenate([p['tris'].reshape(-1) for p in k['prims']])] = True
        for c in cloths + bone_chains:
            body[c['vertices']] = False
        under = coat.skin(k, weight_maps, body)  # (the body the coats lie on)
        body = s0['pos'][body]
        coat.choose(cloth_chains, [skel['names'][parent] for parent in parents])  # (which the port's own cloth moves)
        if standing is not None:                 # (resting outside the legs as the fighter stands)
            swung = [i for i, c in enumerate(cloth_chains) if not c['hangs']]                 # (the title's)
            turned, moved = cloth.settle(k, [cloth_chains[i] for i in swung], skel, [parents[i] for i in swung],
                                         standing, body,
                                         (getattr(d, 'CLOTH_LEGS', None) or {}).get('settle', cloth.SETTLE_MARGIN))
            log('  cloth: %d links turned off the legs in the standing pose (%d vertices moved)' % (turned, moved))
        if stance8 is not None and any(c.get('floor') is not None for c in cloth_chains):
            from ..tekken8 import cloth as cloth8    # (a Tekken 8 chain resting on the floor in the stance)
            laid, moved = cloth8.lay_on_floor(k, cloth_chains, skel, parents, stance8(skel))
            for root, heights in laid:
                log('  %s: laid on the floor in the stance, its joints %s mm high (%d vertices moved)' % (
                    root, ' '.join('%.0f' % h for h in heights), moved))
    if dangling:                                 # (posed once the cloth is; an Improved model's as the plain one's)
        dangling_springs, turns, off_them = pendants.pose(k, skel, falling, dangling, weight_maps,
                                                          cache['hung'] if improved else None)
        if cache is not None:
            cache['hung'] = turns
        skel, made, hung_bones = pendants.append(k, skel, falling, dangling, weight_maps, cloth_chains,
                                                 parents if cloth_chains else [], order, cloth.OPT_FIRST)
    elif cloth_chains:
        skel, made = hanging.append_bones(skel, k, [c['bones'] for c in cloth_chains], parents, cloth.OPT_FIRST)
    if cloth_chains:
        if improved:
            why = cloth_like.give(k, cloths, cloth_chains, cache['surfaces'], log)
            if why:
                log('  not made of more vertices: %s; its clothes\' textures alone are finer' % why)
                return None
        elif cache is not None:
            cache['surfaces'] = cloth_like.surfaces(k, cloths, cloth_chains)
        for c, new in zip(cloth_chains, made):
            for wm in weight_maps.values():
                wm[c['bones']] = new
        if (getattr(d, 'TEKKEN8', None) or {}).get('long_cloth'):
            cloth.long_cloth(cloth_chains, d.TEKKEN8['long_cloth'])
        cloth_springs = dict(cloth_springs or {}, **cloth.springs(skel, made, cloth_chains, body,
                                                                       getattr(d, 'CLOTH_LEGS', None)))
        drawn = np.zeros(len(s0['pos']), bool)
        for c in cloths + bone_chains:
            drawn[c['vertices']] = True
        cloth_springs['coat'] = coat.block(skel, made, cloth_chains, under, coat.skin(k, weight_maps, drawn))
        log('  cloth: %d chains, %d bones (OPT %d..), %d capsules (%s), %d pairs, %d links between chains' % (
            len(made), sum(map(len, made)), cloth.OPT_FIRST, len(cloth_springs['capsules']),
            ', '.join('%s %s' % (skel['names'][b][4:], '/'.join('%.0f' % x for x in size))
                      for b, _, size in cloth_springs['capsules']),
            len(cloth_springs['pairs']), len(cloth_springs['links'])))
    if dangling:                                 # ... and of what else hangs on the costume
        cloth_springs = pendants.joined(cloth_springs, pendants.springs(skel, hung_bones, dangling_springs, off_them))
        names = [k['bones']['names'][c[0]].split('@')[0] for c in dangling]
        log('  hanging pieces: %s (%d bones, OPT %d..; laid down: %s)' % (
            ', '.join(names), sum(map(len, dangling)), min(pendants.number(skel, bones[0]) for bones in hung_bones),
            ', '.join(names[i] for i in sorted({i for i, _, _ in turns})) or 'none'))
    if chains:                                   # ... and the hair's and tails', after the cloth's (a garment of the
                                                 # body lists the extra bones before its own: wardrobe.piece_bones)
        parents = [int(weight_maps[part][k['bones']['parents'][bones[0]]]) for part, bones, _ in chains]
        skel, made = hanging.append_bones(skel, k, [bones for _, bones, _ in chains], parents)
        if hanging.OPT_FIRST + sum(map(len, made)) > cloth.OPT_FIRST:
            raise ValueError('more hanging chain bones than OPT %d..%d hold' % (hanging.OPT_FIRST, cloth.OPT_FIRST))
        for (_, bones, _), new in zip(chains, made):
            for wm in weight_maps.values():
                wm[bones] = new
        log('  hanging chains: %s (%d bones, OPT %d..; %d vertices moved)' % (
            ', '.join(k['bones']['names'][bones[0]].split('@')[0] for _, bones, _ in chains),
            sum(map(len, made)), hanging.OPT_FIRST, hung))
    hidden = None
    if getattr(d, 'HIDE', None):                 # chains left out: the triangles skinned to them
        bones = [b for part, root in d.HIDE for b in hanging.find(k, part, root)]
        s0 = k['prims'][0]
        hidden = ((np.isin(s0['joints'], bones) & (s0['weights'] > 0)) * s0['weights']).sum(1) > 0.5
        log('  left out: %s (%d vertices)' % (', '.join(root for _, root in d.HIDE), int(hidden.sum())))
    covered = {}                                 # part -> its vertices in front of an item worn over it (COVERED)
    for part, material in getattr(d, 'COVERED', []):
        s0 = k['prims'][0]
        tris = np.concatenate([p['tris'] for p in k['prims'] if p['material'] == material])
        if hidden is not None:
            tris = tris[~hidden[tris].any(1)]
        front = in_front(s0['pos'], s0['pos'][tris])
        covered[part] = front if part not in covered else covered[part] | front
        log('  %s: %d triangles in front of %s left out' % (part, sum(
            int(front[p['tris']].any(1).sum()) for p in k['prims'] if p['part'] == part), material))
    shrink = getattr(d, 'DECIMATE', None) if source.game == 'tekken7' else None
    if shrink:                                   # (a definition's: a model too big to skin every frame, Noctis's)
        from . import decimate
        weights = {tag: PART_WEIGHTS.get(tag[:3], 1.0) for tag, _ in worn}
        # (the classes of a Tekken 8 costume: without them Noctis's calves came down from 468 to 85 triangles, whose
        # corners stood through his trousers' hems, skin over an area six times his own game's; with them 1.7 times)
        classes = {tag: dict(PART_CLASSES, few=TRIMMINGS) for tag in weights if tag[:3] not in PART_WEIGHTS}
        # (an Improved fighter's body: what its weapons and all else of the plain model leave of its vertices)
        target = shrink['body'] if not improved else IMPROVED_VERTICES - (cache['vertices'] - cache['body'])
        k = decimate.decimate(k, target, weights, log=log, classes=classes)
        if cache is not None and not improved:
            cache['body'] = decimate.count(k)
        if 'source' in k:                        # the masks above on the streams left
            hidden = hidden[k['source']] if hidden is not None else None
            covered = {part: front[k['source']] for part, front in covered.items()}
    parts, prims = list(worn), list(k['prims'])
    sockets = [('item%d' % n, path, offsets) for n, (path, offsets) in enumerate(
        socket_items(items, lambda path: blueprint_mesh(paks, path)))]
    for tag, path, offsets in sockets:           # static meshes worn on the head (glasses): rigid on its Head joint
        prims += load_socket_item(paks, k, tag, path, offsets)
        weight_maps[tag] = skeleton.weight_map(k['bones'], skel['names'], lambda i, tag=tag: tag)[0]
        log('  %s: worn on %s (offsets %s)' % (path.split('/')[-1],
                                               skel['names'][weight_maps[tag][k['bones']['names'].index('Head')]],
                                               offsets))
    if getattr(d, 'TIGER', None):                # a summoned model: extra bones of the fighter's (tiger.py)
        tk = load_tekken7_model(paks, [('tiger', d.TIGER['mesh'])], ['tiger'])
        skel, first = tiger.append_bones(skel, tk['bones'])
        weight_maps['tiger'] = first + np.arange(len(tk['bones']['names']))
        parts.append(('tiger', d.TIGER['mesh']))
        prims += [dict(p, pos=tiger.hidden(p['pos'])) for p in tk['prims']]
        log('  tiger: %d extra bones (OPT %d..), %d sections' % (len(tk['bones']['names']), tiger.OPT_FIRST,
                                                               len(tk['prims'])))
    mesh_order = dict(d.MESHES)
    for n, (tag, _) in enumerate(extra + [p for p in worn if p[0] not in d.MESHES and source.game == 'tekken8']):
        mesh_order.setdefault(tag, ('%s_%s' % (d.CODE, tag), 'KOSHI_jnt', 40 + n))
    for n, (tag, _, _) in enumerate(sockets):
        mesh_order.setdefault(tag, ('%s_%s' % (d.CODE, tag), 'ATAMA_jnt_assist', 50 + n))
    loaded = {}                                  # weapon meshes by path
    from . import prefabs8
    if source.game == 'tekken8' and prefabs8.spec(d):
        weapons = prefabs8.placed(source.store, d, weapons, log)
    if source.game == 'tekken8' and weapons:     # (its own: tekken8_weapons)
        skel = tekken8_weapons(skel, k, d, weapons, weight_maps, mesh_order, log)
    # --- a Tekken 8 summoned model with its own skeleton (Miary Zo's snakes: convert/snakes8.py) ---
    from . import snakes8
    if source.game == 'tekken8' and snakes8.spec(d):
        skel, first, snake_prims, snake_parts = snakes8.model(source, d, skel, log)
        up = skel['names'][skel['parent'][first]]
        for n, (tag, path) in enumerate(snake_parts):
            weight_maps[tag] = first + np.arange(snakes8.bone_count(d))
            parts.append((tag, path))
            mesh_order[tag] = ('%s_%s' % (d.CODE, tag), up[4:] if up.startswith('cha:') else up, 120 + n)
        prims += snake_prims
    # --- end of the summoned model ---
    if source.game == 'tekken8' and prefabs8.spec(d):         # (its summoned creatures: convert/prefabs8.py)
        skel, made, made_prims = prefabs8.model(source, d, skel, log)
        for n, (tag, path, first, count) in enumerate(made):
            weight_maps[tag] = first + np.arange(count)
            parts.append((tag, path))
            up = skel['names'][skel['parent'][first]]
            mesh_order[tag] = ('%s_%s' % (d.CODE, tag), up[4:] if up.startswith('cha:') else up, 130 + n)
        prims += made_prims
    for n, w in enumerate(weapons if source.game == 'tekken7' else []):   # weapons its animations pose: extra bones
        tag = 'weapon%d' % n
        if w.get('mesh'):
            if w['mesh'] not in loaded:
                loaded[w['mesh']] = load_tekken7_model(paks, [(tag, w['mesh'])], [tag])
            wk = loaded[w['mesh']]
        else:                                    # a weapon only hitting: its bones are the costume's
            wk = k
        skel, index, number, points = weapons_mod.append_bones(skel, wk['bones'], w)
        kept = []
        if w.get('mesh') and w.get('draw', True):
            weight_maps[tag] = np.full(len(wk['bones']['names']), index, np.int64)
            own = wk['bones']['names'].index(w['bone'])
            kept = [dict(q, part=tag) for q in (weapons_mod.triangles(q, own) for q in wk['prims']) if len(q['tris'])]
            if kept and shrink and shrink.get('weapons'):    # (a share of its vertices, or as few as its hard
                one = dict(wk, prims=kept)                    # edges leave: what is left is no warning)
                kept = decimate.decimate(one, int(decimate.count(one) * shrink['weapons']),
                                         log=lambda line: None if 'WARNING' in line else log(line))['prims']
            parts.append((tag, w['mesh']))
            prims += kept
            up = skel['names'][skel['parent'][index]]          # (w['parent'], or the weapon it is carried in)
            mesh_order[tag] = ('%s_wpn%d' % (d.CODE, n), up[4:] if up.startswith('cha:') else up, 100 + n)
        log('  weapon %s: OPT %d under %s (%s), hit points OPT %s, %d triangles drawn' % (
            w['bone'], number, w['parent'], 'pair %d' % w['pair'] if w.get('pair') is not None else 'still', points,
            sum(len(q['tris']) for q in kept)))
    # cards a definition crosses ({material: shortest mm}: cross_cards)
    cross = getattr(d, 'TEKKEN8', {}).get('cross_cards', {}) if source.game == 'tekken8' else {}
    if cross:
        prims = [cross_cards(p, cross[p['material']], log=log) if p['material'] in cross else p for p in prims]
    names = [n[4:] if n.startswith('cha:') else n for n in skel['names']]
    bidx = {n: i for i, n in enumerate(names)}
    if improved:
        why = other_bones(cache['skeleton'], skel)
        if why:
            log('  not made of more vertices: %s; its clothes\' textures alone are finer' % why)
            return None
    elif cache is not None:
        cache['skeleton'] = dict(skel, names=list(skel['names']), opt=list(skel['opt']))
    templates = load_templates(archives, dict(FACE_LAYERS, **d.TEMPLATES), d.TEMPLATE_TEXTURES)
    materials = source.materials()
    if source.game == 'tekken7':                 # (Tekken 8's come with its costume: tekken8_model)
        colours = colours_over(materials.costume_colours(t7['costume']), t7.get('colours') or {})
        colours_2p = materials.costume_colours(t7['costume_2p']) if t7.get('costume_2p') else None
    palette = colours2p.Palette(archives.read(colours2p.KEY_GRID),
                                [archives.read(k).decode('utf-8') for k in (colours2p.KEY_1P, colours2p.KEY_2P)]) \
        if colours_2p else None
    textures = source.textures()
    mat_paths = source.material_paths(parts)
    for _, path, _ in sockets:
        for ref in StaticMesh(load(paks, path)).materials:
            if short_ref(ref):
                mat_paths.setdefault(short_ref(ref).split('.')[-1], short_ref(ref))
    if source.game == 'tekken7':
        twice = tell_apart(prims, mat_paths, colours, colours_2p)
        if twice:
            log('  materials of one name in two parts, told apart: %s' % ', '.join(twice))
        # a cloth that shows a part of its pictures gets that part alone (not one a finer pattern is laid over)
        cloths = {n: materials.effective(mat_paths[n]) for n in {p['material'] for p in prims} & set(mat_paths)}
        cloths = [n for n, eff in cloths.items() if eff['base'].startswith(('M_CH_Base', 'M_CH_Aniso'))
                  and not eff['base'].startswith('M_CH_AnisoHair') and 'machieru' not in eff['base']
                  and list(mat_paths.values()).count(mat_paths[n]) == 1]
        windows = sizes.windows(prims, sorted(cloths)) if not improved else cache['windows']
        if cache is not None:
            cache['windows'] = windows           # (the pictures are cut once)
        prims = sizes.windowed(prims, windows)
        materials.windows = {mat_paths[n]: w for n, w in windows.items()}
        for name, (left, top, width, height) in windows.items():
            log('  %s shows a part of its pictures: %d/%d of them across, %d/%d down' % (
                name, width, sizes.STEPS, height, sizes.STEPS))
    skin_level = np.array(skin.LEVEL[source.game])
    skin_gain = getattr(d, 'SKIN_GAIN', None)       # (a definition's own, a linear gain: Angel Jin's pale skin)
    skin_even = set(getattr(d, 'SKIN_EVEN', ()))    # (its skins of one hue: skin.even)

    def level_of(rgb, gain, where=None):
        """skin.py's level for a skin texture: the source's, or where a definition's gain takes this one."""
        return skin_level if gain is None else skin.level_of_gain(skin.skin_colour(rgb, where), gain)
    # what the materials are made into, kept for a Tekken 8 model's next try (convert): what build_material and
    # layer_material fill must be one of these, a dict of its own would be empty then
    looks = cache.setdefault('looks', {}) if cache is not None else {}

    def look(what, new=dict):
        return looks.setdefault(what, new())
    bank = looks.setdefault('bank', TextureBank(GIDX_BASE + SLOT_GIDX * slot))
    built = look('built')
    baked = look('baked')           # material -> its bake, from its classification to its building
    shines = look('shines')         # cloth, skin -> its shine map (fabric.shine, skinmaps.shine_map) or None
    lights = look('lights')         # skin -> its light map (skinmaps.light_map: Tekken 8's)
    shine_colours = look('shine_colours')       # skin -> its shine's colour (skinmaps.shine_colour)
    iris = look('iris')             # eye material -> its iris's width in its texture (eyes.py)
    sheens = look('sheens')         # Tekken 7 hair -> its sheen texture (hair7.sheen)
    bright_hairs = look('bright_hairs', set)    # hair made solid: Tekken 8's (bake.bright_hair; hair7.clumps), all of
                                                # Tekken 7's
    dyes = look('dyes')             # Tekken 7 hair's Color01 -> all hair with it: mean colour, metal? (hair7_dye)
    cutoffs = look('cutoffs')       # hair material -> Tekken 7's alpha threshold (0..255)
    layers = look('layers')         # material -> its added 2P colour layer (fit, palette numbers)
    tints = look('tints')           # cloth -> its two palette colours and mask (colours.tint) and palette numbers
    seconds = look('seconds')       # cloth -> player 2's colours, of its own size (an Improved fighter's tint)
    palettes = look('palettes')     # the palette entries
    made, made_layers = look('made'), look('made_layers')   # the materials of a polygon and of its 2P colour layer
    surface = look('surface')       # material -> how large it is on the body (sizes.surfaces)
    if not surface:
        surface.update(sizes.surfaces(prims))
    faces = {p['material'] for p in prims if p['part'][:3] == 'fac'}
    # (a summoned animal's fur, in Tekken 7's hair shader: tufts in its coat's own colours, not a head's strands. Under
    # hair7 Kazumi's tiger's lost the dark roots they join its coat with: spread by 20 levels, not 52)
    furs = {p['material'] for p in prims if p['part'] == 'tiger'}
    kinds = look('kinds')
    flat = getattr(d, 'FLAT', {})
    # Tekken 7 lights its fighters with rim terms besides the colour (Fresnel on M_CH_Base and its kin, its hair's)
    # that TTT2's templates do not have: an outfit and hair as dark as Noctis's (colours 0.02..0.06 of the textures')
    # are black in TTT2, their prints and lighter tips gone; a definition's GAIN {template kind or material name: linear
    # gain} lifts them
    gains = dict(getattr(d, 'GAIN', {}))
    grey = set(getattr(d, 'GREY', ()))
    deep = getattr(d, 'DEEP', 1.0)          # (a definition's: how much stronger its clothes' colours are, fabric.light)
    dark_metal = getattr(d, 'TEKKEN8', {}).get('dark_metal', {}) if source.game == 'tekken8' else {}
    # a material's metal without dark_metal's colours: (unused, its strength, its reflection, unused) x bake.specular's
    shine = getattr(d, 'TEKKEN8', {}).get('shine', {}) if source.game == 'tekken8' else {}
    hair_thick = getattr(d, 'TEKKEN8', {}).get('hair_thick', {}) if source.game == 'tekken8' else {}
    # cloths whose shine's strength (its R) a gain lifts
    # costume IDs brought to the colours Tekken 8 shows them in (convert/idlook.py)
    id_look = getattr(d, 'TEKKEN8', {}).get('id_look', {}) if source.game == 'tekken8' else {}
    # eye materials whose iris's linear colour takes a factor (r, g, b) (eyes.stored: Miary Zo's red ones)
    iris_tint = getattr(d, 'TEKKEN8', {}).get('iris', {}) if source.game == 'tekken8' else {}
    # costume materials whose emission and Fresnel colour go into their colour, by a gain (bake.glowing_cloth)
    emission = getattr(d, 'TEKKEN8', {}).get('emission', {}) if source.game == 'tekken8' else {}
    # materials whose player 2 colours an ADDED layer draws (colours2p.fit_add: drawn unlit, no palette reaches them),
    # by the gain its palette colour takes for TTT2's light on it
    layer_add = getattr(d, 'TEKKEN8', {}).get('layer_add', {}) if source.game == 'tekken8' else {}
    # added layers weaker in some rows of their texture than in others (layer_rows_gain: Angel Jin's primaries take
    # more of the stage's light than his coverts)
    layer_rows = getattr(d, 'TEKKEN8', {}).get('layer_rows', {}) if source.game == 'tekken8' else {}
    # materials whose colour texture may be larger than MAX_TEX (this longest side), halved after all others (Angel
    # Jin's chest emblem: at 256 texels its gold flames are a blur over his whole chest)
    big = getattr(d, 'TEKKEN8', {}).get('big', {}) if source.game == 'tekken8' else {}
    # id4 costume materials baked with a look of their own (bake.bake_id4's look: their glow's hue, metal, tint)
    id4_look = getattr(d, 'TEKKEN8', {}).get('id4_look', {}) if source.game == 'tekken8' else {}
    # materials drawn with one normal for all their vertices ({material: (x, y, z)}, the model's axes; skinned, it turns
    # with their bones): Angel Jin's unlit wings take TTT2's hit light by their normals (flat_normals)
    flat_nrm = getattr(d, 'TEKKEN8', {}).get('flat_normals', {}) if source.game == 'tekken8' else {}
    # alpha-tested materials whose colours are filled in under their alpha (bake.fill_under: Angel Jin's wings, dark
    # texels round each feather; their 2P layer's colours alike)
    fill_under = set(getattr(d, 'TEKKEN8', {}).get('fill_under', ())) if source.game == 'tekken8' else set()
    # skins whose other texels (a mask: 'tx03_MTM' R, scales and metal round Angel Jin's face) keep their own colours
    # at the skin's brightness (x their own 'other' gain if they name one), with their decal (tx13_Decal x
    # DecalColor) painted in, at a gain of their own if they name one: skin.masked, bake.skin_parts
    skin_mask = getattr(d, 'TEKKEN8', {}).get('skin_mask', {}) if source.game == 'tekken8' else {}

    def bake(name, eff):
        """bake_albedo, or for a material the definition's FLAT names (one without a colour texture: Leroy's lenses)
        that colour parameter of it at that alpha, flat."""
        if name in flat:
            colour, alpha = flat[name]
            return (np.full((32, 32, 3), np.clip(_col(eff['vectors'][colour]), 0, 1), np.float32),
                    np.full((32, 32), alpha, np.float32))
        if prefabs8.bakes(d, eff):
            return prefabs8.bake(d, eff, textures, name)
        rgb, al = source.bake_albedo(eff, textures, grey=name in grey)
        if name in id4_look and rgb is not None:        # (a definition's: an id4 costume's look, bake.bake_id4)
            from ..tekken8 import bake as bake8
            if bake8.is_id4(eff):
                rgb, al = bake8.bake_id4(eff, textures, look=id4_look[name])
        if name in emission and rgb is not None:
            from ..tekken8 import bake as bake8
            rgb = bake8.glowing_cloth(rgb, eff, textures, emission[name])
        elif source.game == 'tekken8' and rgb is not None and name not in dark_metal and name not in id_look:
            from ..tekken8 import bake as bake8
            rgb = bake8.film_darks(rgb, eff)
        return rgb, al

    # --- glowing parts (Tekken 8 summons: tekken8/bake.py bake_emissive), the definition's 'glow' template ---
    def glow_kind(name, eff, kind):
        """classify()'s kind, or 'glow' for a part that glows (its emission share: bake.emission_share) when the
        definition has the 'glow' template (else it stays lit, logged)."""
        from ..tekken8 import bake as bake8
        share = bake8.emission_share(eff, textures)
        glow = bake8.classify(name, eff['base'], None, share) if share is not None else None
        if not glow or glow[0] != 'glow':
            return kind
        if 'glow' not in templates:
            log('  material %s glows (emission %.0f%%) but the definition has no glow template: lit' % (
                name, 100 * share))
            return kind
        log('  material %s glows (emission %.0f%% of its look): its glow baked into its colour' % (name, 100 * share))
        return glow

    def glow_bake(eff):
        from ..tekken8 import bake as bake8
        return bake8.bake_emissive(eff, textures)

    def painted(eff):
        """Whether an eye has a texture of its own (else it is a flat glow: Akuma's)."""
        return any(textures.exists(eff['textures'].get(k)) for k in ('Diffuse', 'DiffuseMap', 'Sclera', 'BaseColor',
                                                                     'BaseColor_A'))

    def glow_two_sided(name):
        return bool(materials.effective(mat_paths[name], colours)['overrides'].get('TwoSided'))
    # --- end of glowing parts ---

    def side_of(name, kind, size):
        """The longest side of the textures of a material whose colours are `size` (w, h): by its surface on the body
        (sizes.py); a definition's 'big' over it. Tekken 8's brows and lashes were made at theirs (lashes.py), and an
        eye keeps up to EYE_TEX."""
        if name in big:
            return big[name]
        if kind == 'eye':
            return EYE_TEX
        if name not in surface or name in sheets or name in atlas:
            return MAX_TEX
        if kind == 'cloth':
            return sizes.longest(*size, surface[name][0])
        most = hair7.side(*size, MAX_TEX) if kind == 'hair' and source.game == 'tekken7' else MAX_TEX
        return min(most, sizes.longest(*size, surface[name][0], sizes.FINE))

    def finer_size(name, size, most=sizes.FINER_MOST):
        """The size of a cloth's texture of `size` (w, h) in an Improved fighter, no side over `most`."""
        if name not in surface or size is None:
            return 0, 0
        return pow2_size(*size, cap=min(most, sizes.longest(*size, surface[name][0], sizes.FINER_TEXELS,
                                                            sizes.FINER_MOST)))

    def shine_map(name, eff, size):
        """A cloth's shine map (fabric.shine), no side over `size` texels, or None."""
        if source.game == 'tekken7':
            return fabric.shine(*fabric.surface7(eff, textures, size))
        from ..tekken8 import bake as bake8
        if bake8.is_sheer(eff):
            return fabric.sheer(np.zeros((1, 1, 3), np.float32))[1]
        if prefabs8.bakes(d, eff):
            return prefabs8.shine(d, eff, textures)
        return bake8.specular(eff, textures, size, dark=dark_metal.get(name) or shine.get(name),
                              least_metal=id4_look.get(name, {}).get('least_metal'))

    def of_face(name, kind):
        """Whether a material is one of the face's (Angel Jin's head is of his body's part)."""
        return name in faces or kind in ('eye', 'mouth', 'shade', 'lash', 'overlay') or (
            kind == 'skin' and skinmaps.is_face(name))

    def kind_of(name):
        """The definition's MATERIALS entry, else classify()."""
        if name.split('@')[0] in d.MATERIALS:       # (@: one of two of this name: tell_apart)
            return d.MATERIALS[name.split('@')[0]]
        if name not in kinds:
            eff = materials.effective(mat_paths[name], colours)
            try:
                rgb, al = baked[name] = bake(name, eff)
            except (KeyError, ValueError):
                rgb, al = None, None
            # (Tekken 7's own blend mode says whether an alpha means anything: M_CH_Base_mask and _dither are cut by it,
            # M_CH_Base is not, whatever part of a texture shared with others is clear)
            cut = None if eff.get('blend') == 'BLEND_Opaque' else al
            kinds[name] = source.classify(name, eff['base'], cut) if rgb is not None else None   # nothing to draw
            if source.game == 'tekken7' and kinds[name] == ('hair', False, True) \
                    and hair7.layer(al, eff['scalars'].get('AlphaThreshold', 0.5)):
                kinds[name] = ('overlay', False, True)      # (a shaved scalp: soft, not strands)
            if kinds[name] is not None and source.game == 'tekken8':
                kinds[name] = glow_kind(name, eff, kinds[name])
            if kinds[name] is not None and prefabs8.bakes(d, eff):
                kinds[name] = (kinds[name][0], False, kinds[name][2])       # (small textures: no normal map)
            if kinds[name] is not None and prefabs8.lace_kind(name) in templates:
                kinds[name] = (prefabs8.lace_kind(name), False, True)       # (a lace model's 'kind': lace8.py)
            if kinds[name] is None:
                baked.pop(name, None)
            log('  material %s (%s): %s' % (name, eff['base'], kinds[name]))
        return kinds[name]

    def hair_drawn(name):
        """The texels the cards of a material are drawn at (h, w), None for all."""
        if name not in mat_paths or (kind_of(name) or ('',))[0] != 'hair':
            return None
        eff = materials.effective(mat_paths[name], colours)
        al = bake(name, eff)[1]
        if al is None:
            return None
        if source.game == 'tekken7':
            return al >= min(max(eff['scalars'].get('AlphaThreshold', 0.5), 0.0), 1.0)
        from ..tekken8 import bake as bake8
        return al >= bake8.hair_clip(eff)
    hangs = [skel['names'][b].startswith('cha:OPT') for b in weight_maps['har']] if 'har' in weight_maps else []
    scalps = occlusion.under_hair(k, log, hair_drawn,        # {the face's skin: where the hair hides it}
                                  occlusion.far_swinging(k['bones'], hangs) if hangs else ())

    def scalp_colour():
        """The mean colour (linear) the pack gives most of the fighter's hair: its scalp's (occlusion.hide)."""
        most = collections.Counter()
        for p in prims:
            if p['part'] == 'har' and (kind_of(p['material']) or ('',))[0] == 'hair':
                most[p['material']] += len(p['tris'])
        if not most:
            return None
        name = most.most_common(1)[0][0]
        eff = materials.effective(mat_paths[name], colours)
        if source.game == 'tekken7':
            colour = hair7.look(hair7_dye(eff)[0])
        else:
            from ..tekken8 import bake as bake8
            rgb, al = bake(name, eff)
            colour = hair7.mean_colour([(rgb, np.ones(rgb.shape[:2]) if al is None else al, bake8.hair_clip(eff))])
        return np.clip(colour * gains.get(name, 1.0), 0, 1)

    def texel_width(name, rgb):
        """hair7.texel_width of a material's cards for the texture `rgb` (H, W, 3)."""
        return hair7.texel_width([p for p in prims if p['material'] == name], rgb.shape[1::-1])

    def hair7_bake(name, eff, rgb=None, al=None):
        """A Tekken 7 hair's baked colours and alpha at its texture's size in the pack, and its alpha test's cut; the
        colours all in its Color01 (its other dyes: hair7_ends)."""
        if rgb is None:
            rgb, al = bake(name, eff)
        dyes_, share = hair_colour(eff, textures, rgb.shape[:2])
        if share is not None:
            rgb = rgb / np.maximum(dyes_, 1e-4) * _col(eff['vectors']['Color01'])
        w, h = rgb.shape[1::-1]
        cut = min(max(eff['scalars'].get('AlphaThreshold', 0.5), 0.0), 1.0)
        return (*hair7.sized(rgb, al, pow2_size(w, h, cap=hair7.side(w, h, MAX_TEX)), cut), cut)

    def hair7_ends(eff, shape, size):
        """A Tekken 7 hair's other dyes at the size (w, h) of its texture in the pack: their colours over Color01's and
        how much of each texel has them (hair7.dyed), or None. shape: its colour texture's."""
        dyes_, share = hair_colour(eff, textures, shape)
        if share is None:
            return None
        return hair7.sized(dyes_ / np.maximum(_col(eff['vectors']['Color01']), 1e-4), share, size)

    def hair7_dye(eff):
        """The mean colour of all of a Tekken 7 fighter's hair dyed as this material's is (the same Color01), and
        whether any of it is a metal."""
        def colour(e):
            return tuple(np.round(_col(e['vectors']['Color01']), 4)) if 'Color01' in e['vectors'] else None
        key = colour(eff)
        if key not in dyes:
            alike = [(name, e) for name, e in ((n, materials.effective(mat_paths[n], colours)) for n in mat_paths)
                     if colour(e) == key and name not in furs and (kind_of(name) or ('',))[0] == 'hair']
            dyes[key] = (hair7.mean_colour([hair7_bake(name, e) for name, e in alike]),
                         any(e['scalars'].get('Metallic', 1.0) > 0 for _, e in alike))
        return dyes[key]

    def build_material(name, turned=False):
        """The material of a polygon of `name`; turned: a hair's texture upside down (its UVs turned: tips_first)."""
        if (name, turned) in made:
            return copy.deepcopy(made[name, turned])
        kind, use_normal, alpha = kind_of(name)
        if kind == 'overlay' and 'lash' in name.lower():
            kind = 'lash'
        mat, vtype, slots = templates[kind]
        if name not in built:
            eff = materials.effective(mat_paths[name], colours)
            # (a lace model's pictures, or a summon the definition's prefabs bake, drawn with a 'glow' template as
            # baked: prefabs8.bake)
            rgb, al = baked.pop(name, None) or (None, None)     # (as kind_of baked it)
            if kind == 'glow' and not prefabs8.lace(name) and not prefabs8.bakes(d, eff):
                rgb, al = glow_bake(eff)
            elif rgb is None:
                rgb, al = bake(name, eff)
            if rgb is None:
                raise ValueError('material %s has no colour texture' % name)
            if name in id_look:                  # (a definition's: IDs at Tekken 8's look)
                from . import idlook
                rgb = idlook.apply(rgb, eff, textures, id_look[name])
            if cache is not None and name in cache.get('shown', ()):    # (a definition's TEKKEN8['covered'])
                from . import covered
                bare, rgb = rgb, covered.paint(rgb, cache['shown'][name])
            if cache is not None and name in cache.get('occlusion', ()):    # (a definition's TEKKEN8['skin_occlusion'])
                rgb = occlusion.apply(rgb, cache['occlusion'][name])
            if name in dark_metal:
                from ..tekken8 import bake as bake8
                rgb = bake8.dark_metal(rgb, eff, textures, dark_metal[name])
            if source.game == 'tekken8' and kind == 'hair':
                from ..tekken8 import bake as bake8
                if bake8.is_bright_hair(rgb, al, eff):
                    bright_hairs.add(name)
                elif name in hair_thick:
                    rgb, al = bake8.thick_hair(rgb, al, eff, hair_thick[name])
                    bright_hairs.add(name)
                elif al is not None:
                    # (thin lines over and over, blended there: cut, Reina's crown was specks, Miary Zo's locks dots)
                    cut = bake8.hair_clip(eff)
                    rgb, al = hair7.sized(rgb, al, pow2_size(rgb.shape[1], rgb.shape[0]))
                    rgb = hair7.filled(hair7.combed(rgb, al, cut, texel_width(name, rgb)), al, cut)
                    al = hair7.clumps(al, cut, texel_width(name, rgb))
                    bright_hairs.add(name)
            if kind == 'skin' and name in skin_mask:     # (a definition's: only the skin texels take the skin's colours)
                from ..tekken8 import bake as bake8
                other, decal = bake8.skin_parts(eff, textures, rgb.shape[:2], skin_mask[name])
                own_gain = skin_mask[name].get('gain', skin_gain)
                rgb = skin.masked(rgb, other, decal, level_of(rgb, own_gain, other < 0.5), skin_mask[name].get('other'))
            elif kind == 'skin':                 # TTT2's skin colours (skin.py)
                rgb = skin.even(rgb, game=source.game) if name in skin_even else rgb
                rgb = skin.stored(rgb, level_of(rgb, skin_gain), game=source.game)
            if kind == 'skin':                   # (its shine and shade: skinmaps.py)
                size = skinmaps.FACE_SIZE if skinmaps.is_face(name) else skinmaps.BODY_SIZE
                shines[name] = skinmaps.shine_map(eff, textures, source.game, d.SEX, slots[2]['mean'], size)
                if source.game == 'tekken8' and name not in (cache or {}).get('occlusion', ()):
                    lights[name] = skinmaps.light_map(eff, textures, slots[3]['mean'], size)
                shine_colours[name] = skinmaps.shine_colour(rgb, source.game)
                scalp = scalp_colour() if name in scalps else None
                if scalp is not None:
                    rgb = occlusion.hide(rgb, scalps[name], scalp)
                shown = [p for p in prims if p['material'] == name]
                lip = mouths.inner_lips(shown, [weight_maps[p['part']] for p in shown], skel['names'])
                if lip is not None:
                    rgb = occlusion.hide(rgb, lip, srgb_to_linear(mouths.INNER_LIP))
            elif kind == 'eye' and painted(eff):
                iris[name] = eyes.iris_width(eff, source.game)
                rgb = eyes.stored(rgb, source.game, iris[name], iris_tint.get(name))
            elif kind == 'mouth':                # TTT2's own mouths' brightness (mouths.py)
                shown = [p for p in prims if p['material'] == name]
                rgb = mouths.stored(rgb, mouths.kind(name, mat_paths), mouths.surface(
                    shown, [weight_maps[p['part']] for p in shown], skel['names']) if shown else None)
            elif kind == 'shade':
                from ..tekken8 import bake as bake8
                al = eyes.shade(al, max([bake8.iris_glow(materials.effective(mat_paths[p['material']], colours))
                                         for p in prims if (kind_of(p['material']) or ('',))[0] == 'eye'], default=0.0))
            elif name in sheets:                 # (Tekken 8's eyebrows, painted on the skin: lashes.sheet)
                rgb, al = sheets[name]
                rgb = np.clip(rgb * gains.get(name, 1.0), 0, 1)
            elif name in atlas:                  # (its lashes: lashes.py)
                from ..tekken8 import bake as bake8
                rgb, al = lashes.strands(rgb, al, bake8.hair_clip(eff), *atlas[name],
                                         strong=d.TEKKEN8.get('lash_strength', lashes.STRONG))
            elif kind == 'lash' and source.game == 'tekken7':
                cards = [p for p in prims if p['material'] == name]
                al = lashes.lighter_below(al, cards, [lashes.lower_share(p, weight_maps[p['part']], skel['names'])
                                                      for p in cards])
            elif kind == 'hair' and source.game == 'tekken7' and name not in furs:
                shape = rgb.shape[:2]
                rgb, al, cut = hair7_bake(name, eff, rgb, al)
                ends = hair7_ends(eff, shape, rgb.shape[1::-1])
                texel = texel_width(name, rgb)
                if slots[1]['texture'] is not None:
                    sheens[name] = hair7.sheen(nut.decode(slots[1]['texture']), rgb, al, cut, texel)
                dye, metal = hair7_dye(eff)
                own, rgb = rgb, np.clip(hair7.stored(rgb, al, cut, dye, texel, metal) * gains.get(name, 1.0), 0, 1)
                if ends is not None:
                    rgb = hair7.dyed(rgb, own, al, cut, *ends)
                rgb, al = hair7.filled(rgb, al, cut), hair7.clumps(al, cut, texel if metal else None)
                al, cut = hair7.tested(al, cut)
                cutoffs[name] = clear_of_dissolve(int(round(255 * cut)))
                bright_hairs.add(name)
            elif name in gains or kind in gains:  # (a definition's GAIN)
                rgb = np.clip(rgb * gains.get(name, gains.get(kind)), 0, 1)
            if source.game == 'tekken7' and kind in ('overlay', 'lash'):
                if name not in sheets and eff['base'].startswith('M_CH_AnisoHair'):
                    rgb = lashes.lit_as_hair(rgb)
                rgb = lashes.warm(rgb)
            if name in fill_under and al is not None:    # (a definition's: no dark texels round what its alpha draws)
                from ..tekken8 import bake as bake8
                rgb = bake8.fill_under(rgb, al >= 0.5)
            if source.game == 'tekken7' and kind == 'cloth':
                rgb = rgb if lifted(name, kind) else fabric.light(rgb, deep)
            elif kind == 'cloth':
                from ..tekken8 import bake as bake8
                rgb = fabric.sheer(rgb)[0] if bake8.is_sheer(eff) else bake8.satin_look(rgb, eff, textures)
            built[name] = image_of(rgb, al, kind), eff['textures'].get('Normal') if use_normal else None
            if kind == 'cloth':
                shines[name] = shine_map(name, eff, fabric.SIZE if source.game == 'tekken7'
                                         else side_of(name, kind, built[name][0].size))
            if 'AlphaThreshold' in eff['scalars'] and name not in cutoffs:
                cutoffs[name] = clear_of_dissolve(int(round(255 * min(max(eff['scalars']['AlphaThreshold'], 0.0), 1.0))))
            if colours_2p is not None and kind == 'cloth' and shines[name] is not None:
                eff2 = materials.effective(mat_paths[name], colours_2p)
                rgb2, _ = bake(name, eff2)
                if name in id_look:
                    from . import idlook
                    looks2 = idlook.looks_2p(bake(name, eff)[0], eff, rgb2, eff2, textures, id_look[name])
                    rgb2 = idlook.apply(rgb2, eff2, textures, looks2)
                if cache is not None and name in cache.get('shown', ()):     # (where player 1's are)
                    from . import covered
                    rgb2 = covered.paint(rgb2, cache['shown'][name], bare)
                if name in dark_metal:
                    from ..tekken8 import bake as bake8
                    rgb2 = bake8.dark_metal(rgb2, eff2, textures, dark_metal[name])
                rgb2 = np.clip(rgb2 * gains.get(name, gains.get(kind, 1.0)), 0, 1)
                if source.game == 'tekken7':
                    rgb2 = rgb2 if lifted(name, kind) else fabric.light(rgb2, deep)
                else:
                    from ..tekken8 import bake as bake8
                    rgb2 = fabric.sheer(rgb2)[0] if bake8.is_sheer(eff) else bake8.satin_look(rgb2, eff2, textures)
                side, one = side_of(name, kind, built[name][0].size), built[name][0]
                two = image_of(rgb2, None, kind)
                if one.mode == 'RGBA':
                    two.putalpha(one.getchannel('A').resize(two.size, Image.LANCZOS))
                seconds[name] = two
                one, two = (bank.sized(im, alpha, name in fill_under, side) for im in (one, two))     # (as the pack's)
                places = sizes.places([p for p in prims if p['material'] == name], *one.shape[1::-1])
                if cache is not None and name in cache.get('shown', ()):     # (its two colours for what is seen)
                    places = covered.seen(places, cache['shown'][name], one.shape[:2])
                f = colours2p.tint(one[..., :3] / 255.0, two[..., :3] / 255.0, palette, places)
                if f is not None:
                    tints[name] = f, palette_numbers(f, 0.0), two[..., :3]
            if colours_2p is not None and name in layer_add and 'colour' in templates:
                # (a definition's: player 2's colours added over a material no palette reaches: colours2p.fit_add)
                eff2 = materials.effective(mat_paths[name], colours_2p)
                rgb2, _ = bake(name, eff2)
                rgb2 = np.clip(rgb2 * gains.get(name, gains.get(kind, 1.0)), 0, 1)
                if name in fill_under and al is not None:
                    from ..tekken8 import bake as bake8
                    rgb2 = bake8.fill_under(rgb2, al >= 0.5)
                img1 = built[name][0]
                c1 = np.asarray(img1.convert('RGB'), np.float64) / 255.0
                c2 = np.asarray(image_of(rgb2, None, kind).convert('RGB'), np.float64) / 255.0
                drawn = (np.asarray(img1.getchannel('A')) >= 128) if img1.mode == 'RGBA' else np.ones(c1.shape[:2], bool)
                rows = layer_rows.get(name)
                most = max(g for _, g in rows) if rows else 1.0   # (the palette at the most, the shade under it)
                f = colours2p.fit_add(c1, c2, drawn, palette, np.asarray(layer_add[name], np.float64) * most)
                if f is not None and rows:
                    f['shade'] = f['shade'] * layer_rows_gain(rows, len(f['shade']))[:, None] / most
                if f is not None:
                    layers[name] = f, palette_numbers(f)
        albedo, normal = built[name]
        mat = copy.deepcopy(mat)
        if kind == 'cloth' and shines.get(name) is not None:     # (its own shader and numbers: fabric.py)
            fabric.dress(mat, shines[name], highlight(name))
        if name in tints:
            palette_props(mat, *tints[name][:2])
        if (kind == 'glow' or prefabs8.bakes(d, materials.effective(mat_paths[name], colours))) and glow_two_sided(name):
            mat['cull'] = 0                      # (a two-sided glowing part: the tail's fur cards)
        elif kind == 'glow_cut' and not prefabs8.lace(name) and glow_two_sided(name):
            mat['cull'] = 0                      # (a two-sided sheet a definition draws unlit: Angel Jin's wings)
        elif source.game == 'tekken8' and prefabs8.two_sided(name):
            mat['cull'] = 0                      # (a summon's sheet whose back layer a remesh left out: convert/remesh8.py)
        if kind == 'hair' and mat['alpha_test'] and name in cutoffs:
            mat['ref'] = cutoffs[name]  # where Tekken 7 cuts its strands (the template's own cut is higher)
        if (kind in ('cloth', 'glow_cut') or prefabs8.lace(name)) and alpha and not mat['alpha_test'] \
                and 'colour_alpha' in templates:
            for key in ('alpha_test', 'alpha_func', 'ref'):    # cloth with holes (lace, frills, feathers): alpha-tested
                mat[key] = templates['colour_alpha'][0][key]
            if name in getattr(d, 'TEKKEN8', {}).get('own_cut', ()):   # (a definition's: where Tekken 8 cuts it)
                mat['ref'] = cutoffs[name]
            if prefabs8.lace_ref(name) is not None:            # (a dissolving lace model's: convert/lace8.py)
                mat['ref'] = prefabs8.lace_ref(name)
        if name in shine_colours:
            mat['props'] = [(n, shine_colours[name] + list(v[3:]) if n == 'NU_vReg_00' else v) for n, v in mat['props']]
        ids, side = [], side_of(name, kind, albedo.size)
        for i, slot in enumerate(slots):
            if i == 0:
                image = albedo.transpose(Image.FLIP_TOP_BOTTOM) if turned else albedo
                ids.append(bank.image((name, turned), image, 2 if alpha else 0, alpha,
                                      solid=cutoffs.get(name, HAIR_SOLID_REF) if name in bright_hairs else None,
                                      cap=side, apart=name in fill_under or name in atlas))
                if name in tints:                # (its colour and how much of it is its own: tintblocks.py)
                    f, _, two = tints[name]
                    ids[-1], tint_mask = bank.tint(name, ids[-1], two, f['ends'])
                if kind == 'cloth':              # (an Improved fighter's, by the same two palette colours)
                    pictures = (image, seconds[name]) if name in tints else (image,)

                    def colour_at(size, pictures=pictures, apart=name in fill_under):
                        out = [bank.sized(im, alpha, apart, size=size) for im in pictures]
                        return out if len(out) > 1 else out[0]
                    bank.finer_at(ids[-1], finer_size(name, image.size, sizes.CANVAS), colour_at)
                if name in big:                  # (a definition's: a picture with small detail, halved last)
                    bank.kept.add(ids[-1] - bank.first)
            elif i == 1 and name in sheens:
                ids.append(bank.add(('sheen', name), sheens[name], slot['fmt']))
            elif name in iris and slot['texture'] is not None:       # (eyes.py: TTT2's own eye maps)
                own = nut.decode(slot['texture'])
                ids.append(bank.add(('eye', slot['texture']['gidx'], round(iris[name], 3)),
                                    eyes.fitted(eyes.shine(own) if i == eyes.SHINE_SLOT else own, iris[name]),
                                    slot['fmt']))
            elif kind == 'hair' and source.game == 'tekken8' and slot['texture'] is not None:
                # Tekken 8 has nothing like the template's other textures (the hair shader's ramps from the roots
                # along v and its highlights' noise, the same in TTT2's hair textures): the template's own
                ids.append(bank.add(('template', slot['texture']['gidx']), nut.decode(slot['texture']), slot['fmt']))
            elif i == 2 and shines.get(name) is not None:
                ids.append(shine_of(name, slot))
                if kind == 'cloth' and not fabric.is_flat(shines[name]):
                    eff = materials.effective(mat_paths[name], colours)
                    bank.finer_at(ids[-1], finer_size(name, shine_size(eff), sizes.CANVAS),
                                  lambda size, eff=eff: shine_map(name, eff, max(size)))
            elif i == 3 and name in tints:       # (which texels keep their own colour, the rest's palette colour)
                ids.append(tint_mask)
            elif i == 3 and lights.get(name) is not None:
                ids.append(bank.add(('light', name), lights[name], slot['fmt']))
            elif i == 1 and normal_slot(slot):
                # a normal map slot (R = 0, G = Y, B = 0, A = X)
                if textures.exists(normal):
                    ids.append(bank.normal(normal, Image.fromarray(textures.get(normal)[0]), side))
                    if kind == 'cloth':
                        bank.finer_at(ids[-1], finer_size(name, textures.size(normal, sizes.FINER_MOST)),
                                      lambda size, path=normal: bank.relief(
                                          Image.fromarray(textures.get(path, max(size))[0]), size))
                else:
                    ids.append(bank.constant((0, 128, 0, 128), 2))
            else:
                mean = slot['mean'] if slot['mean'] is not None else np.array([128, 128, 128, 255])
                ids.append(bank.constant(tuple(mean), slot['fmt']))
        for t, gid in zip(mat['textures'], ids):
            t['id'] = gid
            t['wrap_s'] = t['wrap_t'] = WRAP_REPEAT        # Tekken 7 repeats textures (UVs run past 0..1)
        if (kind == 'hair' and name not in furs) or (kind not in ('cloth', 'glow') and of_face(name, kind)) \
                or prefabs8.lace(name):
            # (halved after all others: the hair's narrow cards, whose strands would blur; the face, what is looked at
            # first: at 256 texels Miary Zo's painted eyeshadow edge and winged eyeliner went to DXT blocks; a lace
            # summon's pictures, its pieces' holes and torn edges)
            bank.kept.update(i - bank.first for i in ids)
        bank.drawn_on(ids, surface.get(name, (0.0, 1.0))[1])
        if name in tints:
            bank.together([ids[0], ids[3]])      # (its colour and how much of it is its own: texel for texel)
        made[name, turned] = mat, vtype, kind
        return copy.deepcopy(made[name, turned])

    def lifted(name, kind):
        """Whether a definition's GAIN brings a material to what its own game shows already (Noctis's outfit, measured
        on his pictures: fabric.light over it made his grey shirt, 48 49 59 there, 73 83 103)."""
        return name in gains or kind in gains

    def image_of(rgb, alpha, kind):
        """A baked colour as TTT2 stores it (albedo_image); a cloth's at fabric.POWER."""
        return albedo_image(rgb, alpha, fabric.POWER if kind == 'cloth' else None)

    def highlight(name):
        """The numbers of a cloth's highlight: in white, or in its own colour (woven cloth, satin, sheer cloth)."""
        eff = materials.effective(mat_paths[name], colours)
        if source.game == 'tekken7':
            return fabric.WOVEN if fabric.is_woven(eff) else fabric.PLAIN
        from ..tekken8 import bake as bake8
        return (fabric.SHEER if bake8.is_sheer(eff)
                else fabric.WOVEN if bake8.is_satin(eff, textures) else fabric.PLAIN)

    def shine_size(eff):
        """The size (w, h) of the picture a cloth's shine map is made from, or None."""
        t = eff['textures']
        path = t.get('RMA_A') if source.game == 'tekken8' else t.get('specluar') if '_met_nopat' in eff['base'] \
            else t.get('Normal')
        return textures.size(path, sizes.CANVAS) if textures.exists(path) and not prefabs8.bakes(d, eff) else None

    def shine_of(name, slot):
        """The texture of a cloth's or a skin's shine map (one colour where it hardly varies)."""
        if fabric.is_flat(shines[name]):
            return bank.constant(tuple(shines[name].reshape(-1, 4).mean(0).round().astype(int)), slot['fmt'])
        return bank.add(('shine', name), shines[name], slot['fmt'])

    def palette_numbers(f, *offset):
        """The palette numbers of a tint's or an added layer's two colours -> (nn, nn + 1), written to `palettes` with
        what the game adds to their shades (colours.Palette.place)."""
        nn = colours2p.FIRST_PALETTE + len(palettes)
        for k, (_, rgb1, _, rgb2) in enumerate(f['groups']):
            palettes[nn + k] = ([float(x) for x in rgb1], [float(x) for x in rgb2]) + offset
        return nn, nn + 1

    def palette_props(mat, f, nns):
        """`mat` with the palette colours (player 1's and the numbers the game finds a player's by) of a fit."""
        values = {n: [float(x) for x in rgb1] + [float(colours2p.ID_BASE + nn)]
                  for n, (_, rgb1, _, _), nn in zip(('NU_vReg_04', 'NU_vReg_07'), f['groups'], nns)}
        mat['props'] = [(n, values.get(n, v)) for n, v in mat['props']]

    def layer_material(name):
        """The colourable, alpha-tested material of an added 2P colour layer (colours.fit_add)."""
        if name in made_layers:
            return copy.deepcopy(made_layers[name])
        f, nns = layers[name]
        albedo = built[name][0]
        mat, vtype, slots = templates['colour']
        mat = copy.deepcopy(mat)
        alpha_from = templates.get('colour_alpha', templates['colour'])[0]
        for key in ('alpha_test', 'alpha_func', 'ref'):
            mat[key] = alpha_from[key]
        mat['src'], mat['dst'] = ADD_BLEND       # (added to what is under it, as the game's own lit additive parts)
        size = pow2_size(*albedo.size, cap=side_of(name, kind_of(name)[0], albedo.size))       # (its base's own)

        def image(a):
            return np.asarray(Image.fromarray(a, 'L').resize(size, Image.LANCZOS))
        if albedo.mode == 'RGBA':                # (the base's own alpha, sized as the bank sizes it: the layer covers
            # what the base draws to the texel; cut at 128 and sized apart, gold hairlines showed at its edges)
            cut = np.asarray(albedo.resize(size, Image.LANCZOS))[..., 3]
        else:
            cut = image((f['alpha'] * 255).astype(np.uint8))
        shade = np.stack([image((np.clip(f['shade'], 0, 1) * 255 + 0.5).astype(np.uint8))] * 3 + [cut], -1)
        ids = []
        for i, slot in enumerate(slots):
            if i == 0:
                ids.append(bank.add(('layer-shade', name), shade, 2))
            elif i == 1 and normal_slot(slot):                  # (flat: lit by ADD_NORMAL alone)
                ids.append(bank.constant((0, 128, 0, 128), 2))
            elif i == 3:                                        # (one group: the mask's one colour)
                ids.append(bank.constant((255, 0, 0, 255), 0))
            elif i == 2:                                        # (no shine of its own: it only adds colour)
                ids.append(bank.constant((0, 0, 0, 255), slot['fmt']))
            else:
                mean = slot['mean'] if slot['mean'] is not None else np.array([128, 128, 128, 255])
                ids.append(bank.constant(tuple(mean), slot['fmt']))
        for t, gid in zip(mat['textures'], ids):
            t['id'] = gid
            t['wrap_s'] = t['wrap_t'] = WRAP_REPEAT        # Tekken 7 repeats textures (UVs run past 0..1)
        palette_props(mat, f, nns)
        bank.drawn_on(ids, surface.get(name, (0.0, 1.0))[1])
        bank.together([ids[0], made[name, False][0]['textures'][0]['id']])       # (one alpha: texel for texel)
        made_layers[name] = mat, vtype
        return copy.deepcopy(made_layers[name])

    # Tekken 8's eyebrows and lashes (their strand cards' materials: lashes.py): the brows painted on a sheet of the
    # face's skin {material: (rgb, alpha)}; for the others the part of their atlas they use (None: all) and
    # their cards' size
    sheets, atlas = {}, {}

    def paint_brow(names, among, level):
        """The eyebrow materials `names` (lowest first) painted as one, the last of them, on the skin of the
        primitives `among`."""
        nonlocal prims
        layers = []
        for n in names:
            eff = materials.effective(mat_paths[n], colours)
            clip = None if eff['base'].startswith('M_CH_trans') else 0.5 if source.game == 'tekken7' \
                else bake8.hair_clip(eff)
            rgb, al = bake(n, eff)
            if eff['base'].startswith('M_CH_AnisoHair'):
                rgb = lashes.lit_as_hair(rgb)
            layers.append(([p for p in prims if p['material'] == n], rgb, al, clip))
        sheet = lashes.sheet(layers, [p for p in among if (kind_of(p['material']) or ('',))[0] == 'skin'], level)
        if sheet:
            sheets[names[-1]] = sheet[1:]
            surface.update(sizes.surfaces(sheet[:1]))
            log('  %s: painted on the skin (%d vertices for %d)' % (
                ' + '.join(names), len(sheet[0]['pos']), sum(len(np.unique(p['tris'])) for x in layers for p in x[0])))
            prims = [p for p in prims if p['material'] not in names] + [sheet[0]]

    if source.game == 'tekken7':                # (Negan's: strips of strands over a painted brow)
        brows = [n for n in dict.fromkeys(p['material'] for p in prims)
                 if 'brow' in n.lower() and (kind_of(n) or ('',))[0] == 'overlay']
        hairs = [n for n in brows if materials.effective(mat_paths[n], colours)['base'].startswith('M_CH_AnisoHair')]
        if hairs:
            face = next((p['part'] for p in prims if (kind_of(p['material']) or ('',))[0] == 'eye'), None)
            paint_brow([n for n in brows if n not in hairs] + hairs, [p for p in prims if p['part'] == face], 1.0)
    if source.game == 'tekken8':
        from ..tekken8 import bake as bake8
        strands = [n for n in dict.fromkeys(p['material'] for p in prims)
                   if bake8.is_strands(n) and (kind_of(n) or ('',))[0] == 'overlay']
        for name in [n for n in strands if 'lash' not in n.lower()]:
            own = [p for p in prims if p['material'] == name]
            paint_brow([name], [p for p in prims if p['part'] == own[0]['part']], lashes.LEVEL)
        cut = lashes.boxes(prims, [n for n in strands if n not in sheets])
        atlas = {n: (cut.get(n), lashes.spans(prims, n)) for n in strands if n not in sheets}
        for name in strands:                     # (made from the cards as this try has them, not as the last had)
            built.pop(name, None)
            made.pop((name, False), None)
            bank.forget((name, False))

    meshes, dropped = {}, []
    seen = set()                    # the triangles drawn so far (a hair material's second pass draws them again)

    def second_pass(prim):
        """Whether it is Tekken 7's blended pass over a hair (M_CH_AnisoHair_Pass2): its first pass has the colours
        and the strands (Master Raven's braids name both, the blended one first)."""
        return source.game == 'tekken7' and kind_of(prim['material']) is not None \
            and '_Pass2' in materials.effective(mat_paths[prim['material']], colours)['base']
    prims = sorted(bands(prims), key=second_pass)       # (before the numbers: `drawn` and `back` go by them)

    def both_sides(name):
        """Whether a material is cloth that Tekken 7 draws from both sides (Tekken 8's fighters fill their vertex
        budget as they are)."""
        return source.game == 'tekken7' and (kind_of(name) or ('',))[0] == 'cloth' and bool(
            materials.effective(mat_paths[name], colours)['overrides'].get('TwoSided'))
    drawn = [i for i, p in enumerate(prims) if kind_of(p['material']) is not None]
    back = {drawn[i]: m for i, m in backs.find([prims[i] for i in drawn], both_sides, log).items()}
    if source.game == 'tekken7':                 # (Tekken 8's sleeves: not looked at)
        prims = creases.even(prims, drawn, [i for i in drawn if kind_of(prims[i]['material'])[0] == 'cloth'],
                             weight_maps, skel['names'], skel['parent'], bone.world_matrices(skel), log)
    prims = plates.under(prims, getattr(d, 'PLATES', {}), weight_maps, skel['names'], log)
    for number, prim in enumerate(prims):
        name = prim['material']
        if kind_of(name) is None:
            dropped.append(name)
            continue
        behind = back.get(number, np.zeros(len(prim['tris']), bool))         # (its triangles drawn from behind too)
        if hidden is not None and len(hidden) == len(prim['pos']):
            keep = ~hidden[prim['tris']].any(1)
            prim, behind = dict(prim, tris=prim['tris'][keep]), behind[keep]
            if not len(prim['tris']):
                continue
        if prim['part'] in covered and len(covered[prim['part']]) == len(prim['pos']):
            keep = ~covered[prim['part']][prim['tris']].any(1)
            prim, behind = dict(prim, tris=prim['tris'][keep]), behind[keep]
            if not len(prim['tris']):
                continue
        if kind_of(name)[0] == 'lens':
            prim = outer_sheet(prim)
            behind = np.zeros(len(prim['tris']), bool)                      # (glass: no cloth, no back)
        corners = np.sort(np.round(prim['pos'][prim['tris']], 1).reshape(len(prim['tris']), -1), 1)
        shape = hash(corners[np.lexsort(corners.T[::-1])].tobytes())
        if shape in seen:
            dropped.append(name + ' (a second pass)')
            continue
        seen.add(shape)
        # Tekken 8's hair cards run from their tips at the top of their textures: turned over, as TTT2's run
        turned = source.game == 'tekken8' and kind_of(name)[0] == 'hair' and tips_first(prim)
        mat, vtype, kind = build_material(name, turned)
        # Tekken 7 splits vertices its meshes share (copies with the same position, normal, uv and skin weights);
        # they are welded: the game skins a fighter's vertices into a buffer made for its own fighters' (~30k)
        used = np.unique(prim['tris'])
        same = np.concatenate([np.round(prim['pos'][used], 3), np.round(prim['nrm'][used], 4),
                               np.round(prim['uv'][used], 6), weight_maps[prim['part']][prim['joints'][used]],
                               np.round(prim['weights'][used], 4)], 1)
        _, first, which = np.unique(same, axis=0, return_index=True, return_inverse=True)
        remap = np.full(len(prim['pos']), -1, np.int64)
        remap[used] = which.reshape(-1)
        tris = remap[prim['tris']]
        keep = (tris[:, 0] != tris[:, 1]) & (tris[:, 1] != tris[:, 2]) & (tris[:, 0] != tris[:, 2])
        tris, behind = tris[keep], behind[keep]
        used = used[first]
        fold_nrm, edge, pleats = np.zeros((0, 3)), np.zeros(0, bool), (np.zeros(0, np.int64), np.zeros((0, 3)))
        if both_sides(name):                     # (its folds' corners: backs.py)
            pose = backs.opened(prim['pos'][used], weight_maps[prim['part']][prim['joints'][used]],
                                prim['weights'][used], skel['names'], skel['parent'], bone.world_matrices(skel))
            tris, of, fold_nrm, edge = backs.folds(prim['pos'][used], prim['nrm'][used], tris, pose)
            used = np.concatenate([used, used[of]])
            pleats = backs.pleats(prim['pos'][used], prim['nrm'][used], tris, edge)
        n_own, over = len(used), np.zeros(0, np.int64)                      # (the folds' corners the last of them)
        if behind.any():                         # (a strip hanging free: its back is no inside)
            free = behind & backs.strips(prim['pos'][used], tris)
            turn, over = backs.turned(tris[free], n_own)
            tris, used = np.concatenate([tris, turn]), np.concatenate([used, used[over]])
            behind = np.concatenate([behind & ~free, np.zeros(len(turn), bool)])
        front, n_front = tris, len(used)
        if behind.any():                         # (cloth seen from inside as well: backs.py)
            turn, of = backs.turned(tris[behind], n_front)
            tris, used = np.concatenate([tris, turn]), np.concatenate([used, used[of]])
        n = len(used)
        if n >= 0xFFFF:
            raise ValueError('section of %s has too many vertices for one NUD polygon' % name)
        pos = prim['pos'][used]
        nrm = prim['nrm'][used]
        nrm[n_own - len(fold_nrm):n_own] = fold_nrm
        nrm[n_own:n_front] = -nrm[over]
        if n > n_front:                          # (the back of a fold's corner has the corner's own normal turned, a
            lit = nrm[:n_front].copy()           # pleat's edge's the pleat's beside it)
            lit[pleats[0]] = pleats[1]
            nrm[n_front:] = lit[of]
        nrm[n_front:] = backs.lean(-nrm[n_front:])
        edge = n_own - len(edge) + np.flatnonzero(edge)                     # (the edges of its pleats)
        nrm[edge] = backs.lean(nrm[edge])
        if kind == 'shade':                      # (clear of the eyeball: eyes.py)
            pos = pos + (0.0, 0.0, eyes.SHADE_OFFSET)
        # winding: TTT2's front faces are counter-clockwise around the vertex normal; orient by the normals
        g = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
        if float(((g * nrm[tris].sum(1)).sum(1) < 0).mean()) > 0.5:
            tris = tris[:, [0, 2, 1]]
        nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
        uv = prim['uv'][used]
        if turned:
            uv = uv * (1.0, -1.0) + (0.0, 1.0)
        if name in atlas:
            low = lashes.below(prim, lashes.lower_share(prim, weight_maps[prim['part']], skel['names']))
            uv = lashes.moved(uv, atlas[name][0], low[used])
        # skin weights: Tekken 7 bones -> TTT2 bones, merged, the four largest, renormalised
        tj = weight_maps[prim['part']][prim['joints'][used]]
        tw = prim['weights'][used]
        bones = np.zeros((n, 4), np.int64)
        wts = np.zeros((n, 4))
        for v in range(n):
            acc = {}
            for j, w in zip(tj[v], tw[v]):
                if w > 0:
                    acc[int(j)] = acc.get(int(j), 0.0) + float(w)
            top = sorted(acc.items(), key=lambda x: -x[1])[:4]
            s = sum(w for _, w in top)
            for q, (j, w) in enumerate(top):
                bones[v, q] = j
                wts[v, q] = w / s
            for q in range(len(top), 4):
                bones[v, q] = top[0][0]
        # tangent frame: TTT2's tangent is +dP/du, its bitangent -dP/dv
        tan = prim['tan'][used][:, :3]
        tan = tan - nrm * (tan * nrm).sum(1, keepdims=True)
        tan /= np.maximum(np.linalg.norm(tan, axis=1, keepdims=True), 1e-9)
        a, b, c = tris.T
        e1, e2 = pos[b] - pos[a], pos[c] - pos[a]
        du1, dv1 = uv[b, 0] - uv[a, 0], uv[b, 1] - uv[a, 1]
        du2, dv2 = uv[c, 0] - uv[a, 0], uv[c, 1] - uv[a, 1]
        det = du1 * dv2 - du2 * dv1
        ok = np.abs(det) > 1e-12
        dPdv = (e2 * du1[:, None] - e1 * du2[:, None]) / np.where(ok, det, 1)[:, None]
        acc = np.zeros((n, 3))
        for col in (a, b, c):
            np.add.at(acc, col[ok], dPdv[ok])
        bit = np.cross(nrm, tan)
        bit *= np.where((bit * -acc).sum(1) >= 0, 1.0, -1.0)[:, None]
        # the template's vertex type when it has float bone weights, else 0x13 (u32 bones, f32 weights,
        # f32 normal / bitangent / tangent)
        vt = vtype if (vtype & 0xF0) == 0x10 else 0x13
        verts = np.zeros(n, nud.vertex_dtype(vt, 0x10))
        verts['pos'] = pos
        if 'pw' in verts.dtype.names:
            verts['pw'] = 100.0                      # what the game's files store
        verts['nrm'][:, :3] = nrm
        verts['nrm'][:, 3] = 1.0
        if 'tan' in verts.dtype.names:
            verts['tan'][:, :3] = tan
            verts['tan'][:, 3] = 1.0
            verts['bitan'][:, :3] = bit
            verts['bitan'][:, 3] = 1.0
        if name in flat_nrm:                     # (a definition's: one normal for the whole material)
            flat_normals(verts, flat_nrm[name])
        verts['bones'] = bones
        verts['w'] = wts
        verts['uv'][:, 0, :] = uv
        halves = [(tris, verts, mat)]
        if n > n_front:                          # (the backs in a polygon of their own: their material has no shine)
            back_side = tris.min(1) >= n_front
            halves = [(tris[~back_side], verts[:n_front], mat),
                      (tris[back_side] - n_front, verts[n_front:], backs.matt(mat))]
        for half, hverts, hmat in halves:
            strip = strips.stripify(half)
            if not strips.check(half, strip) or len(strip) >= 0x10000:
                raise ValueError('could not make triangle strips for %s' % name)
            meshes.setdefault(prim['part'], []).append(dict(vtype=vt, uvtype=0x10, pflag=4, tail=bytes(12),
                                                            indices=np.array(strip, np.uint16), verts=hverts,
                                                            materials=[hmat], _order=ORDER[kind]))
        if name in layers:
            # an added layer over each side of a two-sided sheet: the second one turned (its triangles), each a hair
            # off its side (the template's vertex type: the colourable shader's tangents); both lit as a sheet facing
            # up (ADD_NORMAL: lit by its own normal, a card's side away from the stage's light added almost nothing)
            lmat, lvtype = layer_material(name)
            lvt = lvtype if (lvtype & 0xF0) == 0x10 else 0x13
            for side, ltris in zip((1.0, -1.0), layer_sides(pos[:n_front], nrm[:n_front], front)):
                lverts = np.zeros(n_front, nud.vertex_dtype(lvt, 0x10))
                for field in verts.dtype.names:
                    if field in lverts.dtype.names:
                        lverts[field] = verts[field][:n_front]
                lverts['pos'] = pos[:n_front] + side * nrm[:n_front] * ADD_OFFSET
                if 'pw' in lverts.dtype.names:
                    lverts['pw'] = 100.0
                flat_normals(lverts, ADD_NORMAL)
                lstrip = strips.stripify(ltris)
                if not strips.check(ltris, lstrip) or len(lstrip) >= 0x10000:
                    raise ValueError('could not make triangle strips for the 2P colour layer of %s' % name)
                meshes[prim['part']].append(dict(vtype=lvt, uvtype=0x10, pflag=4, tail=bytes(12),
                                                 indices=np.array(lstrip, np.uint16), verts=lverts,
                                                 materials=[copy.deepcopy(lmat)], _order=ORDER['colour'],
                                                 _layer=name, _trim=(uv, ltris)))
    # each layer over the triangles it draws (colours.drawn_triangles: its alpha test passes somewhere in them, at
    # its texture's size once the textures fit their budget, LAYER_MARGIN texels round included): a layer is a copy
    # of its polygon's vertices, and over a costume whose colours change only in places most of them drew nothing
    # (Miary Zo: 16.4k layer vertices of her 54.5k, 10.1k of them drawing)
    halvings = (bank.finest() if improved else bank).fit(texture_bytes, dry=True)
    layers = dict(layers)                        # (those left out below come back in a next try)
    for tag in meshes:
        kept = []
        for p in meshes[tag]:
            if '_trim' in p:
                uv, tris = p.pop('_trim')
                mat = p['materials'][0]
                i = mat['textures'][0]['id'] - bank.first
                alpha = bank.halved(i, halvings.get(i, 0))[..., 3]
                drawn = colours2p.drawn_triangles(uv, tris, alpha, mat['ref'], LAYER_MARGIN)
                if not drawn.any():
                    continue
                used, ltris = np.unique(tris[drawn], return_inverse=True)
                ltris = ltris.reshape(-1, 3)
                strip = strips.stripify(ltris)
                if not strips.check(ltris, strip) or len(strip) >= 0x10000:
                    raise ValueError('could not make triangle strips for the 2P colour layer of %s' % p['_layer'])
                p['verts'], p['indices'] = p['verts'][used], np.array(strip, np.uint16)
            kept.append(p)
        meshes[tag] = kept
    empty = sorted(set(layers) - {p['_layer'] for polys in meshes.values() for p in polys if p.get('_layer')})
    for name in empty:
        layers.pop(name, None)
    if empty:
        log('  2P colours: no layer over %s (none of its triangles draws any of it)' % ', '.join(empty))

    def leave_out(name):
        for tag in meshes:
            meshes[tag] = [p for p in meshes[tag] if p.get('_layer') != name]
        layers.pop(name, None)
    if improved:                                 # (its layers are the plain model's: their colours are in its palettes)
        for name in cache['left_out']:
            leave_out(name)
    total = sum(len(p['verts']) for polys in meshes.values() for p in polys)
    by_size = collections.Counter()
    for polys in meshes.values():
        for p in polys:
            if p.get('_layer'):
                by_size[p['_layer']] += len(p['verts'])
    budget = IMPROVED_VERTICES if improved else getattr(d, 'VERTEX_BUDGET', VERTEX_BUDGET)
    if source.game == 'tekken8' and cache is not None and (     # (an Improved fighter's need not fill it)
            abs(budget - total) > LAYER_SLACK if fill is None and not improved
            else total > budget and not (fill or {}).get('last')):
        # (convert: made again, decimated to fill the budget by these measures)
        return dict(total=total, budget=budget, layers=dict(by_size), counts=counted,
                    target=fill['used'] if fill else cache['target'], room=budget - LAYER_SLACK // 2 - total)

    def used_textures():
        return {t['id'] for polys in meshes.values() for p in polys for m in p['materials'] for t in m['textures']}

    plain = []
    for name, n in by_size.most_common():
        if total <= budget:
            break
        leave_out(name)
        total -= n
        plain.append(name)
    if improved and plain:
        log('  not made of more vertices: it would lose the 2P colour layers over %s; its clothes\' textures alone are '
            'finer' % ', '.join(plain))
        return None
    if cache is not None:
        cache['left_out'] = plain + empty
    if plain:
        log('  over %d vertices: no 2P colour layers over %s (player 2 has player 1\'s colours there)' % (
            budget, ', '.join(plain)))
    # the textures the materials use (a left-out layer's are not), numbered again (the bank as it is stays for an
    # Improved fighter's model: `made` names its numbers)
    bank = copy.copy(bank)
    renumber = bank.keep(used_textures())
    slots = {id(t): t for polys in meshes.values() for p in polys for m in p['materials'] for t in m['textures']}
    for t in slots.values():
        t['id'] = renumber[t['id']]
    for polys in meshes.values():
        for p in polys:
            p.pop('_layer', None)
    nmeshes = []
    for tag in sorted(meshes, key=lambda p: mesh_order[p][2]):
        mname, singlebind, _ = mesh_order[tag]
        polys = sorted(meshes[tag], key=lambda p: p['_order'])
        for p in polys:
            del p['_order']
        sph = nud.bounding_sphere(np.concatenate([p['verts']['pos'] for p in polys]))
        nmeshes.append(dict(name=mname, sphere=sph, center=sph[:3], sort_bias=0.0, zero=0, boneflag=0x2c,
                            singlebind=bidx[singlebind], polys=polys))
    allp = np.concatenate([p['verts']['pos'] for m in nmeshes for p in m['polys']])
    if improved:                            # (each piece in the half the plain one's is in)
        from . import wardrobe
        pieces = wardrobe.pieces_like(nmeshes, cache['pieces'])
    else:
        pieces = outfit_halves(nmeshes, d, skel)
    bank.load_copies(texture_files(nmeshes, d, skel, pieces))
    if improved:
        bank = bank.improved(texture_bytes)
        log('  textures: %d, %d KB' % (len(bank.sources), bank.total() // 1024))
    else:
        if cache is not None:
            cache.update(bank=copy.copy(bank), vertices=len(allp), pieces=pieces)
        asked = bank.total()
        halved = bank.fit(texture_bytes)
        log('  textures: %d, %d KB%s' % (len(bank.sources), bank.total() // 1024,
                                         ' (%d KB before %d were halved to the budget)' % (asked // 1024, halved)
                                         if halved else ''))
    if len(allp) > budget:
        log('  WARNING: %d vertices: more than the game skins for a fighter (about %d); the other fighters in a fight '
            'may break' % (len(allp), budget))
    model = dict(version=0x0201, sphere=nud.bounding_sphere(allp), bone_first=None, meshes=nmeshes)
    log('  model: %d meshes, %d polygons, %d vertices, %d textures (dropped: %s)' % (
        len(nmeshes), sum(len(m['polys']) for m in nmeshes), len(allp), len(bank.textures),
        ', '.join(dropped) or 'none'))
    if palettes:
        log('  2P colours: %s%s; palette numbers %s' % (
            ', '.join(sorted(tints)), '; added layers over %s' % ', '.join(sorted(layers)) if layers else '',
            sorted(palettes)))
    lids.hang(model, skel)                       # (its eyes close as TTT2's face animations turn the donor's)
    out = palettes or None
    if source.game == 'tekken8':                 # (the game's record order: convert/recordorder.py)
        from . import recordorder
        skel, model = recordorder.write(skel, model, log)
    if improved:
        return nud.write(model), nut.write(bank.textures)
    return nud.write(model), nut.write(bank.textures), bone.write(skel), out, cloth_springs
