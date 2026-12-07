"""Make a rigid worn piece (ADR 0056) from a Meshy model: references, fit and payload, reusing the item pipeline
(tools/items) with the part GfxObj, not a Setup, as the retail reference.

A piece replaces one part GfxObj (the drawn one: tools.garments.survey) in one texture set. Its work folder is
out/garments/pieces/<gfxobj>@<slug>/ (gitignored; reference renders never leave out/):

    py -m tools.garments.piece refs 0x01001808 --slug celdon-girth --item 6043 --body 0x02001AA0
    (imagegen concept from refs/, Meshy through the workbench as worn:<slug>, Save GLB)
    py -m tools.garments.piece fit 0x01001808 --slug celdon-girth --glb <saved model.glb>
    py -m tools.garments.piece payload 0x01001808 --slug celdon-girth
    py -m tools.garments.wear piece --payload out/worn-clothing/payload/celdon-girth --gfxobj 0x01001808 --item 6043 --body 0x02001AA0

refs exports the GfxObj drawn in the item's textures on that body and renders the item pipeline's neutral views;
fit aligns the model to it (blender_align.py --kind worn: standing and facing front as generated, only scale and
position fitted) and bakes two LODs; payload writes the item-format
payload (mesh.json in the GfxObj's frame, maps) that the runtime draws on the part.
"""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tools import ace_world  # noqa: E402
from tools.garments import survey as garment_survey  # noqa: E402
from tools.items import pipeline  # noqa: E402
if str(ROOT / 'ue' / 'Tools') not in sys.path:
    sys.path.append(str(ROOT / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402

PIECES = ROOT / 'out' / 'garments' / 'pieces'
PAYLOADS = ROOT / 'out' / 'worn-clothing' / 'payload'


def gfxobj_hex(text):
    value = int(text, 0)
    if value >> 24 != 0x01:
        raise SystemExit(f'{text} is not a GfxObj id (0x01xxxxxx)')
    return f'0x{value:08X}'


def work_dir(gfxobj, slug):
    path = PIECES / f'{gfxobj}@{slug}'
    path.mkdir(parents=True, exist_ok=True)
    return path


def part_textures(survey, weenie, body, gfxobj):
    """The texture changes (old, new) the item's clothing table makes on the part that draws gfxobj on body."""
    target = int(gfxobj, 16)
    for swap in survey.swaps(weenie['clothing_base'], body):
        if swap['drawn'] == target:
            return [(old, new) for old, new in swap['textures']]
    raise SystemExit(f'{weenie.get("name", weenie["wcid"])} does not draw {gfxobj} on body 0x{survey.body(body):08X}')


def retexture_argument(textures):
    return ','.join(f'0x{old:08X}=0x{new:08X}' for old, new in textures if old != new)


def retail_gltf(work, gfxobj):
    return work / f'gfxobj_{gfxobj}.gltf'


def cmd_refs(args):
    gfxobj = gfxobj_hex(args.gfxobj)
    work = work_dir(gfxobj, args.slug)
    survey, weenies = garment_survey.load(args.export, ace_folder=args.ace_world)
    weenie = next((w for w in weenies if w['wcid'] == args.item and 'clothing_base' in w), None)
    if weenie is None:
        raise SystemExit(f'weenie {args.item} has no ClothingBase')
    textures = part_textures(survey, weenie, args.body, gfxobj)
    write_json_atomic(str(work / 'piece.json'), {'gfxobj': gfxobj, 'item': args.item, 'body': f'0x{args.body:08X}',
                                                 'textures': [[f'0x{o:08X}', f'0x{n:08X}'] for o, n in textures]},
                      indent=1, encoding='ascii', trailing_newline=True)
    command = [str(pipeline.DATPIPE), '--dat', str(args.dat), '--out', str(work), 'export', gfxobj]
    if retexture_argument(textures):
        command += ['--retexture', retexture_argument(textures)]
    subprocess.run(command, check=True, capture_output=True)
    # blender_ref_render.py reads <work>/setup_<id>.gltf; the export names a GfxObj gfxobj_<id>.gltf.
    shutil.copyfile(retail_gltf(work, gfxobj), work / f'setup_{gfxobj}.gltf')
    pipeline.blender('blender_ref_render.py', work.resolve(), gfxobj, 1024)
    from tools.items import soft_reference
    soft_reference.soften(work / 'refs')
    print(f'references in {work / "refs"} ({weenie.get("name")}, textures {retexture_argument(textures) or "own"})')


def cmd_fit(args):
    gfxobj = gfxobj_hex(args.gfxobj)
    work = work_dir(gfxobj, args.slug)
    retail = retail_gltf(work, gfxobj)
    if not retail.is_file():
        raise SystemExit(f'no {retail}: run refs first')
    runs = work / 'meshy'
    runs.mkdir(exist_ok=True)
    number = 1 + max((int(p.name[1:]) for p in runs.iterdir() if p.is_dir() and p.name[1:].isdigit()), default=0)
    run = runs / f'r{number}'
    run.mkdir()
    shutil.copyfile(args.glb, run / 'model.glb')
    # The item fit's defaults (tools/items/pipeline.py fit); a piece has no gems, prongs or per-surface tuning.
    line = pipeline.blender('blender_align.py', retail.resolve(), (run / 'model.glb').resolve(), run.resolve(), args.kind,
                            args.detail_budget, args.budget, args.roll, 12.0, '', 0, args.brightness, 1.0, '', 1.0, '',
                            '', args.spin, 0, '', args.detail_map)[0]
    print(f'{run.name}: {line}')


def cmd_payload(args):
    from PIL import Image
    gfxobj = gfxobj_hex(args.gfxobj)
    work = work_dir(gfxobj, args.slug)
    runs = sorted((p for p in (work / 'meshy').iterdir() if p.is_dir()), key=lambda p: int(p.name[1:]))
    run = work / 'meshy' / args.run if args.run else runs[-1]
    target = Path(args.out) if args.out else PAYLOADS / args.slug
    target.mkdir(parents=True, exist_ok=True)
    lods = (('aligned.glb', 'baked', '', args.texture_size), ('aligned-lod1.glb', 'baked-lod1', 'lod1', 512))
    missing = [str(run / glb) for glb, _, _, _ in lods if not (run / glb).is_file()]
    if missing:
        raise SystemExit(f'missing {missing}: run fit first')
    print(pipeline.blender('blender_export_payload.py', (target / 'mesh.json').resolve(),
                           *((run / glb).resolve() for glb, _, _, _ in lods), retail_gltf(work, gfxobj).resolve())[0])
    for _, maps, subdirectory, size in lods:
        out = target / subdirectory
        out.mkdir(parents=True, exist_ok=True)
        for source, name in pipeline.MESHY_MAPS.items():
            image = Image.open(run / maps / source)
            image = image.convert('RGB') if name != 'base-color.png' else image.convert('RGBA')
            if max(image.size) > size:
                image = image.resize((size, size), Image.LANCZOS)
            image.save(out / name, optimize=True)
    print(f'piece payload {target} ({run.name})')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('refs'); p.add_argument('gfxobj'); p.add_argument('--slug', required=True)
    p.add_argument('--item', type=int, required=True, help='a worn item wcid drawing the GfxObj (its texture set)')
    p.add_argument('--body', type=lambda text: int(text, 0), default=garment_survey.DEFAULT_BODY)
    p.add_argument('--dat', type=Path, default=ROOT / 'dat')
    p.add_argument('--export', type=Path, default=garment_survey.EXPORT)
    p.add_argument('--ace-world', type=Path, default=ace_world.DUMP_FOLDER)
    p.set_defaults(func=cmd_refs)
    p = sub.add_parser('fit'); p.add_argument('gfxobj'); p.add_argument('--slug', required=True)
    p.add_argument('--glb', type=Path, required=True, help='the textured Meshy model (the workbench saves worn GLBs)')
    p.add_argument('--kind', choices=('worn', 'prop', 'upright'), default='worn',
                   help='worn (default): keep the model standing and facing front, as generated; prop searches freely')
    p.add_argument('--detail-budget', type=int, default=12000)
    p.add_argument('--budget', type=int, default=3000)
    p.add_argument('--detail-map', type=int, choices=(1024, 2048, 4096), default=1024)
    p.add_argument('--roll', type=float, default=0.0,
                   help='degrees to turn the model about the vertical when its facing comes out wrong (worn)')
    p.add_argument('--spin', type=float, default=0.0)
    p.add_argument('--brightness', type=float, default=0.5)
    p.set_defaults(func=cmd_fit)
    p = sub.add_parser('payload'); p.add_argument('gfxobj'); p.add_argument('--slug', required=True)
    p.add_argument('--run', default='', help='the fitted run (r1); default the latest')
    p.add_argument('--out', default='', help='payload folder; default out/worn-clothing/payload/<slug>')
    p.add_argument('--texture-size', type=int, default=1024)
    p.set_defaults(func=cmd_payload)
    args = parser.parse_args(argv)
    args.func(args)
    return 0


if __name__ == '__main__':
    sys.exit(main())
