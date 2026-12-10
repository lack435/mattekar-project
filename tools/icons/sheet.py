"""The review sheet for a batch: what a reviewer needs to accept or reject each icon at a glance.

Per icon: retail (enlarged), the remaster, both sizes it is seen at (retail's own -- 32 for an item, 20 or 25 for a
skill or attribute -- and 48), and the remaster under two retail effects (magical and fire) -- the effect traced along every edge, an opening's too, as M_ItemEffectRim
and retail draw it. Under each: the checks and the corrections applied.
"""
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from tools.icons.images import on_grey, resize

MAGICAL = 0x060011CA
FIRE = 0x06001B2E
_TILE = 150
_COLUMNS = (136, _TILE + 6, 40, 56, 102, 102)
_HEADINGS = ('retail x4', 'remaster', '@retail', '@48', 'magical', 'fire')
_OK = (160, 220, 160)
_LOOK = (240, 200, 120)


def effect_preview(art, gradient, size=96):
    """The remaster over an effect: a rim along its edges, inner ones included, in the gradient."""
    gradient = gradient.convert('RGBA').resize((size, size), Image.BILINEAR)
    small = resize(art, size)
    alpha = small.split()[3]
    grown = np.asarray(alpha.filter(ImageFilter.MaxFilter(7)), np.int16)
    rim = np.clip(grown - np.asarray(alpha, np.int16), 0, 255)
    preview = Image.composite(gradient, Image.new('RGBA', (size, size), (0, 0, 0, 0)),
                              Image.fromarray(rim.astype(np.uint8)))
    preview.alpha_composite(small)
    return preview


def build(rows, effects):
    """rows: (label, retail, art, report, look) per icon; effects: {did: gradient image}. Two icons per
    row of the sheet; look names why a reviewer should look closer (empty when nothing stands out)."""
    row_height = _TILE + 36
    half = sum(_COLUMNS) + 20
    sheet = Image.new('RGB', (half * 2, row_height * ((len(rows) + 1) // 2) + 24), (36, 36, 40))
    draw = ImageDraw.Draw(sheet)
    for side in range(2):
        x = side * half + 8
        for width, heading in zip(_COLUMNS, _HEADINGS):
            draw.text((x, 6), heading, fill=(220, 220, 220))
            x += width
    for index, (label, retail, art, report, look) in enumerate(rows):
        x, y = (index % 2) * half + 8, 24 + (index // 2) * row_height
        tiles = (retail.convert('RGBA').resize((128, 128), Image.NEAREST), resize(art, _TILE), resize(art, retail.width),
                 resize(art, 48), effect_preview(art, effects[MAGICAL]), effect_preview(art, effects[FIRE]))
        left = x
        for width, tile in zip(_COLUMNS, tiles):
            tile = on_grey(tile)
            sheet.paste(tile, (x, y + (_TILE - tile.height) // 2))
            x += width
        holes = '' if report.get('hole_match') is None else f"  holes {report['hole_match']}"
        draw.text((left, y + _TILE + 4), f"{label}  shape {report['silhouette']}  dE {report['colour_delta_e']}"
                  f"  struct {report['structure']}{holes}", fill=(220, 220, 220))
        notes = report.get('applied', []) + report.get('flags', []) + ([look] if look else [])
        draw.text((left, y + _TILE + 18), ', '.join(notes) or 'ok',
                  fill=_LOOK if report.get('flags') or look else _OK)
    return sheet


_CONTACT_CELL = (176, 172)


def contact(rows, columns=6):
    """The sheet to describe a batch from: rows are (label lines, retail icon) per icon, the retail icon enlarged
    four times as its pixels are, with the DID and the item names under it."""
    width, height = _CONTACT_CELL
    count = max(1, len(rows))
    sheet = Image.new('RGB', (width * min(columns, count), height * ((count + columns - 1) // columns)), (36, 36, 40))
    draw = ImageDraw.Draw(sheet)
    for index, (lines, retail) in enumerate(rows):
        x, y = (index % columns) * width, (index // columns) * height
        sheet.paste(on_grey(retail.convert('RGBA').resize((128, 128), Image.NEAREST)), (x + (width - 128) // 2, y + 6))
        for line_index, line in enumerate(lines[:2]):
            draw.text((x + 6, y + 138 + 14 * line_index), line[:28], fill=(220, 220, 220) if line_index == 0 else _LOOK)
    return sheet
