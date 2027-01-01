"""The added fighter's item database (`<code>.xml`, BXML), made from the donor's.

A fighter's database has two top-level elements: InstanceInfo (one Instance per costume item: its Data, the Model
sections A/B naming part models in the fighter's own packs, effects) and OffsetInfo. The added fighter has no parts
of its own (everything is in its body model), so it keeps only the donor's default-costume Instances (same labels
and indices: upper and lower body, head, the default effects and the rage aura) with their part lists emptied. A
database naming parts the fighter's packs do not have makes the loading screen hang.

Worn items: an Instance whose part models all come from the game's COMMON packs (Group attributes `mci tci bci pci
gci hci eci nci`, and `ci`, which reads the shared "texchange" packs), or which has no part model at all (hit effects,
rage and aura: effect files only), needs nothing from the fighter's own packs, so the added fighter keeps it as it is
in the donor's database: same label and index (a customization record names an item by its index, and the donor's shop
rows stay valid), with the Offsets its Groups name (Name + Path) copied into OffsetInfo. Which of them: every one worn
in the places of `WORN` (glasses, upper and lower accessories, hit effect, rage, aura; the dummies the title puts on
the opponent of an item's move are among them), read from the donor's database by that rule, no list of items. An
Offset places the item on a joint found by name in the body's skeleton (the first bone whose name contains the Joint
text), and the added skeletons keep the donor's bone names, so the Joint text is copied unchanged; the place itself was
made for the donor's body and is moved to the fighter's by places.py.

The fighter's effects: its moves spawn effects by id (move property 0x801f = body part << 8 | id), and the ids mean
the effect files that the worn items' EffectParameters name; the default set's character effect Instance
(`cmn_eff_default`) gets the fighter's ids, naming its effect files by bare name (the title loads
`<code>/alo/<name>.alo` with the fighter's code: copies of the game's own, effects.py). The hit effects a player can
wear are Instances of the same slot, so one takes the default's place whole, with every id: each names all the
character effects again and differs in the hit effect alone (id 0: `_a`, `_b`, `_s`, `_ss` by bare name, the comic ones
by a path in the common folder). The kept ones therefore get the fighter's ids too, all but their own hit effect
(`with_own_effects`): as the donor's they would take its fireballs and trails away.
"""
import copy
import re

from ..ttt2 import bxml

DEFAULT_COSTUME = 'デフォルトコスチューム'       # the EquipType of default-costume items ("default costume")
EFFECT_INSTANCE = 'cmn_eff_default'     # the default set's character effects
ANY_BONE = '指定無し'                  # an effect parameter's bone: "unspecified" (the move's body part)
HIT_EFFECT = 0                         # the effect id of the hit effect, what a worn hit effect changes

OWN_PACK = ('mi', 'ti', 'bi', 'pi', 'gi', 'hi', 'ei', 'ni')    # a Group's members of the fighter's own packs
EFFECTS = 'エフェクト'                 # the EquipPos of the character effects (the hit effect worn)
GLASSES, AURA = 'メガネ', 'オーラ'
AURA_FILE = re.compile(r'eff_aura(\d)\d(\w)\.alo$')     # an aura's effect file: its kind, its size, its colour
# The places (EquipPos) whose items the added fighter keeps when they need no pack of its own: glasses, upper and lower
# accessories, hit effect, rage, aura. Hair accessories (ヘアカスその他) are common too, but are made for the donor's hair
WORN = (GLASSES, 'その他上半身', 'その他下半身', EFFECTS, 'レイジ', AURA)
SOLD = ('共有アイテム', 'エフェクト')     # ... of these kinds (EquipType "shared item", "effect"): not an artist costume's


def groups(inst):
    """The part-model Groups of an Instance (both Model sections)."""
    return [g for m in inst['children'] if m['tag'] == 'Model' for g in m['children'] if g['tag'] == 'Group']


def common_only(inst):
    """Whether the Instance has part models and all of them come from the common packs."""
    found = groups(inst)
    return bool(found) and not any(name in OWN_PACK for g in found for name, _ in g['attrs'])


def data_of(inst):
    """The attributes of an Instance's Data (its place, its kind)."""
    return next((dict(c['attrs']) for c in inst['children'] if c['tag'] == 'Data'), {})


def kept(inst, places=WORN):
    """Whether the added fighter keeps the donor's Instance: worn in one of `places`, and needing no pack of the
    donor's own (its part models are common ones, or it has none)."""
    data = data_of(inst)
    return data.get('EquipPos') in places and data.get('EquipType') in SOLD and (common_only(inst) or not groups(inst))


def offsets_named(inst):
    """The (Name, Path) of the Offsets an Instance's Groups are placed by."""
    return {(dict(o['attrs']).get('Name'), dict(o['attrs']).get('Path'))
            for g in groups(inst) for o in g['children'] if o['tag'] == 'Offset'}


def body_only(donor_db, effects=None, places=WORN):
    """effects: {effect id: [(effect name, bone or None)]} added to the character effect Instance.
    places: the donor's worn items kept whole (with_items)."""
    info, offsets = bxml.parse(donor_db)[:2]
    instances = []
    for inst in info['children']:
        if data_of(inst).get('EquipType') != DEFAULT_COSTUME:
            continue
        inst = copy.deepcopy(inst)
        kids = []
        for c in inst['children']:
            if c['tag'] == 'Model' and not any(g['tag'] == 'EffectGroup' for g in c['children']):
                c['children'] = []               # no part model; effect groups stay
            if c['tag'] != 'ModelBConditions':
                kids.append(c)
        inst['children'] = kids
        if effects and dict(inst['attrs']).get('label') == EFFECT_INSTANCE:
            add_effects(inst, effects)
        instances.append(inst)
    return with_items(bxml.write([dict(tag=info['tag'], attrs=info['attrs'], children=instances),
                                  dict(tag=offsets['tag'], attrs=offsets['attrs'], children=[])]), donor_db, places)


def with_items(db, donor_db, places=WORN):
    """The database with the donor's worn items of `places` (kept) added after its own Instances, as they are in the
    donor's database, and the Offsets they are placed by; the hit effects with the fighter's own effects
    (with_own_effects). Left out: an index or Offset the database already holds."""
    info, offsets = bxml.parse(db)[:2]
    donor_info, donor_offsets = bxml.parse(donor_db)[:2]
    own = next((i for i in info['children'] if dict(i['attrs']).get('label') == EFFECT_INSTANCE), None)
    indices = {dict(i['attrs']).get('index') for i in info['children']}
    placed = set()
    for inst in donor_info['children']:
        index = dict(inst['attrs']).get('index')
        if index in indices or not kept(inst, places):
            continue
        inst = copy.deepcopy(inst)
        if own is not None and data_of(inst)['EquipPos'] == EFFECTS:
            with_own_effects(inst, own)
        info['children'].append(inst)
        indices.add(index)
        placed |= offsets_named(inst)

    def name(offset):
        return dict(offset['attrs']).get('Name'), dict(offset['attrs']).get('Path')
    placed -= {name(o) for o in offsets['children']}
    offsets['children'] += [copy.deepcopy(o) for o in donor_offsets['children'] if name(o) in placed]
    return bxml.write([info, offsets])


def with_wardrobe(db, source, instances, own_groups):
    """The database with garments fitted to the fighter (wardrobe.py).
    source: the parsed database the garments come from; instances: its Instances to add, as they are (label, index
    and Groups kept: their own-pack members are in the fighter's pack under the same numbers), with the Offsets they
    name; own_groups: {EquipPos: Group attributes}: the part model of the fighter's own outfit piece, given to its
    default-costume Instance of that position (section A), so that the piece is worn as an item and gives way to a
    garment in its slot."""
    info, offsets = bxml.parse(db)[:2]
    for inst in info['children']:
        data = [c for c in inst['children'] if c['tag'] == 'Data']
        attrs = own_groups.get(dict(data[0]['attrs']).get('EquipPos')) if data and \
            dict(data[0]['attrs']).get('EquipType') == DEFAULT_COSTUME else None
        if attrs is None:
            continue
        model = next((c for c in inst['children'] if c['tag'] == 'Model' and dict(c['attrs']).get('section') == 'A'), None)
        if model is not None and not any(dict(g['attrs']).get('mi') == dict(attrs)['mi'] for g in model['children']):
            model['children'].insert(0, dict(tag='Group', attrs=list(attrs), children=[]))
    indices = {dict(i['attrs']).get('index') for i in info['children']}
    placed = set()
    for inst in instances:
        if dict(inst['attrs']).get('index') not in indices:
            info['children'].append(copy.deepcopy(inst))
            indices.add(dict(inst['attrs']).get('index'))
            placed |= offsets_named(inst)

    def name(offset):
        return dict(offset['attrs']).get('Name'), dict(offset['attrs']).get('Path')
    placed -= {name(o) for o in offsets['children']}
    offsets['children'] += [copy.deepcopy(o) for o in source[1]['children'] if name(o) in placed]
    return bxml.write([info, offsets])


def _is_effects(inst):
    """Whether an Instance is a set of character effects: the default one or a hit effect to wear."""
    return dict(inst['attrs']).get('label') == EFFECT_INSTANCE or data_of(inst).get('EquipPos') == EFFECTS


def _parameters(inst):
    return [p for c in inst['children'] if c['tag'] == 'EffectParameters' for p in c['children']]


def effect_names(donor_db, generic=True):
    """The bare names of the donor's effect files the fighter's database can name: the default character effects' and
    the hit effects' that can be worn instead; generic=False: only the latter's (id HIT_EFFECT)."""
    out = []
    for inst in bxml.parse(donor_db)[0]['children']:
        default = dict(inst['attrs']).get('label') == EFFECT_INSTANCE
        if default and generic:
            names = [dict(g['attrs']).get('Filename', '/') for m in inst['children'] if m['tag'] == 'Model'
                     for g in m['children'] if g['tag'] == 'EffectGroup']
        elif not default and _is_effects(inst) and kept(inst):
            names = [dict(p['attrs']).get('effect', '/') for p in _parameters(inst)
                     if int(dict(p['attrs']).get('id', -1)) == HIT_EFFECT]
        else:
            continue
        out += [n for n in names if '/' not in n and n not in out]
    return out


def with_own_effects(inst, own):
    """Gives a worn hit effect (an Instance, changed) the character effects of the fighter's default set `own`: every
    id but the hit effect's, with the files they name."""
    def is_hit(p):
        return int(dict(p['attrs']).get('id', -1)) == HIT_EFFECT

    def groups_of(source, params):
        names = {dict(p['attrs']).get('effect') for p in params}
        return [copy.deepcopy(g) for m in source['children'] if m['tag'] == 'Model' for g in m['children']
                if g['tag'] == 'EffectGroup' and dict(g['attrs']).get('Filename') in names]
    hit = [p for p in _parameters(inst) if is_hit(p)]
    others = [copy.deepcopy(p) for p in _parameters(own) if not is_hit(p)]
    files = groups_of(inst, hit)
    named = {dict(g['attrs']).get('Filename') for g in files}
    files += [g for g in groups_of(own, others) if dict(g['attrs']).get('Filename') not in named]
    for c in inst['children']:
        if c['tag'] == 'Model':
            c['children'] = files if dict(c['attrs']).get('section') == 'A' else []
        elif c['tag'] == 'EffectParameters':
            c['children'] = hit + others


def _aura_files(info):
    """[(Instance, {effect file: (kind, colour, bone)})] of the auras in an item database."""
    out = []
    for inst in info['children']:
        if data_of(inst).get('EquipPos') == AURA:
            found = [(AURA_FILE.search(a.get('effect', '')), a) for a in (dict(p['attrs']) for p in _parameters(inst))]
            out.append((inst, {a['effect']: (*m.groups(), a.get('bone')) for m, a in found if m}))
    return out


def auras(info):
    """{(kind, colour, bone): the effect file} of a fighter's auras, for with_auras."""
    return {key: path for _, files in _aura_files(info) for path, key in files.items()}


def with_auras(info, files):
    """Has the auras in an item database (changed) come out of another fighter's effect files (`auras`), each its own
    kind's and colour's: the title has every aura in several sizes."""
    for inst, named in _aura_files(info):
        swap = {path: files.get(key, path) for path, key in named.items()}
        for c in inst['children']:
            for e in c['children']:
                e['attrs'] = [(k, swap.get(v, v)) for k, v in e['attrs']]


def add_effects(inst, effects):
    """Names the effect files in the Instance's model (section A) and maps the ids to them (in place of the
    donor's effects of the same ids)."""
    model = next(c for c in inst['children'] if c['tag'] == 'Model' and dict(c['attrs']).get('section') == 'A')
    params = next((c for c in inst['children'] if c['tag'] == 'EffectParameters'), None)
    if params is None:
        params = dict(tag='EffectParameters', attrs=[], children=[])
        inst['children'].append(params)
    params['children'] = [c for c in params['children'] if int(dict(c['attrs']).get('id', -1)) not in effects]
    used = {dict(c['attrs']).get('effect') for c in params['children']} | {p for fs in effects.values() for p, _ in fs}
    model['children'] = [c for c in model['children'] if c['tag'] != 'EffectGroup' or
                         dict(c['attrs']).get('Filename') in used]       # effect files no id names any more
    named = {dict(c['attrs']).get('Filename') for c in model['children'] if c['tag'] == 'EffectGroup'}
    for effect_id, files in sorted(effects.items()):
        for path, bone in files:
            if path not in named:
                model['children'].append(dict(tag='EffectGroup', attrs=[('Filename', path)], children=[]))
                named.add(path)
            params['children'].append(dict(tag='Parameter', attrs=[('id', str(effect_id)), ('bone', bone or ANY_BONE),
                                                                   ('effect', path)], children=[]))


def effect_files_named(db):
    """The bare effect names a database's character effects map ids to, the default ones' and the hit effects' that can
    be worn (its effect files still in use)."""
    return {name for inst in bxml.parse(db)[0]['children'] if _is_effects(inst)
            for name in (dict(p['attrs']).get('effect', '/') for p in _parameters(inst)) if '/' not in name}


def effect_ids(db):
    """The effect ids a database's character effect Instance maps."""
    info = bxml.parse(db)[0]
    for inst in info['children']:
        if dict(inst['attrs']).get('label') == EFFECT_INSTANCE:
            return {int(dict(p['attrs']).get('id')) for c in inst['children'] if c['tag'] == 'EffectParameters'
                    for p in c['children']}
    return set()
