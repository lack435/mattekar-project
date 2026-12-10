"""Imagegen prompts for Remastered item icons: one fixed art direction plus a short per-icon object line.

The art direction was settled in the style-set round (16 icons across armour, weapons, jewellery, books,
gems, herbs and bottles). What each clause is for:

- "tiny renders of the game's own 3D item models ... grounded, low-fantasy" -- without it the model draws
  generic high-fantasy icons (it put Celtic knotwork on a plain mottled ring).
- "simple, clean forms" -- an earlier "chunky forms" thickened every thin object (spear, ring, bracelet).
- "stair-stepped edges are pixels, not shape; isolated dark pixels are artifacts" -- the model copied a key's
  pixel steps as geometry and built a notch from black pixels at a knife's tip.
- No colour words in the object line: colour comes from the reference, and where the two disagreed the model
  followed the words (a pale drumstick came out roasted). Remaining drift is corrected in post.py.
- An explicit orientation for anything whose up is not obvious from its silhouette: a pair of gauntlets came
  out upside down, and the checks cannot see that (checks.py, structure).

References, in order: the retail icon enlarged smoothly (images.soft_reference), the retail style sheet
(RETAIL_STYLE_BOARD, built from the player's DATs and never committed), and, once approved icons exist, a sheet
of approved remasters (the gold set) so later batches match them.

An icon's spec is a small object in its batch manifest:

    {"object": "a pair of blue studded gauntlets standing upright side by side",
     "orientation": "the fingers point up and the open cuffs are at the bottom",
     "opening": "the hole of the ring",
     "notes": "the grip is wrapped in red cord bands"}

Only ``object`` is required.

A spell batch (manifest ``kind: spell``) draws spell icons: painted emblems rather than renders of 3D items, so it has its own art direction and retail style sheet (RETAIL_SPELL_STYLE_BOARD); the object line names
the emblem. Its icons are what spell scrolls carry, so they are remastered before the scrolls, and a scroll can take
its spell's remastered icon as a reference (build's reference).

A character batch (manifest ``kind: character``, #7662) draws the Character window's skill, attribute and vital icons:
an emblem on a glossy orange sphere (skills) or a glowing figure or heart on a dark disc (attributes, vitals), 20 and
25 px in retail rather than 32, and opaque on black, which the pipeline keys out (images.clear_dark_surround). It has
its own art direction and style sheet (RETAIL_CHARACTER_STYLE_BOARD); the object line names the emblem and its backing.
"""

# The retail icons on the style sheet: a spread of categories, none of them icons being remastered from it.
RETAIL_STYLE_BOARD = (
    '0x060014AA', '0x06001369', '0x060014C0', '0x060016CC', '0x060027C0', '0x060026C1', '0x060019F7', '0x06005BFC',
    '0x0600605D', '0x06005A6E', '0x06001786', '0x06001C5E', '0x060017E5', '0x060018A3', '0x06005C4E', '0x06002A13',
)

# The spell style sheet: emblems of every kind (weapons, figures, hearts, elements, void), none of them a scroll.
RETAIL_SPELL_STYLE_BOARD = (
    '0x06001369', '0x06001370', '0x06001377', '0x0600137E', '0x06001382', '0x06001388', '0x060013B1', '0x060013C1',
    '0x06001CF4', '0x06001D79', '0x06002559', '0x06002726', '0x06002917', '0x060029B2', '0x06003426', '0x06006E62',
)

# The character style sheet: skills of every kind (combat, magic, trade, assessment), attributes and a vital. The
# set is only 47 icons, so these are remastered too; the sheet is for style, as the prompt says.
RETAIL_CHARACTER_STYLE_BOARD = (
    '0x060002C8', '0x060002C7', '0x06004C3B', '0x06000165', '0x0600016E', '0x06000133', '0x0600016D', '0x06001363',
    '0x06001364', '0x06001366', '0x060019E4', '0x06001A54', '0x06006E8C', '0x06007126', '0x06007128', '0x0600740C',
)

FIELDS = ('object', 'orientation', 'opening', 'notes')
KINDS = ('item', 'spell', 'character')

_REFERENCES = (
    "Remaster one inventory icon from Asheron's Call (1999). The FIRST reference image is the original 32x32 icon, "
    "enlarged and softened: redraw exactly that object. It is a tiny low-resolution image: its stair-stepped and "
    "blurry edges are pixels, not shape, and isolated dark or black pixels are shading artifacts, not notches, holes "
    "or extra parts -- read it for the object's design, proportions, pose and colours, and draw clean straight edges "
    "and smooth curves. The SECOND reference image is a sheet of other original icons from the same game, for style "
    "only -- do not draw anything from it.")

_GOLD = (
    " The THIRD reference image is a sheet of icons already remastered in the approved style: match their rendering, "
    "materials, lighting and outline, but do not draw anything from it.")

_DIRECTION = (
    "Art direction (Asheron's Call remastered): the original icons are tiny renders of the game's own 3D item "
    "models -- grounded, low-fantasy, functional objects with simple, clean forms and believable worn materials "
    "(forged iron and steel, leather, cloth, wood, bone, glass, gemstones); strong dyed colours set against dark, "
    "muted values. Remastered means: the same object as the original artists would render it today at high "
    "resolution -- same design, same level of ornament, same colours and colour placement as the first reference -- "
    "with crisp modern materials and lighting. Keep the original's proportions: thin parts stay thin (blades, shafts, "
    "bands, strings, rims), long parts stay long; do not thicken or shorten anything, and keep small details the "
    "original shows (small stones, bands, studs). It is NOT generic high-fantasy or mobile-game art: add no "
    "filigree, knotwork, runes, trim, borders, extra colours, sparkle, glow, gloss or exaggerated proportions that "
    "the original does not show. Soft key light from the upper left, matte to satin finish, overall value as dark as "
    "the original.")

_SPELL_REFERENCES = (
    "Remaster one spell icon from Asheron's Call (1999). The FIRST reference image is the original 32x32 icon, "
    "enlarged and softened: repaint exactly that emblem. It is a tiny low-resolution image: its stair-stepped and "
    "blurry edges are pixels, not shape, and isolated dark or black pixels are shading artifacts, not notches, holes "
    "or extra parts -- read it for the emblem's design, proportions, pose and colours, and paint clean straight edges "
    "and smooth curves. The SECOND reference image is a sheet of other original spell icons from the same game, for "
    "style only -- do not draw anything from it.")

_SPELL_DIRECTION = (
    "Art direction (Asheron's Call remastered): the original spell icons are small painted emblems of what the spell "
    "does -- a heart, a shield, a figure, a weapon, a bolt or swirl of an element -- in bold, saturated colours. "
    "Remastered means: the same emblem as the original artists would paint it today at high resolution -- same "
    "design, same colours and colour placement, same outline -- with crisp, clean shading and edges. Keep the original's "
    "proportions: thin parts stay thin, and keep small details the original shows. It is NOT generic high-fantasy "
    "or mobile-game art: add no filigree, runes, borders, extra colours, sparkle, glow, gloss or photographic "
    "detail that the original does not show. It must read clearly at a glance on a spell bar.")

_SPELL_PRESENTATION = (
    "Presentation: the emblem alone, in the same pose, orientation and position as the original, filling the square "
    "as much as the original does; crisp silhouette with the original's outline and no pale rim or halo round it; the "
    "background exactly as in the original -- fully transparent where the original's is transparent, and any opening that passes right through "
    "the emblem{opening} stays fully transparent; no shadow, no extra border, no text. It must still read as the "
    "original when shrunk to 32x32.")

_CHARACTER_REFERENCES = (
    "Remaster one skill icon from Asheron's Call (1999), from the character sheet. The FIRST reference image is the "
    "original small icon, enlarged and softened: repaint exactly that emblem on its round backing. It is a tiny "
    "low-resolution image: its stair-stepped and blurry edges are pixels, not shape, and isolated dark or black "
    "pixels are shading artifacts, not notches, holes or extra parts -- read it for the design, proportions, pose and "
    "colours, and paint clean straight edges and smooth curves. The SECOND reference image is a sheet of the original "
    "skill, attribute and vital icons from the same game, for style only -- do not draw anything from it.")

_CHARACTER_DIRECTION = (
    "Art direction (Asheron's Call remastered): each original skill icon is a small painted emblem of the skill -- a "
    "shield, a weapon, a tool, a book, a figure, a creature -- set on a glossy orange sphere, and each attribute and "
    "vital icon is a glowing figure or a heart on a dark round disc. Remastered means: the same emblem on the same "
    "sphere or disc as the original artists would paint it today at high resolution -- same design, same colours and "
    "colour placement, same light on the sphere -- with crisp, clean shading and edges. The emblem stays as large as "
    "the original's, and any part of it that reaches past the sphere's edge does so exactly as in the original. Keep "
    "the original's proportions: thin parts stay thin, and keep small details the original shows. It is NOT generic "
    "high-fantasy or mobile-game art: add no filigree, runes, borders, rims, extra colours, sparkle, glow, gloss or "
    "photographic detail that the original does not show. It must read clearly at a glance beside a line of text.")

_CHARACTER_PRESENTATION = (
    "Presentation: the emblem on its sphere or disc alone, in the same pose, orientation and position as the "
    "original, filling the square as much as the original does; crisp round silhouette with no pale rim or halo "
    "round it; fully transparent background everywhere outside the sphere or disc and the parts of the emblem that "
    "reach past it, and any opening that passes right through{opening} stays fully transparent; no shadow, no extra "
    "border, no text. It must still read as the original when shrunk to 24x24.")

# What refine and edit ask to keep of the background and outline, by kind. Each names the transparent background:
# a refine that only said "the background as it is" came back opaque.
KEEP = {'item': 'the fully transparent background and the thin dark outline',
        'spell': "the fully transparent background around the emblem and the original's outline",
        'character': 'the fully transparent background around the sphere or disc, and its round outline'}

_PRESENTATION = (
    "Presentation: the object alone, in the same pose, orientation and position as the original, filling the "
    "square as much as the original does; crisp silhouette with a thin dark outline; fully transparent background, "
    "and any opening that passes right through the object{opening} stays fully transparent; no shadow, no border, "
    "no text. It must still read as the original when shrunk to 32x32.")


_REFERENCE = (
    " The {ordinal} reference image is the remastered icon of the symbol this icon shows small (a scroll shows its "
    "spell's emblem): paint that symbol as it is drawn there, in its shapes and colours, at the size and place the "
    "first reference shows it.")

# A skill or attribute icon's emblem is often its mastery spell's, already remastered: the drawing comes from that
# spell icon, but the colours from the skill's own, as the spell versions are often recoloured (blue steel weapons).
_CHARACTER_REFERENCE = (
    " The {ordinal} reference image is the remastered spell icon of the same emblem: paint the emblem as it is drawn "
    "there -- its shapes, materials and rendering -- but in the colours, size and place the first reference shows it, "
    "on the first reference's sphere or disc.")


def reference_sentence(ordinal, kind='item'):
    """What the reference icon is, named by its place among the images given (THIRD, FOURTH; SECOND on a refine)."""
    return (_CHARACTER_REFERENCE if kind == 'character' else _REFERENCE).format(ordinal=ordinal).strip()


def build(spec, gold=False, kind='item', reference=False):
    """The imagegen prompt for one icon; gold says a sheet of approved remasters is the third reference, kind is the
    batch's (item, spell or character), and reference that the remastered icon of the symbol it shows comes last."""
    if kind not in KINDS:
        raise ValueError(f'unknown icon kind {kind!r}: one of {", ".join(KINDS)}')
    unknown = sorted(set(spec) - set(FIELDS))
    if unknown:
        raise ValueError(f'unknown icon spec fields: {", ".join(unknown)}')
    if not spec.get('object'):
        raise ValueError('icon spec needs an object')
    subject = f"Object: {spec['object'].rstrip('.')}."
    if spec.get('orientation'):
        subject += (f" ORIENTATION (important): {spec['orientation'].rstrip('.')}, exactly as in the first "
                    "reference.")
    if spec.get('notes'):
        subject += f" {spec['notes'].rstrip('.')}."
    opening = f" ({spec['opening']})" if spec.get('opening') else ''
    references, direction, presentation = {
        'item': (_REFERENCES, _DIRECTION, _PRESENTATION),
        'spell': (_SPELL_REFERENCES, _SPELL_DIRECTION, _SPELL_PRESENTATION),
        'character': (_CHARACTER_REFERENCES, _CHARACTER_DIRECTION, _CHARACTER_PRESENTATION)}[kind]
    symbol = ' ' + reference_sentence('FOURTH' if gold else 'THIRD', kind) if reference else ''
    return '\n\n'.join((references + (_GOLD if gold else '') + symbol, subject, direction,
                        presentation.format(opening=opening)))
