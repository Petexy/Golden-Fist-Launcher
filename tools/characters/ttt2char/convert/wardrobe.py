"""Tekken Tag Tournament 2's own garments on an added fighter (its Customize outfits, fitted at import).

How the game dresses its own fighters (what this follows):
  * A fighter's base model (`<code>.nud`) is a face plus the bare body cut in every way a garment can leave it
    showing: `kubiA..E_O_OBJ` (neck), `ude_*_O_OBJ` (arms and hands), `asi_*_O_OBJ` (legs and feet), `hara_O_OBJ`
    (midriff). The game draws one cut of each family, chosen by mesh NAME from the worn items' ShapeType words, and
    none of a family for a default-costume item (empty ShapeTypes).
  * Everything worn, the default costume too, is an item: an Instance of the item database whose Groups name part
    models in packs (`mi ti bi pi`: the fighter's own; `mci tci bci pci`: the common ones). A garment is modelled on
    its fighter's body, in that body's bind pose, and may carry that body's skin (chest, shoulders).
  * A part's vertices are bound through the BODY's skeleton (measured: moving a joint in a part's own skeleton file
    changes nothing), so a garment made for another body follows the wearer's joints but keeps the other body's
    bind-pose shape: on a body with other joints it must be re-posed first.

So an added fighter, whose body is one imported model with its own outfit in it, gets:
  1. `fit`: the source fighter's cuts and garments moved from the source's bind pose to the fighter's, each vertex by
     its own weights' blend of the joints' shifts (the skeletons share bones 0..137 by name, with the same rest
     rotations; helper joints sit in proportion along the limbs, so the blend stretches a limb evenly);
     and made as thick as the fighter where it is not the source's build (`girth_of`: its own outfits' bare skin
     against the source's bare body, patch by patch: Akuma's arms are half again as thick as Lars's);
     its trousers and skirts go in under the fighter's own coat and over its bare belly (`Beneath`);
  2. the cuts appended to its body model with copies of the source's skin textures, their colours scaled to the
     fighter's own skin (`skin_gain`: its face's plain skin against the source's), and the neck's top ring moved
     onto the head's open rim (`Neck`: tucked just inside it, so no gap opens);
  3. its own imported outfit taken OUT of the body model and made the parts of the default-costume Instances
     (`<code>_bdu*` meshes: the upper body item, `<code>_bdl*`: the lower; a full-body piece and the piece worn
     with it by the half they cover, a Tekken 8 costume's one mesh parted in two: own_pieces), each with a skeleton of its own (piece_skeleton). Worn by
     default it looks as it did; a record that puts a garment in that slot does not load it, exactly as the game
     drops a default costume: nothing of it can show under or through the garment (a record that leaves the
     slot empty, or names an item the database lacks, gets the default item from the game: seen in fights, the
     body cannot go missing that way);
  4. the garments as own-pack parts under the SOURCE's member numbers with the source's Instances as they are (labels
     and indices kept: records and shop rows name items by index), their common-pack members left to the game.

What an outfit is comes from the game's shop list (key C0810D5D: a row names the Instances of one purchase, such as
a T-shirt with its sleeves and gloves, and its default colours); every row of the source fighter that dresses the
upper body, the lower body or the whole (slot 7: neither of the fighter's own pieces is drawn under it) is fitted
(`outfit_rows`), except its own default costumes.

A garment with bones of its own (`bi`: a skeleton that is the source's body plus the garment's swaying bones, held
by the body's joints) keeps them: the bones' places are relative to the body joint that holds them, so the skeleton
is written with the fighter's joints under the same member number. Its springs (`pi`: a spring file naming those
bones by number, with the capsules of the body they slide over) are copied as they are under the same member number:
a hakama's legs and a necktie swing on the fighter as on the source. The game's loader of a part's springs stops the
game on a member that does not begin as a spring file does (`SPRING_MAGIC`: its own check, a write to address 0 in
sub_02102D68), so only such members are copied, and when the source's spring pack is not found the garments are
worn without springs (`static`: the bones stay where their joints hold them) rather than with a wrong file.
A garment whose own bones are numbered like bones of the fighter's body gets free numbers for them (`renumbering`).

A costume with hair or a hat of its own (`is_wig`: Zelda's, Link's) hides the fighter's (`without_hair`) and is laid on
its skull (`Wig`). The donor's held things made of its own packs' members (an umbrella, a sword) come with them as they
are (`own_things`), for every fighter: also for one without garments.

Whose wardrobe: the fighter's donor's (`source_of`: the default items and the Instances its own outfit is worn as
are the donor's, so the donor's shop rows mean the same items in its database; women: Jun, men: Lars). A definition
says `WARDROBE = False` to have no garments; there is no list of garments or of fighters anywhere: what is fitted is
read from the player's game by the rules here, and a fighter is left without a wardrobe by rule too: one that is not the
source's size (HUMAN_REACH: the giants, Azazel among them), one whose body is not an upper piece, a lower piece and
a face (a Tekken 7 preset outfit in one piece keeps its body whole). A Tekken 8 fighter's costume is ONE mesh; it is
made an upper and a lower piece here (split_piece: island by island, by the half of the body that holds it; only
bare skin running through the waist is parted), so Reina, Azucena, Miary Zo, Victor and Clive have the wardrobe as
the Tekken 7 fighters do, their heads, hair, worn items, weapons and summoned things staying in the body model.
A fighter without garments has a shop list all the same (`shop_list`: the donor's rows whose items its database has).
A pack without one (SHOP_FILE: a fighter on its stand-in) is one CUSTOMIZE mode cannot be entered with: the port's grid
passes it and its face there is grey (art.greyed).

Not done here (say so to the player rather than guess): hair and head items, a source other than the donor. Girth is
the limbs' and the trunk's only (`Girth`): the muscles' shapes, the hands and the feet stay the source's.
"""
import copy
import struct

import numpy as np

from ..ttt2 import bone as bonefile, bxml, mop as mopfile, nud as nudfile, nut as nutfile
from ..ttt2.archive import key_of, member_key, pack_of
from ..pack import IMPROVED as IMPROVED_FOLDER
from . import headwear, itemdb

IMPROVED = IMPROVED_FOLDER + '/'    # (a pack's improved models lie in it under the plain files' names: improved.py)
SALE_KEY = 0xC0810D5D               # the shop list (BXML: a Fighter element per fighter, Equipment/Item rows)
SHOP_FILE = 'shop.bxml'             # a pack's own shop list: what CUSTOMIZE mode offers the fighter (shop_list)
FACE_MESH = 'cha:kao_O_OBJ'         # the game's face mesh (not copied: the fighter keeps its own head)
CUT_PREFIXES = ('kubi', 'ude_', 'asi_', 'hara')     # the bare-body families of a base model
NECK_CUTS = 'kubi'                  # ... the neck's among them
SKIN_FLAGS = 0x20A00099             # the body-skin material
FACE_SKIN_FLAGS = (0x20A00099, 0x20A201D9)      # ... and a face's skin as the importer and the game write it
FIRST_TEXTURE = 0x700               # the copied skin textures' ids in the fighter's range (model.py's come first,
                                    # the effects' from particles.FIRST_ID = 0x800)
OWN_STEP = 4                        # ... a body's pieces take up to this many numbers (preset outfits: the next)
OWN_FIRST = 900                     # own-pack member numbers of the fighter's own outfit pieces (the source's
                                    # garments keep the source's numbers, all far below)
UPPER, LOWER = '上半身(胴体)', '下半身'    # EquipPos of the upper-body and lower-body items
OWN_PIECES = (('_bdu', UPPER), ('_bdl', LOWER))     # the imported body's meshes (model.py's names) -> the item
OWN_OTHERS = ('_bdf', '_dep')       # ... and its pieces that are the one or the other by what they cover (own_pieces)
LOWER_ROOT = 'KOSHI_jnt'            # the joint the lower body hangs from (a piece bound to it and below is a lower)
HEAD_ROOT = 'ATAMA_jnt_assist'      # ... of the head (what its face, hair and hats hang from)
WIG_SHARE = 0.9                     # the share of its weights on the head's joints from which a garment's part is a wig
SKULL_TOP = 90.0                    # mm from the crown down to about the brows: the skin a skull's ball is fitted to
SKULL_STEP = 4.0                    # mm between the places the skin is looked at (a scalp's vertices: 10 to 15 apart)
SKULL_BLUR = 0.05                   # radians over which the skin's distance is blended (about 5 mm on a skull)
WIG_LOW, WIG_END = -0.15, -0.8      # heights of a direction from the skull's middle (-1: straight down): hair hanging
                                    # lower than the first goes with what is above it, less and less down to the second
HAIR_PARTS = ('_har', '_hed')       # how the meshes of a fighter's own hair and headgear are named, after its code
PIECE_SIDE = 0.75                   # the share of a piece's weights on one half of the body that makes it that half's
PIECE_WELD = 1                      # decimals of a mm within which two vertices of a piece are one point (split_piece)
PIECE_COVER = 0.98                  # the share of a polygon's vertices lying on another's that makes it drawn over it
PIECE_SCRAP = 0.01                  # the share of a cloth's surface under which a half's scraps of it go with the rest
WAIST_SECTORS = 24                  # directions round the hips in which the lower body's cloth's top is taken (_waistline)
HUMAN_REACH = 200.0                 # mm a joint may lie from the source's for the source's clothes to be fitted
                                    # (the human-sized fighters' joints: up to about 130; the giants': 250 and more)
BODY_SLOTS = (8, 12)                 # the record's slots of the upper-body and the lower-body garment
THING_PLACES = ('メガネ', 'その他上半身', 'その他下半身')    # EquipPos of glasses, upper, lower accessories (own_things)
FULL_SLOT = 7                       # ... of a garment for the whole body (a dress), worn in place of both
WORN_EXTRA = 400                    # extra (OPT) bones a body's skeleton and a row's parts worn on it may list in all:
                                    # the port was seen to fight with 523 on one fighter, and hair, a hat and what
                                    # else is worn on top bring up to about 120 (piece_skeleton)
# The most of them one garment of a donor's wardrobe lists, for the upper and for the lower body (its default costume's
# aside, which is not offered): Lars's armour and his judo trousers; Jun's shirt with a tie and her hakama
GARMENT_EXTRA = {'lar': (14, 13), 'jun': (11, 22)}
NECK_REACH = 45.0                   # mm from the head's rim over which the neck is drawn toward it
NECK_UNDER = 4.0                    # mm the source's neck runs under the fighter's own where that one goes further down
                                    # (Under)
NECK_PATHS = (96, 2.0, 160.0)       # directions round the neck its surface is followed in; mm between the places kept
                                    # along each, and how far down (Under)
NECK_EVEN = 4                       # ... and the directions to either side the way down is evened out over
NECK_TUCK = (2.0, 1.5)              # mm the neck's top ring goes up and inward of the rim
NECK_RING = 1.0                     # mm from the source head's rim within which a vertex is the neck's top ring
GAIN_SPAN = (0.1, 2.5)              # the skin gain is kept within this
LUMA = np.array([0.2126, 0.7152, 0.0722])
GAIN_KNEE = 0.6                     # linear level above which a brightened skin texture is eased toward white
                                    # instead of cut off at it (toned)
SKIN_SATURATION = 0.15              # the least saturation (of the 8-bit colour) of a texel counted as skin (plain_skin)
FREE_BONES = range(700, 800)         # the numbers a garment's own bones get when the fighter's body has theirs
                                    # (renumbering): no part of a donor has them (they go to 453, 598, 599 and from
                                    # 1010) and no body this importer makes (300 to 699, weapons from 800)
SPRING_MAGIC = b'\x40\xa0\x00\x00'  # how a spring file begins (5.0): the game's loader insists on it
TEXTURE_CHECKS = 6                  # how many of a texture pack's files are held against their models (source_packs)
MOTION_NEAR = 200                   # how many entries round a fighter's item database are searched for its held things'
                                    # animations (Jun's: the one before it)
COMMON_FIRST = 3000                 # own-pack member number of a changed common part: this and its number there
SPRING_MATCH = 0.8                  # how well a spring pack's files must agree with their skeletons (spring_pack)
GIRTH_BINS = 4                      # girth is measured in this many stretches of each bone of a limb's axis ...
GIRTH_SECTORS = 6                   # ... and this many directions round it (a patch of skin is held against the same patch)
GIRTH_SAMPLES = 4                   # vertices of each body a patch needs
GIRTH_PATCHES = 6                   # patches a limb needs to be measured at all
GIRTH_RINGS = 2                     # whole rings of patches a limb needs to be measured by its rings (girth_of)
GIRTH_SPAN = (0.8, 1.5)             # a limb is made this much thinner or thicker at most
GIRTH_SAME = 0.12                   # a limb within this of the source's keeps the source's girth
GIRTH_SHARE = 0.7                   # the share of a vertex's weights on a limb's bones that makes it a sample of it
GIRTH_SHOULDER = (0.5, 0.25)        # how far to either side of a shoulder's joint (shares of its distance from the
                                    # trunk's axis) the trunk's girth gives way to the arm's ...
GIRTH_ROUND = (0.5, 1.0)            # ... and how far round the arm's axis: wholly up to the first of these shares of
                                    # that distance, not at all from the second (a deltoid lies within the first: 0.45)
GIRTH_END = 0.8                     # from here along a limb its girth eases toward the hand's or foot's (unchanged)
WAIST = ('MOMO_R_jnt', 'MUNE2_jnt')  # the joints between whose heights a bare waist is measured (Waist)
WAIST_ARMS = ('SAKOTSU_R_jnt', 'SAKOTSU_L_jnt')     # ... what hangs from these is not the waist's (an arm beside it)
WAIST_SHARE = 0.3                   # the most of a vertex's weights on an arm for it to be a sample of the waist
WAIST_ROUND = (12, 25.0, 0.75)      # directions round the waist; a ring's height, mm; the share of a ring's
                                    # directions that must be bare for the waist to count as bare (Waist)
WAIST_TURNS = 48                    # directions the blended differences are kept in
WAIST_NEAR = 40.0                   # mm within which the source's skin must lie from a sample of the fighter's
WAIST_SMOOTH = 20.0                 # mm over which the measured differences are blended (and fade where none is)
WAIST_MOST = 40.0                   # mm the waist is moved at most
WAIST_TOP = 'KUBI_jnt'              # the joint at whose height the waist's shape has run out, going up
WAIST_BELOW = 120.0                 # mm under the lowest bare skin over which it runs out, going down
WAIST_STEP = 10.0                   # mm between the heights the blended differences are kept at
BENEATH = (12.0, 36)                # the height, mm, of a ring round the hips and legs and the directions in it, in
                                    # which the fighter's own upper piece is held against a lower garment (Beneath)
BENEATH_GAP = 8.0                   # mm the garment is kept inside the upper piece's first layer
BENEATH_SPAN = (0.7, 1.25)          # ... by making it this much narrower at most (and wider: over bare skin)
BENEATH_SKIN = 2.0                  # mm the garment is kept outside the upper piece's bare skin
BENEATH_HANGS = 45.0                # mm outside it from which something of the garment hangs free and is left out of
                                    # account (a belt's ends: 80; the widest trousers: 36)
BENEATH_EVEN = 2                    # rings and directions to either side the narrowing is evened out over
BENEATH_HIPS = (120.0, 20.0)        # mm under the hips' joints: a leg's own axis up to the first, the upright through
                                    # the hips from the second
BENEATH_GRAIN = 9.0                 # mm between the places a surface is looked at
HALVED = 2                          # texture format (BC3: normal and specular maps) stored at half size


# ------------------------------------------------------------------------------------------------ the game's packs
def find_pack(archives, indices, accepts, check=None):
    """The key of the pack holding members `indices` (a pack's key is compiled into the game, not made from a name;
    a member's key is the pack's continued over the member's number, which can be undone: so every archive entry is
    tried as the first member, and the pack is the one whose other members exist and whose members `check`
    (default: the first) all pass `accepts(index, data)`. None when there is none."""
    indices = sorted(set(indices))
    if not indices:
        return None
    check = indices[:1] if check is None else sorted(set(check) & set(indices)) or indices[:1]
    found = []
    for key in archives.where:
        k = pack_of(key, indices[0])
        if all(archives.has(member_key(k, i)) for i in indices[1:]):
            found.append(k)
    for k in found:
        try:
            if all(accepts(i, archives.read(member_key(k, i))) for i in check):
                return k
        except (ValueError, AssertionError, KeyError, IndexError, struct.error):
            continue
    return None


def spring_pack(archives, bones):
    """The key of the pack whose members are the spring files of the garments: `bones` = {member number: the
    extra bones' numbers of the skeleton the same Group names}. Every member must begin as a spring file does (the
    game stops on one that does not), and the members must drive the bones of their skeletons: many packs hold
    spring files under the same few numbers, and another fighter's would be loaded without complaint and throw the
    cloth about. A file and its skeleton need not agree bone for bone (a skeleton also has helper bones no spring
    drives; a file may name a bone more), so the pack is the one whose files agree best with their skeletons
    (SPRING_MATCH of the bones on average at least). None when there is none."""
    indices = sorted(bones)
    if not indices:
        return None
    best, best_score = None, 0.0
    for key in archives.where:
        pack = pack_of(key, indices[0])
        try:
            if not all(archives.has(member_key(pack, i)) for i in indices):
                continue
            score = 0.0
            for i in indices:
                data = archives.read(member_key(pack, i))
                if data[:4] != SPRING_MAGIC:
                    raise ValueError
                ids, mine = set(mopfile.read(data)['opt_ids']), set(bones[i])
                score += len(ids & mine) / max(len(ids | mine), 1)
        except (ValueError, AssertionError, KeyError, IndexError, struct.error):
            continue
        if score / len(indices) > best_score:
            best, best_score = pack, score / len(indices)
    return best if best_score >= SPRING_MATCH else None


def _attrs(el):
    return dict(el['attrs'])


def _group_members(db_info, kind):
    """{member index: (Instance label, Filename)} of the Groups naming own-pack members of `kind` ('mi', 'ti'..)."""
    out = {}
    for inst in db_info['children']:
        for g in itemdb.groups(inst):
            a = _attrs(g)
            if kind in a:
                out.setdefault(int(a[kind]), (_attrs(inst).get('label'), a.get('Filename', '')))
    return out


def source_packs(archives, db_info, base_nut):
    """The source fighter's own model and texture packs' keys, the common bone pack's, and the source's own bone
    and spring packs': (model, texture, bones, own bones, springs), None for one not found.
    The model pack is the one whose member is the mesh an Instance's Filename names; the texture pack the one whose
    member holds the textures a model of the same Group draws; a bone pack one whose member is the source's
    skeleton again (an own one: with more bones after it); the spring pack the one whose members drive the spring
    bones of the skeletons their Groups name (`spring_pack`)."""
    models = _group_members(db_info, 'mi')

    def is_model(index, data):
        name = models[index][1].rsplit('/', 1)[-1].replace('.nud', '')
        return data[:4] == b'NDP3' and any(m['name'] == name for m in nudfile.read(data)['meshes'])
    model_pack = find_pack(archives, models, is_model, sorted(models)[:TEXTURE_CHECKS])
    texture_pack = bone_pack = own_bone_pack = None
    pairs, bones, own_bones, springs, body_bones = {}, set(), set(), {}, set()
    for inst in db_info['children']:
        for g in itemdb.groups(inst):
            a = _attrs(g)
            if 'mi' in a and 'ti' in a:
                pairs.setdefault(int(a['ti']), int(a['mi']))
            if 'bci' in a:
                bones.add(int(a['bci']))
                if 'mi' in a:               # (a model of the fighter's own: bound to the fighter's skeleton)
                    body_bones.add(int(a['bci']))
            if 'bi' in a:
                own_bones.add(int(a['bi']))
            if 'pi' in a and 'bi' in a:
                springs.setdefault(int(a['pi']), int(a['bi']))
    if model_pack is not None and pairs:
        def is_textures(index, data):
            ids = {t['gidx'] for t in nutfile.read(data)['textures']}
            drawn = texture_ids(nudfile.read(archives.read(member_key(model_pack, pairs[index]))))
            return len(ids & drawn) * 2 > len(drawn)
        # (other fighters' texture packs hold files under the same numbers, with a texture or two in common:
        # the pack is the one whose files hold most of what their models draw, for several of them)
        texture_pack = find_pack(archives, pairs, is_textures, sorted(pairs)[:TEXTURE_CHECKS])
    if bones or own_bones:
        base = bonefile.read(base_nut) if isinstance(base_nut, bytes) else base_nut

        def is_bones(index, data):
            b = bonefile.read(data)
            n = len(base['names'])
            return len(b['names']) >= n and [x.split(':')[-1] for x in b['names'][:n]] == \
                [x.split(':')[-1] for x in base['names']] and np.abs(b['t'][:n] - base['t']).max() < 0.01
        # (the common bone pack also holds the accessories' few bones under the numbers between: the skeletons
        # the fighter's own models are bound to are the ones to tell it by)
        bone_pack = find_pack(archives, bones, is_bones, body_bones)
        own_bone_pack = find_pack(archives, own_bones, is_bones)
    springs_of = None
    if own_bone_pack is not None:
        springs_of = spring_pack(archives, {pi: bonefile.read(archives.read(member_key(own_bone_pack, bi)))['opt']
                                            for pi, bi in springs.items()})
    return model_pack, texture_pack, bone_pack, own_bone_pack, springs_of


def common_spring_pack(archives, db_info, bone_pack):
    """The key of the common packs' spring files (`pci`), or None: the pack whose members drive the bones of the common
    skeletons (`bci`) the same Groups name."""
    found = {}
    for a in (_attrs(g) for inst in db_info['children'] for g in itemdb.groups(inst)):
        if 'pci' in a and 'bci' in a and bone_pack is not None and archives.has(member_key(bone_pack, int(a['bci']))):
            found.setdefault(int(a['pci']), int(a['bci']))
    return spring_pack(archives, {pci: bonefile.read(archives.read(member_key(bone_pack, bci)))['opt']
                                  for pci, bci in found.items()})


def motion_pack(archives, code, db_info, bone_pack):
    """The key of the source fighter's own pack of held things' animations (`gi`: an umbrella that opens), or None.
    Its files have no name of any kind in them, only their size: {u32 frames, u32 3 x bones} little-endian, then a row
    of three floats three times for each bone of each frame. So it is looked for beside the fighter's item database,
    where the game keeps it: the nearest entry of that archive that is the animation of the skeleton the same Group
    names (`bi`)."""
    wanted = [(int(a['gi']), int(a['bi'])) for inst in db_info['children'] for a in map(_attrs, itemdb.groups(inst))
              if 'gi' in a and 'bi' in a]
    here = archives.where.get(key_of(code + '.xml'))
    if not wanted or bone_pack is None or here is None:
        return None
    index, bones = wanted[0]
    if not archives.has(member_key(bone_pack, bones)):
        return None
    tracks = 3 * len(bonefile.read(archives.read(member_key(bone_pack, bones)))['names'])
    near = sorted((abs(place - here[1]), key) for key, (archive, place) in archives.where.items() if archive == here[0])
    for distance, key in near[:MOTION_NEAR]:
        data = archives.read(key)
        if len(data) > 8 and struct.unpack_from('<I', data, 4)[0] == tracks and \
                len(data) == 8 + 12 * tracks * struct.unpack_from('<I', data)[0]:
            return pack_of(key, index)
    return None


def texture_ids(model):
    return {t['id'] for m in model['meshes'] for p in m['polys'] for mat in p['materials'] for t in mat['textures']}


# ------------------------------------------------------------------------------------------------ the shop list
def shop_rows(archives, labels):
    """{label: {'items': [(slot, Instance index, variant)], 'colours': [(register, number)]}} of the shop list's
    rows `labels`. A row's `instances` is `slot_index_variant|...`; its `colorgara` `group_entry_x_colour_s|...`
    sets colour register 26 + 5 * group + entry."""
    out = {}
    if not archives.has(SALE_KEY):
        return out
    want = set(labels)
    for fighter in bxml.parse(archives.read(SALE_KEY)):
        for equipment in fighter['children']:
            for item in equipment['children']:
                a = _attrs(item)
                if a.get('label') in want and a['label'] not in out:
                    items = [tuple(int(x) for x in part.split('_')) for part in a.get('instances', '').split('|') if part]
                    colours = []
                    for part in a.get('colorgara', '').split('|'):
                        f = part.split('_')
                        if len(f) >= 4:
                            colours.append((26 + 5 * int(f[0]) + int(f[1]), int(f[3])))
                    out[a['label']] = dict(items=items, colours=colours)
    return out


def outfit_rows(archives, code):
    """The labels of fighter `code`'s shop rows that dress the upper, the lower or the whole body (its rows are the
    ones labelled `<code>_...`), in the list's order."""
    out = []
    if not archives.has(SALE_KEY):
        return out
    for fighter in bxml.parse(archives.read(SALE_KEY)):
        for equipment in fighter['children']:
            for item in equipment['children']:
                a = _attrs(item)
                slots = [part.split('_')[0] for part in a.get('instances', '').split('|') if part]
                dresses = any(str(s) in slots for s in BODY_SLOTS + (FULL_SLOT,))
                if dresses and a.get('label', '').startswith(code + '_') and a['label'] not in out:
                    out.append(a['label'])
    return out


def shop_list(archives, source_code, db):
    """The fighter's own shop list for CUSTOMIZE mode (SHOP_FILE, the game's format: one Fighter element): the
    source fighter's rows whose every item is an Instance of the fighter's database `db` (bytes), under the source's
    element id, item ids and labels, so that the game's names, prices, ownership and unlocks of those rows are the
    source's. A row is only listed when all it wears can be loaded (the mode waits for ever on a missing one).
    -> bytes, or None when the game has no list for the source or nothing of it fits."""
    if not archives.has(SALE_KEY):
        return None
    have = {int(_attrs(i)['index']) for i in bxml.parse(db)[0]['children'] if i['tag'] == 'Instance'}
    for fighter in bxml.parse(archives.read(SALE_KEY)):
        labels = [_attrs(item).get('label', '') for e in fighter['children'] for item in e['children']]
        if not any(label.startswith(source_code + '_') for label in labels):
            continue
        kept = []
        for equipment in fighter['children']:
            rows = []
            for item in equipment['children']:
                parts = [part.split('_') for part in _attrs(item).get('instances', '').split('|') if part]
                if parts and all(len(f) >= 2 and f[1].lstrip('-').isdigit() and int(f[1]) in have for f in parts):
                    rows.append(item)
            if rows:
                kept.append(dict(equipment, children=rows))
        return bxml.write([dict(fighter, children=kept)]) if kept else None
    return None


def listed_under(shop):
    """The select id of the game's fighter a shop list (shop_list's bytes) is listed under."""
    return int(_attrs(bxml.parse(shop)[0])['id'])


def record_text(rows, defaults=()):
    """The developer switch's text (TTT2_TEST_CUSTOMIZE, after `<code>:`) for wearing the shop rows `rows` (what
    shop_rows returns for them) over `defaults` [(slot, index)] (the default items of the slots they leave)."""
    slots = dict(defaults)
    colours = {}
    for row in rows:
        for slot, index, variant in row['items']:       # (a variant: which of the item's textures, a swimsuit's colour)
            slots[slot] = index if variant < 0 else '%d/%d' % (index, variant)
        colours.update(dict(row['colours']))
    return ','.join(['%d=%s' % kv for kv in sorted(slots.items())] + ['c%d=%d' % kv for kv in sorted(colours.items())])


# ------------------------------------------------------------------------------------------------ fitting
def joint_shifts(source_bon, target_bon, part_bon=None):
    """Per bone of `part_bon` (default: the source's skeleton), how far the joint of that name moves from the
    source's bind pose to the target's (model space, mm). A part's own bones (spring bones the body does not have)
    move with their nearest ancestor the body has."""
    part = source_bon if part_bon is None else part_bon
    src = dict(zip((n.split(':')[-1] for n in source_bon['names']), bonefile.world_matrices(source_bon)[:, :3, 3]))
    dst = dict(zip((n.split(':')[-1] for n in target_bon['names']), bonefile.world_matrices(target_bon)[:, :3, 3]))
    out = np.zeros((len(part['names']), 3))
    for i, name in enumerate(part['names']):
        j = i
        while j >= 0 and part['names'][j].split(':')[-1] not in dst:
            j = part['parent'][j]
        if j >= 0:
            n = part['names'][j].split(':')[-1]
            if n in src:
                out[i] = dst[n] - src[n]
    return out


def _moved(verts, shifts):
    """How far each skinned vertex moves: its weights' blend of its bones' shifts."""
    bones = np.minimum(verts['bones'].astype(np.int64), len(shifts) - 1)
    w = verts['w'].astype(np.float64)
    total = w.sum(1, keepdims=True)
    w = np.where(total > 0, w / np.maximum(total, 1e-9), 0.0)
    return (shifts[bones] * w[..., None]).sum(1)


def fit(model, shifts, neck=None, girth=None, wig=None):
    """`model` (a NUD's dict, changed in place) moved to the target's bind pose; `neck` also draws what lies near
    the source head's rim to the target head's; `girth` (a Girth.of: per vertex array, how far its limb's girth
    moves it) makes its limbs and trunk as thick as the fighter's; `wig` (a Wig's pull and which bones are the
    head's) lays what is worn on the head on the fighter's skull."""
    for mesh in model['meshes']:
        points = []
        for poly in mesh['polys']:
            v = poly['verts']
            if 'bones' not in v.dtype.names:
                continue
            old = v['pos'].astype(np.float64)
            new = old + _moved(v, shifts)
            if girth is not None:
                new += girth(v)
            if neck is not None:
                if neck.under is not None and mesh['name'].startswith(CUT_PREFIXES):
                    new += neck.under_pull(old, new, v)
                else:
                    new += neck.pull(old)
                    neck.bind(old, v)
            if wig is not None:
                new += wig(v, new)
            v['pos'] = new
            points.append(new)
        if points:
            sphere = nudfile.bounding_sphere(np.concatenate(points))
            mesh['sphere'] = sphere
            mesh['center'] = sphere[:3]
    every = [p['verts']['pos'] for m in model['meshes'] for p in m['polys']]
    if every:
        model['sphere'] = nudfile.bounding_sphere(np.concatenate(every))
    return model


# ------------------------------------------------------------------------------------------------ girth
def _short(name):
    return name.split(':')[-1]


def limbs(bon):
    """The limbs girth is measured and changed on, of a body skeleton: {name: (kind, bone numbers, [3 points])}:
    each arm (the joints from the shoulder to the wrist and their helper bones; the hand is not in it), each leg
    (hip to ankle; not the foot) and the trunk (everything else but the neck, the head, the hands and the feet),
    with the three joints its axis runs through. {} for a skeleton without those joints."""
    names = [_short(n) for n in bon['names']]
    where = {n: i for i, n in enumerate(names)}
    parent = bon['parent']
    wanted = ['KOSHI_jnt', 'MUNE2_jnt', 'KUBI_jnt'] + [n % s for s in 'RL' for n in (
        'SAKOTSU_%s_jnt', 'KATA_%s_jnt', 'UDE_%s_jnt', 'TE_%s_jnt', 'MOMO_%s_jnt', 'HIZA_%s_jnt', 'ASHI_%s_jnt')]
    if any(n not in where for n in wanted):
        return {}
    world = bonefile.world_matrices(bon)[:, :3, 3]

    def under(root, stop=()):
        out = set()
        for i in range(len(names)):
            j = i
            while j >= 0 and names[j] not in stop:
                if names[j] == root:
                    out.add(i)
                    break
                j = parent[j]
        return out
    out, taken = {}, set()
    for s in 'RL':
        hand, foot = under('TE_%s_jnt' % s), under('ASHI_%s_jnt' % s)
        # (the collar bone, the shoulder blade and the shoulder's front and back helpers are the trunk's)
        arm = under('KATA_%s_jnt' % s, ('TE_%s_jnt' % s,)) | {i for i in under('SAKOTSU_%s_jnt' % s) - hand
                                                               if names[i].startswith(('KATA_50', 'KATA_100', 'slide_'))}
        leg = under('MOMO_%s_jnt' % s, ('ASHI_%s_jnt' % s,)) | {where[n] for n in ('MOMO_50_%s' % s,) if n in where}
        out['arm ' + s] = ('arm', arm, world[[where[n % s] for n in ('KATA_%s_jnt', 'UDE_%s_jnt', 'TE_%s_jnt')]])
        out['leg ' + s] = ('leg', leg, world[[where[n % s] for n in ('MOMO_%s_jnt', 'HIZA_%s_jnt', 'ASHI_%s_jnt')]])
        taken |= arm | leg | hand | foot
    taken |= under('KUBI_jnt') | under('KUBI_jnt_assist')
    out['trunk'] = ('trunk', set(range(len(names))) - taken, world[[where[n] for n in ('KOSHI_jnt', 'MUNE2_jnt', 'KUBI_jnt')]])
    return out


def _round_axis(pos, points):
    """Where each position is about a limb's axis (3 joints): (how far along it, 0..2: the joint it is past plus
    the share of the way to the next; the vector from the axis to it; which of GIRTH_SECTORS directions round the
    axis it lies in)."""
    along = np.zeros(len(pos))
    out = np.zeros((len(pos), 3))
    sector = np.zeros(len(pos), np.int64)
    first = points[1] - points[0]
    past = (pos - points[1]) @ first > 0
    for k in range(2):
        d = points[k + 1] - points[k]
        length = max(float(np.linalg.norm(d)), 1e-6)
        d = d / length
        pick = past if k else ~past
        t = (pos[pick] - points[k]) @ d
        r = pos[pick] - points[k] - t[:, None] * d
        ref = np.array((0.0, 0.0, 1.0)) if abs(d[2]) < 0.9 else np.array((0.0, 1.0, 0.0))
        u = ref - (ref @ d) * d
        u /= np.linalg.norm(u)
        angle = np.arctan2(r @ np.cross(d, u), r @ u)
        along[pick] = k + np.clip(t / length, 0.0, 1.0)
        out[pick] = r
        sector[pick] = np.minimum(((angle + np.pi) / (2 * np.pi) * GIRTH_SECTORS).astype(np.int64), GIRTH_SECTORS - 1)
    return along, out, sector


def _weights(v):
    w = v['w'].astype(np.float64)
    return w / np.maximum(w.sum(1, keepdims=True), 1e-9)


def skin_patches(meshes, bon):
    """The bare skin of a body in patches: {(limb, stretch along it, direction round it): [sum of the distances
    from the limb's axis, vertices]} over the skin polygons of `meshes` (bound through skeleton `bon`)."""
    out = {}
    parts = limbs(bon)
    for mesh in meshes:
        for poly in mesh['polys']:
            v = poly['verts']
            if 'bones' not in v.dtype.names or not poly['materials'] or poly['materials'][0]['flags'] != SKIN_FLAGS:
                continue
            pos, w, bones = v['pos'].astype(np.float64), _weights(v), v['bones'].astype(np.int64)
            for name, (_, mine, points) in parts.items():
                pick = (w * np.isin(bones, list(mine))).sum(1) > GIRTH_SHARE
                if not pick.any():
                    continue
                along, r, sector = _round_axis(pos[pick], points)
                stretch = np.minimum((along * GIRTH_BINS).astype(np.int64), 2 * GIRTH_BINS - 1)
                for key, dist in zip(zip(stretch.tolist(), sector.tolist()), np.linalg.norm(r, axis=1)):
                    cell = out.setdefault((name,) + key, [0.0, 0])
                    cell[0] += dist
                    cell[1] += 1
    return out


def girth_of(source, target, rings=False):
    """How much thicker than the source's the fighter's arms, legs and trunk are: {kind: factor}, from the two
    bodies' skin_patches (the fighter's: of every outfit it has). A patch of bare skin both show is held against
    the same patch (a rolled sleeve shows one stretch of the arm); a limb's factor is the median over its patches.
    An arm or a leg the fighter never bares takes the other's (a man with thin bare forearms has thin legs in his
    trousers; 1 for one who bares neither). The trunk's factor is for its top, the shoulders, and is the mean of the
    two (what a collar bares of a trunk is the neck's root more than the chest, and measures as anything); toward
    the hips a trunk takes the legs' (Girth). Within GIRTH_SAME of the source a factor is 1 (the
    source's girth as it is); kept within GIRTH_SPAN.
    rings: a limb with GIRTH_RINGS stretches bare all the way round is measured by those rings instead, each ring's
    mean distance against the source's (for a body whose limbs do not lie about their joints' axes as the source's
    do: patch by patch a limb that is only off its axis measures thick on one side and thin on the other, and the
    median of that is not its girth; a Tekken 8 body's arm, of the source's girth, measured 0.86 of it)."""
    ratios = {}
    for key, (total, count) in target.items():
        theirs = source.get(key)
        if theirs is not None and count >= GIRTH_SAMPLES and theirs[1] >= GIRTH_SAMPLES and theirs[0] > 0:
            ratios.setdefault(key[0].split(' ')[0], []).append((total / count) / (theirs[0] / theirs[1]))
    seen = {kind: float(np.median(ratios[kind])) for kind in ('arm', 'leg') if len(ratios.get(kind, ())) >= GIRTH_PATCHES}
    if rings:
        whole = {}                  # (limb, stretch) -> [the fighter's mean distances, the source's], a patch each
        for key, (total, count) in target.items():
            theirs = source.get(key)
            if theirs is not None and count >= GIRTH_SAMPLES and theirs[1] >= GIRTH_SAMPLES and theirs[0] > 0:
                cell = whole.setdefault(key[:2], [[], []])
                cell[0].append(total / count)
                cell[1].append(theirs[0] / theirs[1])
        round_ = {}
        for (limb, _), (ours, theirs) in sorted(whole.items()):
            if len(ours) == GIRTH_SECTORS:
                round_.setdefault(limb.split(' ')[0], []).append(sum(ours) / sum(theirs))
        seen.update({kind: float(np.median(round_[kind])) for kind in ('arm', 'leg')
                     if len(round_.get(kind, ())) >= GIRTH_RINGS})
    rest = float(np.mean(list(seen.values()))) if seen else 1.0
    raw = {kind: seen.get(kind, rest) for kind in ('arm', 'leg')}
    raw['trunk'] = (raw['arm'] + raw['leg']) / 2
    out = {}
    for kind, f in raw.items():
        f = float(np.clip(f, *GIRTH_SPAN))
        out[kind] = 1.0 if abs(f - 1.0) < GIRTH_SAME else f
    return out


def own_skin(body, code, bon):
    """skin_patches of a fighter's own outfit in a body model (every `<code>_bd..` mesh, whole or in pieces)."""
    return skin_patches([m for m in body['meshes'] if m['name'].startswith(code + '_bd')], bon)


def pack_girth(archives, code, source_code, bodies, rings=False):
    """girth_of a fighter against its wardrobe's source, over all its bodies ([(model bytes, skeleton bytes)]: an
    arm one outfit covers is bare in another), or None when the game has no such source. rings: girth_of's."""
    if not archives.has(key_of(source_code + '.nud')) or not archives.has(key_of(source_code + '.bon')):
        return None
    source = nudfile.read(archives.read_name(source_code + '.nud'))
    theirs = skin_patches([m for m in source['meshes'] if is_cut(m['name'])],
                          bonefile.read(archives.read_name(source_code + '.bon')))
    ours = {}
    for model, skeleton in bodies:
        for key, (total, count) in own_skin(nudfile.read(model), code, bonefile.read(skeleton)).items():
            cell = ours.setdefault(key, [0.0, 0])
            cell[0] += total
            cell[1] += count
    return girth_of(theirs, ours, rings)


class Girth:
    """Makes the source's bare body and garments as thick as the fighter (factors: girth_of): each vertex moves
    away from (or toward) its limb's axis in the source's bind pose, by the limb's factor times the share of its
    weights on the limb's bones, so a limb's girth runs out smoothly into the hand, the foot and the neck, which
    keep the source's. The trunk goes from the legs' factor at the hips to its own at the shoulders. Round the
    shoulders its skin is made thick round the ARM's axis instead (GIRTH_SHOULDER): away from the trunk's would be
    along the arm, whose own skin stays where it is (Akuma's shoulder, 80 mm out over it, lay in a ridge round the
    bare upper arm). Toward an arm's or a leg's far end (GIRTH_END) the factor eases to its square root: a thick
    forearm narrows to the wrist of a hand that is not made thicker."""

    def __init__(self, source_bon, factors):
        self.source = source_bon
        self.factors = factors
        self.parts = limbs(source_bon) if any(f != 1.0 for f in factors.values()) else {}
        self.known = {_short(n) for n in source_bon['names']}
        self.kind = {}                  # bone name -> limb (the hands', the feet's, the neck's and the head's: none)
        for name, (_, mine, _) in self.parts.items():
            for i in mine:
                self.kind[_short(source_bon['names'][i])] = name

    def of(self, part_bon=None):
        """The mover for models bound through skeleton `part_bon` (default: the source's): a garment's own bones
        belong to the limb of their nearest ancestor the body has. -> f(verts) -> how far each moves, or None
        when nothing changes."""
        if not self.parts:
            return None
        bon = self.source if part_bon is None else part_bon
        member = []
        for i in range(len(bon['names'])):
            j = i
            while j >= 0 and _short(bon['names'][j]) not in self.known:
                j = bon['parent'][j]
            member.append(self.kind.get(_short(bon['names'][j])) if j >= 0 else None)

        def moved(v):
            pos, w = v['pos'].astype(np.float64), _weights(v)
            bones = v['bones'].astype(np.int64)
            out = np.zeros((len(pos), 3))
            for name, (kind, _, points) in self.parts.items():
                f = self.factors[kind]
                if f == 1.0 and (kind != 'trunk' or self.factors['leg'] == 1.0):
                    continue
                mine = [i for i, m in enumerate(member) if m == name]
                share = (w * np.isin(bones, mine)).sum(1)
                pick = share > 0
                if not pick.any():
                    continue
                along, r, _ = _round_axis(pos[pick], points)
                if kind == 'trunk':             # (the legs' girth at the hips, its own at the shoulders)
                    factor = self.factors['leg'] + (f - self.factors['leg']) * along / 2.0
                else:
                    ease = np.clip((along / 2.0 - GIRTH_END) / (1.0 - GIRTH_END), 0.0, 1.0)
                    factor = f + (np.sqrt(f) - f) * ease
                push = r * (factor - 1.0)[:, None]
                if kind == 'trunk':
                    push = self.shoulders(pos[pick], push)
                out[pick] += push * share[pick][:, None]
            return out
        return moved

    def shoulders(self, pos, push):
        """The trunk's `push` of the vertices at `pos`, round the shoulders turned into the arm's."""
        for name, (kind, _, points) in self.parts.items():
            if kind != 'arm':
                continue
            way = points[1] - points[0]
            way = way / max(float(np.linalg.norm(way)), 1e-6)
            _, middle, _ = _round_axis(points[:1], self.parts['trunk'][2])
            wide = float(middle[0] @ way)       # (from the trunk's axis to the joint)
            inner, outer = GIRTH_SHOULDER
            t = np.clip(((pos - points[0]) @ way / max(wide, 1e-6) + inner) / (inner + outer), 0.0, 1.0)
            r = _round_axis(pos, points)[1]
            near, far = GIRTH_ROUND
            u = np.clip((far - np.linalg.norm(r, axis=1) / max(wide, 1e-6)) / (far - near), 0.0, 1.0)
            t = (t * t * (3 - 2 * t) * u * u * (3 - 2 * u))[:, None]
            push = push * (1 - t) + r * (self.factors['arm'] - 1.0) * t
        return push


class Waist:
    """Makes the source's bare body and garments follow the fighter's own waist where the fighter's own outfit
    bares it all the way round (a bare midriff: girth_of's factors are one number for a whole trunk, and hips a
    centimetre wider than the source's show through the hem of a top or the waist of trousers of the source's
    worn with the fighter's own other half). Between the heights of WAIST's joints, each point of the fighter's
    bare skin is held against the source's fitted bare body in the same direction from the upright through the
    hips' joint, at the same height; the differences, blended (WAIST_SMOOTH) and running out evenly above and
    below where they were measured, move every vertex of a cut or a garment toward or away from that upright.
    `found` is False when the fighter has no such waist: nothing moves."""

    def __init__(self, bon, skin, cuts):
        """bon: the fighter's body skeleton; skin: [(positions, each one's share of weights on an arm)] of the
        fighter's own bare skin; cuts: the same of the source's bare body as fitted to the fighter."""
        names = [_short(n) for n in bon['names']]
        self.found = False
        if LOWER_ROOT not in names or any(n not in names for n in WAIST):
            return
        world = bonefile.world_matrices(bon)[:, :3, 3]
        self.centre = world[names.index(LOWER_ROOT)]
        low, high = sorted(float(world[names.index(n)][1]) for n in WAIST)
        sectors, ring, share = WAIST_ROUND

        def samples(parts, margin):
            pos = [p[(a < WAIST_SHARE) & (p[:, 1] >= low - margin) & (p[:, 1] <= high + margin)] for p, a in parts]
            pos = np.concatenate(pos) if pos else np.zeros((0, 3))
            angle, radius = self._round(pos)
            return angle, pos[:, 1], radius
        angle, height, radius = samples(skin, 0.0)
        theirs = samples(cuts, WAIST_NEAR)
        if not len(angle) or not len(theirs[0]):
            return
        # bare all the way round at some height?
        rows = np.floor((height - low) / ring).astype(np.int64)
        cells = np.floor(angle / (2 * np.pi) * sectors).astype(np.int64) % sectors
        if max(len(set(cells[rows == r].tolist())) for r in set(rows.tolist())) < share * sectors:
            return
        # the source's skin in each sample's direction and height: its nearest three points
        mean = float(np.median(radius))
        diff, keep = np.zeros(len(angle)), np.zeros(len(angle), bool)
        for i in range(len(angle)):
            turn = (theirs[0] - angle[i] + np.pi) % (2 * np.pi) - np.pi
            d = np.hypot(turn * mean, theirs[1] - height[i])
            near = np.argsort(d)[:3]
            if d[near[0]] > WAIST_NEAR:
                continue
            w = 1.0 / (d[near] + 1.0)
            diff[i] = radius[i] - float((theirs[2][near] * w).sum() / w.sum())
            keep[i] = True
        if not keep.any():
            return
        angle, height, diff = angle[keep], height[keep], np.clip(diff[keep], -WAIST_MOST, WAIST_MOST)
        # blended onto a grid of directions and heights; above and below where it was measured the waist's shape
        # runs out evenly, to nothing at the neck's root and WAIST_BELOW under the lowest bare skin (a body moved
        # at the waist alone would be kinked there)
        first, last = float(height.min()), float(height.max())
        top = float(world[names.index(WAIST_TOP)][1]) if WAIST_TOP in names else high
        top = max(top, last + WAIST_STEP)
        self.heights = np.arange(first - WAIST_BELOW, top + WAIST_STEP, WAIST_STEP)
        turns = (np.arange(WAIST_TURNS) + 0.5) * 2 * np.pi / WAIST_TURNS
        turn = (turns[:, None, None] - angle[None, None, :] + np.pi) % (2 * np.pi) - np.pi
        d2 = (turn * mean) ** 2 + (self.heights[None, :, None] - height[None, None, :]) ** 2
        g = np.exp(-d2 / (2 * WAIST_SMOOTH ** 2))
        total = g.sum(2)
        ease = np.clip(np.minimum((self.heights - (first - WAIST_BELOW)) / WAIST_BELOW,
                                  (top - self.heights) / (top - last)), 0.0, 1.0)
        self.grid = (g * diff).sum(2) / np.maximum(total, 1e-12) * ease[None, :]
        self.found = True

    def _round(self, pos):
        off = pos[:, [0, 2]] - self.centre[[0, 2]]
        return (np.arctan2(off[:, 1], off[:, 0]) + 2 * np.pi) % (2 * np.pi), np.hypot(off[:, 0], off[:, 1])

    def moves(self, pos, arm):
        """How far each position moves (arm: its share of weights on an arm: that much of it stays)."""
        sectors = self.grid.shape[0]
        angle, radius = self._round(pos)
        a = angle / (2 * np.pi) * sectors - 0.5
        a0 = np.floor(a).astype(np.int64)
        fa = a - a0
        h = np.clip((pos[:, 1] - self.heights[0]) / WAIST_STEP, 0.0, len(self.heights) - 1.0)
        h0 = np.minimum(np.floor(h).astype(np.int64), len(self.heights) - 2)
        fh = h - h0
        inside = (pos[:, 1] >= self.heights[0]) & (pos[:, 1] <= self.heights[-1])
        g = self.grid
        value = (g[a0 % sectors, h0] * (1 - fa) + g[(a0 + 1) % sectors, h0] * fa) * (1 - fh) + \
                (g[a0 % sectors, h0 + 1] * (1 - fa) + g[(a0 + 1) % sectors, h0 + 1] * fa) * fh
        value = value * inside * (1.0 - np.clip(arm, 0.0, 1.0))
        out = np.zeros((len(pos), 3))
        off = pos[:, [0, 2]] - self.centre[[0, 2]]
        out[:, [0, 2]] = off / np.maximum(radius, 1e-6)[:, None] * value[:, None]
        return out

    def fit(self, model, bon):
        """`model` (changed in place; bound through skeleton `bon`) with its waist the fighter's."""
        if not self.found:
            return model
        for mesh in model['meshes']:
            for pos, arm, poly in waist_points([mesh], bon, polys=True):
                poly['verts']['pos'] = pos + self.moves(pos, arm)
        return resphered(model)


class Beneath:
    """Draws the source's lower garments in under the fighter's own upper piece. The source's trousers are cut for
    his own short tops; the fighter's coat is cut for the fighter's own trousers, and the seat, the waistband and
    the thighs of the source's stood through it (800 to 2100 of the garment's cm2 for Leroy, Claudio and Shaheen,
    whose own trousers show none or 100). Round the upright through the hips, and under them round each leg, the
    first layer of the upper piece outside the fighter's own lower piece is found ring by ring and direction by
    direction (BENEATH); where a garment reaches further out than BENEATH_GAP inside it, the garment is made
    narrower there, all its layers together, but not than the fighter's own lower piece: a top that is worn tucked
    in, inside that piece, changes nothing. The bare skin of the upper piece (a belly under a short top) is not
    cloth: where it lies outside the garment, the garment is made wider to lie over it (Josie's stood through every
    waistband). What is changed runs out over the next rings and directions, so a leg is as wide as ever under a hem
    and in the slit of a coat."""

    def __init__(self, bon, upper, lower):
        """bon: the fighter's body skeleton; upper, lower: the meshes of its own two pieces."""
        names = [_short(n) for n in bon['names']]
        world = bonefile.world_matrices(bon)[:, :3, 3]
        joints = [LOWER_ROOT] + ['%s_%s_jnt' % (n, side) for side in 'RL' for n in ('MOMO', 'HIZA', 'ASHI')]
        self.found = all(n in names for n in joints)
        if not self.found:
            return
        at = [world[names.index(n)] for n in joints]
        self.hips = (at[1][1] + at[4][1]) / 2
        self.axes = [at[:1], at[1:4], at[4:7]]          # the upright, the legs
        self.sides = [0.0, np.sign(at[1][0] - at[0][0]), np.sign(at[4][0] - at[0][0])]
        self.middle = at[0][0]
        ring, _ = BENEATH
        self.rows = int(np.ceil(max(max(p[1] for p in at) + HUMAN_REACH, 1.0) / ring))
        cover, own = surface_points(upper, skin=False), surface_points(lower)
        bare = surface_points(upper, skin=True)
        self.limits, self.least = [], []
        for axis, side in zip(self.axes, self.sides):
            inner = self._most(own, axis, side)
            cell, r = self._cells(cover, axis, side)
            beyond = r > np.where(np.isfinite(inner), inner, 0.0).ravel()[cell] - 1.0
            first = np.full(inner.size, np.inf)
            np.minimum.at(first, cell[beyond], r[beyond])
            first = first.reshape(inner.shape)
            self.limits.append(np.maximum(first - BENEATH_GAP, inner))
            # (skin with cloth over it is not seen)
            self.least.append(np.where(np.isfinite(first), -np.inf, self._most(bare, axis, side)) + BENEATH_SKIN)

    def _round(self, pos, axis):
        """Where the axis (joints from the top down) is at each position's height, and each one's offset from it."""
        p = np.array(axis[::-1])
        centre = np.stack([np.interp(pos[:, 1], p[:, 1], p[:, k]) for k in (0, 2)], 1)
        return pos[:, [0, 2]] - centre

    def _cells(self, pos, axis, side):
        """Each position's cell (rings from the floor up, directions) and its distance from the axis; of positions on
        the axis's own side of the body."""
        ring, turns = BENEATH
        pos = pos[(pos[:, 1] >= 0) & (pos[:, 1] < self.rows * ring) & ((pos[:, 0] - self.middle) * side >= 0)]
        off = self._round(pos, axis)
        turn = ((np.arctan2(off[:, 1], off[:, 0]) + np.pi) / (2 * np.pi) * turns).astype(np.int64) % turns
        return (pos[:, 1] / ring).astype(np.int64) * turns + turn, np.hypot(off[:, 0], off[:, 1])

    def _most(self, pos, axis, side, reach=None):
        """The furthest of the positions from the axis in each cell (-inf: none is in it), of those within `reach` (a
        distance per cell)."""
        most = np.full(self.rows * BENEATH[1], -np.inf)
        cell, r = self._cells(pos, axis, side)
        if reach is not None:
            near = r <= reach.ravel()[cell]
            cell, r = cell[near], r[near]
        np.maximum.at(most, cell, r)
        return most.reshape(self.rows, BENEATH[1])

    def shares(self, points):
        """Per axis, how many times its distance from the axis a garment (points of its surface) gets in each cell."""
        out = []
        for axis, side, limit, least in zip(self.axes, self.sides, self.limits, self.least):
            most = self._most(points, axis, side, limit + BENEATH_HANGS)
            there = np.isfinite(most) & (most > 0)
            most = np.where(there, most, 1.0)
            # (over the skin first, then under the cloth: where the two are neighbours, cloth through cloth shows more)
            wider = np.where(there & np.isfinite(least), least / most, 1.0)
            wider = _evened(-_least(-np.clip(wider, 1.0, BENEATH_SPAN[1]), BENEATH_EVEN), BENEATH_EVEN)
            share = np.where(there & np.isfinite(limit), limit / (most * wider), 1.0)
            share = _evened(_least(np.clip(share, BENEATH_SPAN[0], 1.0), BENEATH_EVEN), BENEATH_EVEN)
            out.append(wider * share)
        return out

    def fit(self, model):
        """`model` (a lower garment fitted to the fighter, changed in place) drawn in where the upper piece is."""
        polys = [p for m in model['meshes'] for p in m['polys'] if 'bones' in p['verts'].dtype.names]
        if not self.found or not polys:
            return model
        shares = self.shares(surface_points(model['meshes']))
        if all((s == 1.0).all() for s in shares):
            return model
        ring, turns = BENEATH
        low, high = BENEATH_HIPS
        for poly in polys:
            pos = poly['verts']['pos'].astype(np.float64)
            trunk = np.clip((pos[:, 1] - (self.hips - low)) / (low - high), 0.0, 1.0)
            move = np.zeros((len(pos), 2))
            for axis, side, share in zip(self.axes, self.sides, shares):
                off = self._round(pos, axis)
                y = np.clip(pos[:, 1] / ring - 0.5, 0.0, self.rows - 1.001)
                a = (np.arctan2(off[:, 1], off[:, 0]) + np.pi) / (2 * np.pi) * turns - 0.5
                y0, a0 = np.floor(y).astype(np.int64), np.floor(a).astype(np.int64)
                fy, fa = y - y0, a - a0
                here = (share[y0, a0 % turns] * (1 - fa) + share[y0, (a0 + 1) % turns] * fa) * (1 - fy) + \
                       (share[y0 + 1, a0 % turns] * (1 - fa) + share[y0 + 1, (a0 + 1) % turns] * fa) * fy
                part = trunk if side == 0 else (1 - trunk) * ((pos[:, 0] - self.middle) * side > 0)
                move += off * ((here - 1.0) * part)[:, None]
            pos[:, [0, 2]] += move
            poly['verts']['pos'] = pos
        return resphered(model)


def _least(table, reach):
    """Each cell of a table (rows; directions, which go round) the least of those up to `reach` away."""
    out = table
    for step in range(-reach, reach + 1):
        out = np.minimum(out, np.roll(table, step, 1))
    flat, padded = out, np.pad(out, ((reach, reach), (0, 0)), mode='edge')
    for step in range(2 * reach + 1):
        flat = np.minimum(flat, padded[step:step + len(out)])
    return flat


def _evened(table, reach):
    """Each cell the mean of those up to `reach` away."""
    out = sum(np.roll(table, step, 1) for step in range(-reach, reach + 1)) / (2 * reach + 1)
    padded = np.pad(out, ((reach, reach), (0, 0)), mode='edge')
    return sum(padded[step:step + len(out)] for step in range(2 * reach + 1)) / (2 * reach + 1)


def surface_points(meshes, grain=BENEATH_GRAIN, skin=None):
    """Points spread over the surface of meshes, about `grain` mm apart (a cloth's triangles are larger than the cells
    it is looked at in); skin: only the polygons of the body-skin material (True) or only the others (False)."""
    out = [np.zeros((0, 3))]
    for mesh in meshes:
        for poly in mesh['polys']:
            if skin is not None and skin != (bool(poly['materials']) and poly['materials'][0]['flags'] == SKIN_FLAGS):
                continue
            tris = np.array(nudfile.strip_to_tris(poly['indices']), np.int64).reshape(-1, 3)
            at = poly['verts']['pos'][tris].astype(np.float64)
            if not len(at):
                continue
            longest = np.sqrt(((at - np.roll(at, 1, 1)) ** 2).sum(2)).max(1)
            parts = np.clip(np.ceil(longest / grain).astype(np.int64), 1, 24)
            for n in np.unique(parts):
                t = at[parts == n]
                for i in range(n + 1):
                    for j in range(n + 1 - i):
                        out.append((t[:, 0] * (n - i - j) + t[:, 1] * i + t[:, 2] * j) / n)
    return np.concatenate(out)


def resphered(model):
    """`model` (changed in place) with the bounding spheres of where its vertices are."""
    for mesh in model['meshes']:
        points = [p['verts']['pos'] for p in mesh['polys']]
        if points:
            mesh['sphere'] = nudfile.bounding_sphere(np.concatenate(points))
            mesh['center'] = mesh['sphere'][:3]
    every = [p['verts']['pos'] for m in model['meshes'] for p in m['polys']]
    if every:
        model['sphere'] = nudfile.bounding_sphere(np.concatenate(every))
    return model


def waist_points(meshes, bon, skin=False, polys=False):
    """[(positions, each one's share of weights on an arm)] of meshes bound through skeleton `bon` (Waist), a pair
    per skinned polygon (skin: of the body-skin material only; polys: the polygon with each pair). A bone is an
    arm's when it hangs from WAIST_ARMS (a garment's own bone: by its ancestors)."""
    names = [_short(n) for n in bon['names']]
    arm = np.zeros(len(names) + 1, bool)
    for i in range(len(names)):
        j = i
        while j >= 0 and names[j] not in WAIST_ARMS:
            j = bon['parent'][j]
        arm[i] = j >= 0
    out = []
    for mesh in meshes:
        for poly in mesh['polys']:
            v = poly['verts']
            if 'bones' not in v.dtype.names or (skin and not (poly['materials'] and
                                                              poly['materials'][0]['flags'] == SKIN_FLAGS)):
                continue
            share = (_weights(v) * arm[np.minimum(v['bones'].astype(np.int64), len(arm) - 1)]).sum(1)
            out.append((v['pos'].astype(np.float64), share) + ((poly,) if polys else ()))
    return out


# ------------------------------------------------------------------------------------------------ the neck
def _mesh_points(mesh):
    """(positions, triangles, the polygon and the vertex within it of each position) of a mesh."""
    pos, tris, owner, off = [], [], [], 0
    for k, poly in enumerate(mesh['polys']):
        n = len(poly['verts'])
        pos.append(poly['verts']['pos'].astype(np.float64))
        tris += [(a + off, b + off, c + off) for a, b, c in nudfile.strip_to_tris(poly['indices'])]
        owner += [(k, i) for i in range(n)]
        off += n
    return np.concatenate(pos), np.array(tris, np.int64).reshape(-1, 3), owner


def open_loops(mesh):
    """The mesh's open edges as loops: [indices into _mesh_points' positions] (one vertex per welded point)."""
    pos, tris, _ = _mesh_points(mesh)
    _, first, welded = np.unique(np.round(pos, 2), axis=0, return_index=True, return_inverse=True)
    welded = welded.reshape(-1)
    t = welded[tris]
    edges = np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]])
    edges = edges[edges[:, 0] != edges[:, 1]]
    edges.sort(1)
    uniq, counts = np.unique(edges, axis=0, return_counts=True)
    neighbours = {}
    for a, b in uniq[counts == 1]:
        neighbours.setdefault(int(a), []).append(int(b))
        neighbours.setdefault(int(b), []).append(int(a))
    loops, seen = [], set()
    for start in neighbours:
        if start in seen:
            continue
        loop, stack = [], [start]
        while stack:
            x = stack.pop()
            if x not in seen:
                seen.add(x)
                loop.append(x)
                stack += neighbours[x]
        loops.append([int(first[x]) for x in loop])
    return loops


def neck_loop(mesh):
    """The face mesh's rim around the neck: its widest open loop -> (points in order of angle about the loop's
    centre seen from above, their indices as _mesh_points numbers them)."""
    pos, _, _ = _mesh_points(mesh)
    loops = [l for l in open_loops(mesh) if len(l) >= 6]
    if not loops:
        raise ValueError('the face mesh %s has no open rim' % mesh['name'])
    loop = max(loops, key=lambda l: np.ptp(pos[l][:, [0, 2]], axis=0).sum())
    pts = pos[loop]
    centre = pts.mean(0)
    order = np.argsort(np.arctan2(pts[:, 0] - centre[0], pts[:, 2] - centre[2]))
    return pts[order], [loop[i] for i in order]


class _Ring:
    """A closed loop as a function of the angle about its centre (seen from above)."""

    def __init__(self, points):
        self.centre = points.mean(0)
        angle = np.arctan2(points[:, 0] - self.centre[0], points[:, 2] - self.centre[2])
        order = np.argsort(angle)
        self.angle = np.concatenate([angle[order][-1:] - 2 * np.pi, angle[order], angle[order][:1] + 2 * np.pi])
        self.points = np.concatenate([points[order][-1:], points[order], points[order][:1]])

    def at(self, angle):
        return np.stack([np.interp(angle, self.angle, self.points[:, k]) for k in range(3)], -1)

    def angle_of(self, points):
        return np.arctan2(points[:, 0] - self.centre[0], points[:, 2] - self.centre[2])


class Under:
    """The source's bare neck where the fighter's own goes further down.

    A Tekken 8 face goes down the front of the neck: its rim lies 45 to 50 mm under where the source's neck ends (every
    Tekken 7 face's lies above it). The neck's top ring drawn down to that rim went under the skin of the collarbones,
    which runs out nearly level there, and the folded strip showed over it (22 to 54 triangles of each cut, on all five
    Tekken 8 fighters and on none of the others); drawn down along its surface it left gaps between its few points and
    the rim. So it is not drawn down: it stays, NECK_UNDER inside the fighter's own neck and bound as that is, and only
    from the rim on it comes out, there as far from its place as the rim is (fading over NECK_REACH).

    cuts: the source's bare neck meshes; ring: its top ring (a _Ring, source pose); shifts: joint_shifts;
    goal: angles -> the fighter's rim; face: the fighter's face mesh."""

    def __init__(self, cuts, ring, shifts, goal, face):
        turns, step, most = NECK_PATHS
        self.ring, self.step = ring, step
        self.angle = np.arange(turns) * 2 * np.pi / turns - np.pi
        # (one surface: the cuts are the same skin cut off at different necklines, the largest holds the others')
        mesh = max(cuts, key=lambda m: float(np.ptp(_mesh_points(m)[0], axis=0).sum()))
        old, tris, _ = _mesh_points(mesh)
        new = old + np.concatenate([_moved(poly['verts'], shifts) for poly in mesh['polys']])
        _, first, same = np.unique(np.round(old, 2), axis=0, return_index=True, return_inverse=True)
        old, new, tris = old[first], new[first], same.reshape(-1)[tris]
        paths = [self._path(old, new, tris, a, int(most / step) + 1) for a in self.angle]
        self.length = np.array([n for _, _, n in paths])                # how far down the surface goes, mm
        self.old, self.new = (np.stack([p[k] for p in paths]) for k in (0, 1))
        # how far down the surface each direction's goal is: the place nearest to it (0: at the ring, or above it)
        want = goal(self.angle)
        self.down = np.linalg.norm(self.new - want[:, None], axis=2).argmin(1) * step
        self.down = np.where(want[:, 1] < self.new[:, 0, 1], np.minimum(self.down, self.length), 0.0)
        self.down = np.mean([np.roll(self.down, k) for k in range(-NECK_EVEN, NECK_EVEN + 1)], axis=0)
        self.rest = want - self._at(self.new, self.angle, self.down)    # from there to the rim
        self.face, tris, owner = _mesh_points(face)
        self.verts = [face['polys'][k]['verts'][i] for k, i in owner]
        self.tris = self.face[tris]
        self.middle = want.mean(0)

    def _path(self, old, new, tris, angle, count):
        """The surface cut by the half plane at `angle` about the ring's centre, from the ring down, at `count` places
        `step` apart -> (source pose, moved, the length there is); the last place again past the end."""
        across = np.array([np.cos(angle), -np.sin(angle)])              # (x, z) square to the half plane
        out = np.array([np.sin(angle), np.cos(angle)])
        flat = (old - self.ring.centre)[:, [0, 2]]
        side, ahead = flat @ across, flat @ out
        links = {}
        for t in tris:
            cut = []
            for a, b in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])):
                if (side[a] < 0) != (side[b] < 0):
                    f = side[a] / (side[a] - side[b])
                    if ahead[a] + f * (ahead[b] - ahead[a]) > 0:
                        cut.append((min(a, b), max(a, b)))
            if len(cut) == 2:
                links.setdefault(cut[0], []).append(cut[1])
                links.setdefault(cut[1], []).append(cut[0])

        def place(edge, points):
            a, b = edge
            return points[a] + side[a] / (side[a] - side[b]) * (points[b] - points[a])
        top = self.ring.at(np.array([angle]))[0]
        at = min(links, key=lambda e: np.linalg.norm(place(e, old) - top)) if links else None
        chain, seen = [], set()
        while at is not None:
            chain.append(at)
            seen.add(at)
            at = next((e for e in links[at] if e not in seen), None)
        if not chain:
            return np.repeat(top[None], count, 0), np.repeat(top[None], count, 0), 0.0
        a, b = (np.array([place(e, p) for e in chain]) for p in (old, new))
        run = np.concatenate([[0.0], np.cumsum(np.linalg.norm(np.diff(a, axis=0), axis=1))])
        where = np.arange(count) * self.step
        return (*(np.stack([np.interp(where, run, p[:, k]) for k in range(3)], 1) for p in (a, b)),
                float(min(run[-1], where[-1])))

    def _at(self, table, angle, down):
        """`table` (a value per direction and place) between its directions and places."""
        turns, count = table.shape[:2]
        a = (np.asarray(angle) + np.pi) / (2 * np.pi) * turns
        k = np.clip(np.asarray(down) / self.step, 0, count - 1.001)
        i, j = np.floor(a).astype(int), np.floor(k).astype(int)
        u, w = (a - i)[..., None], (k - j)[..., None]
        i, n = i % turns, (i + 1) % turns
        return ((1 - u) * ((1 - w) * table[i, j] + w * table[i, j + 1])
                + u * ((1 - w) * table[n, j] + w * table[n, j + 1]))

    def pull(self, points, landed):
        """How far source-pose points of the bare neck move from where their joints put them (`landed`), and which of
        them the fighter's own neck covers: {point: the vertex of the face it lies under}."""
        turns = len(self.angle)
        angle = self.ring.angle_of(points)
        a = (angle + np.pi) / (2 * np.pi) * turns
        i = np.round(a).astype(int) % turns
        off = np.linalg.norm(self.old[i] - points[:, None], axis=2)
        j = off.argmin(1)
        run = j * self.step
        run = np.where(run >= self.length[i], self.length[i] + off[np.arange(len(j)), j], run)
        run = np.where(np.linalg.norm(points - self.ring.at(angle), axis=1) < NECK_RING, 0.0, run)

        def between(values):
            k = np.floor(a).astype(int)
            u = (a - k).reshape((-1,) + (1,) * (values.ndim - 1))
            return (1 - u) * values[k % turns] + u * values[(k + 1) % turns]
        down = between(self.down)
        f = np.clip(1.0 - np.maximum(run - down, 0.0) / NECK_REACH, 0.0, 1.0)
        out = between(self.rest) * (f * f * (3 - 2 * f))[:, None]
        covered = {}
        for n in np.flatnonzero(run < down - self.step):
            at = landed[n] + out[n]
            on, normal = _nearest(self.tris, at)
            # (outward is away from the neck's axis: a model's triangles are wound either way)
            away = np.dot(normal[[0, 2]], (on - self.middle)[[0, 2]])
            out[n] = on - normal * (NECK_UNDER if away >= 0 else -NECK_UNDER) - landed[n]
            covered[int(n)] = int(np.linalg.norm(self.face - on, axis=1).argmin())
        return out, covered


def _nearest(tris, at):
    """(the nearest point of the triangles to `at`, the triangle's normal there, by its winding)."""
    a, b, c = tris[:, 0], tris[:, 1], tris[:, 2]
    ab, ac, ap = b - a, c - a, at - a
    n = np.cross(ab, ac)
    area = np.maximum((n * n).sum(1), 1e-9)
    v = (np.cross(ap, ac) * n).sum(1) / area
    w = (np.cross(ab, ap) * n).sum(1) / area
    best = np.where(((v >= 0) & (w >= 0) & (v + w <= 1))[:, None], a + v[:, None] * ab + w[:, None] * ac, np.inf)
    dist = np.linalg.norm(best - at, axis=1)
    for p, q in ((a, b), (b, c), (c, a)):
        d = q - p
        t = np.clip(((at - p) * d).sum(1) / np.maximum((d * d).sum(1), 1e-9), 0.0, 1.0)
        on = p + t[:, None] * d
        nearer = np.linalg.norm(on - at, axis=1)
        best = np.where((nearer < dist)[:, None], on, best)
        dist = np.minimum(dist, nearer)
    k = int(dist.argmin())
    return best[k], n[k] / np.sqrt(area[k])


class Neck:
    """The seam between the fighter's own head and the source's neck.

    source_face / target_face: the two face meshes (the source's `cha:kao_O_OBJ`, the fighter's `<code>_fac`), each
    with an open rim where the neck joins; shifts: joint_shifts of the source's skeleton. The source's neck cuts end
    on the source rim; after the fit they would end where that rim lands on the fighter's joints, which is not
    where the fighter's head ends (another head). pull() moves what lies within NECK_REACH of the source rim by the
    rim's own error, fading with distance, so the cuts' top ring lands on the fighter's rim, NECK_TUCK inside it.
    bind() gives that top ring the bone weights of the fighter's rim where it lands: the source's neck follows the
    head by half at its top as the source's head does at its rim; another head's rim follows it by more or less
    (a Tekken 7 head: by 0.6 to 0.75), and with the head bowed or turned the seam opened by that difference (a
    bright sliver under the jaw of a fighter who stands with his head down)."""

    def __init__(self, source_face, target_face, shifts, cuts=()):
        pts, idx = neck_loop(source_face)
        _, _, owner = _mesh_points(source_face)
        landed = pts.copy()
        for n, i in enumerate(idx):
            poly, v = owner[i]
            landed[n] += _moved(source_face['polys'][poly]['verts'][v:v + 1], shifts)[0]
        self.source = _Ring(pts)
        target_pts, self.target_index = neck_loop(target_face)
        self.target = _Ring(target_pts)
        _, _, target_owner = _mesh_points(target_face)
        rim = [target_face['polys'][k]['verts'][v] for k, v in (target_owner[i] for i in self.target_index)]
        self.bones = sorted({int(b) for x in rim for b, w in zip(x['bones'], x['w']) if w > 0})
        table = np.zeros((len(rim), len(self.bones)))
        for n, x in enumerate(rim):
            for b, w in zip(x['bones'], x['w']):
                if w > 0:
                    table[n, self.bones.index(int(b))] += float(w)
        self.weights = _Ring.__new__(_Ring)             # the rim's weights by the angle about the rim's centre
        at = self.target.angle_of(target_pts)
        order = np.argsort(at)
        self.weights.angle = np.concatenate([at[order][-1:] - 2 * np.pi, at[order], at[order][:1] + 2 * np.pi])
        self.weights.points = np.concatenate([table[order][-1:], table[order], table[order][:1]])
        up, inward = NECK_TUCK
        angle = self.source.angle_of(pts)
        # the same place on the two rims: the same angle about each rim's own centre
        goal = self.target.at(angle)
        radial = goal - self.target.centre
        radial[:, 1] = 0
        radial /= np.maximum(np.linalg.norm(radial, axis=1, keepdims=True), 1e-6)
        goal = goal + np.array([0.0, up, 0.0]) - radial * inward
        self.error = _Ring.__new__(_Ring)
        order = np.argsort(angle)
        a = angle[order]
        self.error.centre = self.source.centre
        self.error.angle = np.concatenate([a[-1:] - 2 * np.pi, a, a[:1] + 2 * np.pi])
        e = (goal - landed)[order]
        self.error.points = np.concatenate([e[-1:], e, e[:1]])
        self.worst = float(np.linalg.norm(goal - landed, axis=1).max())
        self.under = None
        if len(cuts) and e[:, 1].min() < 0:
            rim = _Ring.__new__(_Ring)
            g = goal[order]
            rim.angle, rim.points = self.error.angle, np.concatenate([g[-1:], g, g[:1]])
            self.under = Under(cuts, self.source, shifts, rim.at, target_face)

    def under_pull(self, points, landed, verts):
        """pull() and bind() for the bare neck of a fighter whose own goes further down (Under): what his own covers
        is bound as that is, so it stays covered with the head bowed or turned; the ring elsewhere as ever."""
        out = np.zeros_like(points)
        near = np.flatnonzero(np.abs(points - self.source.centre).max(1) < NECK_REACH * 4)
        if len(near):
            self.bind(points, verts)
            out[near], covered = self.under.pull(points[near], landed[near])
            for n, k in covered.items():
                for what in ('bones', 'w'):
                    verts[what][near[n]] = self.under.verts[k][what]
        return out

    def pull(self, points):
        """How far source-pose points move toward the fighter's rim (zero beyond NECK_REACH of the source rim)."""
        out = np.zeros_like(points)
        near = np.abs(points - self.source.centre).max(1) < NECK_REACH * 4
        if not near.any():
            return out
        p = points[near]
        angle = self.source.angle_of(p)
        d = np.linalg.norm(p - self.source.at(angle), axis=1)
        f = np.clip(1.0 - d / NECK_REACH, 0.0, 1.0)
        f = f * f * (3 - 2 * f)
        out[near] = self.error.at(angle) * f[:, None]
        return out

    def bind(self, points, verts):
        """The neck's top ring (source-pose `points` of `verts` within NECK_RING of the source rim) bound as the
        fighter's rim is where it lands: verts' bones and weights changed in place (the heaviest, as many as a
        vertex holds). -> how many vertices."""
        near = np.abs(points - self.source.centre).max(1) < NECK_REACH * 4
        if not near.any() or not self.bones:
            return 0
        where = np.flatnonzero(near)
        angle = self.source.angle_of(points[where])
        ring = np.linalg.norm(points[where] - self.source.at(angle), axis=1) < NECK_RING
        slots = verts['bones'].shape[1]
        for i, a in zip(where[ring], angle[ring]):
            w = np.array([np.interp(a, self.weights.angle, self.weights.points[:, k]) for k in range(len(self.bones))])
            keep = np.argsort(-w)[:slots]
            keep = keep[w[keep] > 0]
            bones = np.full(slots, verts['bones'][i][0] if not len(keep) else self.bones[keep[0]])
            weights = np.zeros(slots)
            bones[:len(keep)] = [self.bones[k] for k in keep]
            weights[:len(keep)] = w[keep] / w[keep].sum()
            verts['bones'][i] = bones
            verts['w'][i] = weights
        return int(ring.sum())


class Skull:
    """The upper head of a face mesh by direction: `centre` (of the ball that fits its top SKULL_TOP mm best) and how
    far from it the skin lies. The skin is the mesh's polygon with the most vertices (Eliza's horns are others)."""

    def __init__(self, face):
        skin = max(face['polys'], key=lambda p: len(p['verts']))
        pos = skin['verts']['pos'].astype(np.float64)
        points = []
        for t in pos[np.array(nudfile.strip_to_tris(skin['indices']), np.int64).reshape(-1, 3)]:
            if t[:, 1].max() < pos[:, 1].max() - 2 * SKULL_TOP:
                continue
            n = int(np.ceil(np.linalg.norm(t - np.roll(t, 1, 0), axis=1).max() / SKULL_STEP)) or 1
            i, j = np.nonzero(np.add.outer(np.arange(n + 1), np.arange(n + 1)) <= n)
            points.append(np.stack([i, j, n - i - j], 1) / n @ t)
        points = np.concatenate(points)
        top = points[points[:, 1] > points[:, 1].max() - SKULL_TOP]
        ball = np.linalg.lstsq(np.concatenate([2 * top, np.ones((len(top), 1))], 1), (top ** 2).sum(1), rcond=None)[0]
        self.centre = ball[:3]
        self.ways, self.reach = _polar(points - self.centre)

    def at(self, ways):
        """How far the skin lies in each direction: that of the skin within about SKULL_BLUR radians, blended."""
        out = np.empty(len(ways))
        for k in range(0, len(ways), 256):
            w = np.exp((ways[k:k + 256] @ self.ways.T - 1) / SKULL_BLUR ** 2)
            out[k:k + 256] = (w @ self.reach) / np.maximum(w.sum(1), 1e-300)
        return out


def _polar(points):
    """-> the directions of points from the origin, their distances."""
    r = np.linalg.norm(points, axis=1)
    return points / np.maximum(r, 1e-9)[:, None], r


class Wig:
    """Moves what a costume with hair or a hat of its own wears on the head (the hair, a tiara that is a part of the
    dress) from the source's head (its face mesh) to the fighter's: every point lies as far over the skin as it did.
    The joints alone leave it on a skull of the source's size: Lucky Chloe's came through the hair at the crown, a hand
    wide. What hangs lower than WIG_LOW (the direction's height) has no skull behind it: it goes with what is above
    it, down to WIG_END not at all."""

    def __init__(self, source_face, target_face):
        self.source, self.target = Skull(source_face), Skull(target_face)

    def pull(self, verts, moved, below):
        """How far source-pose `verts`, by their joints at `moved`, still go, those that hang from the head's joint
        (`below`: _below of the part's skeleton and HEAD_ROOT)."""
        held = (verts['w'] * below[np.minimum(verts['bones'].astype(np.int64), len(below) - 1)]).sum(1)
        ways, r = _polar(verts['pos'].astype(np.float64) - self.source.centre)
        share = np.clip((ways[:, 1] - WIG_END) / (WIG_LOW - WIG_END), 0.0, 1.0)
        flat = ways * [1, 0, 1]
        flat /= np.maximum(np.linalg.norm(flat, axis=1, keepdims=True), 1e-9)
        over = np.where(ways[:, 1:2] < WIG_LOW, flat * np.sqrt(1 - WIG_LOW ** 2) + [0, WIG_LOW, 0], ways)
        goal = self.target.centre + ways * (r + self.target.at(over) - self.source.at(over))[:, None]
        share = share * share * (3 - 2 * share) * np.clip((held - 0.5) / (WIG_SHARE - 0.5), 0.0, 1.0)
        return (goal - moved) * share[:, None]


# ------------------------------------------------------------------------------------------------ skin tone
def plain_skin(face, textures):
    """The linear colour of a face's plain skin: its skin polygon (the one with the most vertices) sampled at its
    vertices; of the samples that have a skin's colour at all (SKIN_SATURATION: a white beard, grey stubble and
    the whites painted round the eyes have none), the mean of the brighter half (make-up, lips, brows and the
    shaded rim under the chin are the darker half). None without a texture."""
    poly = max(face['polys'], key=lambda p: len(p['verts']))
    return _plain(poly, textures)


def skin_polygon(face, pieces=()):
    """The polygon to take a fighter's skin tone from: its face's skin (the face mesh's polygon with the most
    vertices), unless that one is not drawn as skin (a face drawn with the cloth material, which shows a texture
    about twice as bright: its texture is not the fighter's tone); then the largest skin polygon of its own
    outfit (`pieces`: meshes; bare arms, a neckline), None if it has none."""
    poly = max(face['polys'], key=lambda p: len(p['verts']))
    if poly['materials'] and poly['materials'][0]['flags'] in FACE_SKIN_FLAGS:
        return poly
    others = [p for m in pieces for p in m['polys'] if p['materials'] and p['materials'][0]['flags'] == SKIN_FLAGS
              and len(p['verts']) >= 8]
    return max(others, key=lambda p: len(p['verts'])) if others else None


def _plain(poly, textures):
    image = textures.get(poly['materials'][0]['textures'][0]['id']) if poly is not None and poly['materials'] and \
        poly['materials'][0]['textures'] else None
    if image is None or 'uv' not in poly['verts'].dtype.names or len(poly['verts']) < 8:
        return None
    h, w = image.shape[:2]
    uv = poly['verts']['uv'][:, 0].astype(np.float64)
    x = ((uv[:, 0] % 1.0) * w).astype(np.int64) % w
    y = ((uv[:, 1] % 1.0) * h).astype(np.int64) % h
    rgb = image[y, x, :3].astype(np.float64)
    top = np.maximum(rgb.max(1), 1.0)
    skin = ((top - rgb.min(1)) / top >= SKIN_SATURATION) & (rgb[:, 0] >= rgb[:, 1]) & (rgb[:, 1] >= rgb[:, 2])
    if skin.sum() * 5 >= len(rgb):
        rgb = rgb[skin]
    colours = _linear(rgb)
    luma = colours @ LUMA
    return colours[luma >= np.median(luma)].mean(0)


def skin_gain(source_face, target_face, textures, pieces=()):
    """The per-channel gain (linear colour) that gives the source's body skin the fighter's skin tone: the ratio of
    the two faces' plain skin (the game paints a fighter's body in its face's tone, and a player sees the body
    beside the face: a gain measured only where head and neck meet, a shaded strip, left a fair face on a darker
    body). textures: {id: decoded image} of what is sampled; pieces: the fighter's own outfit's meshes, for a
    fighter whose face is not drawn as skin (skin_polygon). 1 when it cannot be measured."""
    theirs, ours = plain_skin(source_face, textures), _plain(skin_polygon(target_face, pieces), textures)
    if theirs is None or ours is None or (theirs < 1e-4).any():
        return np.ones(3)
    return np.clip(ours / theirs, *GAIN_SPAN)


def _linear(rgb8):
    x = np.asarray(rgb8, np.float64) / 255.0
    return np.where(x <= 0.04045, x / 12.92, ((x + 0.055) / 1.055) ** 2.4)


def _srgb8(linear):
    x = np.clip(linear, 0.0, 1.0)
    return np.clip(np.where(x <= 0.0031308, x * 12.92, 1.055 * x ** (1 / 2.4) - 0.055) * 255.0 + 0.5, 0, 255).astype(np.uint8)


def toned(linear, gain):
    """Linear colours (.., 3) times the skin `gain`. A channel that is made brighter is eased toward white above
    GAIN_KNEE (never below what it was) rather than cut off there: a pale fighter's gain (Noctis: 1.6 to 1.9)
    turned the lit half of the source's muscles into one flat white, which the game's lights then burnt out."""
    x = np.asarray(linear, np.float64)
    y = x * gain
    room = 1.0 - GAIN_KNEE
    eased = np.maximum(GAIN_KNEE + room * (1.0 - np.exp(-(y - GAIN_KNEE) / room)), np.minimum(x, 1.0))
    return np.where((np.asarray(gain) > 1.0) & (y > GAIN_KNEE), eased, y)


# ------------------------------------------------------------------------------------------------ textures
def skin_textures(source_nut, wanted, colour_ids, gain, first_id):
    """Copies of the source's base textures `wanted` (ids) under new ids from `first_id`: the skin's colour
    textures (`colour_ids`) times `gain`, the BC3 maps at half size, the rest as they are.
    -> ([textures], {old id: new id})."""
    out, ids = [], {}
    for t in source_nut['textures']:
        if t['gidx'] not in wanted or t['gidx'] in ids:
            continue
        new = first_id + len(out)
        ids[t['gidx']] = new
        out.append(_skin_copy(t, new, gain if t['gidx'] in colour_ids else None))
    return out, ids


def _skin_copy(t, new, gain):
    """Texture `t` under the id `new`: a colour texture times `gain` (None: not one), a BC3 map at half size."""
    levels = len(t['mips'])
    if gain is not None and t['fmt'] in (0, 2):
        rgba = nutfile.decode(t)
        rgba[..., :3] = _srgb8(toned(_linear(rgba[..., :3]), gain))
        return nutfile.make_texture(rgba, new, t['fmt'], mips=min(levels, 3))
    if t['fmt'] == HALVED and levels > 1 and min(t['w'], t['h']) >= 64:
        return dict(fmt=t['fmt'], w=t['w'] // 2, h=t['h'] // 2, mips=list(t['mips'][1:]), gidx=new)
    return dict(fmt=t['fmt'], w=t['w'], h=t['h'], mips=list(t['mips'][:3]), gidx=new)


def garment_textures(part_nut, source_nut, copies, ids, colour_ids, gain):
    """A garment's own texture file for the fighter. The game's garments carry, beside their cloth, the body skin
    textures their own skin polygons draw, under the base model's ids (a part finds its textures in its own file:
    a skin polygon whose textures are only in the body's file is drawn black or with whatever was drawn before it).
    The fitted garments' skin polygons name the fighter's copies (`ids` {source id: new id}), so those textures go
    in under the new ids: the fighter's copy (`copies`) where the garment's is the base model's, else the
    garment's own version treated the same way. A skin texture only the garment has (the trunk under a swimsuit) keeps
    its id and gets the fighter's tone. -> [textures]."""
    base = {t['gidx']: t for t in source_nut['textures']}
    mine = {t['gidx']: t for t in copies}
    out = []
    for t in part_nut['textures']:
        new = ids.get(t['gidx'])
        if new is None:
            out.append(_skin_copy(t, t['gidx'], gain) if t['gidx'] in colour_ids else t)
        elif t['gidx'] in base and t['mips'] == base[t['gidx']]['mips'] and new in mine:
            out.append(mine[new])
        else:
            out.append(_skin_copy(t, new, gain if t['gidx'] in colour_ids else None))
    return out


def shine(model, ids, gain):
    """The model's skin materials that draw a toned texture (`ids`: renumber's, before it) with the shine's colour
    (NU_vReg_00) of the new tone: over TTT2's fighters it falls with the 2.3rd power of the red stored in the skin
    (skinmaps.shine_colour), which is about one over the linear red gain. The donor's own left Leroy's and Master
    Raven's bare arms dull beside their faces (0.25 against 0.43)."""
    done = set()
    for mesh in model['meshes']:
        for poly in mesh['polys']:
            for mat in poly['materials']:
                toned_skin = mat['flags'] == SKIN_FLAGS and mat['textures'] and mat['textures'][0]['id'] in ids
                if toned_skin and id(mat) not in done:
                    done.add(id(mat))
                    mat['props'] = [(n, [x / float(gain[0]) for x in v[:3]] + list(v[3:]) if n == 'NU_vReg_00' else v)
                                    for n, v in mat['props']]
    return model


def renumber(model, ids):
    """The model's materials with texture ids replaced by `ids` {old: new}."""
    for mesh in model['meshes']:
        for poly in mesh['polys']:
            for mat in poly['materials']:
                for t in mat['textures']:
                    t['id'] = ids.get(t['id'], t['id'])
    return model


# ------------------------------------------------------------------------------------------------ the item database
def fits(inst):
    """Whether an Instance can be fitted here: it is not a default costume (the source's own outfit: its Instances are
    the ones the fighter's own outfit is worn as), and names no member of the one kind no item of the game has
    (`hi`)."""
    data = [c for c in inst['children'] if c['tag'] == 'Data']
    if data and _attrs(data[0]).get('EquipType') == itemdb.DEFAULT_COSTUME:
        return False
    return not any(name == 'hi' for g in itemdb.groups(inst) for name, _ in g['attrs'])


def held(group):
    """Whether a Group's model is placed by an Offset (a hat's, a sword's: a thing that lies in the place of the joint
    the Offset names) and not modelled on the body: nothing of it is fitted."""
    return any(c['tag'] == 'Offset' for c in group['children'])


def held_files(archives, group, model_pack, texture_pack, own_bone_pack, motions):
    """The pack's files of a held Group (`held`): its own-pack members as the source fighter has them, under their
    numbers. None when one of the packs was not found."""
    out = {}
    for name, value in _attrs(group).items():
        place, pack = {'mi': ('model/%s.nud', model_pack), 'ti': ('texture/%s.nut', texture_pack),
                       'ni': ('texture/%s.nut', texture_pack), 'bi': ('bone/%s.bon', own_bone_pack),
                       'ei': ('bone/%s.bon', own_bone_pack), 'gi': ('anim/%s.gyb2', motions)}.get(name, (None, None))
        if place is None:
            continue
        if pack is None:
            return None
        out['parts/' + place % value] = archives.read(member_key(pack, int(value)))
    return out


def own_things(archives, source_code):
    """The source fighter's own things that are not modelled on its body: glasses and accessories (THING_PLACES) with
    models in its own packs, every one placed by an Offset (Jun's umbrella, Lars's sword and eyepiece; not Alex's swim
    ring, which is bound to his body). They are worn by the added fighter as they are, garments or not.
    -> ([Instances], {file name: bytes})."""
    info = bxml.parse(archives.read_name(source_code + '.xml'))[0]
    model_pack, texture_pack, _, own_bone_pack, _ = source_packs(
        archives, info, bonefile.read(archives.read_name(source_code + '.bon')))
    motions = motion_pack(archives, source_code, info, own_bone_pack)
    things, files = [], {}
    for inst in info['children']:
        data = next((_attrs(c) for c in inst['children'] if c['tag'] == 'Data'), {})
        parts = [g for g in itemdb.groups(inst) if any(name in ('mi', 'mci') for name, _ in g['attrs'])]
        if data.get('EquipPos') not in THING_PLACES or data.get('EquipType') == itemdb.DEFAULT_COSTUME \
                or itemdb.common_only(inst) or not parts or not all(map(held, parts)):
            continue
        found = [held_files(archives, g, model_pack, texture_pack, own_bone_pack, motions) for g in parts]
        if None not in found:
            things.append(inst)
            for f in found:
                files.update(f)
    return things, files


def is_wig(model, bon):
    """Whether a garment's model is worn on the head (a costume with a wig or a hat of its own): all of it hangs from
    the head's joint."""
    return bool(model['meshes']) and all(lower_share(m, bon, HEAD_ROOT) > WIG_SHARE for m in model['meshes'])


def without_hair(inst, body, code):
    """The Instance with the fighter's own hair and headgear hidden while it is worn (the game leaves the default head
    item off a fighter in such a costume; an added fighter's hair is in its body model): `Hides`, the texts in whose
    presence in its name a mesh of the wearer is not drawn. The face and what is on it stay."""
    texts = [t for t in (code + part for part in HAIR_PARTS) if any(t in m['name'] for m in body['meshes'])]
    old = [c for c in inst['children'] if c['tag'] == 'Hides']
    if not texts:
        return inst
    hides = dict(tag='Hides', attrs=[], children=[h for c in old for h in c['children']] + [
        dict(tag='Hide', attrs=[('ObjectName', t)], children=[]) for t in texts])
    return dict(inst, children=[c for c in inst['children'] if c['tag'] != 'Hides'] + [hides])


def static(inst):
    """A copy of the Instance without its Groups' own spring files (`pi`): worn with its own bones held still
    (for a source whose spring pack was not found)."""
    out = copy.deepcopy(inst)
    for g in itemdb.groups(out):
        g['attrs'] = [(name, value) for name, value in g['attrs'] if name != 'pi']
    return out


def part_skeleton(part, target):
    """A garment's own skeleton (`bi`: the source's body and the garment's bones) with the fighter's joints: every
    bone the fighter's skeleton has by name takes its place there; the garment's own bones keep theirs, which are
    relative to the joint that holds them."""
    out = dict(part)
    out['t'], out['r'], out['s'] = part['t'].copy(), part['r'].copy(), part['s'].copy()
    where = {n.split(':')[-1]: i for i, n in enumerate(target['names'])}
    for i, name in enumerate(part['names']):
        j = where.get(name.split(':')[-1])
        if j is not None:
            out['t'][i], out['r'][i], out['s'][i] = target['t'][j], target['r'][j], target['s'][j]
    return out


def renumbering(skeletons, taken, base):
    """New numbers for the own bones of the garments whose bones have the numbers of bones of the fighter's body:
    {number: new number}. skeletons: the garments' extra bones (the numbers each lists); taken: the body's own; base:
    those of the source's bare body, which every garment lists. Only the garments that have a taken number are changed,
    and all of their own: in their order (a bone numbered before its parent is made without its bind pose), and a number
    two of them list gets the same new one in both (a judo jacket and its trousers list the same skirt). None when
    there are not enough free numbers (FREE_BONES)."""
    move = set()
    for numbers in skeletons:
        own = set(numbers) - base
        if own & taken:
            move |= own
    free = [n for n in FREE_BONES if n not in taken]
    return dict(zip(sorted(move), free)) if len(move) <= len(free) else None


def renumbered_skeleton(bon, numbers):
    """A garment's skeleton with its own bones' numbers changed (`numbers` {old: new}), in its list and in the names."""
    names = []
    for name in bon['names']:
        n = _extra_number(name)
        if n in numbers:
            head, short = name[:-len(name.split(':')[-1])], name.split(':')[-1]
            name = '%sOPT%d%s' % (head, numbers[n], short[3 + len(str(n)):])
        names.append(name)
    out = dict(bon, names=names, opt=[numbers.get(n, n) for n in bon['opt']])
    out.pop('names_raw', None)
    return out


def renumbered_springs(mop, numbers):
    """A spring file with its bones' numbers changed (`numbers` {old: new}): in its entries, in the capsules each slides
    over and in the bones each is tied to."""
    from . import cloth
    entries, capsules, pairs, links, _ = cloth.parse(mop)
    out = bytearray(mop)
    places = [cloth.MOP_ENTRIES + cloth.MOP_ENTRY * i for i in range(len(entries))]
    at = cloth.MOP_ENTRIES + cloth.MOP_ENTRY * len(entries) + 16 + cloth.MOP_CAPSULE * len(capsules)
    places += range(at, at + len(pairs), cloth.MOP_PAIR)
    at += len(pairs)
    places += [at + i + k for i in range(0, len(links), cloth.MOP_LINK) for k in (0, 4)]
    for place in places:
        n, = struct.unpack_from('>I', out, place)
        struct.pack_into('>I', out, place, numbers.get(n, n))
    return bytes(out)


def spring_links(mop):
    """{OPT number: the OPT numbers its entry in the spring file `mop` is linked to} (neighbouring chains)."""
    from . import cloth
    entries, _, _, links, _ = cloth.parse(mop)
    out, q = {}, 0
    for e in entries:
        number, = struct.unpack_from('>I', e)
        n, = struct.unpack_from('>I', e, 0x38)
        out.setdefault(number, set()).update(
            struct.unpack_from('>I', links, cloth.MOP_LINK * k + 4)[0] for k in range(q, q + n))
        q += n
    return out


def piece_skeleton(bon, meshes, links=None):
    """The skeleton of one of the fighter's own outfit pieces (a part's `bi`), made from the body's (`bon`, parsed):
    the body's bones up to the last extra (OPT) bone the piece's `meshes` are bound to, each at its index in the
    body; the meshes' bone numbers are changed to match (in place). -> the skeleton.
    links (spring_links of the body's spring file): the piece also holds every bone a bone it holds is linked to,
    and so on, with their parents: a chain moves with its neighbours, so a piece holding a coat's chains holds
    all the chains tied to them and they swing in the piece as they did in the body (a piece sharing a chain with
    the other piece then holds the same chains as that one: both move alike).

    What the game was seen to do with a part's skeleton (fights loaded or not, 2026-11-19): it must list (its `opt`
    numbers) exactly the extra bones it holds (the body's whole skeleton with an empty list, or with a part of the
    list: the fight never finishes loading). Its extra bones are its own, moved by its own springs (piece_springs).
    And they must sit at the body's indices (2026-11-21): a piece that left out extra bones before the ones it held
    (Reina's hair chain, the body's first) had its chains posed from the wrong bones, and her jacket threw long black
    needles in fights and in CUSTOMIZE; with every bone up to its last one the body's, nothing moves out of place.
    (Every skeleton the importer makes has its 138 plain bones first and its extra bones after them.)
    Such a skeleton can list many extra bones that are not the piece's own. Today's port loads any number of them
    (runtime/src/title/spring_bones.h; seen: 523 on Miary Zo in a match of four such fighters, 2026-12-31). The title
    itself, and the port before that, counts them in eight bits: 252 and more on one fighter crashed the fight while it
    loaded (Miary Zo 149 + 1 + 105 = 255, Geese's Houou outfit 98 + 61 + 98 = 257), whatever each piece listed, and
    hair or a hat on top counted too. Fewer are still better: every one is moved each frame. A body that would go
    over WORN_EXTRA stays whole, a row that would is left out (build: extra_bones, worn_extra)."""
    order = piece_bones(bon, meshes, links)
    new = {old: i for i, old in enumerate(order)}
    numbers = {_extra_number(bon['names'][i]) for i in order} - {None}
    out = dict(bon, names=[bon['names'][i] for i in order], parent=[new.get(bon['parent'][i], -1) for i in order],
               t=bon['t'][order], r=bon['r'][order], s=bon['s'][order], opt=[n for n in bon['opt'] if n in numbers])
    out.pop('names_raw', None)
    table = np.array([new.get(i, 0) for i in range(len(bon['names']))])
    for mesh in meshes:
        for poly in mesh['polys']:
            v = poly['verts']
            if 'bones' in v.dtype.names:
                v['bones'] = table[np.minimum(v['bones'].astype(np.int64), len(table) - 1)]
    return out


def _extra_number(name):
    """The number of an extra bone (`OPT<n>...`, any namespace before ':'), or None for a plain bone."""
    short = name.split(':')[-1]
    digits = short[3:].split('_')[0] if short.startswith('OPT') else ''
    return int(digits) if digits.isdigit() else None


def extra_bones(bon, meshes, links=None):
    """How many extra bones the skeleton piece_skeleton makes for these meshes lists (the meshes are not changed)."""
    numbers = {_extra_number(bon['names'][i]) for i in piece_bones(bon, meshes, links)} - {None}
    return sum(1 for n in bon['opt'] if n in numbers)


def worn_extra(slots, listed, own_extra):
    """The extra bones a shop row lists when worn: its parts' (`listed`) and those of the fighter's own pieces
    (own_extra {EquipPos: extra bones}) of the halves its `slots` leave (BODY_SLOTS: an upper-body row is worn with
    the own lower piece; a full-body one with neither)."""
    return listed + sum(own_extra[pos] for slot, (_, pos) in zip(BODY_SLOTS, OWN_PIECES)
                        if slot not in slots and FULL_SLOT not in slots)


def chain_order(blocks, before, others, source_code, parts):
    """In which order the chains of a body's extra bones are numbered so that its two garments list the fewest of them
    (a garment lists every one up to the last it holds: piece_skeleton): as they come, or all of the upper or of the
    lower garment first. blocks: [(the model's parts that hold it, its bones)] of each chain; before, others: the extra
    bones numbered before all of them and after; source_code: whose wardrobe (source_of; None: none); parts: the
    model's. -> ([block number] in order, the extra bones a fight has to load with its own garments and with the
    heaviest one of the donor's in place of either; () for a body that is not parted)."""
    tags = [tag[1:] for tag, _ in OWN_PIECES]
    if source_code is None or not all(any(p.startswith(tag) for p in parts) for tag in tags):
        return list(range(len(blocks))), ()
    garments = [[any(p.startswith(tag) for p in held) for held, _ in blocks] for tag in tags]
    heaviest = GARMENT_EXTRA.get(source_code, (max(x[0] for x in GARMENT_EXTRA.values()),
                                               max(x[1] for x in GARMENT_EXTRA.values())))

    def listed(order):
        n, last = before, [0, 0]
        for i in order:
            n += blocks[i][1]
            last = [n if mine[i] else x for x, mine in zip(last, garments)]
        body, (upper, lower) = n + others, last
        return body + upper + lower, body + heaviest[0] + lower, body + upper + heaviest[1]
    orders = [list(range(len(blocks)))] + [sorted(range(len(blocks)), key=lambda i: not mine[i]) for mine in garments]
    best = min(orders, key=lambda order: listed(order)[0])
    return best, listed(best)


def piece_bones(bon, meshes, links=None):
    """The body's bones (indices, in order) that piece_skeleton keeps for a piece of these meshes."""
    number = _extra_number
    used = set()
    for mesh in meshes:
        for poly in mesh['polys']:
            v = poly['verts']
            if 'bones' in v.dtype.names:
                used |= set(v['bones'][v['w'] > 0].tolist())
    keep = {i for i, name in enumerate(bon['names']) if number(name) is None}
    if links is not None:           # (whole chains: the bones below a held one, its links' chains, theirs ..)
        by_number = {number(name): i for i, name in enumerate(bon['names']) if number(name) is not None}
        below = {}
        for i, parent in enumerate(bon['parent']):
            if number(bon['names'][i]) is not None:
                below.setdefault(parent, []).append(i)
        more = [i for i in used if 0 <= i < len(bon['names']) and number(bon['names'][i]) is not None]
        tied = set()
        while more:
            i = more.pop()
            if i in tied:
                continue
            tied.add(i)
            more += below.get(i, []) + [by_number[m] for m in links.get(number(bon['names'][i]), ()) if m in by_number]
            j = bon['parent'][i]
            if 0 <= j < len(bon['names']) and number(bon['names'][j]) is not None:
                more.append(j)
        used = set(used) | tied
    for i in used:
        while 0 <= i < len(bon['names']) and i not in keep:
            keep.add(i)
            i = bon['parent'][i]
    # every extra bone at the body's index: the piece holds all the body's bones up to the last one it needs
    last = max((i for i in keep if number(bon['names'][i]) is not None), default=-1)
    keep |= set(range(last + 1))
    return sorted(keep)


def piece_springs(mop, bon, piece_bon, under=()):
    """The spring file of one of the fighter's own outfit pieces (a part's `pi`), made from the body's (`mop`, its
    skeleton `bon`, parsed): the body's entries for the extra bones the piece's skeleton `piece_bon` lists, the
    capsules they touch (their bone numbers made the piece skeleton's, found by name) and their links to bones the
    piece holds. -> the file, or None when no listed bone has an entry.

    A part's extra bones are its own: the body's springs move the body's bones of the same numbers, not the part's
    (a part listing a bone without an entry in its own spring file holds it still where its joint carries it: the
    coat tails of Noctis's jacket hung stiff and stretched once the jacket was a part). So a piece carries the
    entries the body's file had for its bones, and moves as it did in the body. under: the garments that can be worn
    under it (coat.over)."""
    from . import cloth, coat
    entries, capsules, pairs, links, rest = cloth.parse(mop)
    block = coat.of(mop)            # (what the port moves its coats by)
    length = len(block)
    block = coat.over(block, bon['names'], under)
    rest = coat.renumbered(block, bon['names'], piece_bon['names']) + rest[length:]
    keep = set(piece_bon['opt'])
    where = {n.split(':')[-1]: i for i, n in enumerate(piece_bon['names'])}
    found = {}                      # capsule number in the body's file -> in the piece's
    kept_capsules = []
    for i, c in enumerate(capsules):
        b, = struct.unpack_from('>I', c, 4)
        j = where.get(bon['names'][b].split(':')[-1]) if b < len(bon['names']) else None
        if j is None:
            continue
        found[i] = len(kept_capsules)
        c = bytearray(c)
        struct.pack_into('>I', c, 4, j)
        kept_capsules.append(bytes(c))
    out, out_pairs, out_links = [], [], []
    p = q = 0
    for e in entries:
        number, = struct.unpack_from('>I', e)
        npairs, nlinks = struct.unpack_from('>II', e, 0x34)
        mine = [pairs[cloth.MOP_PAIR * k:cloth.MOP_PAIR * (k + 1)] for k in range(p, p + npairs)]
        tied = [links[cloth.MOP_LINK * k:cloth.MOP_LINK * (k + 1)] for k in range(q, q + nlinks)]
        p, q = p + npairs, q + nlinks
        if number not in keep:
            continue
        mine = [struct.pack('>II', number, found[struct.unpack_from('>I', x, 4)[0]]) + x[8:] for x in mine
                if struct.unpack_from('>I', x, 4)[0] in found]
        tied = [x for x in tied if struct.unpack_from('>I', x, 4)[0] in keep]
        e = bytearray(e)
        struct.pack_into('>II', e, 0x34, len(mine), len(tied))
        out.append(bytes(e))
        out_pairs += mine
        out_links += tied
    if not out:
        return None
    at = cloth.MOP_ENTRIES + cloth.MOP_ENTRY * len(entries)          # (the capsule count's 12 bytes after it)
    return (mop[:cloth.MOP_COUNT] + struct.pack('>I', len(out)) + mop[cloth.MOP_COUNT + 4:cloth.MOP_ENTRIES]
            + b''.join(out) + struct.pack('>I', len(kept_capsules)) + mop[at + 4:at + 16] + b''.join(kept_capsules)
            + b''.join(out_pairs) + b''.join(out_links) + rest)


def is_cut(name):
    return name.endswith('_O_OBJ') and name.startswith(CUT_PREFIXES) and name != FACE_MESH


def source_of(d):
    """The code of the fighter of the game whose wardrobe definition `d` is fitted with, or None for none.
    A definition's `WARDROBE`: False = no garments (CUSTOMIZE mode offers what is not clothing: for_pack); left out (or
    True) = its donor's (`DONOR`: the Instances its own outfit is worn as and its default items are the donor's, so
    the donor's shop rows mean the same items in its database), whichever game the fighter comes from. None too for
    a Tekken 8 fighter imported on its stand-in (importer.with_stand_in: another fighter's skeleton, moves and item
    database until its own moveset can be had; the pack is made again then)."""
    choice = getattr(d, 'WARDROBE', True)
    if choice is False or choice is None or getattr(d, 'WITHOUT_OWN_MOVESET', False):
        return None
    return d.DONOR


def _below(bon, root=None):
    """Per bone (and one more, False: a number past the skeleton), whether it is joint `root` (default: LOWER_ROOT,
    the lower body's) or hangs from it."""
    root = root or LOWER_ROOT
    names = [n.split(':')[-1] for n in bon['names']]
    below = np.zeros(len(names) + 1, bool)
    for i, name in enumerate(names):
        j = i
        while j >= 0 and names[j] != root:
            j = bon['parent'][j]
        below[i] = j >= 0
    return below


def lower_share(mesh, bon, root=None):
    """The share of a mesh's skin weights that are on the lower body's joints (LOWER_ROOT, or `root`, and what hangs
    from it)."""
    below = _below(bon, root)
    lower = total = 0.0
    for poly in mesh['polys']:
        v = poly['verts']
        if 'bones' not in v.dtype.names:
            continue
        w = v['w'].astype(np.float64)
        lower += float((w * below[np.minimum(v['bones'].astype(np.int64), len(below) - 1)]).sum())
        total += float(w.sum())
    return lower / total if total else 0.0


def _islands(points, tris):
    """Which island each vertex of a polygon belongs to (a number per vertex): vertices are of one island when
    triangles join them, vertices at one point (PIECE_WELD) counting as one."""
    _, point = np.unique(np.round(points, PIECE_WELD), axis=0, return_inverse=True)
    point = point.reshape(-1)
    root = np.arange(int(point.max()) + 1 if len(point) else 0)

    def find(x):
        while root[x] != x:
            root[x] = root[root[x]]
            x = root[x]
        return x
    for a, b, c in point[tris].tolist():
        a, b, c = find(a), find(b), find(c)
        root[b] = a
        root[c] = a
    return np.array([find(x) for x in point.tolist()], np.int64)


def _waistline(points, bon):
    """Where the lower body's cloth ends, from its vertices `points` (bind pose) and the body's skeleton: a function
    of positions -> whether each lies above it. The height the cloth reaches is taken per direction round the
    upright through the hips' joint (WAIST_SECTORS: a waistband dips in front), a direction without cloth taking
    its nearest neighbours'."""
    names = [n.split(':')[-1] for n in bon['names']]
    centre = bonefile.world_matrices(bon)[names.index(LOWER_ROOT), :3, 3]

    def sector(p):
        angle = np.arctan2(p[:, 2] - centre[2], p[:, 0] - centre[0])
        return np.floor((angle + np.pi) / (2 * np.pi) * WAIST_SECTORS).astype(np.int64) % WAIST_SECTORS
    tops = np.full(WAIST_SECTORS, -np.inf)
    np.maximum.at(tops, sector(points), points[:, 1])
    have = np.flatnonzero(np.isfinite(tops))
    for i in np.flatnonzero(~np.isfinite(tops)):
        away = np.minimum((have - i) % WAIST_SECTORS, (i - have) % WAIST_SECTORS)
        tops[i] = tops[have[away == away.min()]].max()
    return lambda p: p[:, 1] > tops[sector(p)]


def _material(poly):
    """What tells a polygon's material from the body's others: its flags and the textures it draws."""
    return tuple((mat['flags'],) + tuple(t['id'] for t in mat['textures']) for mat in poly['materials'])


def split_like(mesh, upper, lower):
    """split_piece for the improved model of a piece whose plain one is parted in (upper, lower) already: every island
    goes where the plain model's cloth nearest to it went, and bare skin triangle by triangle. (By split_piece's own
    rules it would not always: an island's half is told by the mean of its vertices, and there are more of them, lying
    elsewhere. Reina's jacket, hanging over her hips, changed halves.) -> (upper mesh, lower mesh)."""
    known = {_material(p) for half in (upper, lower) for p in half['polys']}
    alike = known == {_material(p) for p in mesh['polys']}      # (else its textures are numbered otherwise)
    plans = []
    for poly in mesh['polys']:
        tris = np.array(nudfile.strip_to_tris(poly['indices']), np.int64).reshape(-1, 3)
        plans.append((tris, _lower_like(poly, tris, upper, lower, _material(poly) if alike else None)))
    return _halves(mesh, plans)


def _lower_like(poly, tris, upper, lower, material):
    """split_like: which triangles of a polygon are the lower half's, by the plain halves' polygons of this material
    (None: of any)."""
    points = [[p['verts']['pos'] for p in half['polys'] if material in (None, _material(p))] for half in (upper, lower)]
    if not all(points):
        return np.full(len(tris), bool(points[1]))
    points = [np.concatenate(p).astype(np.float32) for p in points]
    pos = poly['verts']['pos'].astype(np.float32)
    middle = pos[tris].mean(1)
    gap = [_gap(middle, p) for p in points]
    low = gap[1] < gap[0]
    if poly['materials'] and poly['materials'][0]['flags'] == SKIN_FLAGS:
        return low
    island = _islands(pos.astype(np.float64), tris)[tris[:, 0]]
    a, b, c = (pos[tris[:, i]] for i in range(3))
    area = np.linalg.norm(np.cross(b - a, c - a), axis=1)
    _, island = np.unique(island, return_inverse=True)
    whole, below = np.bincount(island, area), np.bincount(island, area * low)
    return (below > whole / 2)[island]


def _gap(points, others, chunk=256):
    """How far each of points (n, 3) is from the nearest of others (m, 3)."""
    return np.concatenate([np.sqrt(((points[i:i + chunk, None] - others[None]) ** 2).sum(-1).min(1))
                           for i in range(0, len(points), chunk)] or [np.zeros(0)])


def split_piece(mesh, bon):
    """A piece of the fighter's own outfit that covers both halves of the body (a Tekken 8 costume is one mesh:
    jacket, trousers, boots and the skin they leave bare), as an upper and a lower piece: (upper mesh, lower mesh),
    each None when nothing of the piece is that half's; `bon`: the body's skeleton.

    Nothing is cut that is one thing. Each polygon (one material) falls into islands (_islands: a jacket, a boot,
    a buckle, an arm's skin); an island is the lower body's when half of its weights are on the lower body's joints
    (lower_share), else the upper body's: a coat goes with the chest that holds it, tails and all, a belt with the
    hips. Only bare skin that runs through the waist (an island of the skin material with between 1 - PIECE_SIDE and
    PIECE_SIDE of its weights below) is parted, triangle by triangle, where its weights pass from the trunk to the
    hips: a bare midriff is the top's above and the trousers' below, as the game's own outfits carry it.
    Where the piece has cloth of the lower body, the skin of the hips is the lower piece's only up to where that
    cloth ends (_waistline): the hips' weights reach the navel, and a bare belly left with the trousers shows
    through the hem of any other top worn over them. What is above the waistband is the top's.
    A cloth nearly all of which (all but PIECE_SCRAP of its surface) is one half's is whole that half's: each half's
    file holds the textures it draws, and a jacket's, the largest a fighter has, were loaded twice for a scrap at the
    hips (Reina's: 60 cm2 of 17,000; Victor's 8 of 22,000).
    A polygon drawn over another's triangles (PIECE_COVER of its vertices lie on the other's: a 2P colour layer
    over its cloth) goes, triangle by triangle, where what it is drawn over went."""
    from . import strips
    below = _below(bon)
    found = []                      # per polygon: (triangles, each vertex's share below, its island, whether skin)
    for poly in mesh['polys']:
        v = poly['verts']
        tris = np.array(nudfile.strip_to_tris(poly['indices']), np.int64).reshape(-1, 3)
        if 'bones' in v.dtype.names:
            share = (_weights(v) * below[np.minimum(v['bones'].astype(np.int64), len(below) - 1)]).sum(1)
        else:
            share = np.zeros(len(v))
        island = _islands(v['pos'].astype(np.float64), tris)
        skin = bool(poly['materials']) and poly['materials'][0]['flags'] == SKIN_FLAGS
        found.append((tris, share, island, skin))
    # the lower body's cloth first: where it ends is where the bare skin above it is the top's
    cloth = [poly['verts']['pos'][island == i].astype(np.float64)
             for poly, (_, share, island, skin) in zip(mesh['polys'], found) if not skin
             for i in np.unique(island) if float(share[island == i].mean()) >= 0.5]
    waist = _waistline(np.concatenate(cloth), bon) if cloth else None
    plans = []                      # per polygon: (triangles, which are the lower body's, each point's half)
    for poly, (tris, share, island, skin) in zip(mesh['polys'], found):
        v = poly['verts']
        pos = v['pos'].astype(np.float64)
        low, parted = np.zeros(len(v), bool), np.zeros(len(v), bool)
        for i in np.unique(island):
            pick = island == i
            mean = float(share[pick].mean())
            if skin and 1 - PIECE_SIDE < mean < PIECE_SIDE:
                low[pick], parted[pick] = share[pick] >= 0.5, True
            else:
                low[pick] = mean >= 0.5
            if skin and waist is not None and mean > 1 - PIECE_SIDE:
                low[pick], parted[pick] = low[pick] & ~waist(pos[pick]), True
        lower = low[tris[:, 0]] if len(tris) else np.zeros(0, bool)
        if len(tris):
            mine = share[tris].mean(1) >= 0.5
            if waist is not None:           # (a triangle is the half its three corners agree on, or its middle's)
                mine = np.where(low[tris].all(1), True, np.where(~low[tris].any(1), False,
                                                                 mine & ~waist(pos[tris].mean(1))))
            lower = np.where(parted[tris[:, 0]], mine, lower)
        where = {}
        for key, side in zip(map(tuple, np.round(pos, PIECE_WELD).tolist()), low.tolist()):
            where.setdefault(key, side)
        plans.append([tris, lower, where])
    cloths = {}                     # a cloth's first texture -> [its surface in the upper half, in the lower]
    names = []
    for poly, (tris, lower, _), (_, _, _, skin) in zip(mesh['polys'], plans, found):
        a, b, c = (poly['verts']['pos'][tris[:, i]].astype(np.float64) for i in range(3))
        area = np.linalg.norm(np.cross(b - a, c - a), axis=1)
        textures = poly['materials'][0]['textures'] if poly['materials'] else ()
        name = textures[0]['id'] if textures and not skin else None
        names.append(name)
        if name is not None:
            of = cloths.setdefault(name, [0.0, 0.0])
            of[0], of[1] = of[0] + float(area[~lower].sum()), of[1] + float(area[lower].sum())
    for plan, name in zip(plans, names):
        up, down = cloths.get(name, (0.0, 0.0))
        if name is not None and 0.0 < min(up, down) < PIECE_SCRAP * (up + down):
            plan[1] = np.full(len(plan[0]), down > up)
            plan[2] = dict.fromkeys(plan[2], down > up)
    # what is drawn over another polygon goes with it
    def lying(a, b):
        return sum(1 for key in plans[a][2] if key in plans[b][2]) / max(len(plans[a][2]), 1)
    under = {}
    for a in range(len(plans)):
        best = None
        for b in range(len(plans)):
            if a == b or not plans[a][2] or lying(a, b) < PIECE_COVER or (b > a and lying(b, a) >= PIECE_COVER):
                continue
            if best is None or len(plans[b][2]) > len(plans[best][2]):
                best = b
        if best is not None:
            under[a] = best
    for a, b in under.items():
        if b in under:              # (drawn over a polygon that is itself drawn over one: left to its own islands)
            continue
        tris, lower, where = plans[a]
        if not len(tris):
            continue
        keys = list(map(tuple, np.round(mesh['polys'][a]['verts']['pos'].astype(np.float64), PIECE_WELD).tolist()))
        mine = np.array([plans[b][2].get(key, where[key]) for key in keys], bool)
        plans[a][1] = mine[tris].sum(1) >= 2
    return _halves(mesh, [(tris, lower) for tris, lower, _ in plans])


def _halves(mesh, plans):
    """A mesh as two, (upper, lower), each None when it would be empty: plans gives each of its polygons' triangles and
    which of them are the lower half's."""
    from . import strips
    out = []
    for half in (False, True):
        polys = []
        for poly, (tris, lower) in zip(mesh['polys'], plans):
            mine = tris[lower == half]
            if not len(mine):
                continue
            used = np.unique(mine)
            table = np.zeros(len(poly['verts']), np.int64)
            table[used] = np.arange(len(used))
            mine = table[mine]
            strip = strips.stripify(mine)
            if not strips.check(mine, strip) or len(strip) >= 0x10000:
                raise ValueError('could not make triangle strips for a half of %s' % mesh['name'])
            part = {k: x for k, x in poly.items() if k != '_offs'}
            part['verts'], part['indices'] = poly['verts'][used].copy(), np.array(strip, '>u2')
            part['materials'] = copy.deepcopy(poly['materials'])
            polys.append(part)
        if polys:
            sphere = nudfile.bounding_sphere(np.concatenate([p['verts']['pos'] for p in polys]))
            out.append(dict(mesh, polys=polys, sphere=sphere, center=sphere[:3]))
        else:
            out.append(None)
    return tuple(out)


def own_pieces(body, code, bon=None, split=False):
    """{EquipPos: [meshes]} of the fighter's own outfit in its body model (model.py's part names), or {} unless it
    has both an upper and a lower piece (a one-piece body cannot give way to one garment). A piece named as an
    upper or a lower body is one; a full-body piece or one worn with it (Noctis's jacket and the trousers it
    comes with) is the half that holds PIECE_SIDE of its weights (`bon`: the body's skeleton); one that covers
    both is neither and the body stays whole, unless `split`: then it is made two pieces (split_piece: new meshes,
    not the body's)."""
    out = {}
    for mesh in body['meshes']:
        for tag, pos in OWN_PIECES:
            if mesh['name'].startswith(code + tag):
                out.setdefault(pos, []).append(mesh)
        if bon is not None and mesh['name'].startswith(tuple(code + tag for tag in OWN_OTHERS)):
            share = lower_share(mesh, bon)
            if PIECE_SIDE <= share:
                out.setdefault(LOWER, []).append(mesh)
            elif share <= 1 - PIECE_SIDE:
                out.setdefault(UPPER, []).append(mesh)
            elif split:
                for pos, half in zip((UPPER, LOWER), split_piece(mesh, bon)):
                    if half is not None:
                        out.setdefault(pos, []).append(half)
            else:
                return {}
    return out if len(out) == len(OWN_PIECES) else {}


def pieces_like(meshes, pieces):
    """own_pieces of an improved body (its `meshes`), each of its outfit's meshes in the half the plain model's of that
    name is in (`pieces`: the plain body's own_pieces), or parted as that one was (split_like); {} when one of the
    halves would be empty."""
    homes = {}
    for pos, of in pieces.items():
        for m in of:
            homes.setdefault(m['name'], {})[pos] = m
    out = {}
    for mesh in meshes:
        home = homes.get(mesh['name'], {})
        halves = split_like(mesh, home[UPPER], home[LOWER]) if len(home) == 2 else [mesh]
        for pos, half in zip((UPPER, LOWER) if len(home) == 2 else home, halves):
            if half is not None:
                out.setdefault(pos, []).append(half)
    return out if len(out) == len(OWN_PIECES) else {}


def outfit_meshes(body, code, bon=None):
    """The meshes of the body model that are the fighter's own outfit pieces (what own_pieces takes out of it)."""
    tags = tuple(code + tag for tag, _ in OWN_PIECES) + (tuple(code + tag for tag in OWN_OTHERS) if bon is not None
                                                          else ())
    return [m for m in body['meshes'] if m['name'].startswith(tags)]


def parted(body, pieces, own_nut, cuts, textures, bon, code, own_first, links=None):
    """A body (parsed model and textures, changed) with its own outfit (own_pieces) taken out and made parts of member
    numbers own_first.., the bare body's `cuts` and their `textures` put in. -> ({'.nud', '.nut', 'parts/model/<n>.nud',
    'parts/texture/<n>.nut': bytes}, [each piece's skeleton: piece_skeleton])."""
    out, skeletons = {}, []
    moved = outfit_meshes(body, code, bon)       # (as they are in the body: a piece made two is new meshes)
    body['meshes'] = [m for m in body['meshes'] if not any(m is x for x in moved)] + cuts
    body['bone_first'] = body['bone_last'] = None
    out['.nud'] = nudfile.write(body)
    kept = texture_ids(body)
    gone = set()
    for number, (_, pos) in enumerate(OWN_PIECES, own_first):
        meshes = pieces[pos]
        skeletons.append(piece_skeleton(bon, meshes, links))
        points = np.concatenate([p['verts']['pos'] for m in meshes for p in m['polys']])
        piece = dict(version=body.get('version', 0x0201), meshes=meshes, sphere=nudfile.bounding_sphere(points),
                     bone_first=None, bone_last=None)
        out['parts/model/%d.nud' % number] = nudfile.write(piece)
        # its textures: a part finds its textures in its own texture file, so every one it draws is in it (a
        # part model without a texture member never finishes loading); those nothing left in the body draws leave
        # the body's file
        drawn = texture_ids(piece)
        mine = [t for t in own_nut['textures'] if t['gidx'] in drawn]
        gone |= drawn - kept
        if not mine:
            mine = sorted(own_nut['textures'], key=lambda t: sum(len(m) for m in t['mips']))[:1]
        out['parts/texture/%d.nut' % number] = nutfile.write(mine)
    own_nut['textures'] = [t for t in own_nut['textures'] if t['gidx'] not in gone] + textures
    out['.nut'] = nutfile.write(own_nut)
    return out, skeletons


def splits(d):
    """Whether definition d's one-piece body is made an upper and a lower piece (split_piece): a Tekken 8 fighter's
    (its costume comes as one mesh). A Tekken 7 fighter's preset outfit in one piece stays whole, as it was.
    The same fighters' girth is measured by whole rings (girth_of): their bodies are the ones whose limbs lie off
    their joints' axes (a bind pose turned from Tekken 8's A-pose, on a mesh the importer thinned out)."""
    from ..characters import game_of
    return game_of(d) == 'tekken8'


def for_pack(archives, d, contents, outfit_codes=(), log=print):
    """The wardrobe of a fighter's whole pack: its body and each preset outfit's body (a complete body of its own
    under another code, sharing the fighter's part packs: its own pieces get the next member numbers).
    d: the definition (CODE, SEX); contents: the pack's files {suffix or name: bytes}, those of the bodies' improved
    models (improved.py) among them: they are parted as the plain ones. -> files to add / replace."""
    if getattr(d, 'WITHOUT_OWN_MOVESET', False):
        return {}
    source_code = source_of(d)
    out = _dressed(archives, d, source_code, contents, outfit_codes, log) if source_code is not None else {}
    things, files = own_things(archives, d.DONOR)
    if things:
        out.update(files)
        source_db = bxml.parse(archives.read_name(d.DONOR + '.xml'))
        for name in ('.xml',) + tuple(c + '.xml' for c in outfit_codes):
            out[name] = itemdb.with_wardrobe(out.get(name, contents[name]), source_db, things, {})
    hair_colour = None
    if source_code is not None:
        worn, hair_colour = _headwear(archives, d, source_code, contents, out, outfit_codes, log)
        out.update(worn)
    # what CUSTOMIZE mode offers: the rows the body it shows can wear (the port shows the first preset outfit's
    # body when there are presets, as a saved slot is worn on it in a fight). A fighter without the donor's garments
    # has the donor's rows that are not clothes: its item database keeps them as every fighter's does
    first = (outfit_codes[0] + '.xml') if outfit_codes else '.xml'
    shop = shop_list(archives, d.DONOR, out.get(first, contents[first]))
    if shop is None:
        log('wardrobe: no shop list (CUSTOMIZE mode stays closed for this fighter)')
    else:
        out[SHOP_FILE] = headwear.recoloured(shop, out[first], hair_colour) if hair_colour else shop
    return out


def _headwear(archives, d, source_code, contents, out, outfit_codes, log):
    """for_pack's hats, masks and hairstyles, on this head (headwear.py), garments or not; bodies of one head share
    them. out: what for_pack made so far. -> ({file name: bytes}, the shop colour nearest to the own hair or None)."""
    base = min(t['gidx'] for t in nutfile.read(contents['.nut'])['textures']) & ~0xFFF
    worn, earlier, hair_colour = {}, {}, None
    for k, code in enumerate(('',) + tuple(outfit_codes)):
        files = {s: out.get(code + s, contents.get(code + s)) for s in ('.nud', '.nut', '.bon', '.xml', '.mop')}
        head = headwear.build(archives, d.CODE, source_code, {s: b for s, b in files.items() if b is not None},
                              own_first=headwear.PRESSED_FIRST + headwear.PRESSED_STEP * k, log=log if not k else
                              lambda s: None, earlier=earlier, scalp_id=base + headwear.SCALP_ID)
        colour = head.pop('hair_colour', None)
        hair_colour = colour if hair_colour is None else hair_colour
        for name, data in head.items():
            worn[code + name if name.startswith('.') else name] = data
    return worn, hair_colour


def _dressed(archives, d, source_code, contents, outfit_codes, log):
    """for_pack's garments: the files of the bodies made to give way to them and of the garments, or {} for a fighter
    they cannot be fitted to."""
    girth = pack_girth(archives, d.CODE, source_code, [(contents[c + '.nud'], contents[c + '.bon'])
                                                       for c in ('',) + tuple(outfit_codes)], rings=splits(d))

    # (the garments are shared by all its bodies: their own bones' numbers must be free in every one)
    numbered = {n for c in ('',) + tuple(outfit_codes) for n in bonefile.read(contents[c + '.bon'])['opt']}

    def improved(code):
        return tuple(contents.get('%s%s%s' % (IMPROVED, code, end)) for end in ('.nud', '.nut'))
    out = build(archives, d.CODE, source_code, {s: contents[s] for s in ('.nud', '.nut', '.bon', '.xml', '.mop')
                                                if s in contents}, log=log,
                girth=girth, split=splits(d), improved=improved(d.CODE), numbered=numbered,
                over={s: contents[outfit_codes[0] + s] for s in ('.nud', '.bon')} if outfit_codes else None)
    if not out:
        return {}
    base = min(t['gidx'] for t in nutfile.read(contents['.nut'])['textures']) & ~0xFFF
    for k, code in enumerate(outfit_codes):
        files = {s: contents[code + s] for s in ('.nud', '.nut', '.bon', '.xml', '.mop') if code + s in contents}
        # (the garments' own skin names the copied skin textures by id: every body holds them under the first's)
        more = build(archives, d.CODE, source_code, files, own_first=OWN_FIRST + OWN_STEP * (k + 1),
                     log=lambda s: None, texture_base=base, girth=girth, split=splits(d), improved=improved(code),
                     numbered=numbered)
        if not more:
            log('wardrobe: preset %s keeps its body whole (no outfits on it)' % code)
            continue
        for name, data in more.items():           # (the garments are the ones fitted to the fighter's first body)
            if name.startswith(('.', IMPROVED + '.')):
                out[name.replace('.', code + '.', 1)] = data
            else:
                out.setdefault(name, data)
    for end in ('.nud', '.nut'):
        if IMPROVED + end in out:
            out[IMPROVED + d.CODE + end] = out.pop(IMPROVED + end)
    return out


def build(archives, code, source_code, files, own_first=OWN_FIRST, labels=None, log=print, texture_base=None,
          girth=None, split=False, improved=(None, None), numbered=(), over=None):
    """Fits the source fighter's outfits to the added fighter.

    files: the body's {'.nud', '.nut', '.bon', '.xml'} and its '.mop' when it has one (bytes, as the importer made
    them: its own pieces carry the springs it had for their bones, piece_springs);
    texture_base: the copied skin textures are numbered from texture_base + FIRST_TEXTURE (default: the id range
    the body's own textures are in);
    own_first: the first own-pack member number for its own outfit pieces;
    labels: the shop rows to fit (default: outfit_rows of the source);
    girth: how much thicker than the source the fighter is (girth_of; default: measured on this body alone);
    split: a piece of its own outfit that covers both halves of the body is made two (own_pieces);
    improved: the (model, textures) of its improved body (improved.py), or (None, None);
    numbered: numbers of extra bones its other bodies (preset outfits) have, which wear the same garments;
    over: the {'.nud', '.bon'} of the body the garments are worn on in a fight when it is not this one (the first
    preset outfit's), whose upper piece they must go in under (Beneath).
    -> {file name: bytes} to add to the pack's files (the four changed, and `parts/...`; the improved ones under
    improved/), or {} when it cannot be done for this fighter (said through log)."""
    labels = outfit_rows(archives, source_code) if labels is None else labels
    body = nudfile.read(files['.nud'])
    target_bon = bonefile.read(files['.bon'])
    for key in (source_code + '.nud', source_code + '.nut', source_code + '.bon', source_code + '.xml'):
        if not archives.has(key_of(key)):
            log('wardrobe: no outfits: the game has no %s' % key)
            return {}
    source = nudfile.read(archives.read_name(source_code + '.nud'))
    source_nut = nutfile.read(archives.read_name(source_code + '.nut'))
    source_bon = bonefile.read(archives.read_name(source_code + '.bon'))
    source_db = bxml.parse(archives.read_name(source_code + '.xml'))
    shifts = joint_shifts(source_bon, target_bon)
    if np.abs(shifts).max() > HUMAN_REACH:
        log('wardrobe: no outfits: not %s\'s size (a joint %.0f mm from its place on %s)'
            % (source_code, np.abs(shifts).max(), source_code))
        return {}
    pieces = own_pieces(body, code, target_bon, split)
    links = spring_links(files['.mop']) if files.get('.mop') else None
    face = next((m for m in body['meshes'] if m['name'] == code + '_fac'), None)
    if not pieces or face is None:
        log('wardrobe: no outfits: the body is not an upper piece, a lower piece and a face')
        return {}
    # the extra bones its pieces list (piece_skeleton): with the body's own, they must stay within WORN_EXTRA
    body_extra = len(target_bon['opt'])
    own_extra = {pos: extra_bones(target_bon, pieces[pos], links) for _, pos in OWN_PIECES}
    if body_extra + sum(own_extra.values()) > WORN_EXTRA:
        log('wardrobe: no outfits: the body and its own pieces would list %d extra bones (%d + %d + %d; at most '
            '%d)' % (body_extra + sum(own_extra.values()), body_extra, own_extra[UPPER],
                                        own_extra[LOWER], WORN_EXTRA))
        return {}
    source_face = next((m for m in source['meshes'] if m['name'] == FACE_MESH), None)
    if source_face is None:
        log('wardrobe: no outfits: %s has no face mesh' % source_code)
        return {}
    rows = shop_rows(archives, labels)
    by_index = {int(_attrs(i)['index']): i for i in source_db[0]['children']}
    model_pack, texture_pack, bone_pack, own_bone_pack, spring_pack = source_packs(archives, source_db[0], source_bon)
    if model_pack is None:
        log('wardrobe: no outfits: %s\'s part models were not found in the game' % source_code)
        return {}
    motions = motion_pack(archives, source_code, source_db[0], own_bone_pack)
    missing = [kind for kinds, pack in ((('ti', 'ni'), texture_pack), (('bi', 'ei'), own_bone_pack),
                                        (('bci',), bone_pack), (('gi',), motions)) for kind in kinds if pack is None]
    # a garment's own bones are numbered (springs name them by number): where the fighter's body already uses the
    # numbers for bones of its own (hair, cloth), the garment's get others (renumbering)
    base_numbers = set(source_bon['opt'])
    taken = (set(target_bon['opt']) | set(numbered)) - base_numbers

    def bones_of(group):            # the extra bones a part model's skeleton lists
        a = _attrs(group)
        pack, index = (own_bone_pack, a.get('bi')) if 'bi' in a else (bone_pack, a.get('bci'))
        if 'mi' not in a or pack is None or index is None:
            return []
        return bonefile.read(archives.read(member_key(pack, int(index))))['opt']

    def listed(inst):               # ... all its parts' together
        return sum(len(bones_of(g)) for g in itemdb.groups(inst))

    def clashes(insts):
        return [numbers for i in insts for numbers in map(bones_of, itemdb.groups(i)) if set(numbers) & taken]
    wanted = []                     # the Instances the rows name, each once, in row order
    clashing = []                   # the extra bones of those with the body's numbers
    for label in labels:
        row = rows.get(label)
        if row is None:
            log('wardrobe: the shop list has no %s' % label)
            continue
        insts = [by_index.get(index) for _, index, _ in row['items']]
        if any(i is None or not fits(i) or any(name in missing for g in itemdb.groups(i) for name, _ in g['attrs'])
               for i in insts):
            if not all(i is not None and _attrs([c for c in i['children'] if c['tag'] == 'Data'][0]).get('EquipType')
                       == itemdb.DEFAULT_COSTUME for i in insts):
                log('wardrobe: %s left out (an item this cannot fit)' % label)
            rows.pop(label)
            continue
        worn = body_extra + worn_extra({slot for slot, _, _ in row['items']}, sum(listed(i) for i in insts),
                                        own_extra)
        if worn > WORN_EXTRA:
            log('wardrobe: %s left out (worn on %s\'s body it lists %d extra bones; at most %d)'
                % (label, code, worn, WORN_EXTRA))
            rows.pop(label)
            continue
        if renumbering(clashing + clashes(insts), taken, base_numbers) is None:
            log('wardrobe: %s left out (%s\'s body has its bones\' numbers, and no others are left)'
                % (label, code))
            rows.pop(label)
            continue
        clashing += clashes(insts)
        wanted += [i for i in insts if i not in wanted]
    numbers = renumbering(clashing, taken, base_numbers)

    def skeleton_of(group):         # a part model's skeleton (what its vertices' bone numbers mean), or None
        a = _attrs(group)
        if 'bi' not in a and ('bci' not in a or bone_pack is None):
            return None
        bon = bonefile.read(archives.read(member_key(own_bone_pack, int(a['bi'])) if 'bi' in a else
                                          member_key(bone_pack, int(a['bci']))))
        return renumbered_skeleton(bon, numbers) if set(bon['opt']) & taken else bon

    neck = Neck(source_face, face, shifts, [m for m in source['meshes'] if m['name'].startswith(NECK_CUTS)])
    if girth is None:
        girth = girth_of(skin_patches([m for m in source['meshes'] if is_cut(m['name'])], source_bon),
                         own_skin(body, code, target_bon))
    thick = Girth(source_bon, girth)
    # skin: the textures the cuts draw, and the garments' own skin, copied with the fighter's tone
    base_ids = {t['gidx'] for t in source_nut['textures']}
    cuts = [m for m in source['meshes'] if is_cut(m['name'])]
    garments = {}                   # member number -> model
    garment_bones = {}
    for inst in wanted:
        for g in itemdb.groups(inst):
            a = _attrs(g)
            if 'mi' in a and not held(g):
                garments[int(a['mi'])] = nudfile.read(archives.read(member_key(model_pack, int(a['mi']))))
                bon = skeleton_of(g)
                if bon is not None:
                    garment_bones[int(a['mi'])] = bon
    used = set()
    colour_ids = set()
    for model in [dict(meshes=cuts)] + list(garments.values()):
        used |= texture_ids(model) & base_ids
        colour_ids |= {mat['textures'][0]['id'] for m in model['meshes'] for p in m['polys'] for mat in p['materials']
                       if mat['flags'] == SKIN_FLAGS and mat['textures']}
    own_nut = nutfile.read(files['.nut'])
    images = {}
    own_meshes = [m for ms in pieces.values() for m in ms]
    sampled = skin_polygon(face, own_meshes)
    for nut, polys in ((source_nut, source_face['polys']), (own_nut, [sampled] if sampled is not None else [])):
        ids = {p['materials'][0]['textures'][0]['id'] for p in polys if p['materials'] and p['materials'][0]['textures']}
        for t in nut['textures']:
            if t['gidx'] in ids and t['fmt'] in (0, 1, 2):
                images[t['gidx']] = nutfile.decode(t)
    gain = skin_gain(source_face, face, images, own_meshes)
    if texture_base is None:
        texture_base = min(t['gidx'] for t in own_nut['textures']) & ~0xFFF
    textures, ids = skin_textures(source_nut, used, colour_ids, gain, texture_base + FIRST_TEXTURE)
    log('wardrobe: %s\'s bare body and %d outfits fitted (joints moved up to %.0f mm, neck ring %.0f mm); skin gain '
        '%.2f %.2f %.2f; %d skin textures, %.1f MB' % (source_code, len(rows), np.abs(shifts).max(), neck.worst,
                                                     gain[0], gain[1], gain[2], len(textures),
                                                     sum(len(m) for t in textures for m in t['mips']) / 2 ** 20))
    log('wardrobe: girth against %s: arms %.2f, legs %.2f, trunk %.2f' % (source_code, girth['arm'], girth['leg'],
                                                                         girth['trunk']))

    out = {}
    # the body: the fighter's own pieces leave it, the cuts join it
    cut_model = renumber(shine(fit(dict(meshes=copy.deepcopy(cuts), sphere=source['sphere']), shifts, neck, thick.of()),
                               ids, gain), ids)
    # a body made two pieces at a bare waist: the source's body and garments take that waist's shape (either
    # piece is worn with garments fitted to the source's hips)
    waist = None
    if split:
        waist = Waist(target_bon, waist_points(own_meshes, target_bon, skin=True),
                      waist_points(cut_model['meshes'], source_bon))
        if waist.found:
            log('wardrobe: %s\'s bare waist followed (up to %.0f mm from %s\'s)' % (code, np.abs(waist.grid).max(),
                                                                                  source_code))
            waist.fit(cut_model, source_bon)
        else:
            waist = None
    own = pieces
    if over is not None:
        over_bon = bonefile.read(over['.bon'])
        own = own_pieces(nudfile.read(over['.nud']), code, over_bon, split) or pieces
    dressed, skeletons = parted(body, pieces, own_nut, cut_model['meshes'], textures, target_bon, code, own_first,
                                links)
    out.update(dressed)
    if improved[0] is not None:     # (its improved model the same way)
        better = nudfile.read(improved[0])
        halves = pieces_like(better['meshes'], pieces)
        # (a half is drawn by the plain one's skeleton, which holds the body's first bones: piece_bones)
        if halves and all(len(piece_bones(target_bon, halves[pos], links)) <= len(skeleton['names'])
                          for (_, pos), skeleton in zip(OWN_PIECES, skeletons)):
            dressed, _ = parted(better, halves, nutfile.read(improved[1]), cut_model['meshes'], textures, target_bon,
                                code, own_first, links)
        else:
            log('wardrobe: no improved model: its halves hang on bones the plain one\'s do not reach')
        out.update((IMPROVED + name, data) for name, data in dressed.items())
    groups = {}
    number = own_first
    for (_, pos), skeleton in zip(OWN_PIECES, skeletons):
        meshes = pieces[pos]
        out['parts/bone/%d.bon' % number] = bonefile.write(skeleton)
        # its springs: the body's entries for the bones it holds (a part's bones are its own: piece_springs)
        springs = piece_springs(files['.mop'], target_bon, skeleton) if files.get('.mop') else None
        groups[pos] = [('mi', str(number)), ('ti', str(number)), ('bi', str(number))]
        if springs is not None:
            out['parts/mop/%d.mop' % number] = springs
            groups[pos].append(('pi', str(number)))
        groups[pos].append(('Filename', '%s/%s.nud' % (code, meshes[0]['name'])))
        number += 1
    # the garments: fitted, under the source's member numbers; their own textures as they are
    wigs = {n for n, m in garments.items() if is_wig(m, garment_bones.get(n) or source_bon)}
    capped = set()                  # those of the costumes one of them belongs to
    for inst in wanted:
        parts = {int(_attrs(g)['mi']) for g in itemdb.groups(inst) if 'mi' in _attrs(g) and not held(g)}
        capped |= parts if parts & wigs else set()
    lowers = {int(_attrs(g)['mi']) for inst in wanted if any(
        _attrs(c).get('EquipPos') == LOWER for c in inst['children'] if c['tag'] == 'Data')
        for g in itemdb.groups(inst) if 'mi' in _attrs(g) and not held(g)}
    beneath = Beneath(target_bon, own[UPPER], own[LOWER])
    wig, under = None, []           # (under: the lower garments as coat.over takes them)
    for index, model in sorted(garments.items()):
        part = garment_bones.get(index)
        s = shifts if part is None else joint_shifts(source_bon, target_bon, part)
        if part is None and nudfile.used_bones(model)[1] >= len(shifts):
            s = np.concatenate([shifts, np.zeros((nudfile.used_bones(model)[1] + 1 - len(shifts), 3))])
        on_head = None
        if index in capped:         # (what of it is worn on the head: laid on the fighter's skull)
            wig = wig or Wig(source_face, face)
            below = _below(source_bon if part is None else part, HEAD_ROOT)

            def on_head(verts, moved, below=below):
                return wig.pull(verts, moved, below)
        model = fit(model, s, neck, thick.of(part), on_head)
        if waist is not None:
            waist.fit(model, source_bon if part is None else part)
        if index in lowers:
            beneath.fit(model)
            names = np.array([n.split(':')[-1] for n in (source_bon if part is None else part)['names']])
            for v in (p['verts'] for m in model['meshes'] for p in m['polys'] if 'bones' in p['verts'].dtype.names):
                bones = np.where(v['w'] > 0, v['bones'], 0).astype(np.int64)
                under.append((v['pos'].astype(np.float64), names[np.minimum(bones, len(names) - 1)],
                              v['w'].astype(np.float64)))
        out['parts/model/%d.nud' % index] = nudfile.write(renumber(shine(model, set(ids) | colour_ids, gain), ids))
    upper = 'parts/mop/%d.mop' % (own_first + [pos for _, pos in OWN_PIECES].index(UPPER))
    if upper in out:                # (its own coat lies on the shop's trousers too)
        skeleton = skeletons[[pos for _, pos in OWN_PIECES].index(UPPER)]
        out[upper] = piece_springs(files['.mop'], target_bon, skeleton, under)
    common_springs = None
    if numbers and any('pci' in _attrs(g) for i in wanted for g in itemdb.groups(i)):
        common_springs = common_spring_pack(archives, source_db[0], bone_pack)
    wanted = copy.deepcopy(wanted)          # (a Group whose common skeleton is changed names its own: below)
    for g in (g for inst in wanted for g in itemdb.groups(inst)):
        a = _attrs(g)
        if held(g):                         # (as it is: nothing of it is modelled on the body)
            out.update(held_files(archives, g, model_pack, texture_pack, own_bone_pack, motions))
            continue
        for name in ('ti', 'ni'):           # (`ni`: the textures all the colours of an item share)
            if name in a:
                out['parts/texture/%s.nut' % a[name]] = nutfile.write(garment_textures(
                    nutfile.read(archives.read(member_key(texture_pack, int(a[name])))), source_nut, textures, ids,
                    colour_ids, gain))
        bon = skeleton_of(g)
        moved = numbers if bon is not None and set(bon['opt']) & set(numbers.values()) else {}
        springs = None
        if 'pi' in a and spring_pack is not None:
            springs = archives.read(member_key(spring_pack, int(a['pi'])))
        if moved:                           # (common members with other numbers are the fighter's own)
            own = {name: (name[0] + 'i', str(COMMON_FIRST + int(a[name]))) for name in ('bci', 'pci') if name in a}
            if 'pci' in own:
                if common_springs is None:  # (the common file would move the fighter's own bones of those numbers)
                    del own['pci']
                    g['attrs'] = [x for x in g['attrs'] if x[0] != 'pci']
                else:
                    springs = archives.read(member_key(common_springs, int(a['pci'])))
            g['attrs'] = [own.get(name, (name, value)) for name, value in g['attrs']]
            a = _attrs(g)
        if 'bi' in a:
            out['parts/bone/%s.bon' % a['bi']] = bonefile.write(part_skeleton(bon, target_bon))
        if springs is not None:
            out['parts/mop/%s.mop' % a['pi']] = renumbered_springs(springs, moved) if moved else springs
    for k, inst in enumerate(wanted):       # (a costume with its own hair: the fighter's gives way)
        if any(int(_attrs(g).get('mi', -1)) in wigs for g in itemdb.groups(inst)):
            wanted[k] = without_hair(inst, body, code)
    if spring_pack is None and any('pi' in _attrs(g) for i in wanted for g in itemdb.groups(i)):
        log('wardrobe: %s\'s spring files were not found in the game: its garments are worn without springs'
            % source_code)
        wanted = [static(i) for i in wanted]
    out['.xml'] = itemdb.with_wardrobe(files['.xml'], source_db, wanted, groups)
    out['wardrobe.txt'] = ''.join('%s: %s\n' % (label, record_text([rows[label]])) for label in labels
                                  if label in rows).encode('utf-8')
    return out
