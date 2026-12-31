"""Split the approved broadleaf source sheets into two BC7 pages per family.

The original UVs stay on every mesh. See leaf_texel in painted_broadleaf
for the matching tile transforms. No player setup step uses Pillow.
"""
from pathlib import Path
import sys


def pack(source, directory):
    from PIL import Image, ImageFilter

    directory.mkdir(exist_ok=True, parents=True)
    sheet = Image.open(source)
    if sheet.size != (8192, 8192) or sheet.mode != 'RGBA':
        raise ValueError(f'Unexpected painted broadleaf layout in {source}')

    def foliage(box, size):
        tile = sheet.crop(box)
        # Keep the transparent gutter's RGB for filtering, and preserve the
        # fine veins without sharpening alpha or changing the cutout.
        rgb = tile.convert('RGB').resize(size, Image.Resampling.LANCZOS)
        rgb = rgb.filter(ImageFilter.UnsharpMask(.8, 55, 2))
        rgb.putalpha(tile.getchannel('A').resize(size, Image.Resampling.LANCZOS))
        return rgb

    if source.stem == 'T_PaperBirch':
        wood = sheet.crop((2048, 4096, 6144, 8192))
        wood.putalpha(255)
        leaves = Image.new('RGBA', (4096, 4096))
        leaves.paste(foliage((0, 0, 8192, 4096), (4096, 2048)))
        leaves.paste(foliage((0, 4096, 2048, 8192), (1024, 2048)), (0, 2048))
        for i in range(2):
            top = 4096 + 2048*i
            short = foliage((6144, top, 8192, top+2048), (1536, 1536))
            leaves.paste(short, (1024 + 1536*i, 2048))
    else:
        leaves = foliage((0, 0, 6144, 6144), (4096, 4096))
        wood = Image.new('RGBA', (4096, 4096))
        # Full-resolution colour and relief, including both wrap gutters.
        wood.paste(sheet.crop((0, 6144, 4096, 8192)))
        if source.stem == 'T_TwinElm':
            # Low shoots and three broken ends share one quadrant. Distant
            # fans return to their authored 1024 size in the last quadrant.
            wood.paste(sheet.crop((4096, 6144, 6144, 8192)), (0, 2048))
            for i in range(4):
                top = 2048*i
                fan = foliage((6144, top, 8192, top+2048), (1024, 1024))
                wood.paste(fan, (2048 + 1024*(i%2), 2048 + 1024*(i//2)))
        elif source.stem == 'T_Marae':
            wood.paste(sheet.crop((6144, 0, 8192, 2048)), (0, 2048))
            wood.paste(sheet.crop((6144, 2048, 8192, 4096)), (2048, 2048))
        else:
            raise ValueError(f'Unknown painted broadleaf atlas {source}')
    leaves.save(directory / source.name, compress_level=2)
    wood.save(directory / (source.stem + 'Wood.png'), compress_level=2)


if __name__ == '__main__':
    pack(Path(sys.argv[1]), Path(sys.argv[2]))
