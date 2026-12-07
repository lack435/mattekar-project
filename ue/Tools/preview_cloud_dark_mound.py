"""One-instance, reversible audition of the supplied 020003E3 cloud-art bundle.

All imports remain unsaved. No catalog routes, existing remasters or shared
materials are modified. Call prepare outside PIE, then apply at an absolute
native placement in PIE. restore retires every preview binding and camera.
"""
import hashlib
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import Session,world
from material_graph_edit import quiet
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather

STATE = '_cloud_dark_mound_pilot'
PREPARED = '_cloud_dark_mound_prepared'
TEXTURE_ROOT = '/Game/_LocalArtAuditions/CloudDarkMound'
SOURCE_GEOMETRY_HASH = '4aea02d79aec2883a7ee5e27cfdf9f2e5d79f91cf1bb0837575cde9b63e25060'
SOURCE_HASH = '5447e96051d64c029d120d70a6cbe30181d5482b5b8192f673cef6c9a07d8485'


def validate(path):
    data = json.loads((path/'mound.mesh.json').read_bytes())
    if (data['setup_id']!='020003E3' or data['source_geometry_sha256']!=SOURCE_GEOMETRY_HASH
            or data['source_sha256']!=SOURCE_HASH
            or data['coordinate_system']!='UE-local-centimetres-clockwise'
            or data['generated_collision']!='None' or len(data['lods'])!=4
            or data['screen_sizes']!=[1,.35,.13,.045]):
        raise ValueError('Wrong mound identity, coordinates or LOD policy')
    for channel in ('base','rough','normal'):
        record = data['textures'][channel]
        expected = 'mound_'+channel+'.png'
        if record['file']!=expected or hashlib.sha256((path/expected).read_bytes()).hexdigest()!=record['sha256']:
            raise ValueError('Mound texture integrity failed: '+channel)
    previous = float('inf')
    for level in data['lods']:
        count = len(level['vertices'])
        indices = level['triangles']
        if (not 0<count or len(indices)%3 or not 0<len(indices)//3<previous
                or any(type(i)!=int or not 0<=i<count for i in indices)):
            raise ValueError('Invalid mound topology')
        previous = len(indices)//3
        for key,width in (('vertices',3),('uvs',2),('colors',4)):
            if len(level[key])!=count or any(len(v)!=width or any(not math.isfinite(x) for x in v) for v in level[key]):
                raise ValueError('Invalid mound vertex channel '+key)
    return data


def finish(path):
    maps = {}
    for channel in ('base','rough','normal'):
        task = unreal.AssetImportTask()
        for key,value in dict(filename=str(path/('mound_'+channel+'.png')),destination_path=TEXTURE_ROOT,
                destination_name='T_Mound_'+channel,automated=True,replace_existing=True,
                save=False,factory=unreal.TextureFactory()).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(TEXTURE_ROOT+'/T_Mound_'+channel)
        if not texture:
            raise RuntimeError('Cannot import mound '+channel)
        texture.set_editor_property('srgb',channel=='base')
        texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT
            if channel=='base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        texture.set_editor_property('never_stream',False)
        maps[channel] = texture
    return build_surface(maps)


def build_surface(maps):
    code = '''
float3 Colour=Texture2DSample(MoundBase,MoundBaseSampler,UV.xy).rgb;
float3 N=Texture2DSample(MoundNormal,MoundNormalSampler,UV.xy).rgb*2.0-1.0;
N.y=-N.y;
float3 X=BasisX-Origin, Y=BasisY-Origin, Z=BasisZ-Origin;
float3 Normal=normalize(N.x*X/max(dot(X,X),0.0001)+N.y*Y/max(dot(Y,Y),0.0001)+N.z*Z/max(dot(Z,Z),0.0001));
float Roughness=Texture2DSample(MoundRough,MoundRoughSampler,UV.xy).r;
float AO=1.0, Metallic=0.0;
'''
    def extend(candidate):
        editing = unreal.MaterialEditingLibrary
        surface = next(n for n in editing.get_material_expressions(candidate)
            if isinstance(n,unreal.MaterialExpressionCustom) and 'BasisX-Origin' in n.get_editor_property('code'))
        pins = list(surface.get_editor_property('inputs'))
        bindings = []
        for name,point in (('Origin',(0,0,0)),('BasisX',(100,0,0)),('BasisY',(0,100,0)),('BasisZ',(0,0,100))):
            constant = editing.create_material_expression(candidate,unreal.MaterialExpressionConstant3Vector)
            quiet(constant,'constant',unreal.LinearColor(*point,0))
            transform = editing.create_material_expression(candidate,unreal.MaterialExpressionTransformPosition)
            quiet(transform,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
            quiet(transform,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
            pin = unreal.CustomInput()
            quiet(pin,'input_name',name)
            pins.append(pin)
            bindings.append((name,constant,transform))
        quiet(surface,'inputs',pins)
        for name,constant,transform in bindings:
            if not (editing.connect_material_expressions(constant,'',transform,'') and
                    editing.connect_material_expressions(transform,'',surface,name)):
                raise RuntimeError('Cannot bind mound instance normal frame')
        quiet(candidate,'two_sided',False)
        quiet(candidate,'dithered_lod_transition',True)
    candidate = material({'mound':maps},None,0,shader_code=code,
        exterior_weather={'response':weather.STONE},extend=extend)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:
        raise RuntimeError('Mound shader maps: '+'; '.join(errors))
    return candidate


def prepare(directory):
    if world():
        raise RuntimeError('Stop PIE before preparing the mound pilot')
    path = Path(directory).resolve()
    data = validate(path)
    surface = finish(path)
    levels = []
    for geometry,screen in zip(data['lods'],data['screen_sizes']):
        level = unreal.AcPreviewMeshLod()
        for name,value in dict(vertices=[unreal.Vector(*v) for v in geometry['vertices']],
                triangles=geometry['triangles'],colors=[unreal.LinearColor(*v) for v in geometry['colors']],
                u_vs=[unreal.Vector2D(*v) for v in geometry['uvs']],screen_size=screen).items():
            level.set_editor_property(name,value)
        levels.append(level)
    mesh = unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(levels,surface)
    if not mesh or mesh.get_num_lods()!=4:
        raise RuntimeError('Cannot build transient mound LOD chain')
    counts = [mesh.get_num_triangles(i) for i in range(4)]
    if counts!=[len(level['triangles'])//3 for level in data['lods']]:
        raise RuntimeError('Mound import changed authored topology')
    setattr(unreal,PREPARED,dict(mesh=mesh,material=surface,payload=str(path),counts=counts))
    print('CLOUD_MOUND_PREPARED',counts)


def restore():
    session = getattr(unreal,STATE,None)
    if session:
        session.restore()
    setattr(unreal,STATE,None)


def apply(at):
    restore()
    prepared = getattr(unreal,PREPARED,None)
    if not prepared:
        raise RuntimeError('Prepare the mound before PIE')
    session = Session(dict(source_id='0x020003E3',at=list(at),mesh=prepared['mesh'],lod=-1))
    setattr(unreal,STATE,session)
    session.resume()
    print('CLOUD_MOUND_APPLIED',session.status())


def status():
    session = getattr(unreal,STATE,None)
    return session.status() if session else dict(state='restored')
