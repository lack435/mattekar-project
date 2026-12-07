# Native object palette publication

ObjDesc palette ranges are decoded as described in [create-object.md](create-object.md).
The renderer consumes the applied palette, with a separate reference for each part.

## Retail composition

`CPartArray::DoObjDescChanges` (0x519D40) applies mesh replacements first,
texture changes second, and palette changes last. A part's original palette is
the first nonzero original palette among its GfxObj surfaces
(`CPhysicsPart::DetermineBasePal`, 0x50E750). A texture replacement changes its
image, rather than changing this original palette identity.
When a surface's DAT palette is zero, its initial indexed image supplies the
original palette (`CSurface::InitEnd`, 0x537140). Follow the ImgTex's image
reference to the P8 or INDEX16 RenderSurface's default palette; zero in the
surface record does not mean that the part is unpaletted.

`CPartArray::SetPalette` (0x519940) composes one palette from the ObjDesc base
and its ordered subpalette list. It assigns that palette only to parts whose
original palette equals the ObjDesc base. Placeholder parts with a different
base retain their own palette. The same composed palette is shared by all
matching parts.

Before composition, `Palette::InitLoad` (0x53EDC0) expands a 256-color DAT
palette to 2048 colors by repeating each color eight times. This applies to
base and replacement palettes. Palette-set ID lists are not color palettes
and are not expanded.

`Palette::Modify` (0x53EEC0) copies the half-open range
`[Offset, Offset + ColorCount)` from the replacement palette to the same range
of the destination. The source starts at Offset, not at index zero. Later
overlapping ranges replace the earlier colors. Both palettes must contain the
whole range. A sole full-range replacement can use the replacement palette
directly (`Palette::makeModifiedPalette`, 0x53F120).

The bridge publishes these applied colors as AcPalette and references them by
object and part in AcPalShift. Parts without a reference use their DAT palette.
This is shared by the world renderer, static recoloring and the paper doll.

## Native boundary

Use the player's direct portal DAT for base and replacement colors and for the
Setup/GfxObj/surface identities that select matching parts. A raw GfxObj has
one part. A Setup uses its ordered parts, after ObjDesc mesh replacement.
Surface records carry flags, an image and palette for image/clip-map surfaces,
or a solid color otherwise. Their first nonzero original palette selects the
part's base.

Publish only complete composed palettes, with bounded part references and the
existing palette truncation flag. Missing DAT records or invalid ranges must
not publish partial colors. Reuse cached unchanged compositions. A new ObjDesc
must invalidate the object's composition without recreating its actor. Leaving
the world clears palette counts along with the ordinary frame header. No
shared-memory format change is needed.

Local worn-item provenance uses the existing conservative coverage rule: prefer
one unique outerwear source, then one unique underlayer source; ambiguous
coverage has no source. Preserve a provenance-only part record when an item
changes colors without replacing the mesh.
