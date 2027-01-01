"""Negan (The Walking Dead) from Tekken 7 (PC), in his default costume.

Only names, paths and rules live here; every byte of his model, textures and moveset is read from the player's own
Tekken 7 and Tekken Tag Tournament 2 files when the importer runs. His materials are classified by the importer
(model.classify); MATERIALS lists only exceptions.
"""
NAME = 'Negan'
SHORT_NAME = 'NEGAN'
TEKKEN7_ID = 50
TEKKEN7_CODE = 'nsa'
CODE = 'nsa'
REVISION = 2                  # his moves' sound effects (Tekken 7's bank 15); effects at his bat's point; his knife;
                              # his bat stance's low parries (2)
SEX = 'male'

# Ordered built-in Tekken 7 preset sets for the native costume chooser.
PRESETS = (
    ('DefaultCos1P', 'Default'),
    ('DefaultCos2P', 'Default 2P'),
    ('s9', 'S9'),
    ('s9_cleanprisoner', 'S9 cleanprisoner'),
)

DONOR = 'lar'                 # Lars Alexandersson: a slim male skeleton
DONOR_ROW = 38

_ITEM = '/Game/Character/Item'
TEKKEN7 = {
    'costume': _ITEM + '/Sets/NSA/CS_NSA_DefaultCos1P',
    'costume_2p': _ITEM + '/Sets/NSA/CS_NSA_DefaultCos2P',
    'parts': [
        ('fac', _ITEM + '/Meshes/nsa/Face/nsa_fac/Meshes/SK_CH_nsa_fac'),
        ('bdl', _ITEM + '/Meshes/nsa/Lower/nsa_bdl_1p/Meshes/SK_CH_nsa_bdl_1p'),
        ('bdu', _ITEM + '/Meshes/nsa/Upper/nsa_bdu_1p/Meshes/SK_CH_nsa_bdu_1p'),
        ('fah', _ITEM + '/Meshes/nsa/Face_Hair/nsa_fah_1p/Meshes/SK_CH_nsa_fah_1p'),
        ('har', _ITEM + '/Meshes/nsa/Hair/nsa_har_1p/Meshes/SK_CH_nsa_har_1p'),
    ],
    'merge_order': ['fac', 'bdl', 'bdu', 'fah', 'har'],
}

MESHES = {
    'fac': ('nsa_fac', 'ATAMA_Joint', 0),
    'bdl': ('nsa_bdl', 'KOSHI_jnt', 1),
    'bdu': ('nsa_bdu', 'MUNE2_jnt', 2),
    'fah': ('nsa_fah', 'ATAMA_jnt_assist', 3),
    'har': ('nsa_har', 'ATAMA_jnt_assist', 4),
}

# (his eyebrows and his beard are thin strands Tekken 7 blends over the face: cut out as TTT2's hair is they were white
# and black specks, some lit red or blue by the lamp behind him. Leroy's materials of these names are his full white
# beard, grey when blended: cut out)
MATERIALS = dict.fromkeys(('MI_CH_nsa_fah_eyebrow', 'MI_CH_nsa_fah_1p_1', 'MI_CH_nsa_fah_1p_2',
                           'MI_CH_nsa_fah_1p_2_Base'), ('overlay', False, True))

# his trousers' dye is a mauve grey (0.217 0.193 0.23), player 2's a neutral one (0.222 0.245 0.238), and in his own
# Tekken 7 pictures they are brown (81 65 57) and olive (110 105 88): the lamps he alone is shown in are warm
GAIN = {'MI_CH_nsa_bdl_1p_pants': (1.56, 1.32, 0.87)}

# the material templates: Jun's (they are only shaders; the textures are his)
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
    'bust': (_UI + '/VS_CH_L/VS_CH_L_NSA_7FR_DEF', (313, 224, 155)),
    'body': (_UI + '/CS_CH_L/CS_CH_L_NSA', (616, 258, 150)),
    'name': _UI + '/CS_CH_NAME/CS_CH_NAME_NSA',
    'costume': _UI + '/CS_CH_SLOT/CS_CH_SLOT_NSA_01',
}

# His intro on player 1's side: he holds his bat out to the partner's side, so he stands this much farther from the partner
# (convert/shots.py).
INTROS = {'srm': {'out': 350.0}}

VOICE_PREFIX = 'na'
# his Tekken 7 intros last 7 to 12 s and his words come at their end, after TTT2's 6 s: he never said them. The quiet
# seconds before them are left out (convert/voice.shorten; from, to)
LINE_CUTS = {'na_s00': (2.7, 8.7), 'na_s01': (2.2, 5.6), 'na_s02': (3.1, 4.9)}

# the id maps: Heihachi in both games, and his generic moves against TTT2's (Heihachi, the donor, Asuka)
ALIGN = [('heihachi', 13), ('self', 13), ('heihachi', 14), ('self', DONOR_ROW), ('heihachi', 9), ('self', 23)]
MOVESET = {
    'name': '[NEGAN]',
    # bounds (convert/move_overrides.py): the moves the Tekken 7 Bound Mod makes bounds
    'bounds': dict.fromkeys(('Na_2rp', 'Na_3lklprpkm', 'Na_4lrp', 'Na_4rprp', 'Na_Batrp', 'Na_Batrplk',
                             'Na_lprpwp'), True),
    'drop_moves': r'^Na_Direct$',
    'direct': [(r'^(la|mk)_s', 'anim', ['na_s%02d' % k for k in range(4)]),     # the donor's intros -> his
               (r'^la_w', 'anim', ['na_w%02d' % k for k in range(4)])],         # win poses
    # tag combo on his d/f+2 (Tekken 7 names it generically, Co_t_srpF: TTT2 gives its fighters' own d/f+2 none,
    # 0 of 18, but it is his main launcher, as the other added fighters' own-named d/f+2)
    'tag_combos': {'Co_t_srpF': True},
}

# his bat (Lucille) in his right hand, posed by his animations' second extra pair (the first poses the copy for his
# left hand, not drawn; weapons.py); the points it hits with (Tekken 7 hit locations: its tip, Tekken 7's own point;
# 0x6f along the bat, in cm from Tekken 7's grip)
WEAPONS = [{'mesh': _ITEM + '/Meshes/nsa/extra/nsa_exp_1p/Meshes/SK_CH_nsa_exp_1p', 'bone': 'ATH_R_weapon001',
            'parent': 'TE_R_jnt', 'pair': 1, 'points': {0x70: 'ATH_R_weapon001_top', 0x6f: 45}, 'summon': 9}]
# the bat is out whatever his moves say (they hide it in the right hand, 0x82c5 2, to show it in the left, where it is
# not drawn): a number none of them has. Only a worn item that takes his right hand puts it away (moveset.item_hands)
REST_SUMMONS = (9,)
# the knife and the bat in his left hand (not drawn) hit next to the hand. 0x72 is no point of the bat: the moves
# that hit with it, (0x72, 0, 0x72, elbow) as Tekken 7's lines of a fist, are punches with the bat held up and back
# (2, 1,2, 4,2, 1,4,2: its tip 400-750 mm behind the fist at their active frames) or upright (u/f+2, d/f+1,2), so it
# is the point past his right fist, TTT2's 40 (as a point 70 cm along the bat it lay behind the fist: 1,2, 4,2 and
# 1,4,2 never hit)
HIT_LOCATIONS = {0x6b: 0x0d, 0x6e: 0x0d, 0x72: 40}
# his knife (an item of the same mesh, still in his left hand: no animation poses it), shown only while a move has it
# out (Tekken 7's 0x82c4 1 .. 0x82c5 1: d, d/f, f + 1, a throw and two tag moves; convert/moveset.SUMMON_PROPS)
WEAPONS.append({'mesh': WEAPONS[0]['mesh'], 'bone': 'ATH_L_weapon002', 'parent': 'TE_L_jnt', 'pair': None,
                'summon': 1})
# his shirt (preset 's9', his only cloth) ends 0.27 of the thigh down, like Reina's jacket, but hangs loose, 39 mm off
# his jeans: as a short jacket (cloth.short) it was kept out only of what it rests on, and they came through its front
# at his right hip, 15 x 8 cm in his stance. As a coat, resting 15 mm further off the thighs, a spot of 3 x 5 cm is left
# (what comes through in seven moves: 930 cm2, now 226)
CLOTH_LEGS = {'short': 0.0, 'settle': 15.0}
