# Portal restriction glyphs

The world tooltip's badges for a portal that can't be summoned (a hand holding a portal) or
can't be recalled or linked to (an arrow sweeping back into a portal). Each badge has three
white layers, each tinted from the theme on the rich tooltip's Badges line
(`FAcUiRichTooltipBadge`, `AcPortalGlyphs`):
- `<Glyph>Portal`: the portal, in `color.portal`;
- `<Glyph>Motif`: the hand or the arrow, in `color.text`;
- `<Glyph>Strike`: a bar across the portal alone, in `color.negative`.

The map's Recall button (#10120) draws the recall glyph whole, with no strike and no gap: `RecallPortal` in
`color.portal` and `RecallMotif` in `color.text`.

They are MIT-licensed and project-authored, promoted from the `portal-restriction-glyphs`
source in mattekar-art-lab. `provenance.json` records the source revision and digests, and
`python -m tools.interface_art.portal_glyphs` checks the bytes against it. No retail pixels
are inputs.

Only the 64 px exports are promoted. The tooltip draws them at 20 layout units, mipmapped.

Import as Texture2D into `/Game/Mattekar/UI/PortalGlyphs` as `T_PortalGlyph_<Name>`, with
the menu-bar glyphs' UI settings (`tools/interface_art/glyph_textures.py`). In editor Python,
`portal_glyphs.import_textures()` imports them, and `portal_glyphs.scrub_textures()`
strips the dev box's paths from their import data.
