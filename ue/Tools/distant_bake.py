"""Install an authored building's capture bake as its last, single-section LOD (a far proxy).

The bake (art-lab: gharundim-structures/bazaar-distant-v1, sho-structures/distant-v1) is a remeshed
shell with base, normal, metallic/roughness/specular and occlusion maps captured from the dry finishes,
under <source>/Distant/<name>*. Its slot is <prefix>Distant_<name>; AcReducedLodSections exempts such a
last LOD from keeping LOD0's sections.
"""
import unreal

import authored_roof_weather as weather
from gharundim_bazaar_materials import expression
from import_cottage_props import promote, save
from material_graph_edit import batch, quiet
from winter_cap_graph import compose_winter_cap


def texture(source, root, name, channel):
    task = unreal.AssetImportTask()
    task.filename = str(source / 'Distant' / (name + '_' + channel + '.png'))
    task.destination_path = root.rstrip('/')
    task.destination_name = 'T_' + name + '_' + channel
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = unreal.load_asset(root + task.destination_name)
    if not asset:
        raise RuntimeError('Missing distant texture: ' + task.filename)
    asset.set_editor_property('srgb', channel == 'base')
    asset.set_editor_property('compression_settings',
        unreal.TextureCompressionSettings.TC_NORMALMAP if channel == 'normal' else
        unreal.TextureCompressionSettings.TC_DEFAULT if channel == 'base' else
        unreal.TextureCompressionSettings.TC_MASKS)
    asset.set_editor_property('never_stream', False)
    asset.set_editor_property('max_texture_size', 2048)
    asset.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    save(asset)
    return asset


def material(source, root, name, response=weather.STONE, winter_cap=None):
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    textures = {channel: texture(source, root, name, channel) for channel in ('base', 'normal', 'mrs', 'ao')}
    candidate = unreal.new_object(unreal.Material)
    with batch(candidate) as compiled:
        quiet(candidate, 'used_with_instanced_static_meshes', True)
        nodes = {}
        for channel, asset in textures.items():
            nodes[channel] = expression(candidate, unreal.MaterialExpressionTextureSample,
                texture=asset, sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if channel == 'base' else
                unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if channel == 'normal' else
                unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        for channel, pin, output in (('base', 'RGB', prop.MP_BASE_COLOR),
                                     ('normal', 'RGB', prop.MP_NORMAL),
                                     ('ao', 'R', prop.MP_AMBIENT_OCCLUSION)):
            editing.connect_material_property(nodes[channel], pin, output)
        # Weather composition reads whole nodes, so give each packed channel
        # a scalar mask rather than connecting a TextureSample output directly.
        for channel, output in (('r', prop.MP_METALLIC), ('g', prop.MP_ROUGHNESS), ('b', prop.MP_SPECULAR)):
            mask = expression(candidate, unreal.MaterialExpressionComponentMask,
                r=channel == 'r', g=channel == 'g', b=channel == 'b', a=False)
            editing.connect_material_expressions(nodes['mrs'], 'RGB', mask, '')
            editing.connect_material_property(mask, '', output)
        weather.compose_exterior(candidate, {'response': response})
    if compiled.errors:
        raise RuntimeError(name + ': ' + str(compiled.errors))
    if winter_cap:
        compose_winter_cap(candidate, winter_cap)
    return promote(candidate, root + 'M_' + name)


def install(source, root, name, mesh, finish, screen_size, prefix='GH_'):
    task = unreal.AssetImportTask()
    task.filename = str(source / 'Distant' / (name + '.fbx'))
    task.destination_path = root.rstrip('/')
    task.destination_name = 'SM_ImportDistant_' + name
    task.automated = True
    task.replace_existing = True
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = False
    options.import_textures = False
    options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = False
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    task.options = options
    task.factory = unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    temporary = next((asset for asset in task.get_objects() if isinstance(asset, unreal.StaticMesh)), None)
    if not temporary:
        raise RuntimeError('Missing distant mesh: ' + name)
    slots = list(temporary.static_materials)
    if len(slots) != 1:
        raise RuntimeError('A distant bake must have one section: ' + name)
    slots[0].material_interface = finish
    slot_name = prefix + 'Distant_' + name
    slots[0].material_slot_name = slot_name
    temporary.static_materials = slots
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    # The bake follows however many close levels the importer kept (lod_chain can leave out a
    # close LOD2 whose band the bake all but covers, #4995), and replaces a bake already there.
    count = mesh.get_num_lods()
    names = [str(slot.material_slot_name) for slot in mesh.static_materials]
    last = count - 1
    baked = (count > 1 and mesh.get_num_sections(last) == 1
             and names[editor.get_lod_material_slot(mesh, last, 0)] == slot_name)
    index = last if baked else count
    screens = list(editor.get_lod_screen_sizes(mesh))[:index] + [screen_size]
    if editor.set_lod_from_static_mesh(mesh, index, temporary, 0, True) != index:
        raise RuntimeError('Cannot append the distant LOD: ' + name)
    if not editor.set_lod_screen_sizes(mesh, screens):
        raise RuntimeError('Cannot set the distant switch: ' + name)
    # A remeshed shell can close a doorway, so it never becomes the camera body: its section cooks no
    # collision, and the collision rule never picks such a level (the Sho grocer's bake keeps 6% of LOD0).
    editor.enable_section_collision(mesh, False, index, 0)
    if editor.is_section_collision_enabled(mesh, index, 0):
        raise RuntimeError('Cannot turn off the distant collision: ' + name)
    mesh.set_editor_property('lod_for_collision', 0)  # the rule picks a close level (#4995)
    save(mesh)
    unreal.EditorAssetLibrary.delete_asset(temporary.get_path_name())
