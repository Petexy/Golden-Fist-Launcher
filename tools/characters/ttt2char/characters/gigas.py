"""Gigas from Tekken 7 (PC), in his default costume.

Only names, paths and rules live here; every byte of his model, textures and moveset is read from the player's own
Tekken 7 and Tekken Tag Tournament 2 files when the importer runs. His materials are classified by the importer
(model.classify); MATERIALS lists only exceptions.
"""
NAME = 'Gigas'
SHORT_NAME = 'GIGAS'
TEKKEN7_ID = 25
TEKKEN7_CODE = 'crz'
CODE = 'crz'
REVISION = 4                  # his moves' sound effects (Tekken 7's bank 15); his Overkill throw at his own frames (2);
                              # his Claw Hammer deals 20 when it ends a juggle (3); his own Tekken 7 side-hit
                              # launch (4)
SEX = 'male'

# Ordered built-in Tekken 7 preset sets for the native costume chooser.
PRESETS = (
    ('DefaultCos1P', 'Default'),
    ('DefaultCos2P', 'Default 2P'),
    ('1p_c1', '1p c1'),
    ('bolts', 'Bolts'),
    ('brick', 'Brick'),
    ('warrior', 'Warrior'),
    ('warrior_silver', 'Warrior silver'),
    ('xerxes', 'Xerxes'),
    ('xerxes_mask_c1', 'Xerxes mask c1'),
)

DONOR = 'lar'                 # Lars Alexandersson: a slim male skeleton
DONOR_ROW = 38

_ITEM = '/Game/Character/Item'
# His forearms, hands, thighs and shins are dyed another red (0.205 0.017 0) than his chest and arms (0.665 0.069
# 0.053); in his own Tekken 7 picture they are nearly one red (shin 115 24 1, thigh 114 24 3, belly 125 21 12), here,
# three times as dark in the numbers, they were brown boots and gloves: this one comes out at 149 to the chest's 178
_RED = {'r': 0.46, 'g': 0.047, 'b': 0.03, 'a': 1.0}
# His hoses' olive (0.18 0.152 0.121) comes out khaki (98 84 66) where the picture has a dark grey (75 78 66 along
# them); his visor's pink (0.675 0.365 0.313: 155 103 89) is a dark brown glass in his portraits (90 45 38), over which
# his six lamps glow
_HOSE, _VISOR = {'r': 0.11, 'g': 0.112, 'b': 0.098, 'a': 1.0}, {'r': 0.2, 'g': 0.085, 'b': 0.066, 'a': 1.0}
TEKKEN7 = {
    'colours': {'MI_CH_crz_bdl_1p_02': {'Color02': _RED}, 'MI_CH_crz_bdl_1p_03': {'Color01': _RED},
                'MI_CH_crz_bdu_1p_05': {'Color02': _RED}, 'MI_CH_crz_bdu_1p_06': {'Color01': _RED},
                'MI_CH_crz_bdu_1p_02': {'Color01': _HOSE},
                'MI_CH_crz_hed_1p_01': {'Color03': _VISOR}, 'MI_CH_crz_face': {'Color03': _VISOR}},
    'costume': _ITEM + '/Sets/CRZ/CS_CRZ_DefaultCos1P',
    'costume_2p': _ITEM + '/Sets/CRZ/CS_CRZ_DefaultCos2P',
    'parts': [
        ('fac', _ITEM + '/Meshes/crz/Face/crz_fac/Meshes/SK_CH_crz_fac'),
        ('bdl', _ITEM + '/Meshes/crz/Lower/crz_bdl_1p/Meshes/SK_CH_crz_bdl_1p'),
        ('bdu', _ITEM + '/Meshes/crz/Upper/crz_bdu_1p/Meshes/SK_CH_crz_bdu_1p'),
        ('hef', _ITEM + '/Meshes/crz/Full_Head/crz_hef_1p/Meshes/SK_CH_crz_hef_1p'),
    ],
    'merge_order': ['fac', 'bdl', 'bdu', 'hef'],
}

MESHES = {
    'fac': ('crz_fac', 'ATAMA_Joint', 0),
    'bdl': ('crz_bdl', 'KOSHI_jnt', 1),
    'bdu': ('crz_bdu', 'MUNE2_jnt', 2),
    'hef': ('crz_hef', 'ATAMA_jnt_assist', 3),
}

MATERIALS = {}

# his reds are deeper in his own Tekken 7 pictures (104 13 0 to 139 28 16) than his materials' numbers and the lamps
# that suit the other sixteen make them (170 47 42; his forearms, 124 40 0, came out brown): over his pictures' reds
# 1.4 fits best, over all seventeen's 1.1, hardly better than 1
DEEP = 1.4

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
    'bust': (_UI + '/VS_CH_L/VS_CH_L_CRZ_TK7_DEF', (373, 287, 113)),
    'body': (_UI + '/CS_CH_L/CS_CH_L_CRZ', (514, 300, 105)),
    'name': _UI + '/CS_CH_NAME/CS_CH_NAME_CRZ',
    'costume': _UI + '/CS_CH_SLOT/CS_CH_SLOT_CRZ_01',
}

VOICE_PREFIX = 'cz'

# the id maps: Heihachi in both games, and his generic moves against TTT2's (Heihachi, the donor, Asuka)
ALIGN = [('heihachi', 13), ('self', 13), ('heihachi', 14), ('self', DONOR_ROW), ('heihachi', 9), ('self', 23)]
MOVESET = {
    'name': '[GIGAS]',
    # bounds (convert/move_overrides.py): the moves the Tekken 7 Bound Mod makes bounds
    'bounds': dict.fromkeys(('Cz_10comb8', 'Cz_2rp', 'Cz_3rk4lrp', 'Cz_4lrp', 'Cz_4rk', 'Cz_6lrp2', 'Cz_6rplplp',
                             'Cz_s_trkrp', 'Cz_zutuki'), True),
    # his Claw Hammer (1+3 / 2+4 on an opponent in the air: Cz_air_n, Tekken 7's 60) deals 20 when it ends a juggle
    # (TTT2 never scales a throw's damage in a combo); a jumping opponent still takes the 60
    'juggle_throw_damage': {'Cz_air_n': 20},
    # Cz_WPunchip's hit on the opponent's side (the reaction's left fields): Tekken 7's own c_y00L_move (49 frames)
    # instead of the donor's namesake (TTT2's: 50 frames, airborne 1-38 the same, the opponent down 1 frame later)
    'own_reactions': ('c_y00L_move',),
    'drop_moves': r'^Cz_Direct$',
    'direct': [(r'^(la|mk)_s', 'anim', ['cz_s%02d' % k for k in range(3)]),     # the donor's intros -> his
               (r'^la_w', 'anim', ['cz_w%02d' % k for k in range(3)])],         # win poses
}

# Tekken 7 simulates the five tubes on his back as chains its mesh models 2.6 m straight out behind him (its physics
# arcs them over his shoulders): left out (the triangles skinned to them, convert/model.py HIDE).
HIDE = [('bdu', 'HLP_L_CollarBone__offset_OPT001'), ('bdu', 'HLP_R_CollarBone__offset_OPT001'),
        ('bdu', 'Spine2__offset_OPT001'), ('bdu', 'Spine2__offset_OPT009'), ('bdu', 'Spine2__offset_OPT017')]

# His armour: the plates' material -> the materials of his suit under them, which moves with them (convert/plates.py)
PLATES = {'MI_CH_crz_bdu_1p_01': ('MI_CH_crz_bdu_1p_05', 'MI_CH_crz_bdu_1p_04'),
          'MI_CH_crz_bdl_1p_01': ('MI_CH_crz_bdl_1p_02',)}
