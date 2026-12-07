"""Imagegen prompts for Remastered portable items (ADR 0045): one template per visual tier.

The ladder was set from a test batch of weapons, a shield and casters (art-lab pilot notes):

- ``common`` -- the bulk of the catalogue. The same item made by a master craftsman: one signature
  feature, detail where a player looks, the outline held within about five percent.
- ``high`` -- higher-level loot. Legendary and lavishly ornate, the outline still held.
- ``endgame`` -- end-game and named loot. Legendary plus adornments that break the silhouette, with the
  core identity (item type, primary part, length, grip) locked.

Guards learned from the batch apply to every tier: colours stay in the retail regions (the game
recolours the item from them), no part is added or removed (an extra band is a new colour region), and
the render is a flat base-colour reference. Every tier is paired with a blurred retail render and told to
take only proportions, parts and colour regions from it: given the sharp render, imagegen traced the 1999
polygon kinks and painted textures (batch 07). End-game adornments are chunky and rigid (a wielded item is
one rigid mesh, and thin chains do not survive model generation) and take the colour of the part they sit
on.

An item spec is a small JSON object kept with the item's art:

    {"name": "Long Sword", "view": "front",
     "description": "A straight double-edged steel blade ...",
     "signature": "a crossguard with sculpted, flared terminals ...",
     "proportions": "the blade is about four fifths of the overall length ...",
     "primary": "a straight double-edged blade",
     "grip": "the one-hand grip between the guard and the pommel",
     "colours": "bright steel blade, brass-yellow crossguard and pommel, dark brown leather grip"}

``grip`` is omitted for items that are not held by a grip (shields, orbs, props). The optional ``sharp`` and
``smooth`` name the reference's deliberate angles (a sharp bend, a point, a spur) and the facets that only stand in
for curves (a polygonal bone, a kinked arc), so the concept keeps the first crisp and rounds the second. ``view`` names the
reference render the prompt is paired with. ``"charms": true`` lets a special end-game item carry charms on
chains; they come out of model generation rough, so set it only for an item worth cleaning up in Blender.
"""
import json

TIERS = ('common', 'high', 'endgame')

REQUIRED = ('name', 'view', 'description', 'signature', 'proportions', 'primary', 'colours')

# "No glowing effects" keeps glow out of the concept, whose colours become the payload's base colour: the game itself
# draws the parts that stand in for a translucent or luminous retail surface as glowing glass (the payload's surface
# tags, AcItemReplacement's finishes), so a retail crystal still glows and a painted glow would only flatten it.
_STYLE = {
    'common': (
        "Remaster this Asheron's Call game item for Mattekar. Treat the reference as a crude low-poly placeholder "
        "for a finer object and interpret what it was meant to be: the same item, as a master craftsman would make "
        "it for a modern fantasy game. It must read as a clear, exciting upgrade at a glance -- more characterful "
        "and far more finely made -- while staying believable and functional, not ornate high fantasy. Spend the "
        "detail where a player looks and give the item one memorable signature feature that fits its shape. Use "
        "sculpted transitions, chased and relief-engraved metal, fluting, forged and hammered surfaces, layered "
        "wraps and bindings, shaped rivets, fine inlay in the item's own materials. Keep decoration to about a "
        "third of each surface and leave the rest plain. No gems, glowing effects, skulls or wings."),
    'high': (
        "Remaster this Asheron's Call game item for Mattekar as a legendary version of itself: the same item "
        "reimagined as a masterwork for a high-fantasy game, lavishly ornate and dramatic, the kind of item a hero "
        "is remembered for. Treat the reference as a crude placeholder and push its design as far as it will go "
        "while it is still recognisably this item. Sweep and sculpt every form: elaborate relief and filigree, "
        "and make the item's existing collars, guards, caps and fittings dramatic and sculpted, with ornamental "
        "flourishes, layered bindings and elaborate wraps -- refining the parts it has, not adding new ones. No "
        "glowing effects."),
    'endgame': (
        "Remaster this Asheron's Call game item for Mattekar as a legendary version of itself: the same item "
        "reimagined as a masterwork for a high-fantasy game, lavishly crafted and dramatic. Treat the reference as "
        "a crude placeholder. Go beyond its outline: the item may wear adornments that break the silhouette -- "
        "chunky, rigid additions attached to it such as sculpted crests and fins, swept flanges, flared or layered "
        "guards, spurs, and crowns or cages around its ends. Each adornment is solid and takes the colour of the "
        "part it is attached to"),
}

# The end-game style ends with one of these. Special items may carry charms on chains: they do not survive
# model generation cleanly, so a spec opts in only for an item worth cleaning up by hand afterwards.
_CHARMS = ". It may also carry a few charms hanging on short chains, in the item's own metals. No glowing effects."
_NO_CHARMS = "; no chains, hanging charms, cords or thin wires. No glowing effects."

VIEWS = ('front', 'back', 'left', 'right', 'threequarter')

_IDENTITY = {
    'common': (
        "Keep the overall outline, length and width within about five percent of the reference and keep each part "
        "where it is: {proportions}. Secondary shapes may change their profile within that outline; add no new "
        "protruding parts."),
    'high': (
        "Keep the item's layout -- {primary} in the same place and proportion, its overall length, and every part "
        "where it is: {proportions}. Secondary shapes may grow and change, but the outline stays the item's."),
    'endgame': (
        "It must still read instantly as this item. Keep its core identity intact: the same kind of item, "
        "{primary} in the same place and proportion, its overall length, and every original part still present."),
}

_GRIP = " Keep {grip} exactly where it is and clear of decoration so a hand can hold it."

_PARTS = {
    'common': " Do not add or remove parts: keep the same number of bands, bosses, straps and flanges as the reference.",
    'high': " Do not add or remove parts: keep the same number of bands, bosses, straps and flanges as the reference.",
    'endgame': (" Add no extra bands, bosses or straps: adornments are separate pieces attached to the item, not more "
                "of its original parts."),
}

# Low-poly retail meshes mix deliberate angles (a sharp bend, a point, a spur) with facets that only stand in
# for curves. A spec names which is which: ``sharp`` stays crisp, ``smooth`` becomes curves.
_SHARP = " Keep these deliberate angles crisp and exact: {sharp}."
_SMOOTH = (" Make each of these one continuous curve, with rounded sections and no corner, angle or crease left "
           "anywhere along it, since its facets only come from the low polygon count: {smooth}.")

# Imagegen traces whatever the reference shows, polygon edges and painted texture included, so the reference
# is a blurred render (pipeline refs writes <setup>_<view>_soft.png) and the prompt says what to take from it.
_REFERENCE = (
    "The reference image is a deliberately blurred render of a 1999 model built from about a hundred triangles "
    "and one small painted texture; this concept is for a modern model with many thousands of triangles and "
    "high-resolution materials. Take only the item's proportions, its parts, their layout and where each colour "
    "sits from the reference, and invent all the shape and surface detail fresh: do not trace its straight "
    "polygon segments, hard kinks, boxy blocks or flat painted texture. Every curve the old model builds from "
    "straight segments becomes one smooth, continuous curve, with rounded sections, bevelled edges and true "
    "material detail (wood grain, forged and chased metal, cut stone and crystal), sharp and finely made, so "
    "that beside the old model it is obviously a modern remaster.")

_COLOUR = (
    "Keep every part in the colour it has in the reference, because the game recolours the item from those colour "
    "regions: {colours}. Do not introduce new colours or new inset stones.")

_RENDER = (
    "A product reference for 3D modelling: orthographic, the same {view} view, orientation and scale as the "
    "reference image, centered{room}. Flat, even, shadowless lighting like a base-colour texture: no specular "
    "highlights, reflections, rim light, ambient-occlusion darkening or cast shadows. Plain flat light grey "
    "background. No text, no other objects.")


def build(spec, tier):
    """The imagegen prompt for an item spec at a visual tier."""
    if tier not in TIERS:
        raise ValueError(f'tier must be one of {", ".join(TIERS)}')
    missing = [key for key in REQUIRED if not spec.get(key)]
    if missing:
        raise ValueError(f'item spec is missing {", ".join(missing)}')
    if spec['view'] not in VIEWS:
        raise ValueError(f'view must be one of {", ".join(VIEWS)} (the reference renders)')
    item = f"Item: {spec['name']}. {spec['description']}"
    if tier == 'common':
        item += f" Signature: {spec['signature']}."
    identity = _IDENTITY[tier].format(**spec) + _PARTS[tier]
    if spec.get('grip'):
        identity += _GRIP.format(grip=spec['grip'])
    if spec.get('sharp'):
        identity += _SHARP.format(sharp=spec['sharp'])
    if spec.get('smooth'):
        identity += _SMOOTH.format(smooth=spec['smooth'])
    room = ', with room around it for the adornments' if tier == 'endgame' else ''
    view = 'three-quarter' if spec['view'] == 'threequarter' else spec['view']
    style = _STYLE[tier]
    if tier == 'endgame':
        style += _CHARMS if spec.get('charms') else _NO_CHARMS
    return '\n\n'.join((style, item, identity, _COLOUR.format(**spec),
                        _RENDER.format(view=view, room=room), _REFERENCE))


def load(path):
    with open(path, encoding='utf-8') as handle:
        return json.load(handle)
