#!/usr/bin/env python3
"""Generate the Mattekar brand assets (icons, splash, previews) from the brand sources.

The identity is the "Codex" look (ADR 0007, 2026-09 amendment): an old bestiary
page -- vellum, ink, horn gold, the eye's red -- with IM Fell for type. Sources:

    assets/brand/mattekar_emblem_<view>.svg   the creature, traced from studio renders
                                              by tools/brand/trace_mattekar.py
    assets/fonts/IMFellEnglishSC-Regular.ttf  wordmark and splash type (outlined here, so
    assets/fonts/IMFellEnglish-Italic.ttf     no system fonts are needed to build)

The monogram (the Mask M) is constructed below. This script composes it, the wordmark and
the splash as SVG (also written to assets/brand/ as sources for the website and print) and
rasterizes everything with resvg:

    py tools/make_brand_assets.py

Outputs (committed):
    ue/Build/Windows/Application.ico       packaged-game exe icon (UBT picks it up)
    ue/Content/Splash/Splash.bmp           packaged-game startup splash
    ue/Content/Splash/EdSplash.bmp         editor startup splash (UE reads this fixed
                                           name; same art as the game splash)
    wizard/Assets/mattekar.ico             setup wizard window/exe icon
    wizard/Assets/emblem.png               the emblem alone, for setup's sidebar and dialogs
    ue/Content/Slate/Brand/Mattekar/mattekar_emblem.png
                                           the emblem centred on a clear 512 px square, for
                                           the game's pre-world (its vellum plate is drawn in-game)
    ue/Content/Slate/Brand/Mattekar/mattekar_emblem_mono.png
                                           its silhouette in plain white on the same square,
                                           tinted per symbol by the brightness calibration
    assets/brand/mattekar_monogram.svg     the Mask M on its ink tile (favicon, small icons)
    assets/brand/mattekar_monogram_ink.svg the Mask M in ink alone (light grounds, print)
    assets/brand/mattekar_wordmark.svg     "Mattekar" in IM Fell English SC, outlined
    assets/brand/mattekar_splash.svg       the splash, as a source
    assets/brand/mattekar_mark_1024.png    icon tile preview
    assets/brand/mattekar_splash.png       splash preview (same pixels as the BMP)
    assets/brand/mattekar_splash_rtx.bmp   the splash with the NVIDIA RTX attribution, which
                                           the player bundle ships when it ships NVIDIA's
                                           runtime (tools/make_product_bundle.py)
    assets/brand/codex_palette.json        the Codex palette (PALETTE below) as data
    ue/Content/Mattekar/UI/Theme/codex_palette.json
                                           the same bytes, staged for the in-game theme
    ue/Content/Slate/Fonts/Mattekar/*.ttf  the game's faces, byte copies of assets/fonts
                                           (tools/brand_fonts.py lists them)

Requires: Pillow, fonttools, resvg-py (all provisioned by setup.bat).
"""

import io
import math
import os
import shutil
import sys

import resvg_py
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont
from PIL import Image

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BRAND = os.path.join(REPO, "assets", "brand")
FONTS = os.path.join(REPO, "assets", "fonts")

# The repo's one JSON writer (the harness's writer guard rejects any other json.dump in tools/).
sys.path.insert(0, os.path.join(REPO, "ue", "Tools"))
from manifest_io import write_json_atomic  # noqa: E402

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import brand_fonts  # noqa: E402

# Codex palette -- taken from the beast (assets/brand/README.md): name -> (hex, role).
PALETTE = {
    "snowfield": ("#efe5cf", "Page ground (vellum)"),
    "fur": ("#f6eedb", "Panels, emblem fur"),
    "hoof": ("#2a2017", "Ink: text, outlines, dark splash ground"),
    "hide": ("#5a4630", "Captions, secondary text"),
    "horn": ("#c9a86a", "Gilt rules, horns"),
    "eye": ("#8e2a1e", "Links and the single accent"),
    "fur_shade": ("#d6c8a8", "Emblem-only tint: fur shade"),
    "hoof_sheen": ("#6b6056", "Emblem-only tint: hoof sheen"),
    "eye_glint": ("#e0662c", "Emblem tint: eye glint, also the monogram's eyes"),
}
TINTS = ("fur_shade", "hoof_sheen", "eye_glint")
PALETTE_FILES = ("assets/brand/codex_palette.json",
                 "ue/Content/Mattekar/UI/Theme/codex_palette.json")

# The names the compositions (and the site's scripts/sync_brand.py) use.
VELLUM = PALETTE["snowfield"][0]
INK = PALETTE["hoof"][0]
HORN = PALETTE["horn"][0]
FUR = PALETTE["fur"][0]
GLINT = PALETTE["eye_glint"][0]

ICO_SIZES = [16, 24, 32, 48, 64, 128, 256]
SMALL_ICON = 32      # at or below this the traced emblem turns to mush: use the monogram
SPLASH_W, SPLASH_H = 720, 370
SETUP_EMBLEM_H = 360  # setup shows it at up to 150px tall: sharp at 200% display scale and above
SPLASH_RTX_ATTRIBUTION = "Uses NVIDIA RTX"  # the RTX SDK's splash attribution (#1809)
SPLASH_RTX_BMP = "assets/brand/mattekar_splash_rtx.bmp"  # make_product_bundle.py reads it
# The game's emblem (ADR 0046 P3-30): the pre-world sets it on a vellum page. Under Content/Slate
# it ships as the game's faces do (the engine stages Content/Slate for every Slate app).
GAME_EMBLEM_PNG = "ue/Content/Slate/Brand/Mattekar/mattekar_emblem.png"
GAME_EMBLEM_PX = 512  # square; the pre-world shows it at ~220 units, sharp at 2x
# The emblem's silhouette in plain white on the same canvas (#1961 part 2): the brightness
# calibration tints it to one grey per symbol, which the full-colour emblem cannot show.
GAME_EMBLEM_MONO_PNG = "ue/Content/Slate/Brand/Mattekar/mattekar_emblem_mono.png"


# ---- text as outlines ----------------------------------------------------------------------

class Face:
    """A font whose glyphs are emitted as SVG path data (no font needed at render time)."""

    def __init__(self, filename):
        self.font = TTFont(os.path.join(FONTS, filename))
        self.glyphs = self.font.getGlyphSet()
        self.cmap = self.font.getBestCmap()
        self.upm = self.font["head"].unitsPerEm
        self.kern = {}
        if "kern" in self.font:
            for table in self.font["kern"].kernTables:
                self.kern.update(getattr(table, "kernTable", {}))

    def _layout(self, text, size, tracking):
        scale = size / self.upm
        x, out, prev = 0.0, [], None
        for ch in text:
            name = self.cmap[ord(ch)]
            if prev is not None:
                x += self.kern.get((prev, name), 0) * scale + tracking
            out.append((name, x))
            x += self.font["hmtx"][name][0] * scale
            prev = name
        return out, x, scale

    def width(self, text, size, tracking=0.0):
        return self._layout(text, size, tracking)[1]

    def path(self, text, size, x, baseline, tracking=0.0):
        """SVG path data for text whose left edge is x, sitting on baseline."""
        layout, _, scale = self._layout(text, size, tracking)
        parts = []
        for name, gx in layout:
            pen = SVGPathPen(self.glyphs)
            self.glyphs[name].draw(TransformPen(pen, (scale, 0, 0, -scale, x + gx, baseline)))
            parts.append(pen.getCommands())
        return "".join(parts)


def _inner(svg):
    return svg.split(">", 1)[1].rsplit("</svg>", 1)[0].strip()


def _emblem(view):
    """(viewBox numbers, inner markup) of a traced emblem SVG."""
    with open(os.path.join(BRAND, f"mattekar_emblem_{view}.svg"), encoding="ascii") as f:
        svg = f.read()
    vb = svg.split('viewBox="', 1)[1].split('"', 1)[0]
    return [float(v) for v in vb.split()], _inner(svg)


def _place(view, x, y, height):
    """The emblem scaled to `height` with its top-left at (x, y); returns (markup, width)."""
    (vx, vy, vw, vh), inner = _emblem(view)
    s = height / vh
    return (f'<g transform="translate({x:.2f} {y:.2f}) scale({s:.5f}) translate({-vx:g} {-vy:g})">'
            f"{inner}</g>"), vw * s


# ---- compositions --------------------------------------------------------------------------

# ---- the monogram: the Mask M --------------------------------------------------------------
#
# The mattekar head-on, drawn as an M: its horns are the outer strokes, its snout the V and the
# cleft in its brow the valley. Constructed, not traced (it must hold at 16px), on a 256-unit
# design grid. Only the left half is given; the right is its mirror about x = 128.
#   - Each horn springs from the crown (y = 46) and sweeps out and down to a point on the
#     baseline; its inner edge meets the face at the top of the M's counter.
#   - The face and the valley are both cut at 75 deg, so each arm of the V is an even stroke.
#   - The eyes are almond cuts beside the valley. At icon sizes an almond would only smudge,
#     so there each eye becomes whole pixels of that icon (_pixel_eyes).

_TIP = (46.0, 216.0)                       # horn point, on the baseline
_HORN_OUT = [("C", (36.0, 188.0), (29.0, 148.0), (30.0, 110.0)),       # from _TIP, up the
             ("C", (31.26, 62.0), (70.0, 46.0), (108.0, 46.0))]         # outside to the crown
_HORN_IN = [("C", (54.0, 184.0), (56.64, 150.0), (62.0, 120.0)),        # from _TIP, up the
            ("C", (65.91, 98.13), (77.13, 86.02), (91.40, 80.81))]      # inside to the face
_CHIN = (126.0, 210.0)                     # the snout's blunt tip, 4 units wide
_VALLEY = (128.0, 110.0)                   # bottom of the brow cleft
_CROWN_Y = 46.0
_CUT = 1 / 3.7320508                       # 1 / tan(75 deg): run per unit of rise
_EYE = [(103.0, 104.0), ("C", (109.0, 101.0), (116.0, 103.0), (120.0, 110.0)),
        ("C", (113.0, 113.0), (106.0, 111.0), (103.0, 104.0))]


def _reversed(start, segs):
    """The same run of segments walked backwards: (new start, segments)."""
    pts = [start] + [s[-1] for s in segs]
    back = [("L", pts[i]) if s[0] == "L" else ("C", s[2], s[1], pts[i])
            for i, s in reversed(list(enumerate(segs)))]
    return pts[-1], back


def _mirrored(segs):
    return [(s[0], *((256 - x, y) for x, y in s[1:])) for s in segs]


def _monogram_contours():
    """(head, eye) in design units: each a (start, segments) contour; the eye is the left one."""
    notch_top = (_VALLEY[0] - (_VALLEY[1] - _CROWN_Y) * _CUT, _CROWN_Y)
    outer = _HORN_OUT + [("L", notch_top), ("L", _VALLEY)]         # tip -> crown -> valley
    inner_start, inner = _reversed(_TIP, _HORN_IN)                  # face -> tip
    inner = [("L", inner_start)] + inner                            # chin -> face -> tip
    right_outer = _mirrored(_reversed(_TIP, outer)[1])              # valley -> right tip
    right_inner = _mirrored(_reversed(_CHIN, inner)[1])             # right tip -> right chin
    head = (_TIP, outer + right_outer + right_inner + [("L", _CHIN)] + inner)
    return head, (_EYE[0], _EYE[1:])


def _bounds(contour, steps=32):
    start, segs = contour
    pts, cur = [start], start
    for s in segs:
        if s[0] == "C":
            p0, p1, p2, p3 = cur, s[1], s[2], s[3]
            for i in range(1, steps + 1):
                t = i / steps
                u = 1 - t
                pts.append(tuple(u ** 3 * a + 3 * u * u * t * b + 3 * u * t * t * c + t ** 3 * d
                                 for a, b, c, d in zip(p0, p1, p2, p3)))
        cur = s[-1]
        pts.append(cur)
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    return min(xs), min(ys), max(xs), max(ys)


def _path_data(contours, place):
    def pt(p):
        x, y = place(p)
        return f"{x:.2f}".rstrip("0").rstrip(".") + " " + f"{y:.2f}".rstrip("0").rstrip(".")
    out = []
    for start, segs in contours:
        out.append("M" + pt(start))
        out += [s[0] + " ".join(pt(p) for p in s[1:]) for s in segs]
        out.append("Z")
    return "".join(out)


def _placement(size, drop):
    """Design units -> the 256 box: the head's larger side `size`, centred, `drop` below."""
    x0, y0, x1, y1 = _bounds(_monogram_contours()[0])
    s = size / max(x1 - x0, y1 - y0)
    dx, dy = 128 - s * (x0 + x1) / 2, 128 + drop - s * (y0 + y1) / 2
    return lambda p: (s * p[0] + dx, s * p[1] + dy)


def monogram_paths(size=216.0, drop=0.0):
    """Path data (head, eyes) for the Mask M, its larger side `size`, centred on a 256 box.

    `drop` moves it down from the box centre. The eyes are both almond contours, drawn to be
    painted over the head or cut out of it (fill-rule evenodd) -- see monogram_svg().
    """
    head, eye = _monogram_contours()
    place = _placement(size, drop)
    right_eye = ((256 - eye[0][0], eye[0][1]), _mirrored(eye[1]))
    return _path_data([head], place), _path_data([eye, right_eye], place)


def _pixel_eyes(px, size, drop):
    """The eyes as whole pixels of a `px`-pixel icon: [(x, y, w, h)] in 256-box units.

    Each eye takes the pixel under its almond's centre -- one pixel below 24px, a 2x1 slit
    reaching outward from there -- mirrored, so both land on the icon's pixel grid.
    """
    u = 256 / px
    x0, y0, x1, y1 = _bounds((_EYE[0], _EYE[1:]))
    cx, cy = _placement(size, drop)(((x0 + x1) / 2, (y0 + y1) / 2))
    w = 1 if px < 24 else 2
    col, row = math.floor(cx / u) - (w - 1), math.floor(cy / u)
    return [(c * u, row * u, w * u, u) for c in (col, px - col - w)]


MONOGRAM_TILE = (206.0, 3.0)  # (mark size, drop) on the icon tile, tuned at 16/24/32px


def monogram_svg(ground=INK, fg=FUR, eye=GLINT, px=None):
    """The Mask M on a rounded `ground` tile (None: no tile), with `eye`-coloured eyes.

    The defaults are the brand's own: the fur-white head on an ink tile with ember eyes.
    `eye=None` cuts the eyes out instead (the one-colour mark). `px` draws it for a
    `px`-pixel icon, its eyes snapped to that icon's pixels (_pixel_eyes).
    """
    if ground:
        size, drop = MONOGRAM_TILE
        tile = f'<rect x="1" y="1" width="254" height="254" rx="59" fill="{ground}"/>'
    else:
        size, drop, tile = 232.0, 0.0, ""
    head, eyes = monogram_paths(size, drop)
    if px:
        art = f'<path d="{head}" fill="{fg}"/>' + "".join(
            f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" fill="{eye}"/>'
            for x, y, w, h in _pixel_eyes(px, size, drop))
    elif eye:
        art = f'<path d="{head}" fill="{fg}"/><path d="{eyes}" fill="{eye}"/>'
    else:
        art = f'<path d="{head}{eyes}" fill="{fg}" fill-rule="evenodd"/>'
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256">'
            f"<title>Mattekar</title>{tile}{art}</svg>\n")


def wordmark_svg():
    sc = Face("IMFellEnglishSC-Regular.ttf")
    size, tracking = 120, 4
    w = round(sc.width("Mattekar", size, tracking) + 8)
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} 132" width="{w}" height="132">\n'
        f'<path d="{sc.path("Mattekar", size, 4, 100, tracking)}" fill="{INK}"/>\n'
        "</svg>\n"
    )


def icon_svg(size):
    """The app icon at `size` px: the Mask M on its ink tile when small, else the emblem.

    Above SMALL_ICON the traced emblem sits on a vellum tile with an ink rim (its ink hooves
    would vanish on ink); both tiles share one outline, 1..255 with a 59-unit corner.
    """
    if size <= SMALL_ICON:
        return monogram_svg(px=size)
    tile = f'<rect x="6" y="6" width="244" height="244" rx="54" fill="{VELLUM}" stroke="{INK}" stroke-width="10"/>'
    (_, _, vw, vh), _ = _emblem("three_quarter")
    h = min(196.0, 196.0 * vh / vw)  # fit a 196px box
    w = vw * h / vh
    art, _ = _place("three_quarter", (256 - w) / 2, (256 - h) / 2 + 4, h)
    return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256">{tile}{art}</svg>'


def emblem_svg(view="three_quarter"):
    """The traced emblem alone on a clear ground, cropped to its viewBox.

    Setup (wizard/) sets it on a vellum plate it draws itself, in the palette's colours, as the
    splash does; WPF cannot draw the SVG, so it gets these pixels.
    """
    (vx, vy, vw, vh), inner = _emblem(view)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{vx:g} {vy:g} {vw:g} {vh:g}" '
            f'width="{vw:g}" height="{vh:g}">{inner}</svg>')


def splash_svg(rtx=False):
    """Ink page, gilt double rule, the emblem on a vellum plate at left, wordmark at right.

    Dark on purpose: the UE editor draws its own version / loading / copyright text over
    EdSplash.bmp, and a dark ground keeps that legible (and spares a white flash at start-up).
    That text sits in the wordmark column's open band between the tagline and the URL, placed
    by ue/Config/DefaultGame.ini [WindowsSplashLayout.EdSplash] in bitmap pixels: moving the
    column, tagline or URL means re-measuring those rects.

    `rtx` adds the NVIDIA RTX attribution, for a game that ships NVIDIA's runtime (#1809).
    """
    sc = Face("IMFellEnglishSC-Regular.ttf")
    it = Face("IMFellEnglish-Italic.ttf")
    W, H = SPLASH_W, SPLASH_H
    # the creature sits on a vellum plate: its ink hooves would vanish into the ink page
    emblem, ew = _place("three_quarter", 44, 58, 254)
    plate_w, plate_h = ew + 32, H - 64
    plate = (f'<rect x="28" y="32" width="{plate_w:.1f}" height="{plate_h}" fill="{VELLUM}" '
             f'stroke="{HORN}" stroke-width="2"/>'
             f'<rect x="33" y="37" width="{plate_w - 10:.1f}" height="{plate_h - 10}" fill="none" '
             f'stroke="{INK}" stroke-width="0.8"/>')
    x0 = 28 + plate_w + 34
    col = W - x0 - 44
    size, tracking = 88, 3
    while sc.width("Mattekar", size, tracking) > col and size > 40:
        size -= 2
    name_w = sc.width("Mattekar", size, tracking)
    tag = "Asheron's Call remastered"  # the website's tagline; centred on the name like the kicker
    tsize = 23
    while it.width(tag, tsize) > col and tsize > 14:
        tsize -= 1
    base, rule_y = 176, 202
    mid = x0 + name_w / 2
    # "Project" rides above the name as a small kicker in the eye's red (ADR 0007), centred on it,
    # so the mark still reads Mattekar. On the ink page the red is the eye's glint, as the
    # monogram's eyes are: the eye itself is too dark to read there. Its baseline clears the
    # name's caps by the kicker's descender (the small-cap J) and a little air.
    kicker, ksize = "Project", round(size * 0.32)
    ktracking = ksize * 0.3
    kicker_w = sc.width(kicker, ksize, ktracking)
    cap_top = base - size * sc.font["glyf"][sc.cmap[ord("M")]].yMax / sc.upm
    kicker_path = sc.path(kicker, ksize, mid - kicker_w / 2, cap_top - 12, ktracking)
    url = sc.path("mattekar.ac", 17, W - 44 - sc.width("mattekar.ac", 17, 1.5), H - 38, 1.5)
    # The NVIDIA RTX SDK's EULA (6.1(b)) puts the NVIDIA marks on a game's splash screen (#1809):
    # at the column's foot, level with the URL and clear of the editor's text band above it
    # (ue/Config/DefaultGame.ini [WindowsSplashLayout.EdSplash]). Set in Fira Sans, not our
    # display face, so their mark is not restyled as ours.
    attribution = ""
    if rtx:
        rtx_path = Face("FiraSans-Medium.ttf").path(SPLASH_RTX_ATTRIBUTION, 13, x0, H - 38, 0.4)
        attribution = f'<path d="{rtx_path}" fill="{HORN}"/>\n'
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}">\n'
        f'<rect width="{W}" height="{H}" fill="{INK}"/>\n'
        f'<rect x="12" y="12" width="{W - 24}" height="{H - 24}" fill="none" stroke="{HORN}" stroke-width="2"/>\n'
        f'<rect x="18" y="18" width="{W - 36}" height="{H - 36}" fill="none" stroke="{HORN}" stroke-width="0.8"/>\n'
        f"{plate}\n{emblem}\n"
        f'<path d="{kicker_path}" fill="{GLINT}"/>\n'
        f'<path d="{sc.path("Mattekar", size, x0, base, tracking)}" fill="{VELLUM}"/>\n'
        f'<path d="M{x0:.1f} {rule_y}H{mid - 12:.1f}M{mid + 12:.1f} {rule_y}H{x0 + name_w:.1f}" '
        f'stroke="{HORN}" stroke-width="1.5"/>\n'
        f'<path d="M{mid:.1f} {rule_y - 6}l6 6l-6 6l-6 -6Z" fill="{HORN}"/>\n'
        f'<path d="{it.path(tag, tsize, mid - it.width(tag, tsize) / 2, rule_y + 40)}" fill="{HORN}"/>\n'
        f'<path d="{url}" fill="{HORN}"/>\n'
        f"{attribution}"
        "</svg>\n"
    )


# ---- rasterize + write ---------------------------------------------------------------------

def palette_json():
    def entries(names):
        return [{"name": n, "hex": PALETTE[n][0], "role": PALETTE[n][1]} for n in names]
    return {"schema": "mattekar.brand.palette", "version": 1,
            "colors": entries(n for n in PALETTE if n not in TINTS),
            "tints": entries(TINTS)}


def render(svg, width, height):
    png = resvg_py.svg_to_bytes(svg_string=svg, width=width, height=height)
    return Image.open(io.BytesIO(bytes(png))).convert("RGBA")


def write_all(root=REPO):
    def out(rel):
        path = os.path.join(root, rel.replace("/", os.sep))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        print("[brand] wrote", rel)
        return path

    splash = splash_svg()
    sources = {"assets/brand/mattekar_monogram.svg": monogram_svg(),
               "assets/brand/mattekar_monogram_ink.svg": monogram_svg(ground=None, fg=INK, eye=None),
               "assets/brand/mattekar_wordmark.svg": wordmark_svg(),
               "assets/brand/mattekar_splash.svg": splash}
    for rel, svg in sources.items():
        with open(out(rel), "w", encoding="ascii", newline="\n") as f:
            f.write(svg)

    icons = {sz: render(icon_svg(sz), sz, sz) for sz in ICO_SIZES}
    for rel in ("ue/Build/Windows/Application.ico", "wizard/Assets/mattekar.ico"):
        icons[256].save(out(rel), format="ICO", sizes=[(sz, sz) for sz in ICO_SIZES],
                        append_images=[icons[sz] for sz in ICO_SIZES[:-1]])
    render(icon_svg(1024), 1024, 1024).save(out("assets/brand/mattekar_mark_1024.png"))
    (_, _, ew, eh), _ = _emblem("three_quarter")
    render(emblem_svg(), round(ew * SETUP_EMBLEM_H / eh), SETUP_EMBLEM_H).save(
        out("wizard/Assets/emblem.png"))
    # The game's copy: the emblem fitted and centred on a clear square canvas.
    scale = GAME_EMBLEM_PX / max(ew, eh)
    fitted = render(emblem_svg(), max(1, round(ew * scale)), max(1, round(eh * scale)))
    canvas = Image.new("RGBA", (GAME_EMBLEM_PX, GAME_EMBLEM_PX), (0, 0, 0, 0))
    canvas.paste(fitted, ((GAME_EMBLEM_PX - fitted.width) // 2, (GAME_EMBLEM_PX - fitted.height) // 2))
    canvas.save(out(GAME_EMBLEM_PNG))
    mono = Image.new("RGBA", canvas.size, (255, 255, 255, 0))
    mono.putalpha(canvas.getchannel("A"))
    mono.save(out(GAME_EMBLEM_MONO_PNG))

    image = render(splash, SPLASH_W, SPLASH_H).convert("RGB")
    image.save(out("assets/brand/mattekar_splash.png"))
    # UE looks for the fixed name Content/Splash/EdSplash.bmp for the editor (else the stock
    # engine splash); same art as the game splash.
    for rel in ("ue/Content/Splash/Splash.bmp", "ue/Content/Splash/EdSplash.bmp"):
        image.save(out(rel), format="BMP")
    # A clone may build without NVIDIA's optional plugins, so the committed splash does not claim
    # them; the player bundle swaps this one in when it ships NVIDIA's runtime.
    render(splash_svg(rtx=True), SPLASH_W, SPLASH_H).convert("RGB").save(
        out(SPLASH_RTX_BMP), format="BMP")

    palette = palette_json()
    for rel in PALETTE_FILES:
        write_json_atomic(out(rel), palette, indent=2, encoding="ascii", newline="\n",
                          trailing_newline=True)

    # The game's faces (ADR 0046 P2): assets/fonts is canonical, the game reads the copies.
    for name in brand_fonts.copied_fonts():
        shutil.copyfile(os.path.join(FONTS, name), out(f"{brand_fonts.RUNTIME_FONT_DIR}/{name}"))


def main():
    write_all()
    return 0


if __name__ == "__main__":
    sys.exit(main())
