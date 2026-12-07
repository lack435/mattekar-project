"""Blurred copies of the retail reference renders: the image imagegen is paired with (prompts.py says why).

    py -m tools.items.soft_reference out/items/<setup>/refs    # refs exported before pipeline refs wrote them
"""
import sys
from pathlib import Path

from PIL import Image, ImageFilter

# 7 px on the 1024 px renders: the polygon edges and painted texture are gone, proportions and colour regions stay.
RADIUS_PER_PIXEL = 7 / 1024


def soften(refs):
    """Write <setup>_<view>_soft.png beside each reference render in refs, on black, and return their paths."""
    written = []
    for path in sorted(Path(refs).glob('*.png')):
        if path.stem.endswith('_soft'):
            continue
        image = Image.open(path).convert('RGBA')
        flat = Image.new('RGB', image.size, (0, 0, 0))
        flat.paste(image, mask=image.getchannel('A'))
        target = path.with_name(f'{path.stem}_soft.png')
        flat.filter(ImageFilter.GaussianBlur(image.width * RADIUS_PER_PIXEL)).save(target)
        written.append(target)
    return written


def renders_nothing(refs):
    """True when refs holds reference renders and none has a visible pixel: a Setup whose surfaces are all fully
    transparent (a placeholder) is no reference to pair with imagegen. One blank view alone is not: a flat card
    seen edge-on can render nothing."""
    renders = [path for path in Path(refs).glob('*.png') if not path.stem.endswith('_soft')]
    return bool(renders) and not any(Image.open(path).convert('RGBA').getchannel('A').getbbox() for path in renders)


if __name__ == '__main__':
    for refs in sys.argv[1:]:
        print(f'{len(soften(refs))} soft references in {refs}')
