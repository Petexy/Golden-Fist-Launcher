"""How a cloth, a leather or a metal of Tekken 7 or Tekken 8 shines in TTT2: its shine map and its shader's numbers.

TTT2 draws clothes with three pixel programs, chosen by a material's flags (read from the game's shader file; the
fighters' own default costumes use them 373, 170 and 44 times):
    0x244x0099  the lamp's highlight:                 cloth, leather
    0x246x0099  the same and a mirror of the room:    metal, patent leather
    0x245x0099  a velvet, no highlight:               the silk dresses of Lili and Anna
All three show the stored colour times the light, no factor, and what they write is the picture: so a cloth's stored
colour is what it looks like. Tekken 7's sets named *_old are TTT2's own costumes carried over by Namco, the same
textures under both games' materials: over 35 untinted ones of 14 fighters TTT2 stores Tekken 7's colour as it is
(gain 1.00), its darks a little lighter (50 44 40 as 53 48 44): linear ** POWER, not the sRGB curve.
Tekken 7's own fighters are another matter (light): their artists drew light cloth darker and let Tekken 7's lamps
raise it. Their white cloth is stored (with POWER) at 145 to 185 of 255 (Lidia 145, Geese 155, Kazumi 160, Claudio 165,
Leroy 180), where TTT2's own white dresses and shirts are 215 to 240 (Lili 225, Jun 240); in Tekken 7's own pictures the
same 145 to 190 look 206 to 240. So each channel is raised by itself, by LIGHT_GAIN with a soft end at LIGHT_TOP, a
white dress's (stored 114 becomes about 152, 140 185, 160 206, 185 224, 216 234). By itself, as Tekken 7's film curve
does: raised together Gigas was salmon. Dark cloth is raised too: over 39 patches of 16 fighters in the pictures the
game's own lamps make (the costume pictures, not the painted portraits) everything over 0.05 (linear) is up 1.6 to 1.9
times (Geese's hakama 80 14 23 looks 129 38 43, Leroy's trousers 73 29 29 look 106 30 29, Shaheen's 55 65 65 look 96 111
99), and only black cloth stays (Eliza's sleeves, Claudio's vest, 0.02 to 0.03). So nothing up to LIGHT_FROM and all of
it from LIGHT_FULL on. Until now those were 0.04 and 0.35, taken from white cloth and Negan's black jacket alone: dark
colours had half their brightness (Eliza's dress maroon, Josie's skirt navy, Shaheen's trousers slate).
The third texture S shapes the rest:
    highlight = S.R x NU_vReg_00.x x lamp x (R.L) ^ e x (NU_vReg_00.y white + NU_vReg_00.z the lit colour)
    e = (1.08 - S.A) x 25 where NU_vReg_08.w is 1:  A 111 is a small hard glint, A 191 leather, A 247 a wide soft sheen
    mirror = S.G x light x the room, mixed in by NU_vReg_03.w (0.5 in 105 of the 170)
Over 63 of the *_old materials (roughness = lerp(RoughnessMin, RoughnessMax, the normal map's alpha)):
    S.R = 0.75 x (1 - the roughness map), the same picture turned round (correlation 0.95 to 1.0)
    S.R x NU_vReg_00.x is about STRENGTH x (1 - roughness): 0.2 to 0.4 for leather (roughness 0.3 to 0.5), 0.1 to 0.2
        for cloth (0.7 to 0.9); metal shines more (0.5 to 1.0)
    S.A rises with roughness: 191 at 0.25, 207 at 0.45, 231 at 0.65, 250 at 0.85; metal lower (111 to 216)
    S.G is 0 but for metal (Metallic 0.9 to 1, roughness below 0.55), there about 0.55 x S.R; Metallic 0.8 and less was
        put on leather, cloth and all by Tekken 7's artists, and means nothing there
    woven cloth (M_CH_Aniso) mostly has its highlight in its own colour (NU_vReg_00 1, 0.4, 0.8, 10: Bob's shirt, Eddy's
        top, Xiaoyu's dress, Lee's net), the rest in white (1, 1, 0, 10)
    the mirror's program has a second highlight: S.R x the alpha of the room's picture ^ e, a lamp painted there. With
        ray traced light that is a lamp the mirrored ray meets or not: a hard white patch, as strong as S.R (on Victor's
        suit and Reina's coat; TTT2's own skin has it too). So satin, which Tekken 8 marks as metal (0.4 to 0.7), is
        none here, metal mirrors less from roughness MIRROR_SMOOTH on and not at all at MIRROR_ROUGH (Kunimitsu's whole
        outfit is metal of 0.65, its cloth too), and a material that does not mirror more than MIRROR_LEAST over
        METAL_SHARE of its map (buttons, a zip, Gigas's plates: 10 of 255) has the highlight's program
    NU_vReg_00.w is the exponent where NU_vReg_08.w is 0. The title's program does not read it here, the port's ray
        traced light does, to find the lamp whose highlight is the brightest: the map's own exponent, by strength
Until now every cloth had one material, Jun's jacket's: the program for METAL with a mirror of 37 and a strength of 74
of 255 over every texel, which is what made sleeves look like plastic.
"""
import numpy as np
from PIL import Image

POWER = 1 / 2.2                                 # a cloth's stored colour: linear ** this
LIGHT_GAIN, LIGHT_FROM, LIGHT_FULL, LIGHT_TOP = 1.9, 0.02, 0.1, 0.86      # light: linear gain, from and to, the most
HIGHLIGHT, MIRROR = 0x24400099, 0x24600099      # the programs' flags
STRENGTH, METAL_STRENGTH = 0.5, 0.35            # S.R at roughness 0, and what metal adds
SATIN = 0.16                                    # what a satin's own highlight adds (Tekken 8's IDnn_AnisoPower)
WIDTH, WIDTH_SLOPE, METAL_WIDTH = 0.66, 0.38, 0.15      # S.A at roughness 0, its rise with it, what metal takes off
MIRRORED = 0.55                                 # S.G as a share of S.R, on metal
MIRROR_SMOOTH, MIRROR_ROUGH = 0.45, 0.65        # .. whole up to this roughness, none from that on
METAL_SHARE, MIRROR_LEAST = 0.4, 24             # the part of a map that must mirror by more than this (of 255) for the
                                                # mirror's program (real metal: 0.43 to 1 of it, the rest 0 to 0.38)
METAL_FROM, METAL_FULL = 0.85, 1.0              # Metallic from which a mirror starts, and where it is whole
POLISHED = 0.6, 0.1                              # a metal (Metallic over this) smoother than this fades: surface7
SPECULAR = 0.74                                 # Tekken 7's plain specular (T_CH_glay x its scalar): x 1
WOVEN, PLAIN = (1.0, 0.4, 0.8), (1.0, 1.0, 0.0)         # NU_vReg_00.xyz
SHEER, SHEER_SHINE = (1.0, 0.2, 1.6), (0.6, 0.0, 0.0, 1.0)      # sheer cloth's NU_vReg_00 and its shine map
SHEER_LIFT = 1.7                                # .. and how much lighter its highlight makes it where it faces us
SIZE = 256                                      # a shine map's size at most (TTT2's own are 128 to 512)
FLAT = 3.0                                      # a map varying less than this (of 255) is one colour


def light(rgb, deep=1.0):
    """A Tekken 7 cloth's linear colours (H, W, 3) at the brightness TTT2 needs to show them as Tekken 7 does (the
    module notes), channel by channel. deep: the power each channel's share of the strongest is raised to first, which
    leaves white and grey as they are (a definition's DEEP)."""
    v = np.maximum(np.asarray(rgb, np.float32), 1e-6)
    if deep != 1.0:
        most = v.max(-1, keepdims=True)
        v = most * (v / most) ** deep
    x = np.clip(np.log(v / LIGHT_FROM) / np.log(LIGHT_FULL / LIGHT_FROM), 0, 1)
    lit = v * np.exp(np.log(LIGHT_GAIN) * x * x * (3 - 2 * x))
    return lit / (1 + (lit / LIGHT_TOP) ** 4) ** 0.25


def _sized(a, size=SIZE):
    """One channel (H, W) in 0..1, no side over `size`."""
    h, w = a.shape
    s = min(1.0, size / float(max(h, w)))
    if s == 1.0:
        return a.astype(np.float32)
    return _like(a, (max(4, int(round(h * s))), max(4, int(round(w * s)))))


def _like(a, shape):
    if a.shape == shape:
        return a
    return np.asarray(Image.fromarray(a.astype(np.float32)).resize((shape[1], shape[0]), Image.BOX))


def surface7(eff, textures, size=SIZE):
    """A Tekken 7 material's (roughness, metal, specular (1: plain)), each (H, W) in 0..1. M_CH_Base_met_nopat (Noctis's
    outfit) has all three in its specular map: R the specular (0.3 of plain on the dark studs of his pockets, white dots
    without it), G the metal, B the roughness. A metal all but smooth (Josie's collar, roughness 0.01, the only one)
    shows a point of light and the dark room in its own colour; TTT2's broad white highlight at full strength made its
    dark gold (168 86 38 in Tekken 7) a pale 204 165 110: the smoother, the less of it. size: no side over it."""
    t, s = eff['textures'], eff['scalars']
    low, high = s.get('RoughnessMin', 0.0), s.get('RoughnessMax', 1.0)

    def channel(path, i):
        return _sized(textures.get(path)[0][..., i].astype(np.float32) / 255.0, size)
    own = channel(t['specluar'], 0) if textures.exists(t.get('specluar')) else None
    if '_met_nopat' in (eff['base'] or '') and own is not None:
        rough, metal = channel(t['specluar'], 2), channel(t['specluar'], 1)
        return np.clip(low + (high - low) * rough, 0, 1), metal, np.clip(own / SPECULAR, 0, 1.35)
    rough = channel(t['Normal'], 3) if textures.exists(t.get('Normal')) else np.full((4, 4), 0.5, np.float32)
    rough = np.clip(low + (high - low) * rough, 0, 1)
    metal = np.full(rough.shape, np.clip((s.get('Metallic', 0.0) - METAL_FROM) / (METAL_FULL - METAL_FROM), 0, 1),
                    np.float32)
    specular = np.ones_like(rough) if own is None else _like(own, rough.shape) * s.get('specluar', 1.0) / SPECULAR
    if s.get('Metallic', 0.0) > POLISHED[0]:
        specular = specular * np.clip(rough / POLISHED[1], 0, 1)
    return rough, metal, np.clip(specular, 0, 1.35)


def shine(rough, metal, specular=1.0, satin=0.0):
    """The shine map (H, W, 4) uint8 of a surface: roughness, metal, specular (1: plain) and satin in 0..1."""
    smooth, metal = 1.0 - rough, metal * (1.0 - np.clip(2.0 * np.asarray(satin), 0, 1))       # (satin is no metal)
    out = np.zeros(np.shape(rough) + (4,), np.float32)
    out[..., 0] = (STRENGTH + METAL_STRENGTH * metal) * smooth * specular + SATIN * satin * specular
    polished = np.clip((MIRROR_ROUGH - rough) / (MIRROR_ROUGH - MIRROR_SMOOTH), 0, 1)
    out[..., 1] = MIRRORED * metal * polished * out[..., 0]
    out[..., 3] = WIDTH + WIDTH_SLOPE * rough - METAL_WIDTH * metal
    return (np.clip(out, 0, 1) * 255 + 0.5).astype(np.uint8)


def sheer(rgb):
    """Sheer cloth (stockings: linear colours (H, W, 3) as they look where they face us) -> its stored colours and shine
    map. The skin shows through where it faces us and the cloth is dark at the edges: a dark cloth with a very wide
    highlight mostly in its own colour (SHEER), which TTT2's program fades to nothing at the edges. Measured on Reina's
    stockings: 158 127 115 facing the light, 100 76 68 beside it and below 60 at the edges in her Tekken 8 picture."""
    return rgb * SHEER_LIFT ** (-1 / POWER), np.full((4, 4, 4), np.array(SHEER_SHINE) * 255, np.uint8)


def is_flat(image):
    """Whether a shine map is as good as one colour."""
    return float(np.asarray(image, np.float32).reshape(-1, 4).std(0).max()) < FLAT


def exponent(image):
    """The highlight's exponent of a shine map: the mean, by how strongly each texel shines."""
    a = np.asarray(image, np.float32).reshape(-1, 4) / 255.0
    return float(np.average((1.08 - a[:, 3]) * 25.0, weights=a[:, 0] + 1e-3))


def dress(material, image, highlight=PLAIN):
    """Gives a cloth template's material (nud) the program and the numbers for its shine map `image` and `highlight`
    (PLAIN, WOVEN or SHEER)."""
    mirror = float((np.asarray(image)[..., 1] > MIRROR_LEAST).mean()) >= METAL_SHARE
    material['flags'] = MIRROR if mirror else HIGHLIGHT
    numbers = {'NU_vReg_00': highlight + (round(exponent(image), 2),), 'NU_vReg_03': (0.0, 0.0, 0.0, 0.5),
               'NU_vReg_04': (0.0,) * 4, 'NU_vReg_05': (0.0, 0.0, 0.0, 1.0), 'NU_vReg_07': (0.0,) * 4,
               'NU_vReg_08': (0.0, 0.0, 0.0, 1.0), 'NU_vReg_09': (1.0, 1.0, 0.0, 0.0)}
    if not mirror:
        del numbers['NU_vReg_03']               # (as TTT2's own: the program does not read it)
    material['props'] = [(name, [float(x) for x in v]) for name, v in sorted(numbers.items())]
    return material


def is_woven(eff):
    """Whether a Tekken 7 material is woven cloth (drawn with an anisotropic highlight)."""
    return (eff['base'] or '').startswith('M_CH_Aniso') and not (eff['base'] or '').startswith('M_CH_AnisoHair')
