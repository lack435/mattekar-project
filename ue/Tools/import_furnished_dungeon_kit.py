"""Reimport the furnished chamber payload using its checked-in editable UE graphs.

Material masters are part of the saved kit, like the FBX and image sources. This
import does not reconstruct a live art audition or install any runtime route.
"""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_surface_tiers
import dungeon_lod
import section_preserving_lods
from holtburg_texture_settings import configure as configure_texture
from import_cottage_props import save
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session
import authored_roof_weather as weather
from material_weather_intent import clear, exempt, exterior

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/'
TEXTURES = {
    'PlasterBase': ('plaster-base.png', True),
    'PlasterNormal': ('plaster-normal.png', False),
    'PlasterSurface': ('plaster-surface.png', False),
    'MineralField': ('mineral-field.png', False),
    'MineralGrain': ('mineral-grain.png', False),
    'SlateBase': ('slate-base.png', True),
    'SlateNormal': ('slate-normal.png', False),
    'SlateRoughness': ('slate-roughness.png', False),
    'StoneBase': ('stone-base.png', True),
    'StoneNormal': ('stone-normal.png', False),
    'StoneSurface': ('stone-surface.png', False),
}
MAP_INPUTS = {
    'EarthenPlaster': dict(Plate='MineralGrain', Relief='PlasterNormal', Surface='MineralField'),
    'Slate': dict(Plate='SlateBase', Relief='SlateNormal', Wear='SlateRoughness'),
    'Foundation': dict(Plate='StoneBase', Relief='StoneNormal', Surface='StoneSurface'),
    'PierStone': dict(Plate='StoneBase', Relief='StoneNormal', Surface='StoneSurface'),
}
# The hearth is a placed Setup that can stand outdoors, so its opaque finishes compose the gated
# exterior stage, which stays dry under a roof (#4596); its fire takes no weather anywhere. The
# chamber's own shell finishes stay interior.
EXTERIOR = {'HearthMortar': weather.PLASTER, 'HearthHearth': weather.STONE, 'HearthStone': weather.STONE,
            'HearthHood': weather.STONE, 'HearthSoot': weather.STONE, 'HearthAsh': weather.PLASTER,
            'HearthOak': weather.OAK}
DRY = {'HearthChar': 'emissive', 'HearthEmber': 'emissive', 'HearthFlame': 'emissive'}


def gated(material):
    """Whether a checked-in graph already carries the gated exterior stage from an earlier import."""
    return any(isinstance(node, unreal.MaterialExpressionScalarParameter) and
               str(node.get_editor_property('parameter_name')) == weather.EXTERIOR_GATE
               for node in unreal.MaterialEditingLibrary.get_material_expressions(material))


def payload():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.furnished-dungeon-kit.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid furnished dungeon kit identity/license')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Furnished dungeon payload mismatch: ' + name)
    return manifest


def textures():
    result = {}
    for name, (filename, color) in TEXTURES.items():
        task = unreal.AssetImportTask()
        task.filename = str(SOURCE / filename)
        task.destination_path = ROOT.rstrip('/')
        task.destination_name = 'T_' + name
        task.automated = task.replace_existing = True
        task.save = False
        task.factory = unreal.TextureFactory()
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(ROOT + 'T_' + name)
        if not texture:
            raise RuntimeError('Cannot import furnished kit texture: ' + name)
        configure_texture(texture, color)
        if name in ('MineralField', 'MineralGrain'):
            texture.compression_settings = unreal.TextureCompressionSettings.TC_GRAYSCALE
            texture.srgb = False
            texture.mip_gen_settings = unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE
        texture.address_x = texture.address_y = unreal.TextureAddress.TA_WRAP
        save(texture)
        result[name] = texture
    return result


def materials(manifest, maps):
    editing = unreal.MaterialEditingLibrary
    result = {}
    for role in manifest['materials']:
        material = unreal.load_asset(ROOT + 'M_' + role)
        if not isinstance(material, unreal.Material):
            raise RuntimeError('Missing checked-in editable material graph: ' + role)
        if role in MAP_INPUTS:
            expected = MAP_INPUTS[role]
            matches = []
            for node in editing.get_material_expressions(material):
                if isinstance(node, unreal.MaterialExpressionCustom):
                    names = [str(v) for v in editing.get_material_expression_input_names(node)]
                    if set(expected) <= set(names):
                        inputs = list(editing.get_inputs_for_material_expression(material, node))
                        if len(inputs) != len(names):
                            raise RuntimeError('Incomplete material inputs: ' + role)
                        matches.append(dict(zip(names, inputs)))
            if len(matches) != 1:
                raise RuntimeError('Ambiguous surface graph: ' + role)
            for input_name, texture_name in expected.items():
                matches[0][input_name].set_editor_property('texture', maps[texture_name])
                if texture_name in ('MineralField', 'MineralGrain'):
                    matches[0][input_name].set_editor_property('sampler_type',
                                                              unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
        for node in editing.get_material_expressions(material):
            if isinstance(node, (unreal.MaterialExpressionTextureObject, unreal.MaterialExpressionTextureSample)):
                texture = node.get_editor_property('texture')
                if texture and not texture.get_path_name().startswith('/Game/Mattekar/'):
                    raise RuntimeError('Non-product texture dependency: ' + role)
        # Preserve the accepted High appearance, while giving the shallow
        # plaster trace the normal saved surface-tier route for future binding.
        if role == 'EarthenPlaster' and not authored_surface_tiers.has_tier_gates(material):
            high = next(node for node in editing.get_material_expressions(material)
                        if isinstance(node, unreal.MaterialExpressionStaticSwitchParameter)
                        and str(node.get_editor_property('parameter_name')) == 'SurfaceTierHigh')
            enabled, zero = editing.get_inputs_for_material_expression(material, high)
            gate = editing.create_material_expression(material, unreal.MaterialExpressionStaticSwitchParameter)
            gate.set_editor_property('parameter_name', 'SurfaceTierEnabled')
            gate.set_editor_property('default_value', True)
            if not (editing.connect_material_expressions(enabled, '', gate, 'True')
                    and editing.connect_material_expressions(zero, '', gate, 'False')
                    and editing.connect_material_expressions(gate, '', high, 'True')):
                raise RuntimeError('Cannot connect plaster surface tiers')
        if role not in EXTERIOR:
            exempt(material, DRY.get(role, 'interior'))
        elif gated(material):
            clear(material)
        else:
            exterior(material, EXTERIOR[role])
        editing.recompile_material(material)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError(role + ': ' + str(errors))
        save(material)
        result[role] = material
    return result


def mesh(name, row, finishes, source=SOURCE, root=ROOT):
    """Import one piece with four LODs. A row names its 'material', or 'materials' bound by slot name."""
    task = unreal.AssetImportTask()
    task.filename = str(source / (name + '.fbx'))
    task.destination_path = root.rstrip('/')
    task.destination_name = 'SM_' + name
    task.automated = task.replace_existing = task.replace_existing_settings = True
    task.save = False
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = options.import_textures = options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = data.generate_lightmap_u_vs = False
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    data.compute_weighted_normals = data.remove_degenerates = False
    existing = unreal.load_asset(root + 'SM_' + name)
    if existing:
        previous = existing.get_editor_property('asset_import_data')
        for property_name in ('normal_import_method', 'vertex_color_import_option', 'compute_weighted_normals',
                              'remove_degenerates', 'generate_lightmap_u_vs'):
            previous.set_editor_property(property_name, data.get_editor_property(property_name))
    task.options = options
    task.factory = unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = next((obj for obj in task.get_objects() if isinstance(obj, unreal.StaticMesh)), None)
    if not asset:
        raise RuntimeError('Cannot import furnished kit mesh: ' + name)
    roles = row.get('materials', [row.get('material')])
    slots = [str(slot.material_slot_name) for slot in asset.static_materials]
    if len(slots) != len(roles) or (len(roles) > 1 and sorted(slots) != sorted(roles)):
        raise RuntimeError('Unexpected furnished kit slots: ' + name + ': ' + str(slots))
    for index, slot in enumerate(slots):
        asset.set_material(index, finishes[roles[0] if len(roles) == 1 else slot])
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    # Configure the base before reduction. New LOD models inherit these build
    # settings; changing them one by one afterwards reruns every reduction.
    settings = editor.get_lod_build_settings(asset, 0)
    settings.use_full_precision_u_vs = True
    settings.recompute_normals = settings.recompute_tangents = settings.compute_weighted_normals = False
    editor.set_lod_build_settings(asset, 0, settings)
    # Keep tiny flame cards intact. Other pieces retain source LOD0 and reduce
    # physical surface detail with distance, rather than adding preview chunks.
    # A thin trim section (a module's cap strip) would vanish at the lowest
    # fractions, so those LODs are raised until they keep it (#3548).
    fractions = (1., 1., 1., 1.) if name == 'HearthFlame' else (1., .5, .2, .05)
    section_preserving_lods.build(asset, zip(fractions, (1., .6, .25, .1)))
    dungeon_lod.apply(asset)
    # The runtime clips the floor to each extracted dungeon region from its LOD buffers
    # (AcDungeonRegionMesh::Read); a cooked build keeps them only for a CPU-access mesh.
    asset.set_editor_property('allow_cpu_access', name == 'Floor')
    save(asset)
    return asset


def build():
    require_no_play_session('Importing the furnished dungeon kit')
    manifest = payload()
    pieces = json.loads((SOURCE / 'pieces.json').read_text(encoding='ascii'))
    finishes = materials(manifest, textures())
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        meshes = {name: mesh(name, row, finishes) for name, row in pieces.items()}
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    report = {'source_revision': manifest['source_revision'],
              'meshes': {name: {'triangles': [asset.get_num_triangles(i) for i in range(4)],
                                'sections': [asset.get_num_sections(i) for i in range(4)]}
                         for name, asset in meshes.items()},
              'materials': {role: str(unreal.MaterialEditingLibrary.get_statistics(material))
                            for role, material in finishes.items()}}
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'FurnishedDungeonKitImportReport.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('FURNISHED_DUNGEON_KIT_SAVED', len(meshes), len(finishes))


if __name__ == '__main__':
    build()
