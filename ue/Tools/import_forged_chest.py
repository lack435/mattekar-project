"""Import the forged strongbox in the native body and hinge frames."""
import unreal

import authored_roof_weather as weather
import collision_lod
import section_preserving_lods
from import_cottage_props import promote, require
from authored_prop_materials import import_texture
from preview_oak_furniture import material as oak_material
from preview_bottle_grapes import custom

ROOT = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'


def iron_texture(directory, filename, texture_name, linear):
    if directory is None:
        return require(ROOT+texture_name)
    texture = import_texture(directory/filename, texture_name, linear=linear)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('compression_no_alpha', False)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False):
        raise RuntimeError('Could not save '+texture_name)
    return texture


def iron_finish(directory=None):
    texture = iron_texture(directory, 'chest-forge.png', 'T_forged_chest_hammer', True)
    atlas = iron_texture(directory, 'chest-patina.png', 'T_forged_chest_patina', False)
    planishing = iron_texture(directory, 'chest-planishing.png', 'T_forged_chest_planishing', True)
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    hammer = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
    hammer.texture = texture
    hammer.sampler_type = unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
    facets = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
    facets.texture = planishing
    facets.sampler_type = unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
    detail = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate)
    for node, output, channel in ((hammer,'RGBA','A'),(facets,'RGBA','B'),(vertex,'B','Alpha')):
        if not mel.connect_material_expressions(node, output, detail, channel):
            raise RuntimeError('Could not select the planished fitting detail: '+channel)
    painted = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
    painted.texture = atlas
    painted.sampler_type = unreal.MaterialSamplerType.SAMPLERTYPE_COLOR
    atlas_uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    atlas_uv.set_editor_property('coordinate_index', 1)
    if not mel.connect_material_expressions(atlas_uv, '', painted, 'UVs'):
        raise RuntimeError('Could not bind the iron patina UV channel')
    # The linear alpha byte is neutral at 128. Positive values carry oxide,
    # negative values expose the brighter, smoother lip of a fresh score.
    finish = custom(mel, mat, 'float s=(Mask.x*255-128)/127; return float3(max(s,0),max(-s,0),0);',
                    {'Mask':painted})
    if not mel.connect_material_expressions(painted, 'A', finish, 'Mask'):
        raise RuntimeError('Could not bind the signed iron finish')
    wear = custom(mel, mat, 'return min(.85,3.2*max(0,Tint.r-.22)+.44*Strike.b*(1-Tint.b*Finish.r)+.78*Finish.g);',
                  {'Tint':vertex,'Strike':detail,'Finish':finish})
    # The patina atlas has eight rows, counted from the bottom in Blender. FBX
    # flips V for Unreal. Gutters separate the vault, ends and strap islands.
    parts = custom(mel, mat,
                   'float v = 1 - UV.y; '
                   'bool lid = v > .25 && v < .625 && (UV.x > .5 || v > .5); '
                   'bool strap = v > .625 && (v < .75 || UV.x < .125 || (UV.x > .25 && UV.x < .625)); '
                   'float fitting = saturate(Tint.b / .82); '
                   'return float3(lid ? .5 : 0, fitting, strap ? fitting : 0);',
                   {'UV':atlas_uv,'Tint':vertex})
    color = custom(mel, mat,
                   'float l=dot(Paint.rgb,float3(.30,.59,.11)); '
                   'float3 neutral=lerp(l.xxx,Paint.rgb,.18)*float3(.95,.98,1.03); '
                   'float3 scale = lerp(float3(.30,.32,.35),float3(.54,.56,.59),Finish.r); '
                   'float3 dark = lerp(neutral * scale,float3(.30,.32,.35),Wear.x); '
                   'float3 slate = lerp(neutral * .68,float3(.28,.30,.32),Wear.x); '
                   'return lerp(dark,slate,Parts.r);',
                   {'Paint':painted,'Wear':wear,'Finish':finish,'Parts':parts})
    # The packed source stores OpenGL tangent XY. FBX import flips V for UE.
    normal = custom(mel, mat, 'float2 xy = (Strike.rg*2-1)*float2(1,-1); '
                    'return float3(xy, sqrt(saturate(1-dot(xy,xy))));', {'Strike': detail})
    oxide = custom(mel, mat, 'return Finish.r*(1-Wear.x);', {'Finish':finish,'Wear':wear})
    rough = custom(mel, mat,
                   'float dark = clamp(.55*Strike.a-.07+.49*Oxide.x-.13*Wear.x-.10*Finish.g,.12,.93); '
                   'float slate = Strike.a+.19*Oxide.x-.16*Wear.x-.20*Finish.g; '
                   'return saturate(lerp(dark,slate,Parts.r)+.16*Parts.g*(1-.6*Oxide.x));',
                   {'Strike':detail,'Oxide':oxide,'Wear':wear,'Finish':finish,'Parts':parts})
    metal = custom(mel, mat,
                   'return saturate(lerp(.84+.12*Wear.x-.68*Oxide.x,.74+.14*Wear.x-.58*Oxide.x,Parts.r));',
                   {'Wear':wear,'Oxide':oxide,'Parts':parts})
    # Keep straps dark forged charcoal iron so plain chest stays unmistakably dark iron in daylight
    # and contrasts clearly in darkness against the bright silver-framed teal chest.
    silver = custom(mel, mat,
                    'float clean = saturate(1-1.4*Oxide.x); '
                    'return Parts.b*clean*saturate(.14+.38*Wear.x+.22*Strike.b);',
                    {'Parts':parts,'Oxide':oxide,'Wear':wear,'Strike':detail})
    color = custom(mel, mat, 'return lerp(Base.rgb,float3(.16,.17,.19),Silver.x*.65);',
                   {'Base':color,'Silver':silver})
    rough = custom(mel, mat, 'return max(.36,Base.x-min(.06*Silver.x,max(0,Base.x-.36)));',
                   {'Base':rough,'Silver':silver})
    metal = custom(mel, mat, 'return lerp(Base.x,.82,Silver.x);', {'Base':metal,'Silver':silver})
    for node, channel in ((color, prop.MP_BASE_COLOR), (normal, prop.MP_NORMAL),
                          (rough, prop.MP_ROUGHNESS), (metal, prop.MP_METALLIC)):
        mel.connect_material_property(node, '', channel)
    weather.compose_exterior(mat, {'response': weather.IRON, 'allow_snow': True})
    mel.recompile_material(mat)
    return promote(mat, ROOT+'M_forged_chest_iron')


def finishes(directory=None):
    iron = iron_finish(directory)

    # The shared tavern oak supplies the grain. Only this unvarnished lining is more matte.
    oak = oak_material()
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    mel.get_material_property_input_node(oak, prop.MP_ROUGHNESS).set_editor_property('r', .66)
    mel.get_material_property_input_node(oak, prop.MP_SPECULAR).set_editor_property('r', .34)
    weather.compose_exterior(oak, {'response': weather.OAK, 'allow_snow': True})
    mel.recompile_material(oak)
    finished = {'ForgedIron': iron, 'HoneyOak': promote(oak, ROOT+'M_forged_chest_oak')}
    return finished


def import_piece(source, role, finishes, lods=None, preserve_surfaces=False, drop_weak=True):
    task = unreal.AssetImportTask()
    task.filename = str(source)
    task.destination_path = ROOT.rstrip('/')
    task.destination_name = 'SM_' + role.replace('-', '_') + '_forged'
    task.automated = task.replace_existing = task.replace_existing_settings = True
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = options.import_textures = options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.generate_lightmap_u_vs = data.auto_generate_collision = False
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    task.options = options
    task.factory = unreal.FbxFactory()
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag+' 0')
    try:
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag+' '+str(previous))
    mesh = next((o for o in task.get_objects() if isinstance(o, unreal.StaticMesh)), None)
    if not mesh:
        raise RuntimeError('Strongbox import failed: '+str(source))
    slots = list(mesh.static_materials)
    if {str(slot.material_slot_name) for slot in slots} != set(finishes):
        raise RuntimeError('Strongbox requires its iron and oak slots: '+str(slots))
    for slot in slots:
        slot.material_interface = finishes[str(slot.material_slot_name)]
    mesh.static_materials = slots
    levels = lods if lods is not None else [(1., 1.), (.52, .35), (.23, .12), (.10, .04)]
    section_preserving_lods.build(
        mesh, levels, weighted=preserve_surfaces, preserve_surfaces=preserve_surfaces, drop_weak=drop_weak
    )
    collision_lod.apply(mesh)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Could not save '+mesh.get_path_name())
    n_lods = mesh.get_num_lods()
    print('FORGED_CHEST_IMPORTED', role, mesh.get_bounding_box(),
          'R=%.2f' % mesh.get_bounds().sphere_radius,
          [mesh.get_num_triangles(i) for i in range(n_lods)])
    return mesh
