"""Import the original teal jar, work boots and wooden staff identity replacements."""
import hashlib
import importlib
import json
import math
from pathlib import Path
import sys
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
import import_fishing_props
importlib.reload(import_fishing_props)
from import_fishing_props import material
from import_shared_town_art import save_material
from import_trader_shack import create_mesh

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/ShackGear'
ROOT='/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'


def validate_source():
    manifest=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.shack-gear.payload.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid shack gear identity/license')
    if set(manifest['files'])!={'shack-gear.mesh.json','gear.hlsl'}:
        raise ValueError('Incomplete shack gear payload')
    for name,digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Shack gear payload mismatch: '+name)
    data=json.loads((SOURCE/'shack-gear.mesh.json').read_text(encoding='ascii'))
    if data['schema']!='mattekar.shack-gear.v1' or [p['name'] for p in data['meshes']]!=[
            'teal_jar_glass','teal_jar_lid','work_boots_body','wooden_staff_body']:
        raise ValueError('Invalid shack gear geometry')
    for part in data['meshes']:
        if len(part['lods'])!=2:raise ValueError('Three authored LODs required')
        for mesh in (part,*part['lods']):
            count=len(mesh['vertices']);indices=mesh['triangles']
            if not 0<count<20000 or not indices or len(indices)%3 or len(indices)>30000:
                raise ValueError('Shack gear exceeds geometry budget')
            if any(type(i)!=int or not 0<=i<count for i in indices):
                raise ValueError('Invalid shack gear triangle')
            for channel,width in (('vertices',3),('uvs',2),('colors',4)):
                if len(mesh[channel])!=count or any(len(row)!=width or any(not math.isfinite(v) for v in row) for row in mesh[channel]):
                    raise ValueError('Invalid shack gear vertex channel')
    return data


def glass_material():
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('translucency_lighting_mode',unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mat.set_editor_property('tangent_space_normal',False)
    mel=unreal.MaterialEditingLibrary
    def node(cls):return mel.create_material_expression(mat,cls)
    def constant(value):
        n=node(unreal.MaterialExpressionConstant);n.set_editor_property('r',value);return n
    def link(source,dest,pin):
        if not mel.connect_material_expressions(source,'',dest,pin):raise RuntimeError(pin)
    color=node(unreal.MaterialExpressionVertexColor)
    if not mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR):
        raise RuntimeError('Cannot connect teal glass colour')
    fresnel=node(unreal.MaterialExpressionFresnel)
    edge=node(unreal.MaterialExpressionMultiply);link(fresnel,edge,'A');link(constant(.38),edge,'B')
    opacity=node(unreal.MaterialExpressionAdd);link(edge,opacity,'A');link(constant(.48),opacity,'B')
    mel.connect_material_property(opacity,'',unreal.MaterialProperty.MP_OPACITY)
    mel.connect_material_property(constant(.29),'',unreal.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(constant(.48),'',unreal.MaterialProperty.MP_SPECULAR)
    # Very shallow waviness in the blown glass, with stable local UVs.
    bindings=dict(UV=node(unreal.MaterialExpressionTextureCoordinate),P=node(unreal.MaterialExpressionWorldPosition),
                  N=node(unreal.MaterialExpressionVertexNormalWS),Camera=node(unreal.MaterialExpressionCameraVectorWS))
    custom=node(unreal.MaterialExpressionCustom)
    inputs=[]
    for name in bindings:
        inp=unreal.CustomInput();inp.set_editor_property('input_name',name);inputs.append(inp)
    custom.set_editor_property('inputs',inputs)
    custom.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property('code','''
float H=.028*sin(UV.x*38+sin(UV.y*19))+.009*sin(UV.x*91+UV.y*33);
float3 Normal=normalize(N); Normal*=dot(Normal,Camera)<0?-1:1;
float3 Dx=ddx(P),Dy=ddy(P),Across=cross(Dy,Normal),Along=cross(Normal,Dx);
float D=dot(Dx,Across);
return normalize(Normal-sign(D)*(ddx(H)*Across+ddy(H)*Along)/max(abs(D),.00001));
''')
    for name,source in bindings.items():link(source,custom,name)
    mel.connect_material_property(custom,'',unreal.MaterialProperty.MP_NORMAL)
    mel.recompile_material(mat)
    return mat


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved shack gear')
    data=validate_source()
    finish=save_material(material(SOURCE/'gear.hlsl'),ROOT+'M_ShackGear',two_sided=True)
    glass=save_material(glass_material(),ROOT+'M_TealJarGlass',two_sided=True)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for part in data['meshes']:
        part_finish=glass if part['name'].endswith('glass') else finish
        path=ROOT+'SM_'+part['name']
        mesh=create_mesh(part,part_finish,path)
        for level,geometry in enumerate(part['lods'],1):
            scratch_path=ROOT+'SM_GearImportLOD'
            scratch=create_mesh(geometry,part_finish,scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install authored gear LOD')
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if mesh.get_num_lods()!=3 or not editor.set_lod_screen_sizes(mesh,[1,.18,.06]):
            raise RuntimeError('Cannot configure shack gear LODs')
        for level in range(3):
            settings=editor.get_lod_build_settings(mesh,level)
            settings.use_full_precision_u_vs=True
            settings.use_mikk_t_space=False
            editor.set_lod_build_settings(mesh,level,settings)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):raise RuntimeError('Cannot save '+path)
        print('SHACK_GEAR_SAVED',part['name'],[mesh.get_num_triangles(i) for i in range(3)])
    print('SHACK_GEAR_IMPORT_COMPLETE')


if __name__=='__main__':build()
