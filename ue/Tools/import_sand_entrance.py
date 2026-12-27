"""Import the accepted original sand entrance and its four authored LODs."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_texture_settings import compress
from import_cottage_props import promote
from import_tower_house import create_mesh
from material_graph_edit import batch, mesh_position, quiet, surface_node
from material_weather_intent import exempt
from manifest_io import write_json_atomic
import authored_roof_weather as weather
import collision_lod

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/SandEntrance'
ROOT = '/Game/Mattekar/Rendition/WorldArt/SandEntrance/'


def payload():
    manifest = json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.sand-entrance.payload.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid sand-entrance payload identity/license')
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Sand-entrance payload mismatch: '+name)
    data = json.loads((SOURCE/'entrance.mesh.json').read_text(encoding='ascii'))
    if data['schema'] != 'mattekar.sand-entrance.v1':
        raise ValueError('Invalid sand-entrance mesh schema')
    return data


def texture(filename, name):
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(SOURCE/filename),destination_path=ROOT.rstrip('/'),
                           destination_name=name,automated=True,replace_existing=True,save=False).items():
        task.set_editor_property(key,value)
    task.set_editor_property('factory',unreal.TextureFactory())
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = unreal.load_asset(ROOT+name)
    if not asset:
        raise RuntimeError('Failed texture import: '+filename)
    asset.set_editor_property('srgb',True)
    asset.set_editor_property('never_stream',False)
    asset.set_editor_property('power_of_two_mode',unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    compress(asset)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Failed texture save: '+filename)
    return asset


def material(name, textures, *, roles=0, interior=0, ramp=0, rim=False, exterior=False):
    mat = unreal.new_object(unreal.Material)
    edit = unreal.MaterialEditingLibrary
    code = (SOURCE/'soil-production.hlsl').read_text(encoding='ascii')
    # Mask has its own small expression. Depth/shadow passes never evaluate the
    # six texture samples and procedural shading just to trim the native rim.
    code = code.split('// The independent curved bank covers')[0]
    with batch(mat) as compiled:
        quiet(mat,'two_sided',True)
        quiet(mat,'tangent_space_normal',False)
        if rim:
            quiet(mat,'blend_mode',unreal.BlendMode.BLEND_MASKED)
        world = edit.create_material_expression(mat,unreal.MaterialExpressionWorldPosition)
        model = mesh_position(mat,world)
        bindings = dict(P=world,Model=model,
                        SurfaceNormal=edit.create_material_expression(mat,unreal.MaterialExpressionVertexNormalWS),
                        VertexRoles=edit.create_material_expression(mat,unreal.MaterialExpressionVertexColor))
        for key,value in dict(AuthoredRoles=roles,InteriorRock=interior,RampFaceNormals=ramp).items():
            node=edit.create_material_expression(mat,unreal.MaterialExpressionConstant)
            quiet(node,'r',value)
            bindings[key]=node
        for key,asset in textures.items():
            node=edit.create_material_expression(mat,unreal.MaterialExpressionTextureObject)
            quiet(node,'texture',asset)
            bindings[key]=node
        outputs=(('Colour',3),('Normal',3),('Roughness',1),('AO',1))
        nodes=surface_node(mat,code,bindings,outputs)
        for key,prop in [('Colour',unreal.MaterialProperty.MP_BASE_COLOR),('Normal',unreal.MaterialProperty.MP_NORMAL),
                         ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),('AO',unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)]:
            edit.connect_material_property(nodes[key],'',prop)
        spec=edit.create_material_expression(mat,unreal.MaterialExpressionConstant)
        quiet(spec,'r',.5)
        edit.connect_material_property(spec,'',unreal.MaterialProperty.MP_SPECULAR)
        if rim:
            mask=surface_node(mat,'float2 radial=Model.xy-float2(-30,-74);\n'
                              'float angle=atan2(radial.y,radial.x);\n'
                              'float r=pow(pow(abs(cos(angle))/660,1.8)+pow(abs(sin(angle))/610,1.8),-1.0/1.8);\n'
                              'r+=-24+6*sin(angle*3+.7)+3*sin(angle*5+1.1);\n'
                              'float Mask=step(r+45,length(radial));',{'Model':model},(('Mask',1),))
            edit.connect_material_property(mask['Mask'],'',unreal.MaterialProperty.MP_OPACITY_MASK)
        if exterior:
            # Loose permeable earth: darken when wet while remaining rough.
            response=dict(weather.PLASTER,SurfaceWetRoughnessTarget=.78,SurfaceWetSpecularTarget=.25)
            weather.compose_exterior(mat,{'response':response})
            # Sand has authored smooth normals, including the corrected ramp
            # floor. Flat roof directions would reveal every triangle in rain.
            direction=next(node for node in edit.get_material_expressions(mat)
                           if isinstance(node,unreal.MaterialExpressionCustom) and
                           str(node.get_editor_property('description'))=='Authored roof surface direction')
            entry=unreal.CustomInput()
            entry.set_editor_property('input_name','N')
            quiet(direction,'inputs',[entry])
            quiet(direction,'code','return normalize(N);')
            if not edit.connect_material_expressions(nodes['Normal'],'',direction,'N'):
                raise RuntimeError('Cannot share the sand normal with its weather response')
        else:
            exempt(mat,'interior')
    if compiled.errors:
        raise RuntimeError('Sand material compilation failed: '+str(compiled.errors))
    return promote(mat,ROOT+'M_'+name)


def mesh(name, levels, finish):
    path=ROOT+'SM_'+name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.load_asset(path)
    asset=create_mesh(levels[0],finish,path,110)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options=unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size=False
    options.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1,screen_size=1)]
    if editor.set_lods(asset,options)<0:
        raise RuntimeError('Cannot initialize '+path)
    for level,geometry in enumerate(levels[1:],1):
        scratch_path=ROOT+'SM_ImportLOD'
        scratch=create_mesh(geometry,finish,scratch_path,110)
        if editor.set_lod_from_static_mesh(asset,level,scratch,0,True)!=level:
            raise RuntimeError('Cannot import '+path+' LOD '+str(level))
        unreal.EditorAssetLibrary.delete_asset(scratch_path)
    if not editor.set_lod_screen_sizes(asset,[1,.40,.16,.055]):
        raise RuntimeError('Cannot set LOD thresholds: '+path)
    for level in range(4):
        settings=editor.get_lod_build_settings(asset,level)
        settings.use_full_precision_u_vs=True
        settings.use_mikk_t_space=False
        editor.set_lod_build_settings(asset,level,settings)
    # Runtime fits read original donor attributes, including reduced levels.
    asset.set_editor_property('allow_cpu_access',name not in ('bank','bank_detail'))
    asset.set_editor_property('generate_mesh_distance_field',False)
    collision_lod.apply(asset)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Cannot save '+path)
    return asset


def refit_lods(names=('gravel_fan', 'rock0', 'rock1')):
    """Update LOD1..LOD3 of selected saved SandEntrance meshes while preserving LOD0 and materials."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before refitting saved sand LODs')
    data = payload()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    counts = {}
    for name in names:
        levels = data['meshes'][name]
        path = ROOT + 'SM_' + name
        asset = unreal.load_asset(path)
        if not asset:
            raise RuntimeError('Missing saved sand mesh: ' + path)
        finish = asset.get_material(0)
        for level, geometry in enumerate(levels[1:], 1):
            scratch_path = ROOT + 'SM_ImportLOD'
            scratch = create_mesh(geometry, finish, scratch_path, 110)
            if editor.set_lod_from_static_mesh(asset, level, scratch, 0, True) != level:
                raise RuntimeError('Cannot import ' + path + ' LOD ' + str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if not editor.set_lod_screen_sizes(asset, [1, .40, .16, .055]):
            raise RuntimeError('Cannot set LOD thresholds: ' + path)
        for level in range(1, 4):
            settings = editor.get_lod_build_settings(asset, level)
            settings.use_full_precision_u_vs = True
            settings.use_mikk_t_space = False
            editor.set_lod_build_settings(asset, level, settings)
        asset.set_editor_property('allow_cpu_access', name not in ('bank', 'bank_detail'))
        collision_lod.apply(asset)
        if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
            raise RuntimeError('Cannot save ' + path)
        counts[name] = [asset.get_num_triangles(i) for i in range(4)]
    print('SAND_ENTRANCE_REFIT', json.dumps(counts))
    return counts


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved sand artwork')
    data=payload()
    textures=dict(SandBase=texture('dry-sand-v5.png','T_DrySand'),SoilBase=texture('excavation-soil-base.png','T_Excavation'))
    finishes=dict(body=material('Body',textures,roles=1,exterior=True),
                  rim=material('Rim',textures,rim=True,exterior=True),
                  sand=material('Sand',textures),ramp=material('Ramp',textures,ramp=1,exterior=True),
                  corridor=material('Corridor',textures,interior=.20))
    meshes={name:mesh(name,levels,finishes['body']) for name,levels in data['meshes'].items()}
    path=ROOT+'DA_Entrance'
    kit=unreal.load_asset(path)
    if not kit:
        factory=unreal.DataAssetFactory()
        factory.set_editor_property('data_asset_class',unreal.AcSandEntranceKit)
        kit=unreal.AssetToolsHelpers.get_asset_tools().create_asset('DA_Entrance',ROOT.rstrip('/'),unreal.AcSandEntranceKit,factory)
    if not kit:
        raise RuntimeError('Cannot create the saved entrance kit')
    for name in ('bank','bank_detail'):
        kit.set_editor_property(name,meshes[name])
    for name in ('rim','sand','ramp','corridor'):
        kit.set_editor_property(name,finishes[name])
    scatter=[]
    for part in data['scatter']:
        row=unreal.AcSandEntranceScatter()
        row.set_editor_property('mesh',meshes[part['name']])
        row.set_editor_property('support_width',part.get('support_width',0))
        row.set_editor_property('support_length',part.get('support_length',0))
        row.set_editor_property('relief',part['relief'])
        poses=[]
        for pose in part['own']:
            w,x,y,z=pose['rotation']
            poses.append(unreal.Transform(location=unreal.Vector(*pose['position']),rotation=unreal.Quat(x,y,z,w).rotator(),scale=unreal.Vector(*pose['scale'])))
        row.set_editor_property('authored_placements',poses)
        requests=[]
        for item in part['native']:
            request=unreal.AcSandEntranceRequest()
            request.set_editor_property('position',unreal.Vector(item['x'],item['y'],0))
            for key in ('yaw','size','height'):
                request.set_editor_property(key,item[key])
            requests.append(request)
        row.set_editor_property('native_candidates',requests)
        scatter.append(row)
    kit.set_editor_property('scatter',scatter)
    if not unreal.EditorAssetLibrary.save_loaded_asset(kit):
        raise RuntimeError('Cannot save entrance kit')
    # The weathered finishes are tier-gated masters; the editor's save hook authors their tier sets (#4591).
    report=dict(meshes={name:[asset.get_num_triangles(i) for i in range(4)] for name,asset in meshes.items()},
                materials={name:str(unreal.MaterialEditingLibrary.get_statistics(mat)) for name,mat in finishes.items()})
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'SandEntranceImportReport.json',report,indent=2,encoding='ascii',trailing_newline=True)
    print('SAND_ENTRANCE_IMPORTED',json.dumps(report))


if __name__=='__main__':
    build()
