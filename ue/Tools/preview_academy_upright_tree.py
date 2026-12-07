"""Local reversible one-tree audition. No catalog, source asset or world edits."""
import hashlib
import json
import math
from pathlib import Path
import sys

import unreal

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import art_preview_session as preview

ASSET = 'academy-upright-broadleaf-tree'
LOCAL = '/Game/_LocalArtAuditions/AcademyUprightTree'
PREPARED = '_academy_upright_tree_prepared'
ANCHOR = [2573569.500017166, -30095.770263671875, .4999999888241291]


from academy_upright_tree_material import configure as configure_finish


def prepare(directory):
    source = Path(directory).resolve()
    if preview.world():
        raise RuntimeError('Stop PIE before preparing the tree')
    setattr(unreal, PREPARED, None)
    folder = source / 'source/assets' / ASSET
    recipe = json.loads((folder / (ASSET + '.recipe.json')).read_bytes())
    textures = {}
    for kind, filename in (('Atlas', 'leaf-atlas.png'), ('Normal', 'leaf-normal.png')):
        task = unreal.AssetImportTask()
        for name, value in dict(filename=str(folder / filename), destination_path=LOCAL,
                destination_name='T_AcademyTree' + kind, automated=True, replace_existing=True,
                save=False, factory=unreal.TextureFactory()).items():
            task.set_editor_property(name, value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(LOCAL + '/T_AcademyTree' + kind)
        if not texture:
            raise RuntimeError('Cannot import tree texture ' + kind)
        texture.set_editor_property('srgb', kind == 'Atlas')
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT
            if kind == 'Atlas' else unreal.TextureCompressionSettings.TC_NORMALMAP)
        if kind == 'Atlas':
            texture.set_editor_property('do_scale_mips_for_alpha_coverage', True)
            texture.set_editor_property('alpha_coverage_thresholds', unreal.Vector4(0, 0, 0, .333))
        textures[kind] = texture
    original = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_ColumnarBroadleafTree')
    material = unreal.load_asset(LOCAL + '/M_AcademyTreeCandidate')
    if material is None:
        material = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset('M_AcademyTreeCandidate', LOCAL, original)
    if material is None or material == original:
        raise RuntimeError('Cannot isolate the tree material')
    editing = unreal.MaterialEditingLibrary
    found = set()
    for node in editing.get_material_expressions(material):
        if isinstance(node, unreal.MaterialExpressionTextureSample):
            texture = node.get_editor_property('texture')
            name = texture.get_name() if texture else ''
            if 'ColumnarBroadleafLeafAtlas' in name or name == 'T_AcademyTreeAtlas':
                node.set_editor_property('texture', textures['Atlas'])
                found.add('Atlas')
            elif 'ColumnarBroadleafLeafNormal' in name or name == 'T_AcademyTreeNormal':
                node.set_editor_property('texture', textures['Normal'])
                found.add('Normal')
        elif isinstance(node, unreal.MaterialExpressionCustom):
            description = str(node.get_editor_property('description'))
            if description == 'Baked original needle color':
                low, high = [','.join(str(x) for x in recipe['palette_tint'][name]) for name in ('low', 'high')]
                node.set_editor_property('code', 'return lerp(Color.rgb,Atlas.rgb*lerp(float3('+low+'),float3('+high+'),saturate(Color.r*2.5))*saturate(Color.b*2.0),step(Color.r,Color.g));')
                found.add('Palette')
            elif description == 'Branch pivot in centimetres':
                node.set_editor_property('code', 'return float3(0,0,0);')
            elif 'return Color.rgb*step(MaskColor.r,MaskColor.g)' in node.get_editor_property('code'):
                node.set_editor_property('code', 'return Color.rgb*step(MaskColor.r,MaskColor.g)*'+str(recipe['leaf_subsurface_scale'])+';')
    if found != {'Atlas', 'Normal', 'Palette'}:
        raise RuntimeError('Incomplete material isolation: ' + str(found))
    configure_finish(material, recipe)
    editing.recompile_material(material)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('Candidate shaders: ' + str(errors))
    records = []
    for level in range(4):
        name = ASSET + ('-lod' + str(level) if level else '')
        manifest = json.loads((source / 'manifests/assets' / (name + '.json')).read_bytes())
        path = source / manifest['promotion']['relative_path']
        if hashlib.sha256(path.read_bytes()).hexdigest() != manifest['promotion']['sha256']:
            raise RuntimeError('Tree payload hash mismatch')
        records.append(json.loads(path.read_bytes()))
    # Three temporary batches fit the shared audition API's per-mesh budget.
    # All source triangles survive once; promotion uses the original one-section GLB.
    meshes = []
    for part in range(3):
        levels = []
        for number, data in enumerate(records):
            selected, indices, mapping = [], [], {}
            for face in data['triangles']:
                center = [sum(data['vertices'][i][axis] for i in face) / 3 for axis in (0, 1)]
                group = min(2, int(((math.atan2(center[1], center[0]) + math.pi) / math.tau) * 3))
                if group != part:
                    continue
                for vertex in reversed(face):
                    if vertex not in mapping:
                        mapping[vertex] = len(selected)
                        selected.append(vertex)
                    indices.append(mapping[vertex])
            if not selected:
                raise RuntimeError('Tree audition batch is empty')
            level = unreal.AcPreviewMeshLod()
            values = dict(vertices=[unreal.Vector(data['vertices'][i][0]*100, -data['vertices'][i][1]*100, data['vertices'][i][2]*100) for i in selected],
                triangles=indices, colors=[unreal.LinearColor(*data['colors'][i]) for i in selected],
                u_vs=[unreal.Vector2D(data['uvs'][i][0], 1-data['uvs'][i][1]) for i in selected],
                screen_size=(1, .30, .15, .06)[number])
            for name, value in values.items():
                level.set_editor_property(name, value)
            levels.append(level)
        mesh = unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(levels, material)
        if not mesh or mesh.get_num_lods() != 4:
            raise RuntimeError('Tree audition mesh build failed')
        meshes.append(mesh)
    actual = [sum(mesh.get_num_triangles(level) for mesh in meshes) for level in range(4)]
    expected = [len(record['triangles']) for record in records]
    if actual != expected:
        raise RuntimeError('Tree audition changed authored topology')
    setattr(unreal, PREPARED, dict(meshes=meshes, material=material, counts=actual))
    print('ACADEMY_TREE_PREPARED', json.dumps(dict(triangles=actual, shader_errors=list(errors))))


def apply():
    prepared = getattr(unreal, PREPARED, None)
    if not prepared:
        raise RuntimeError('Prepare the candidate outside PIE first')
    preview.apply(dict(source_id='0x020002F1', at=ANCHOR, mesh=prepared['meshes'][0]))
    session = preview.current()
    if len(session.pairs) != 1:
        session.restore()
        raise RuntimeError('Stream the Academy tree at the recorded anchor, then apply again')
    pair = session.pairs[0]
    try:
        for mesh in prepared['meshes'][1:]:
            clone = session.clone(pair['source'], mesh, pair['placements'], pair['selected'], True)
            pair['clones'].append((clone, pair['selected']))
        for clone, _ in pair['clones']:
            clone.set_world_position_offset_disable_distance(15000)
            clone.set_bounds_scale(1.5)
    except Exception:
        session.restore()
        raise
    print('ACADEMY_TREE_APPLIED', json.dumps(session.status()))


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('prepare', 'apply', 'restore', 'status'))
    parser.add_argument('directory', nargs='?', type=Path)
    args = parser.parse_args()
    if args.action == 'prepare':
        if args.directory is None:
            parser.error('prepare needs the local authored export root')
        prepare(args.directory)
    elif args.action == 'apply':
        apply()
    elif args.action == 'restore':
        preview.current().restore()
    else:
        print(json.dumps(preview.current().status()))
