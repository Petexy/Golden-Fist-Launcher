"""The item database's worn items (convert/itemdb.py): a made-up donor database."""
import unittest

from ttt2char.convert import itemdb
from ttt2char.ttt2 import bxml


def el(tag, attrs=(), children=()):
    return dict(tag=tag, attrs=list(attrs), children=list(children))


SHARED, EFFECT = itemdb.SOLD
UPPER, LOWER, HAIR = 'その他上半身', 'その他下半身', 'ヘアカスその他'


def instance(label, index, equip_type, groups=(), extra=(), place=UPPER):
    return el('Instance', [('label', label), ('index', str(index))],
              [el('Data', [('Name', label), ('EquipType', equip_type), ('EquipPos', place)]),
               el('Model', [('section', 'A')], groups), el('Model', [('section', 'B')])] + list(extra))


def group(attrs, offset=None):
    return el('Group', list(attrs) + [('Filename', 'x.nud')],
              [el('Offset', [('Path', offset[1]), ('Name', offset[0]), ('Condition', 'Normal')])] if offset else [])


def offset(name, path, joint):
    part = [('Joint', joint), ('tx', '1.5'), ('rw', '0.4867402')]
    return el('Offset', [('Name', name), ('Path', path)], [el('OffsetA', part), el('OffsetB', part)])


def effects(label, index, equip_type, params):
    """A set of character effects: params [(id, effect)], a path or the bare name of a file per effect."""
    inst = instance(label, index, equip_type, place=itemdb.EFFECTS, extra=[
        el('EffectParameters', [], [el('Parameter', [('id', str(n)), ('bone', itemdb.ANY_BONE), ('effect', e)])
                                    for n, e in params])])
    names = list(dict.fromkeys(e for _, e in params))
    inst['children'][1]['children'] = [el('EffectGroup', [('Filename', n)]) for n in names]
    return inst


def donor():
    return bxml.write([
        el('InstanceInfo', [], [
            instance('abc_upb_1p', 1, itemdb.DEFAULT_COSTUME, [group([('mi', '20'), ('tci', '7')])],
                     [el('ModelBConditions', [], [el('ModelBCondition', [('Name', 'x')])])]),
            instance('cmn_glasses', 253, SHARED, [group([('mci', '297'), ('tci', '403')], ('eyes', 'head/glasses'))],
                     place=itemdb.GLASSES),
            instance('cmn_tail', 300, SHARED, [group([('mci', '5'), ('bci', '6'), ('pci', '7')], ('hip', 'lower/hip'))],
                     place=LOWER),
            instance('cmn_flag', 301, SHARED, [group([('mci', '8'), ('ci', '13')], ('back', 'upper/back'))]),
            instance('abc_hat', 302, SHARED, [group([('mi', '59'), ('tci', '9')], ('top', 'head/top'))]),
            instance('cmn_mixed', 303, SHARED, [group([('mci', '1')]), group([('mci', '2'), ('ei', '3')])]),
            instance('cmn_aura', 304, EFFECT, place='オーラ'),
            instance('cmn_ribbon', 305, SHARED, [group([('mci', '4')], ('top', 'head/top'))], place=HAIR),
            instance('cmn_team', 306, 'special', [group([('mci', '4')], ('top', 'head/top'))]),
        ]),
        el('OffsetInfo', [], [offset('eyes', 'head/glasses', 'ATAMA_jnt_assist'), offset('eyes', 'head/other', 'KUBI'),
                              offset('hip', 'lower/hip', 'KOSHI'), offset('back', 'upper/back', 'MUNE2'),
                              offset('top', 'head/top', 'ATAMA_jnt')]),
    ])


def labels(db):
    return [dict(i['attrs'])['label'] for i in bxml.parse(db)[0]['children']]


def find(db, label):
    return next(i for i in bxml.parse(db)[0]['children'] if dict(i['attrs'])['label'] == label)


class CommonOnly(unittest.TestCase):
    def test_common_packs_only(self):
        info = bxml.parse(donor())[0]['children']
        got = {dict(i['attrs'])['label'] for i in info if itemdb.common_only(i)}
        self.assertEqual(got, {'cmn_glasses', 'cmn_tail', 'cmn_flag', 'cmn_ribbon', 'cmn_team'})

    def test_every_own_pack_attribute_counts(self):
        for name in ('mi', 'ti', 'bi', 'pi', 'gi', 'hi', 'ei', 'ni'):
            self.assertFalse(itemdb.common_only(instance('x', 1, SHARED, [group([('mci', '1'), (name, '2')])])), name)


class BodyOnly(unittest.TestCase):
    def test_no_places_is_the_body_alone(self):
        db = itemdb.body_only(donor(), places=())
        self.assertEqual(labels(db), ['abc_upb_1p'])
        self.assertEqual(bxml.parse(db)[1]['children'], [])
        self.assertEqual(itemdb.groups(find(db, 'abc_upb_1p')), [])      # the default costume's part list emptied

    def test_every_worn_item_that_needs_no_pack_of_the_donors(self):
        """Glasses, accessories and effects by their place; not hair, not what the donor's own packs hold, and not a
        kind of thing nobody buys."""
        db = itemdb.body_only(donor())
        self.assertEqual(labels(db), ['abc_upb_1p', 'cmn_glasses', 'cmn_tail', 'cmn_flag', 'cmn_aura'])
        self.assertEqual([dict(o['attrs'])['Name'] for o in bxml.parse(db)[1]['children']], ['eyes', 'hip', 'back'])

    def test_item_kept_whole_with_its_offset(self):
        db = itemdb.body_only(donor(), places=(itemdb.GLASSES,))
        self.assertEqual(labels(db), ['abc_upb_1p', 'cmn_glasses'])
        self.assertEqual(find(db, 'cmn_glasses'), find(donor(), 'cmn_glasses'))      # label, index, Groups: unchanged
        offsets = bxml.parse(db)[1]['children']
        self.assertEqual(offsets, [o for o in bxml.parse(donor())[1]['children']
                                   if dict(o['attrs']) == {'Name': 'eyes', 'Path': 'head/glasses'}])
        self.assertEqual(dict(offsets[0]['children'][0]['attrs'])['Joint'], 'ATAMA_jnt_assist')

    def test_another_place_lets_its_items_in(self):
        self.assertIn('cmn_ribbon', labels(itemdb.body_only(donor(), places=itemdb.WORN + (HAIR,))))

    def test_effects_still_go_into_the_effect_instance(self):
        d = bxml.parse(donor())
        d[0]['children'].append(instance(itemdb.EFFECT_INSTANCE, 333, itemdb.DEFAULT_COSTUME, place=itemdb.EFFECTS))
        db = itemdb.body_only(bxml.write(d), {7: [('eff_x', None)]})
        self.assertEqual(itemdb.effect_ids(db), {7})
        self.assertIn('cmn_glasses', labels(db))


class WithItems(unittest.TestCase):
    def test_adding_to_a_made_database_gives_the_importers(self):
        self.assertEqual(itemdb.with_items(itemdb.body_only(donor(), places=()), donor()), itemdb.body_only(donor()))

    def test_twice_changes_nothing(self):
        once = itemdb.body_only(donor())
        self.assertEqual(itemdb.with_items(once, donor()), once)

    def test_shared_offset_copied_once(self):
        d = bxml.parse(donor())
        d[0]['children'].append(instance('cmn_glasses2', 254, SHARED, [group([('mci', '9')], ('eyes', 'head/glasses'))],
                                         place=itemdb.GLASSES))
        db = itemdb.body_only(bxml.write(d), places=(itemdb.GLASSES,))
        self.assertEqual(labels(db), ['abc_upb_1p', 'cmn_glasses', 'cmn_glasses2'])
        self.assertEqual(len(bxml.parse(db)[1]['children']), 1)



def aura(label, index, *params):
    """An aura: params (bone, effect file)."""
    inst = instance(label, index, EFFECT, place=itemdb.AURA, extra=[
        el('EffectParameters', [], [el('Parameter', [('id', '1'), ('bone', b), ('effect', e)]) for b, e in params])])
    names = dict.fromkeys(e for _, e in params)
    inst['children'][1]['children'] = [el('EffectGroup', [('Filename', n)]) for n in names]
    return inst


class Auras(unittest.TestCase):
    """The title has every aura in the sizes of its fighters: eff_aura<kind><size><colour>.alo."""

    def test_the_big_fighters_files_for_the_same_colour_and_bone(self):
        small = el('InstanceInfo', [], [
            aura('cmn_aur_type0red', 1, ('MUNE2', 'cmn/alo/eff_aura00r.alo'), ('HIZA_L', 'cmn/alo/eff_aura01r.alo')),
            aura('cmn_aur_type0blue', 2, ('MUNE2', 'cmn/alo/eff_aura00b.alo')),
            aura('cmn_aur_other', 3, (itemdb.ANY_BONE, 'cmn/alo/eff_other.alo')),
            instance('cmn_glasses', 4, SHARED, [group([('mci', '297')])], place=itemdb.GLASSES)])
        big = el('InstanceInfo', [], [
            aura('big_aur_red', 7, ('HIZA_L', 'cmn/alo/eff_aura01r.alo'), ('MUNE2', 'cmn/alo/eff_aura03r.alo')),
            aura('big_aur_type1', 8, ('MUNE2', 'cmn/alo/eff_aura11b.alo'))])      # (no blue one of kind 0)
        itemdb.with_auras(small, itemdb.auras(big))
        red, blue, other, glasses = small['children']
        self.assertEqual(red, aura('cmn_aur_type0red', 1, ('MUNE2', 'cmn/alo/eff_aura03r.alo'),
                                   ('HIZA_L', 'cmn/alo/eff_aura01r.alo')))
        self.assertEqual(blue, aura('cmn_aur_type0blue', 2, ('MUNE2', 'cmn/alo/eff_aura00b.alo')))
        self.assertEqual(other, aura('cmn_aur_other', 3, (itemdb.ANY_BONE, 'cmn/alo/eff_other.alo')))
        self.assertEqual(glasses, instance('cmn_glasses', 4, SHARED, [group([('mci', '297')])], place=itemdb.GLASSES))

class HitEffects(unittest.TestCase):
    """The hit effects a player can wear take the place of the default character effects, which hold every effect id of
    the fighter's own: a fighter who wears one keeps its fireballs."""

    def donor(self):
        d = bxml.parse(donor())
        usual = [(1, 'eff_smoke'), (2, 'eff_ball')]
        d[0]['children'] += [effects(itemdb.EFFECT_INSTANCE, 333, itemdb.DEFAULT_COSTUME, [(0, 'eff_hit')] + usual),
                             effects('cmn_eff_rank', 334, EFFECT, [(0, 'eff_hit_s')] + usual),
                             effects('cmn_eff_comic', 335, EFFECT, [(0, 'cmn/alo/comic.alo')] + usual)]
        return bxml.write(d)

    @staticmethod
    def of(db, label):
        inst = find(db, label)
        params = {int(dict(p['attrs'])['id']): dict(p['attrs'])['effect'] for c in inst['children']
                  if c['tag'] == 'EffectParameters' for p in c['children']}
        files = [dict(g['attrs'])['Filename'] for c in inst['children'] if c['tag'] == 'Model' for g in c['children']]
        return params, files

    def test_a_worn_hit_effect_has_every_other_effect_of_the_fighters_own(self):
        db = itemdb.body_only(self.donor(), {2: [('eff_own_ball', None)], 0x40: [('eff_own_beam', None)]})
        default = self.of(db, itemdb.EFFECT_INSTANCE)
        self.assertEqual(default[0], {0: 'eff_hit', 1: 'eff_smoke', 2: 'eff_own_ball', 0x40: 'eff_own_beam'})
        for label, hit in (('cmn_eff_rank', 'eff_hit_s'), ('cmn_eff_comic', 'cmn/alo/comic.alo')):
            params, files = self.of(db, label)
            self.assertEqual(params, {**default[0], 0: hit}, label)
            self.assertEqual(sorted(files), sorted(set(params.values())), label)       # each loaded, none twice

    def test_the_files_of_the_hit_effects_are_the_packs_too(self):
        self.assertEqual(itemdb.effect_names(self.donor()), ['eff_hit', 'eff_smoke', 'eff_ball', 'eff_hit_s'])
        self.assertEqual(itemdb.effect_names(self.donor(), generic=False), ['eff_hit_s'])     # (by path: the game's)
        db = itemdb.body_only(self.donor(), {2: [('eff_own_ball', None)]})
        self.assertEqual(itemdb.effect_files_named(db), {'eff_hit', 'eff_smoke', 'eff_own_ball', 'eff_hit_s'})


if __name__ == '__main__':
    unittest.main()
