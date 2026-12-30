"""A pack's improved models: its bodies' model and texture files again, sharper and with more vertices, for a PC whose
game is told to draw Added fighters' detail as Improved (the port's title/improved_models.h; convert/model.py makes them
from the one reading of the fighter's game that the plain files come from).

They lie in the pack's folder improved/ under the plain files' own names. The port draws a body from there only when
every model and texture file the pack has of it is there too, for a model finds its textures by their numbers. Many of
those files would be the plain ones again: a Tekken 7 fighter's model has all of its game's vertices already. Such a
file is written EMPTY, which tells the port to take the plain one. A body with nothing better at all has no files there,
and is drawn plain."""
from .convert.wardrobe import IMPROVED as FOLDER, OWN_FIRST, OWN_STEP   # (parts/<kind>/900..: the bodies' own upper and
                                                                        # lower halves, OWN_STEP numbers a body)
KINDS = ('.nud', '.nut')        # what a body is drawn with


def body_of(name, bodies):
    """The body (one of the codes `bodies`: the fighter's own, then its outfits' as character.ini lists them) the pack's
    file `name` is of, or None (improved_models.cpp body_of)."""
    folder, _, file = name.rpartition('/')
    stem, dot, _ = file.partition('.')
    if not folder:
        return stem if dot and stem in bodies else None
    if folder.count('/') == 1 and folder.startswith('parts/') and stem.isdigit() and int(stem) >= OWN_FIRST:
        of, half = divmod(int(stem) - OWN_FIRST, OWN_STEP)
        return bodies[of] if of < len(bodies) and half < 2 else None
    return None


def finished(contents, code, outfits=()):
    """The files `contents` of a pack ({suffix or name: bytes}: pack.write's) of fighter `code` with those of improved/
    whole: each model and texture file of each body that is better in any of them, empty where it is the plain one's. A
    body with some of its files improved and others missing is a fault of the importer's (ValueError)."""
    bodies = [code, *outfits]
    named = {(code + name if name.startswith('.') else name): data for name, data in contents.items()}
    plain = {}
    for name in named:
        body = body_of(name, bodies)
        if body is not None and name.endswith(KINDS):
            plain.setdefault(body, []).append(name)
    out = {name: data for name, data in contents.items() if not name.startswith(FOLDER)}
    for body, names in plain.items():
        better = {n: named[FOLDER + n] for n in names if named.get(FOLDER + n, named[n]) != named[n]}
        missing = [n for n in names if FOLDER + n not in named]
        if better and missing:
            raise ValueError('%s: %s has no improved file, others of its body have' % (body, ', '.join(missing)))
        if better:
            out.update((FOLDER + n, better.get(n, b'')) for n in names)
    return out
