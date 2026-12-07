# Mattekar brand

The identity is **the Codex**: an old bestiary page -- vellum, ink, horn gold and the
eye's red -- set in IM Fell. It nods to the age of Asheron's Call (the 1999 manual and
lore books) while being built with modern tools.

## Marks

| File | What | Use |
|---|---|---|
| `mattekar_emblem_three_quarter.svg` | The mattekar, three-quarter view | **Primary mark**: site header, splash, icons from 48px up |
| `mattekar_emblem_front.svg` | Front view, symmetrical | Seals, stamps, centred layouts |
| `mattekar_emblem_profile.svg` | Side view, head low | Banners, plates, the 404 page |
| `mattekar_monogram.svg` | The Mask M on its ink tile | Favicon and icons at 32px and below; the in-game menu bar |
| `mattekar_monogram_ink.svg` | The Mask M in ink alone, eyes cut out | Light grounds, print, one-colour use |
| `mattekar_wordmark.svg` | "Mattekar" in IM Fell English SC, outlined | Beside or under the emblem |
| `mattekar_splash.svg` | Game/editor splash | Source for the splash BMPs |

The emblems are **traced, not drawn**: `tools/brand/trace_mattekar.py` cuts the creature
out of the studio renders in `source/`, splits it into flat layers (fur, shade, ink,
hoof sheen, horn, eyes) and traces each to vector. Proportions therefore come straight
from the art. To change the creature, replace a render (same plain grey backdrop) and
re-run the tracer; do not hand-edit the traced paths.

On title surfaces (the website's masthead, the splash, Setup's sidebar, character select)
the name is **Project Mattekar** (ADR 0007): a small "Project" kicker in IM Fell English SC,
about a third of the wordmark's size, tracked wide (0.3 em) and centred over it in the eye's
red, so the mark still reads Mattekar. On an ink ground the red is the eye glint, since the eye
itself is too dark there. `mattekar_wordmark.svg` stays the bare name.

Below 32px the emblem turns to mush -- use the monogram. Give any mark clear space of
at least the height of its horns.

## The monogram -- the Mask M

The mattekar seen head-on, drawn as an M: its horns are the outer strokes, its snout the
V, and the cleft in its brow the valley. Unlike the emblems it is **constructed, not
traced** -- it has to hold at 16px -- so its geometry lives in `tools/make_brand_assets.py`
(the half-outline under "the monogram"; the right half is mirrored). Change it there.

- **Its home is the ink tile:** the fur-white head on ink, eyes in the ember glint. This is
  every icon at 32px and below, and the favicon. From 48px up the icons keep the traced
  emblem on its vellum tile.
- **At icon sizes the eyes are pixels.** The drawn almonds would only smudge, so each icon
  gets its own whole-pixel eyes: one pixel apiece at 16px, a 2x1 slit at 24 and 32px. The
  site's SVG favicon uses the 16px ones, which stay whole pixels at 32px too.
- **One colour:** on vellum or in print use `mattekar_monogram_ink.svg` (ink, eyes cut out).
  Do not set the monogram in horn gold on vellum: at 1.8:1 it disappears.
- Minimum size 16px. Clear space around it: at least the height of one eye.

## Palette -- taken from the beast

| Name | Hex | Role |
|---|---|---|
| Snowfield | `#efe5cf` | Page ground (vellum) |
| Fur | `#f6eedb` | Panels, emblem fur |
| Hoof | `#2a2017` | Ink: text, outlines, dark splash ground |
| Hide | `#5a4630` | Captions, secondary text |
| Horn | `#c9a86a` | Gilt rules, horns |
| Eye | `#8e2a1e` | Links and the single accent |

Emblem tints: fur shade `#d6c8a8`, hoof sheen `#6b6056`, eye glint `#e0662c` (the eye
glint also lights the monogram's eyes).

The palette and tints are also data: `PALETTE` in `tools/make_brand_assets.py` is the
source, written to `codex_palette.json` here and to `ue/Content/Mattekar/UI/Theme/`.

On a dark ground, set the emblem on a vellum plate (as the splash does): its ink hooves
and outline disappear into ink.

## Type

- **IM Fell English SC** -- wordmark, headings, navigation.
- **IM Fell English Italic** -- taglines, captions.
- **EB Garamond** -- running text (web).

IM Fell is under the SIL Open Font License; the fonts and licence are in
[`assets/fonts/`](../fonts/). The brand build outlines the type, so no fonts are
needed at render time. The game sets its window titles, tabs and shell headings in IM
Fell English SC too (ADR 0046): `tools/make_brand_assets.py` copies the TTF from
`assets/fonts/` into `ue/Content/Slate/Fonts/Mattekar/` (see
[`tools/brand_fonts.py`](../../tools/brand_fonts.py)), so edit it here, never there.

## Rebuilding

```
py tools/make_brand_assets.py          # icons, splash BMPs, monogram/wordmark/splash SVGs
py -m pip install -r tools/brand/requirements.txt
py tools/brand/trace_mattekar.py       # only when a render in source/ changes
```

`make_brand_assets.py` writes the exe icon (`ue/Build/Windows/Application.ico`, which the
`Mattekar.exe` front door also carries), the wizard icon (`wizard/Assets/mattekar.ico`) and its
emblem (`wizard/Assets/emblem.png`), the game's emblem for the pre-world
(`ue/Content/Slate/Brand/Mattekar/mattekar_emblem.png`, a clear 512 px square the game sets on a
vellum page), both splash BMPs (`ue/Content/Splash/`), the monogram SVGs and the previews here. Its dependencies (Pillow, fonttools, resvg-py) are installed by
`setup.bat`.

## The setup app

`MattekarSetup.exe` (`wizard/`) wears the Codex as the website does: a vellum page with an ink
sidebar after the splash (gilt double rule, the emblem on a vellum plate, the "Project" kicker
over the wordmark, and the tagline), IM Fell English SC headings over a gilt rule, Fira Sans for text and buttons, and the
eye's red for links and errors. It reads `codex_palette.json` itself (embedded at build time;
XAML names colours by palette name, `{c:Codex hoof}`) and the faces from `assets/fonts/`, so a
palette change reaches it with no copy to update. `MapArtifactDownloaderTests.exe render-screens
<dir>` (in `wizard/tests`) draws every setup page and dialog to PNG for review.
