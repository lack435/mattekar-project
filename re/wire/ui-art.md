# UI element art and bitmap fonts

How the 2015 client turns the image and font records named by its UI layouts into pixels.
The record layouts are in [ui-layout-dat.md](ui-layout-dat.md); this note covers what the
client does with them. The client composites its windows in software into an A8R8G8B8
surface, so matching it means matching that integer and single-precision arithmetic. The
core implements these rules in `AcUiArt.h` (decoders) and `AcUiCanvas.h` (the canvas).

Out of scope here: text layout (line breaking, justification and selection, `GlyphList`),
the layout engine's element states and meter fills, the alpha-image media kind, and how
the composited UI surface reaches the screen.

## Surfaces the UI uses

An image media entry's file ID names a `0x06` RenderSurface, loaded with database type
`0xC` (`Graphic::Graphic`, VA `0x694E00`). `RenderSurface::Serialize` (VA `0x444640`)
reads the ID, the category, width, height, the pixel format and the payload size, then
the payload. It refuses a record whose payload size is not `width * height * bpp / 8`,
except for formats whose flags mark them as variable-size (the raw JPEG format).

In the installed portal DAT the UI's own category (6) holds three formats, and the font
atlases' category (10) holds one:

| Category | Format | Count | Notes |
|---:|---|---:|---|
| 6 | 21, A8R8G8B8 | 12726 | Little-endian words, alpha in the top byte |
| 6 | 20, R8G8B8 | 448 | Three bytes per pixel in memory order blue, green, red |
| 6 | 500, raw JPEG | 79 | Stored width and height are zero; the payload is a JFIF stream |
| 10 | 28, A8 | 86 | One coverage byte per pixel |

No UI or font surface uses a palette format (P8 or INDEX16) or a DXT format. The client
creates UI surfaces in the device's ARGB surface format (`RenderDevice::GetUISurfaceFormat`,
VA `0x54FE80`, the display's `pfARGBSurfaces`), and every blit kernel reads R8G8B8 with an
opaque alpha (`0xFF`), so an R8G8B8 image is indistinguishable from the same image with
alpha 255. The core decodes R8G8B8 and A8R8G8B8 to A8R8G8B8 words, keeps A8 as bytes and
hands JPEG streams on undecoded. The JPEG records are splash and character-creation art
rather than window art, and decoding them needs a JPEG codec outside the core.

A zero image ID clears the element's image (`MediaMachine::Update_Image`, VA `0x4659A0`).
A nonzero ID that does not load is replaced by a 32 x 32 placeholder
(`Graphic::SetToDefaultGraphic`, VA `0x694C90`): `0xFF4C4C66` (`RGBAColor(0.3, 0.3, 0.4, 1)`
truncated per channel by `RGBAColor::GetColor32`, VA `0x424000`), with columns and rows 29
to 31 filled white.

## Drawing an image

`MediaMachine::Update_Image` passes the media entry's draw mode to
`UIRegion::SetImageByDID` (VA `0x6A07E0`), which picks the blit mode:

| Media draw mode | Blit mode | Core |
|---:|---|---|
| 2 | `Blit_3Alpha` | `BlendColor` |
| 3 | `Blit_4Alpha` | `BlendAll` |
| any other | `Blit_Normal` | `Normal` |

`UIRegion::DrawSelf` (VA `0x6A0020`) draws the image once per dirty rectangle through the
tiling routine at VA `0x694A40` with the region's blit mode, its alpha modifier and its
tiling offset. Images are never scaled. Region pixel `(x, y)` takes image pixel
`((x - x0 + ox) mod w, (y - y0 + oy) mod h)`, where `(x0, y0)` is the region's origin,
`(ox, oy)` the tiling offset and `mod` the non-negative remainder. The routine blits the
image directly when the offset is zero and the region fits inside the image, and
otherwise walks whole tiles; both give the same pixels. Retail has no nine-slice: a framed
bar or window is a layout of child elements, each with its own image. The floating vitals
layout (`0x2100006C`) draws each meter as left, middle and right children 10, 130 and 10
pixels wide, and the 130-pixel middle tiles its image.

The alpha modifier byte is `_ftol(opacity * 255.0)` in double precision (truncation), as
`SurfaceWindow::BlitAndColor` (VA `0x4428B0`) computes it.

## The blit kernels

`SurfaceWindow::BlitAndColor` maps each surface format to a kernel format (A8R8G8B8 0,
X8R8G8B8 1, R8G8B8 2) and calls `SoftwareBlitAndColor` (VA `0x6612A0`). That selects a
kernel from the table at VA `0x834150`, indexed `(mode * 3 + source) * 3 + destination`,
and a tint kernel from the table at VA `0x834270`, indexed
`(mode * 3 + mask) * 3 + destination`. A blit copies `min(source, destination)` width and
height from the two windows' top-left corners. Every kernel leaves the destination
untouched when the alpha modifier is zero. With `m = modifier + 1`, the per-pixel rules
for an A8R8G8B8 destination are:

- **Normal** (VA `0x6613C0`, R8G8B8 source `0x661530`): the destination becomes the source
  pixel, alpha included. The modifier only matters when it is zero.
- **3Alpha** (VA `0x661660`, R8G8B8 source `0x661C50`): `a` is the source alpha, scaled to
  `(a * m) >> 8` unless `m` is 256. When `a` is 0 nothing changes. With weight `w = a + 1`,
  `w = 256` copies the source colour and keeps the destination alpha. Otherwise each colour
  channel becomes `d - (((d * w) >> 8) - ((s * w) >> 8))`, saturated to 0..255, and the
  destination alpha is kept.
- **4Alpha** (VAs `0x670C20` and `0x670CE0` dispatch on the SSE check at VA `0x6611C0`;
  the SSE body for an A8R8G8B8 source is at VA `0x66CD10`): `a`, `w` and the zero case as
  for 3Alpha. When `w` is 256 or the destination alpha is 0, the destination becomes the
  source pixel, alpha included. When the destination alpha is 255 the 3Alpha colour rule
  applies and alpha stays 255. Otherwise, with `c = destination alpha + 1` and coverage
  `k = c + w - ((c * w) >> 8)`, each colour channel becomes `d - (d - s) * w / k`, evaluated
  in single precision in that order and rounded to nearest even, and the alpha becomes
  `k - 1`.

Any SSE-capable CPU takes the SSE bodies. The pre-SSE body (VA `0x66CF50`) divides in
integers and truncates, so it can differ by one in a channel.

A tint (`SurfaceWindow::Color`, VA `0x442D10`) applies a constant colour through a mask.
For a 4Alpha tint with an A8 mask (kernel VA `0x66E2B0`) or the alpha byte of an A8R8G8B8
mask, the source pixel is `(coverage << 24) | colour RGB` and the modifier is the colour's
alpha byte. The 4Alpha rule then applies unchanged, so a transparent destination takes the
raw coverage as its alpha even when the colour is translucent.

## Fonts

`Font::Serialize` (VA `0x4437B0`) reads the record that
[ui-layout-dat.md](ui-layout-dat.md#images-and-bitmap-fonts) describes, with no alignment.
`Font::InitLoad` builds a character map (VA `0x4435D0`): it spans the lowest to the highest
listed code unit, starts zeroed, and stores each descriptor's index in order, so a later
duplicate wins.

`Font::GetCharDesc` (VA `0x4434C0`) truncates the code point to 16 bits. A unit inside the
map's span returns the descriptor the map names, so a unit no descriptor lists returns
descriptor 0. A unit outside the span retries as `?` (`0x3F`), and a font with no `?` in
its span draws nothing. `Font::GetCharWidth` (VA `0x443550`) adds the bearings as unsigned
bytes; the glyph draw below uses them signed.

## Drawing a glyph

`SurfaceWindow::DrawCharacter` (VA `0x442D30`) draws one glyph at `(x, y)` relative to the
text element's window and returns the pen advance. It returns 0 without drawing when no
descriptor resolves.

| Flag | Effect |
|---:|---|
| `0x1` | Advance by the font's maximum character width plus one |
| `0x2` | Subtract the font's baseline offset from the glyph's top |
| `0x1000` | Unless `0x1` is set: shift the glyph right by its leading bearing and advance by leading bearing + width + trailing bearing |
| `0x2000` | Skip the foreground atlas |
| `0x4000` | Draw the background (outline) atlas first |
| `0x8000` | Tint the atlas even when it is not A8 |
| `0x100` | Copy atlas alpha into the destination (used to build texture fonts; not in the core) |

Without `0x1` or `0x1000` the advance is the glyph width. The glyph's top is always
`y + top bearing`.

The atlas and destination rectangles come from the routine at VA `0x441620`. The atlas
rectangle is the glyph's atlas rectangle grown by the font's horizontal and vertical border
on each side. The destination rectangle grows the same way, except that its bottom grows by
the horizontal border rather than the vertical one. The destination is then clipped to the
text window's width and height, moving the atlas edges with it. When the foreground's
clipped atlas rectangle (no border) is empty, nothing is drawn and the advance is still
returned.

The text element's own window is clamped to the surface first, and `(x, y)`, the clip
width and height and every child rectangle are relative to the clamped window, so a window
that starts off the surface moves its text rather than cropping it. Each rectangle becomes a
child window (`SurfaceWindow::Attach`, VA `0x440F50`), clamped to its surface's bounds, not
its parent's. A clamped window keeps at least one pixel: its right
and bottom are at least 1 and its left and top at most one less than its right and bottom.
The blit then covers the smaller of the two windows from their top-left corners, so
clamping one side without the other shifts the glyph.

The background pass runs when the font has a background surface and `0x4000` is set. An A8
atlas, or any atlas with `0x8000`, is a 4Alpha tint with the background colour; another
format is a 4Alpha blit at full modifier. The foreground pass runs unless `0x2000` is set,
with the same choice and the text colour.

## Text and outlines

`UIElement_Text::DrawSelf` (VA `0x467D30`) runs a fill pass per line, preceded by an
outline pass when the element's outline bit (`0x10`) is set. The pen restarts at the line's start for each pass, newline
glyphs are skipped, and each glyph advances the pen by `DrawCharacter`'s return.

- Outline pass, font with a background atlas: one call per glyph with flags `0x7000` and
  the outline colour as the background colour.
- Outline pass, font without one: the glyph is drawn at the eight neighbouring offsets,
  rows `dy = -1, 0, 1` and within each `dx = -1, 0, 1`, skipping `(0, 0)`, with flags
  `0x9000`, the outline colour as the colour and `0xFF000000` as the background colour.
- Fill pass: flags `0x1000` with the text colour.

The core's `DrawUiTextLine` draws one line this way; positioning lines is the layout
engine's.

## Verification

The local differential runner's `--ui-art <dat-dir>` command calls the retail routines
above in the mapped client image on the installed DATs and compares them with the core:

- `SoftwareBlitAndColor` on random pixels for the three modes, both source formats and a
  spread of modifiers, and the 4Alpha tint with A8 and A8R8G8B8 masks;
- `RenderSurface::Serialize` and a Normal blit to A8R8G8B8 for every category 6 and 10
  surface;
- `Font::Serialize`, the character map and `Font::GetCharDesc` for every code unit of every
  font;
- `SurfaceWindow::DrawCharacter` for random glyphs, positions, windows, flags and colours
  on a random canvas, per font, and again with each outlined font's horizontal border
  widened by two (every installed font has equal borders, which hides the bottom-edge rule);
- the tiling routine at VA `0x694A40` for random regions, dirty rectangles, tiling offsets,
  modes and opacities over a sample of A8R8G8B8 UI images.

On the installed DATs it ran about 365,000 comparisons in 9 seconds with no mismatch. The
text element's outline passes are specified from the disassembly and tested on fixtures.
