"""Build the Gharu'ndim town arch and wall sign in a rendering editor outside PIE."""

import hashlib
import itertools
import json
import sys
from pathlib import Path

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
import lod_audit_dump
import lod_budget
from import_cottage_props import promote, require, save, set_reduced_lods
from import_shop_signs import import_painting
from material_graph_edit import batch, quiet, require_no_play_session

ROOT = '/Game/Mattekar/Rendition/WorldArt/Signs/Gharundim/'
SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Signs/Gharundim'


def import_relief(name, source=SOURCE, root=ROOT):
    task = u.AssetImportTask()
    task.filename = str(source / (name + '.png'))
    task.destination_path = root.rstrip('/')
    task.destination_name = 'T_' + name
    task.automated = True
    task.replace_existing = True
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = require(root + 'T_' + name)
    texture.set_editor_property('srgb', False)
    texture.set_editor_property('compression_settings', u.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('never_stream', False)
    save(texture)


def keep_resident(path):
    # A full streaming pool cuts a sign's painting to a 64 px mip while the player reads it.
    # Only signs near the player load, at about 2 MB each.
    texture = require(path)
    texture.set_editor_property('never_stream', True)
    save(texture)


def finish(painting=None):
    mat = u.new_object(u.Material)
    ed = u.MaterialEditingLibrary
    with batch(mat) as graph:
        quiet(mat, 'used_with_instanced_static_meshes', True)

        def expr(kind, **settings):
            node = ed.create_material_expression(mat, getattr(u, 'MaterialExpression' + kind))
            for key, value in settings.items():
                quiet(node, key, value)
            return node

        def bind(prop, node, pin=''):
            assert ed.connect_material_property(node, pin, getattr(u.MaterialProperty, 'MP_' + prop))

        def custom(prop, code, **inputs):
            node = expr('Custom', code=code, output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
            pins = []
            for key in inputs:
                pin = u.CustomInput()
                quiet(pin, 'input_name', key)
                pins.append(pin)
            node.set_editor_property('inputs', pins)
            for key, source in inputs.items():
                assert ed.connect_material_expressions(source, 'A' if key == 'Cavity' else '', node, key)
            bind(prop, node)

        color = expr('VertexColor')
        # The same height field drives light response and wear. RG encodes
        # tangent slopes, B is patina and A holds recessed pits and fibres.
        # A shop face binds its own Relief, baked from the cracks in its painting.
        relief = {'parameter_name': 'Relief'} if painting else {}
        detail = expr(
            'TextureSampleParameter2D' if painting else 'TextureSample',
            texture=require(ROOT + ('T_Grain' if painting else 'T_Hammered')),
            sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR,
            **relief,
        )
        if painting:
            tex = expr(
                'TextureSampleParameter2D',
                parameter_name='Painting',
                texture=painting,
                sampler_type=u.MaterialSamplerType.SAMPLERTYPE_COLOR,
            )
            # Shop boards (blue vertex channel) carry their final colour in the painting.
            custom(
                'BASE_COLOR',
                """
                float3 wood = lerp(T.rgb, dot(T.rgb,float3(.27,.62,.11)).xxx,.32);
                wood *= float3(.74,.78,.79)*C.r;
                float wear = smoothstep(.28,.71,C.r)*(1.-smoothstep(.74,.98,C.r));
                float ink = 1.-smoothstep(.01,.078,T.r);
                wood += float3(.075,.054,.034)*wear*smoothstep(.24,.77,D.b);
                float fibre = (D.b-.5)*.52 - (Cavity-.43)*.32;
                return lerp(wood*(1.+fibre*(1.-.4*ink)),T.rgb*(1.+.16*fibre),C.b);""",
                T=tex,
                C=color,
                D=detail,
                Cavity=detail,
            )
            custom(
                'NORMAL', 'return normalize(float3((2.*D.xy-1.)*lerp(.55,.8,C.b),1.));', D=detail, C=color
            )
            custom('ROUGHNESS', 'return lerp(.60+.26*Cavity,.76+.18*Cavity,C.b);', C=color, Cavity=detail)
            bind('SPECULAR', expr('Constant', r=0.24))
        else:
            custom(
                'BASE_COLOR',
                """
                float3 alloy=C.g<.20 ? float3(.175,.173,.16) : C.g<.52 ? float3(.076,.086,.104)
                    : C.g<.85 ? float3(.305,.186,.077) : float3(.089,.062,.043);
                float edge=smoothstep(.70,.97,C.r);
                float oxide=smoothstep(.47,.85,Cavity+.23*(.5-D.b));
                float dirt=saturate(1.22*(.56-C.r)+.48*oxide);
                float3 bare=float3(.34,.32,.28);
                float3 patina=lerp(alloy,float3(.085,.042,.021),oxide*.72);
                float3 metal=lerp(patina,bare,edge*(.22+.56*smoothstep(.29,.76,D.b)));
                return lerp(metal*(.62+.83*D.b)*(.46+.83*C.r),float3(.023,.015,.01),dirt);""",
                D=detail,
                Cavity=detail,
                C=color,
            )
            custom('NORMAL', 'return normalize(float3((2.*D.xy-1.)*.72,1.));', D=detail)
            custom(
                'ROUGHNESS',
                'return clamp(.63+.28*Cavity-.32*C.r+.18*(.5-D.b)-.08*smoothstep(.73,.98,C.r),.25,.87);',
                C=color,
                D=detail,
                Cavity=detail,
            )
            custom(
                'METALLIC',
                'return saturate(.54+.47*C.r-.52*smoothstep(.49,.89,Cavity));',
                C=color,
                Cavity=detail,
            )
        weather.compose_exterior(
            mat, {'response': weather.OAK if painting else weather.IRON, 'allow_snow': True}
        )
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    name = 'M_Plaque' if painting else 'M_Forge'
    return promote(mat, '/Game/Mattekar/Rendition/WorldArt/Gharundim/Signs/' + name)


def levels(asset, floors):
    counts = set_reduced_lods(asset, ((1, 1), (0.44, 0.23), (0.16, 0.1), (0.055, 0.04)))
    surfaces = []
    for i in range(len(counts)):
        corners = iter(lod_audit_dump.read_level(asset, i)[0])
        points = zip(corners, corners, corners)
        surfaces.append(list(zip(points, points, points)))
    moves = [
        max(lod_budget.surface_move(a, b, samples=n) for n in (800, lod_budget.SAMPLES))
        for a, b in itertools.pairwise(surfaces)
    ]
    distances = lod_budget.swap_distances(moves, floors, budget_px=1.85)
    sizes = lod_budget.screen_sizes(asset.get_bounds().sphere_radius, distances)
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    if not editor.set_lod_screen_sizes(asset, sizes):
        raise RuntimeError(asset.get_name())
    pixels = [round(lod_budget.move_px(m, d), 3) for m, d in zip(moves, distances)]
    u.log(f'SIGN_LOD {asset.get_name()} triangles={counts} cm={distances} p95px={pixels}')


def build_mesh(name, materials, floors, source=SOURCE, root=ROOT):
    mesh = u.new_object(u.DynamicMesh)
    data = json.loads((source / (name.lower() + '.mesh.json')).read_bytes())
    for index, role in enumerate(materials):
        section = data[role]
        buffers = u.GeometryScriptSimpleMeshBuffers()
        buffers.vertices = [u.Vector(*v) for v in section['vertices']]
        buffers.triangles = [u.IntVector(*v) for v in section['triangles']]
        buffers.normals = [u.Vector(*v) for v in section['normals']]
        buffers.uv0 = [u.Vector2D(*v) for v in section['uvs']]
        buffers.vertex_colors = [
            u.LinearColor(wear, alloy, float(name == 'Bracket'), 1) for wear, alloy in section['colors']
        ]
        u.GeometryScript_MeshEdits.append_buffers_to_mesh(mesh, buffers, index)
    mesh.weld_mesh_edges(u.GeometryScriptWeldEdgesOptions())
    target = root + 'SM_' + name
    if u.EditorAssetLibrary.does_asset_exist(target):
        asset = require(target)
    else:
        create = u.GeometryScriptCreateNewStaticMeshAssetOptions()
        create.enable_collision = False
        asset, outcome = u.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(
            mesh, target, create
        )
        if not asset or outcome != u.GeometryScriptOutcomePins.SUCCESS:
            raise RuntimeError('Could not create ' + target)
    options = u.GeometryScriptCopyMeshToAssetOptions()
    options.replace_materials = True
    options.new_materials = list(materials.values())
    options.new_material_slot_names = list(materials)
    options.enable_recompute_normals = False
    _, outcome = u.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
        mesh, asset, options, u.GeometryScriptMeshWriteLOD()
    )
    if outcome != u.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Could not build ' + target)
    levels(asset, floors)
    save(asset)


def build():
    require_no_play_session('Building Gharundim signs')
    files = json.loads((SOURCE / 'provenance.json').read_bytes())['files']
    for name, digest in files.items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Payload mismatch: ' + name)
    for name in files:
        if name.endswith('_Relief.png'):
            import_relief(name[:-4])
            keep_resident(ROOT + 'T_' + name[:-4])
        elif name.startswith('0x') and name.endswith('.png'):
            import_painting(SOURCE / name, 'T_' + name[2:-4])
            keep_resident('/Game/Mattekar/Rendition/WorldArt/Signs/ShopSigns/T_' + name[2:-4])
    for name in ('Grain', 'Hammered'):
        import_relief(name)
    materials = {
        'Iron': finish(),
        'Plaque': finish(require('/Game/Mattekar/Rendition/WorldArt/Signs/ShopSigns/T_050017DB')),
    }
    build_mesh('Arch', materials, (2000, 5000, 10000))
    build_mesh('Bracket', materials, (850, 2200, 5000))
    u.log('GHARUNDIM_SIGNS PASS')


if __name__ == '__main__':
    build()
