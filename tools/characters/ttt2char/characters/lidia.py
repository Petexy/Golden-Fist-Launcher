"""Lidia Sobieska from Tekken 7 (PC), in her default costume.

Only names, paths and rules live here; every byte of her model, textures and moveset is read from the player's own
Tekken 7 and Tekken Tag Tournament 2 files when the importer runs. Her materials are classified by the importer
(model.classify); MATERIALS lists only exceptions.
"""
NAME = 'Lidia Sobieska'
SHORT_NAME = 'LIDIA'
TEKKEN7_ID = 56
TEKKEN7_CODE = 'nsd'
CODE = 'nsd'
REVISION = 2                  # her moves' sound effects (Tekken 7's bank 15), her own crouching d/f+3 (1); her hair
                              # swings (2)
SEX = 'female'

# Ordered built-in Tekken 7 preset sets for the native costume chooser.
PRESETS = (
    ('DefaultCos1P', 'Default'),
    ('DefaultCos2P', 'Default 2P'),
    ('1p_c1', '1p c1'),
    ('chic', 'Chic'),
    ('chic_c1', 'Chic c1'),
    ('vip', 'Vip'),
    ('vip_silver', 'Vip silver'),
)

DONOR = 'jun'                 # Jun Kazama: the 139-bone female skeleton
DONOR_ROW = 42

_ITEM = '/Game/Character/Item'
# Her irises are drawn 84 77 87 round a pupil of 34 35 44 (sRGB): under TTT2's lamps one pale wash with the white. They
# are blue round a black pupil in her pictures (110 150 210 where a lamp meets them): this makes them 52 71 105 and the
# pupil 19 32 50
_IRIS = {'r': 0.15, 'g': 0.325, 'b': 0.95, 'a': 1.0}
TEKKEN7 = {
    'colours': {'MI_CH_nsd_Eyes': {'Color02': _IRIS}},
    'costume': _ITEM + '/Sets/NSD/CS_NSD_DefaultCos1P',
    'costume_2p': _ITEM + '/Sets/NSD/CS_NSD_DefaultCos2P',
    'parts': [
        ('fac', _ITEM + '/Meshes/nsd/Face/nsd_fac/Meshes/SK_CH_nsd_fac'),
        ('bdl', _ITEM + '/Meshes/nsd/Lower/nsd_bdl_1p/Meshes/SK_CH_nsd_bdl_1p'),
        ('bdu', _ITEM + '/Meshes/nsd/Upper/nsd_bdu_1p/Meshes/SK_CH_nsd_bdu_1p'),
        ('har', _ITEM + '/Meshes/nsd/Hair/nsd_har_1p/Meshes/SK_CH_nsd_har_1p'),
    ],
    'merge_order': ['fac', 'bdl', 'bdu', 'har'],
}

MESHES = {
    'fac': ('nsd_fac', 'ATAMA_Joint', 0),
    'bdl': ('nsd_bdl', 'KOSHI_jnt', 1),
    'bdu': ('nsd_bdu', 'MUNE2_jnt', 2),
    'har': ('nsd_har', 'ATAMA_jnt_assist', 3),
}

MATERIALS = {}

# the material templates: Jun's (they are only shaders; the textures are hers)
TEMPLATES = {
    'skin': ('jun.nud', 'ude_A_O_OBJ', 0),
    'mouth': ('jun.nud', 'cha:kao_O_OBJ', 0),
    'eye': ('jun.nud', 'cha:kao_O_OBJ', 2),
    'overlay': ('jun.nud', 'cha:kao_O_OBJ', 7),
    'cloth': (0xD4F28D09, 'jun_upb_1p_b', 0),
    'hair': (0x5F412CA4, 'jun_hed_1p', 1),
    'colour': (0xD4F28D09, 'jun_upb_1p_b', 2),
    'colour_alpha': (0xD4F28D09, 'jun_upb_1p_b', 1),
}
TEMPLATE_TEXTURES = ['jun.nut', 0x24F8AE59, 0x277C7A37, 0xAD9B60F0, 0x900FD8C4]

_UI = '/Game/UI_Common/Texture2D/ReplaceImages'
ART = {
    'bust': (_UI + '/VS_CH_L/VS_CH_L_NSD_7FR_DEF', (388, 233, 120)),
    'body': (_UI + '/CS_CH_L/CS_CH_L_NSD', (612, 280, 95)),
    'name': _UI + '/CS_CH_NAME/CS_CH_NAME_NSD',
    'costume': _UI + '/CS_CH_SLOT/CS_CH_SLOT_NSD_01',
}

VOICE_PREFIX = 'nd'

# the id maps: Heihachi in both games, and her generic moves against TTT2's (Heihachi, the donor, Asuka)
ALIGN = [('heihachi', 13), ('self', 13), ('heihachi', 14), ('self', DONOR_ROW), ('heihachi', 9), ('self', 23)]
MOVESET = {
    'name': '[LIDIA]',
    # bounds (convert/move_overrides.py): the moves the Tekken 7 Bound Mod makes bounds
    'bounds': dict.fromkeys(('Nd_2lp', 'Nd_4lprp', 'Nd_66rphrk', 'Nd_6rklklp', 'Nd_9lk', 'Nd_steprk',
                             'Nd_yokorp'), True),
    # her crouching d/f+3 (Odd-tooth Snake, ndod_sya_3lk) has the generic name Co_syalkF: hers, not the donor's
    'own_moves': r'^Co_syalkF$',
    'drop_moves': r'^Nd_Direct$',
    'direct': [(r'^(ju|mk)_s', 'anim', ['nd_s%02d' % k for k in range(3)]),     # the donor's intros -> her
               (r'^ju_w', 'anim', ['nd_w%02d' % k for k in range(3)])],         # win poses
}
# the coat of her preset 'vip' hangs 144 mm off her legs, wide of them (cloth.close; her jacket, 81 mm, is close and
# takes nothing of this): her left thigh, skirt and all, stood through its side in a patch of 3 x 13 cm. With the thighs
# 1.3 times as thick as its nearest link in place of 1.12 it does not (in seven moves 378 cm2, now 267; like Noctis's)
CLOTH_LEGS = {'wide': 1.3}
