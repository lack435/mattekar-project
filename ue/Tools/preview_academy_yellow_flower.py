"""Prepare and bind a reversible native-identity wildflower audition."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import art_preview_session as preview
from academy_flower_material import build

ASSET = 'academy-yellow-wildflower'
LOCAL = '/Game/_LocalArtAuditions/AcademyYellowFlower'
PREPARED = '_academy_yellow_flower_prepared'


def prepare(directory):
    if preview.world():
        raise RuntimeError('Stop PIE before preparing the flower')
    source = Path(directory).resolve()
    if 'reference' in {p.lower() for p in source.parts}:
        raise ValueError('Use an authored source root')
    recipe = json.loads((source / 'source/assets' / ASSET / (ASSET + '.recipe.json')).read_bytes())
    material = unreal.load_asset(LOCAL + '/M_AcademyYellowFlowerCandidate')
    if material is None:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            'M_AcademyYellowFlowerCandidate', LOCAL, unreal.Material, unreal.MaterialFactoryNew())
    build(material)
    levels, expected = [], []
    for number in range(4):
        name = ASSET + ('-lod' + str(number) if number else '')
        record = json.loads((source / 'manifests/assets' / (name + '.json')).read_bytes())
        path = source / record['promotion']['relative_path']
        if hashlib.sha256(path.read_bytes()).hexdigest() != record['promotion']['sha256']:
            raise RuntimeError('Wildflower payload hash mismatch')
        data = json.loads(path.read_bytes())
        expected.append(len(data['triangles']))
        level = unreal.AcPreviewMeshLod()
        for key, value in dict(vertices=[unreal.Vector(x*100, -y*100, z*100) for x, y, z in data['vertices']],
                triangles=[i for face in data['triangles'] for i in reversed(face)],
                colors=[unreal.LinearColor(*c) for c in data['colors']],
                u_vs=[unreal.Vector2D(u, 1-v) for u, v in data['uvs']],
                screen_size=recipe['lod']['screen_sizes'][number]).items():
            level.set_editor_property(key, value)
        levels.append(level)
    mesh = unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(levels, material)
    if not mesh or [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())] != expected:
        raise RuntimeError('Wildflower preview changed authored topology')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('Wildflower preview shaders: ' + str(errors))
    setattr(unreal, PREPARED, dict(mesh=mesh, material=material, counts=expected))
    print('FLOWER_PREPARED', json.dumps(dict(triangles=expected, shaders=list(errors))))


def apply():
    prepared = getattr(unreal, PREPARED, None)
    if not prepared:
        raise RuntimeError('Prepare the flower outside PIE first')
    preview.apply(dict(source_id='0x020003F8', mesh=prepared['mesh']))
    session = preview.current()
    for pair in session.pairs:
        for clone, _ in pair['clones']:
            clone.set_bounds_scale(1.2)
            clone.set_world_position_offset_disable_distance(7500)
            assert clone.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
    print('FLOWER_APPLIED', json.dumps(session.status()))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('prepare', 'apply', 'status', 'restore'))
    parser.add_argument('source', nargs='?', type=Path)
    args = parser.parse_args()
    if args.action == 'prepare':
        if not args.source:
            parser.error('prepare requires the authored source checkout')
        prepare(args.source)
    elif args.action == 'apply':
        apply()
    elif args.action == 'restore':
        preview.current().restore()
    else:
        print(json.dumps(preview.current().status()))
