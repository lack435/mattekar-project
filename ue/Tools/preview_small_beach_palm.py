"""Reversible nearby short-palm study on native Setup 020004B2 placements."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import art_preview_session as preview
from import_trader_shack import create_mesh
from material_graph_edit import batch,quiet,surface_node,require_no_play_session
from manifest_io import write_json_atomic

STATE='_small_beach_palm_study'
PREPARED='_small_beach_palm_prepared'


class Nearby(preview.Session):
    def clone(self,source,mesh,placements,indices,replacement):
        clone=super().clone(source,mesh,placements,indices,replacement)
        if replacement:clone.set_bounds_scale(1.25)
        return clone

    def find(self):
        camera=unreal.GameplayStatics.get_player_camera_manager(self.active_world,0).get_camera_location()
        targets=super().find()
        previous=getattr(unreal,STATE,None)
        if previous and previous.active_world==self.active_world:
            seen={source for source,poses,selected in targets}
            for pair in previous.pairs:
                source=pair['source']
                if preview.valid(source) and source not in seen:
                    poses=preview.transforms(source);targets.append((source,poses,list(range(len(poses)))))
                    seen.add(source)
        found=[]
        for source,poses,selected in targets:
            selected=[index for index in selected if (poses[index].translation-camera).length()<5000]
            if selected:found.append((source,poses,selected))
        return found


def material(folder,shader='small-palm.hlsl'):
    result=unreal.new_object(unreal.Material);editing=unreal.MaterialEditingLibrary
    with batch(result):
        quiet(result,'two_sided',True);quiet(result,'tangent_space_normal',False)
        quiet(result,'used_with_instanced_static_meshes',True)
        quiet(result,'shading_model',unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        def node(cls):return editing.create_material_expression(result,cls)
        def scalar(value):
            expression=node(unreal.MaterialExpressionConstant);quiet(expression,'r',value);return expression
        colour=node(unreal.MaterialExpressionVertexColor)
        surface=surface_node(result,(folder/shader).read_text(encoding='ascii'),
            dict(UV=node(unreal.MaterialExpressionTextureCoordinate),Color=colour,
                 P=node(unreal.MaterialExpressionWorldPosition),NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
                 Camera=node(unreal.MaterialExpressionCameraVectorWS)),
            (('Colour',3),('Normal',3),('Roughness',1),('Subsurface',3)))
        for name,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),('Normal',unreal.MaterialProperty.MP_NORMAL),
                          ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),('Subsurface',unreal.MaterialProperty.MP_SUBSURFACE_COLOR)):
            if not editing.connect_material_property(surface[name],'',prop):raise RuntimeError('Cannot connect small palm '+name)
        editing.connect_material_property(scalar(.22),'',unreal.MaterialProperty.MP_SPECULAR)
        function=unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion')
        if not function:raise RuntimeError('Missing shared biome motion')
        motion=node(unreal.MaterialExpressionMaterialFunctionCall);motion.set_material_function(function)
        for pin,value in dict(Archetype=.92,CalmBreeze=0,Rooted=1,RootHeightCm=1,
                              MaximumOffsetCm=12,SpringHz=.65,MotionStrength=.9,RawPush=1,ContactResponse=1).items():
            if not editing.connect_material_expressions(scalar(value),'',motion,pin):raise RuntimeError('Cannot bind small palm motion '+pin)
        def placed(value):
            point=node(unreal.MaterialExpressionConstant3Vector);quiet(point,'constant',unreal.LinearColor(*value,0))
            transform=node(unreal.MaterialExpressionTransformPosition)
            quiet(transform,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
            quiet(transform,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
            if not editing.connect_material_expressions(point,'',transform,''):raise RuntimeError('Cannot bind small palm instance point')
            return transform
        gain=node(unreal.MaterialExpressionScalarParameter)
        quiet(gain,'parameter_name','SmallPalmWindResponse');quiet(gain,'default_value',3)
        offset=surface_node(result,'float3 Offset=Force*Mask*clamp(Gain,0.0,3.0)*length(Up-Origin)/100.0;',
            dict(Force=(motion,'WorldPositionOffset'),Mask=(colour,'A'),Gain=gain,Origin=placed((0,0,0)),Up=placed((0,0,100))),
            (('Offset',3),))
        if not editing.connect_material_property(offset['Offset'],'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError('Cannot connect small palm motion')
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(result,True):
            raise RuntimeError('Cannot compose small palm weather')
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors:raise RuntimeError('Small palm material failed: '+str(errors))
    return result


def fingerprint(folder):
    return [((folder/name).stat().st_mtime_ns,(folder/name).stat().st_size)
            for name in ('small-palm.mesh.json','small-palm.hlsl')]


def prepare(directory):
    require_no_play_session('Preparing the small palm study')
    folder=Path(directory).resolve()
    if 'reference' in {part.lower() for part in folder.parts}:raise ValueError('Use authored small palm exports')
    data=json.loads((folder/'small-palm.mesh.json').read_bytes())
    if (data.get('schema')!='mattekar.small-palm-study.v1' or data.get('native_identity')!='020004B2'
            or data.get('provenance')!='ProjectAuthored' or data.get('spdx_license')!='MIT' or len(data.get('lods',[]))!=4):
        raise ValueError('Invalid authored small palm study')
    finish=material(folder);meshes=[]
    for geometry in data['lods']:
        if len(geometry['vertices'])>16000 or len(geometry['triangles'])>60000:raise ValueError('Small palm preview budget exceeded')
        meshes.append(create_mesh(geometry,finish,''))
    setattr(unreal,PREPARED,dict(folder=folder,fingerprint=fingerprint(folder),meshes=meshes,finish=finish,data=data))
    print('SMALL_PALM_PREPARED',json.dumps(data['reports']))


def restore():
    session=getattr(unreal,STATE,None)
    if session:session.restore()
    setattr(unreal,STATE,None)


def apply(directory,lod=0):
    if lod not in range(4):raise ValueError('Small palm level must be 0 through 3')
    folder=Path(directory).resolve();prepared=getattr(unreal,PREPARED,None)
    if not prepared or prepared['folder']!=folder or prepared['fingerprint']!=fingerprint(folder):
        raise RuntimeError('Stop PIE and prepare the authored exports before applying')
    if not preview.world():raise RuntimeError('Start PIE at the beach before applying')
    session=Nearby(dict(source_id='0x020004B2',mesh=prepared['meshes'][lod],materials={0:prepared['finish']},lod=0))
    session.active_world=preview.world();targets=session.find()
    if not targets:raise RuntimeError('No small native palms within 50 metres')
    session.prepare(targets);restore();setattr(unreal,STATE,session);session.resume()
    print('SMALL_PALM_PREVIEW',lod,json.dumps(session.status(),default=str))


def action(command,argument=None):
    if command=='restore':restore();return
    session=getattr(unreal,STATE,None)
    if not session:raise RuntimeError('No active small palm study')
    if command in ('baseline','replacement'):
        session.baseline=command=='baseline';session.settle_frames=0;session.state='settling'
    elif command=='camera-release':session.release_camera()
    elif command=='camera-save':
        bookmark=session.save_camera()
        if argument:
            path=Path(argument);path.parent.mkdir(parents=True,exist_ok=True)
            write_json_atomic(str(path.resolve()),bookmark,encoding='ascii')
        print('SMALL_PALM_CAMERA',json.dumps(bookmark))
    elif command=='camera-lock':
        if argument:session.lock_camera(json.loads(Path(argument).read_bytes()))
        else:session.save_camera();session.lock_camera()
    elif command=='status':print('SMALL_PALM_STATUS',json.dumps(session.status(),default=str))
    else:raise ValueError('Unknown small palm command '+command)


if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1]=='prepare':prepare(sys.argv[2])
    elif len(sys.argv)>1 and sys.argv[1]=='apply':apply(sys.argv[2],int(sys.argv[3]) if len(sys.argv)>3 else 0)
    else:action(sys.argv[1] if len(sys.argv)>1 else 'status',sys.argv[2] if len(sys.argv)>2 else None)
