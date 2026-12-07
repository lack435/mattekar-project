"""Imagegen prompts for Remastered placed props: the furniture and tableware the world sets in rooms and on tables.

A prop is drawn in one view, three-quarter from slightly above (blender_prop_render.py), the way a player sees it
on a table or a floor. Its references, in order:

- the retail Setup, blurred (``retail_threequarter_soft.png``): proportions, parts and where each colour sits;
- the current Remastered prop when one exists (``placed_threequarter.png``): the design the remaster keeps, since
  those props were accepted and the rest of the world is built around them;
- the batch's gold concept when one is set: the style every prop of the family shares.

Props share one look per family (a batch's ``style``), so a mug, a goblet and a plate read as one household's
tableware. A placed prop's model is also drawn for the matching portable item when one is held or dropped, and
the game recolours an item from its retail colour regions, so the colour guard of the item prompts applies.

Two rules hold for every prop (the reviewer's direction, batch 01):

- **Facets are technology, not design.** A 1999 prop is built from a few dozen triangles, so its flat sides and
  corners stand for round and curved forms: a five-sided bowl is a round bowl, a square foot a round foot. The
  concept rounds them unless the spec's ``sharp`` names an angle as deliberate (a tray meant to be hexagonal, a
  crate's corners). When it is unclear, generate a version each way and let the reviewer pick.
- **Town goods are town-made.** The world's everyday things are made with simple tools and primitive materials
  by ordinary workers, not master craftsmen: hand-thrown, hand-hammered and hand-carved, a little uneven and
  lopsided, never machine-perfect.

A prop spec carries ``name``, ``description`` (read off the renders) and ``colours`` (the retail regions), and
optionally ``signature`` (one memorable feature), ``keep`` (what of the current prop must survive) and ``sharp``
(the angles that are deliberate). The pipeline adds two references a spec asks for: more retail views when the
three-quarter view hides how the parts sit (the ewer's handle read as a spout), and none of the placed prop when
the remaster should follow retail instead (the reviewer found the placed bottle had strayed too far from it).
"""
FIELDS = ('name', 'description', 'colours', 'signature', 'keep', 'sharp')
# The peoples whose towns set a prop's style (the reviewer: the Gharu'ndim flagon is not generic fantasy).
HERITAGES = ('aluvian', 'gharundim', 'sho', 'viamontian')
_PEOPLE = {'aluvian': 'the Aluvians', 'gharundim': "the Gharu'ndim", 'sho': 'the Sho', 'viamontian': 'the Viamontians'}
REQUIRED = ('name', 'description', 'colours')

_STYLE = (
    "Remaster this Asheron's Call prop for Mattekar: an object that stands in a room of the game world. Make it the "
    "same object as a believable physical thing for a modern fantasy game, made the way such things are made in a "
    "frontier town: by ordinary workers with simple tools and primitive materials, not by a master craftsman. It "
    "is hand-thrown, hand-hammered or hand-carved, so it is a little uneven: a slightly wavering rim, a body a touch "
    "lopsided, hammer marks and tool marks, glaze that pools and thins, never machine-perfect or perfectly "
    "symmetrical. Give it real materials, honest construction (joints, rivets, rolled rims, grain and glaze) and "
    "the wear of daily use. It is everyday, practical and sturdy: no ornament beyond what such a maker would add. "
    "No gems, glowing effects, skulls, wings or text.")

# A fixture (grade 'fixture'): a hall's centrepiece that players look up at -- the batch-17 hanging coal braziers.
# The reviewer wants these to impress, so the tableware's "ordinary workers, a little wonky" brief would undersell them.
GRADES = ('', 'fixture')
_FIXTURE = (
    "Remaster this Asheron's Call prop for Mattekar: an important fixture that stands in a hall of the game world "
    "and that players notice. Make it the same object as a believable physical thing for a modern fantasy game, "
    "made by a master smith or mason for the place it stands in: heavy, purposeful and finely crafted, with rich, "
    "readable detail at every scale -- forged and hammered metal with crisp plates, rivets, rolled rims and joints, "
    "real material texture, and the honest wear, soot and age of long use, never machine-perfect. Coals, embers and "
    "flames it holds may glow. No gems, skulls, wings or text.")

_FAMILY = "Every prop in this set belongs to one world and shares its look: {style}."
_HERITAGE = "This is a prop of {people}, one of the game world's peoples, and has their look: {style}."

_PLACED = (
    "The second reference is the current model of this prop in the game, a clean but plain placeholder. It sets the "
    "design: keep its form, its parts and how they are built ({keep}), and give it the material detail and finish "
    "it lacks.")
_PLACED_DEFAULT_KEEP = 'its silhouette and every part where it is'

_VIEWS = (
    "The next {count} references are the same blurred old model seen from other sides ({names}): use them to read "
    "where each part is and which way it faces, and draw only the three-quarter view.")

_GOLD = "The last reference is an approved prop from this set: match its rendering, finish and level of detail."

_IDENTITY = (
    "Keep the overall outline, height and width within about five percent of the reference and keep each part where "
    "it is. Do not add or remove parts: the same number of bands, handles, feet, lids and straps. The prop stands "
    "alone: no table, cloth or other objects beside it, and nothing in it that the reference does not show.")

_COLOUR = (
    "Keep every part in the colour it has in the reference, because the game recolours it from those colour "
    "regions: {colours}. Do not introduce new colours or inset stones.")

_RENDER = (
    "A product reference for 3D modelling: orthographic, the same three-quarter view from slightly above, "
    "orientation and scale as the reference, centered. Flat, even, shadowless lighting like a base-colour texture: "
    "no specular highlights, reflections, rim light, ambient-occlusion darkening or cast shadows. Plain flat light "
    "grey background. No text.")

_REFERENCE = (
    "The first reference is a deliberately blurred render of the 1999 model, built from a few dozen triangles and "
    "one small painted texture. Take only the prop's proportions, its parts, their layout and where each colour sits "
    "from it, and invent the shape and surface detail fresh: every curve the old model builds from straight "
    "segments becomes one smooth, continuous curve. Its few triangles were a limit of 1999 technology, not the "
    "design: its flat sides and corners stand for round and curved forms, so make a bowl, a foot, a rim or a body "
    "round or oval where the old model is faceted.")

_SHARP = "These angles are deliberate and stay crisp, not rounded: {sharp}."


def build(spec, style='', placed=False, gold=False, views=(), heritage='', grade=''):
    """The imagegen prompt for a prop spec. The references follow the retail render in this order: the placed prop
    (placed), more retail views (views, their names), the batch's gold (gold). A 'fixture' grade asks for a master
    maker's showpiece instead of town-made goods."""
    missing = [key for key in REQUIRED if not spec.get(key)]
    if missing:
        raise ValueError(f'prop spec is missing {", ".join(missing)}')
    item = f"Prop: {spec['name']}. {spec['description']}"
    if spec.get('signature'):
        item += f" Signature: {spec['signature']}."
    parts = [_FIXTURE if grade == 'fixture' else _STYLE]
    if style:
        line = _HERITAGE if heritage in _PEOPLE else _FAMILY
        parts.append(line.format(style=style.rstrip('.'), people=_PEOPLE.get(heritage, '')))
    parts += [item, _IDENTITY, _COLOUR.format(colours=spec['colours']), _RENDER, _REFERENCE]
    if spec.get('sharp'):
        parts.append(_SHARP.format(sharp=spec['sharp'].rstrip('.')))
    if placed:
        parts.append(_PLACED.format(keep=spec.get('keep') or _PLACED_DEFAULT_KEEP))
    if views:
        parts.append(_VIEWS.format(count=len(views), names=', '.join(views)))
    if gold:
        parts.append(_GOLD)
    return '\n\n'.join(parts)
