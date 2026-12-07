"""Imagegen prompts for Remastered signs: one art direction per culture plus a short per-sign spec.

The target (the reviewer's words): a long-time player and a new player both recognise at a glance what the sign
is. So the retail sign's content and layout are kept and only the rendering is new. What the clauses are for:

- "a texture ... edge to edge, no background, no perspective" -- the image is mapped straight onto the sign's
  own face; a picture of a sign on a post would be mapped as a picture.
- "keep every element in the same place and proportion" -- the layout is what a veteran recognises.
- Gharu'ndim "trace the calligraphy stroke for stroke": asked only to letter "Al-Arqas", imagegen replaced the
  plaque's Arabic-style word and flourishes with plain Latin letters; told to retrace each stroke, it kept them.
- The lettering line spells the name exactly; imagegen letters reliably when told the exact text.

References, in order: the retail art enlarged smoothly (a nearest-neighbour enlargement makes the model copy pixel
steps), then the culture's accepted sign (its gold), when one is set, for style only.

A sign's spec is a small object in its batch manifest:

    {"subject": "a row of rounded brown-red stone arches across green hills, a leafy tree on the right",
     "lettering": "Arwic", "notes": "the initial A sits in its own small square box at top left"}
"""

FIELDS = ('subject', 'lettering', 'notes')

_TEXTURE = (
    "A flat, front-on texture filling the whole image edge to edge -- it is mapped straight onto the sign's face in "
    "the game, so: no background, no post or frame beyond what the reference shows, no perspective, no cast "
    "shadows. The FIRST reference image is the original low-resolution art for this sign, enlarged and softened: "
    "its blur and pixel steps are resolution, not design. Content and layout follow it exactly -- keep every element "
    "in the same place and proportion, so a long-time player recognises it at a glance; only the rendering is new.")

_GOLD = (" The SECOND reference image is an accepted remaster from the same set: match its rendering, materials and "
         "weathering, but draw nothing from it.")

DIRECTION = {
    'aluvian': (
        "The sign: a painted cloth town banner for a medieval fantasy town, with a coloured border, a blackletter "
        "town name across the top whose first letter is an illuminated initial in its own small box, and a scene "
        "below. Style: hand-painted gouache and ink on weathered woven linen, visible cloth weave, faded and "
        "sun-worn, soft dye bleeding at edges, an illuminated-manuscript feel, muted natural pigments, readable from "
        "a distance."),
    'gharundim': (
        "The sign: a carved wooden town plaque for a desert fantasy town -- a round disc of pale sun-bleached wood "
        "ringed by small brass rivets, set on a square backing of rust-orange leather. The carving is calligraphy: "
        "trace the reference's calligraphy stroke for stroke, as a clean high-resolution recarving of the same "
        "composition, not new lettering -- every loop, dot, long horizontal stroke, flick and tail the reference has, "
        "in the same place, with the same thick, rounded, brush-like grooves tapering at their ends. Style: "
        "weathered desert woodwork, grain following the disc, grooves darkened with age and oil, warm and slightly "
        "faded colour, readable from a distance."),
    'sho': (
        "The sign: one face of a carved stone town marker for an East-Asian-inspired fantasy town (the image is "
        "twice as tall as wide) -- a weathered green-grey granite face with a slightly raised smooth central panel "
        "running top to bottom, the town name carved down the panel one letter above the next in a brush-stroke "
        "style that suggests East Asian calligraphy, cut into the stone and darkened. Style: ancient carved stone, "
        "lichen and moss in the crevices, rain-streaked, subtle chisel marks, natural muted colours as in the "
        "reference, readable from a distance."),
    'shop': (
        "The sign: the painted face of a hanging wooden shop sign in a low-fantasy medieval town -- a square panel "
        "of three vertical oak boards (their two joints at one third and two thirds of the width) painted with the "
        "shop's emblem, the same emblem as the reference, filling the panel as much as the reference's does. The "
        "reference's two dark iron hanging rings at the top are fittings, not paint: leave them out. Keep the "
        "reference's dark brown wood behind the emblem. Style: a sign-painter's hand-painted emblem in oils on "
        "weathered boards, bold readable shapes and strong outlines so the shop reads from across the street, "
        "worn and sun-faded paint, visible grain and small chips along the board edges, muted natural pigments."),
    'scroll': (
        "The sign: the name panel of a hanging parchment scroll in a fantasy town portal hall -- the destination's "
        "name centred on warm aged parchment in an ornate calligraphic script with swashy capitals and tendril "
        "flourishes, each letter filled with a muted leaf green and edged with a thin near-black ink outline, as in "
        "the reference. Trace the reference's letterforms, swashes and flourishes stroke for stroke at the same size "
        "and place, as a crisp hand-lettered sign-writer's piece, not a font. Style: real iron-gall ink edges, a "
        "slightly uneven green paint fill with a faint lighter highlight, warm tan parchment with soft mottled "
        "ageing, fine fibres and faint stains, matte and evenly lit, readable from across a room. No rods, frame or "
        "border: the parchment fills the image."),
    'portrait': (
        "The sign: the painted canvas inside a carved wooden picture frame in a fantasy portal hall, naming a "
        "destination by its creature or landmark -- the reference shows the subject in its own place, and the "
        "painting keeps that subject, pose, setting and framing so a long-time player knows it at a glance. Paint "
        "the creature or object from the fantasy game Asheron's Call as the reference shows it, with its colours, "
        "markings and silhouette, never a generic real-world animal or a different monster. Style: a painterly "
        "oil portrait on canvas with visible brushwork and fine canvas weave, rich but natural colour, soft "
        "directional light, the subject crisp and readable from across a room. The painting fills the image edge "
        "to edge: no frame, mount, border, caption or lettering."),
}


def build(spec, culture, gold=False):
    """The imagegen prompt for one sign; gold says the culture's accepted sign is the second reference."""
    if culture not in DIRECTION:
        raise ValueError(f'unknown culture {culture!r}: one of {", ".join(DIRECTION)}')
    unknown = sorted(set(spec) - set(FIELDS))
    if unknown:
        raise ValueError(f'unknown sign spec fields: {", ".join(unknown)}')
    if not spec.get('subject'):
        raise ValueError('sign spec needs a subject')
    parts = [_TEXTURE + (_GOLD if gold else ''), DIRECTION[culture], f"This sign shows: {spec['subject'].rstrip('.')}."]
    if spec.get('notes'):
        parts[-1] += f" {spec['notes'].rstrip('.')}."
    if spec.get('lettering'):
        parts.append(f'The lettering must spell exactly "{spec["lettering"]}".')
    return '\n\n'.join(parts)
