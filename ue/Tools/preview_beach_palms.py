"""Bounded palm study on native beach placements; nothing is saved or promoted."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import art_preview_session as preview
from import_trader_shack import create_mesh
from material_graph_edit import batch,quiet,surface_node,require_no_play_session,mesh_position

STATE='_beach_palm_study'
PREPARED='_beach_palm_prepared'


class Nearby(preview.Session):
    def find(self):
        camera=unreal.GameplayStatics.get_player_camera_manager(self.active_world,0).get_camera_location()
        targets=super().find()
        current=getattr(unreal,STATE,None)
        # The shared session only recognises its own singleton's hidden sources.
        # Include sources owned by this study when swapping authored levels.
        if current and current.active_world==self.active_world:
            seen={source for source,placements,selected in targets}
            for pair in current.pairs:
                source=pair['source']
                if preview.valid(source) and source not in seen:
                    placements=preview.transforms(source)
                    targets.append((source,placements,list(range(len(placements)))))
        found=[]
        for source,placements,selected in targets:
            selected=[index for index in selected if (placements[index].translation-camera).length()<8000]
            if selected:found.append((source,placements,selected))
        return found


def material(folder):
    result=unreal.new_object(unreal.Material)
    editing=unreal.MaterialEditingLibrary
    with batch(result):
        quiet(result,'two_sided',True)
        quiet(result,'tangent_space_normal',False)
        quiet(result,'used_with_instanced_static_meshes',True)
        quiet(result,'shading_model',unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(result,'dithered_lod_transition',True)
        def node(cls):return editing.create_material_expression(result,cls)
        def scalar(value):
            expression=node(unreal.MaterialExpressionConstant);quiet(expression,'r',value)
            return expression
        colour=node(unreal.MaterialExpressionVertexColor)
        bindings=dict(UV=node(unreal.MaterialExpressionTextureCoordinate),Color=colour,
            P=node(unreal.MaterialExpressionWorldPosition),NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
            Camera=node(unreal.MaterialExpressionCameraVectorWS))
        surface=surface_node(result,(folder/'palm.hlsl').read_text(encoding='ascii'),bindings,
            (('Colour',3),('Normal',3),('Roughness',1),('Subsurface',3)))
        for name,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),
                          ('Normal',unreal.MaterialProperty.MP_NORMAL),
                          ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                          ('Subsurface',unreal.MaterialProperty.MP_SUBSURFACE_COLOR)):
            if not editing.connect_material_property(surface[name],'',prop):
                raise RuntimeError('Cannot connect palm surface '+name)
        editing.connect_material_property(scalar(.22),'',unreal.MaterialProperty.MP_SPECULAR)
        editing.connect_material_property(scalar(.95),'',unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
        function=unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion')
        if not function:raise RuntimeError('Missing shared biome motion function')
        motion=node(unreal.MaterialExpressionMaterialFunctionCall)
        motion.set_material_function(function)
        for pin,value in dict(Archetype=.92,CalmBreeze=0,Rooted=1,RootHeightCm=1,
                              MaximumOffsetCm=30,SpringHz=.6,MotionStrength=.7,RawPush=1,ContactResponse=1).items():
            if not editing.connect_material_expressions(scalar(value),'',motion,pin):
                raise RuntimeError('Cannot connect palm motion '+pin)
        rooted=node(unreal.MaterialExpressionMultiply)
        if not (editing.connect_material_expressions(motion,'WorldPositionOffset',rooted,'A') and
                editing.connect_material_expressions(colour,'A',rooted,'B')):
            raise RuntimeError('Cannot connect rooted palm frond motion')
        def placed(value):
            point=node(unreal.MaterialExpressionConstant3Vector)
            quiet(point,'constant',unreal.LinearColor(*value,0))
            transform=node(unreal.MaterialExpressionTransformPosition)
            quiet(transform,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
            quiet(transform,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
            if not editing.connect_material_expressions(point,'',transform,''):
                raise RuntimeError('Cannot connect palm instance point')
            return transform
        slow=node(unreal.MaterialExpressionMaterialFunctionCall)
        slow.set_material_function(function)
        for pin,value in dict(Archetype=.92,CalmBreeze=0,Rooted=1,RootHeightCm=1,
                              MaximumOffsetCm=6,SpringHz=.18,MotionStrength=.7,RawPush=1,ContactResponse=-1).items():
            if not editing.connect_material_expressions(scalar(value),'',slow,pin):
                raise RuntimeError('Cannot connect palm trunk motion '+pin)
        if not editing.connect_material_expressions(placed((0,0,850)),'',slow,'WindSamplePosition'):
            raise RuntimeError('Cannot sample wind at the palm crown')
        enabled=node(unreal.MaterialExpressionScalarParameter)
        quiet(enabled,'parameter_name','PalmTrunkSway')
        quiet(enabled,'default_value',1)
        response=node(unreal.MaterialExpressionScalarParameter)
        quiet(response,'parameter_name','PalmWindResponse')
        quiet(response,'default_value',3)
        rest=node(unreal.MaterialExpressionWorldPosition)
        quiet(rest,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        # Every point above 825 cm, including the rooted stalks, receives exactly
        # the same crown translation. The bottom 2.5 m stays anchored. Scaling
        # with each placement keeps the checked 6 cm mesh-space collision limit.
        sway=surface_node(result,"""
float Height=saturate((ModelPosition.z-250.0)/575.0);
float CrownMask=UV.x>=2.0?1.0:Height*Height*(3.0-2.0*Height);
float Scale=length(Up-Origin)/100.0;
float Response=clamp(Gain,0.0,3.0);
float3 TrunkForce=SlowForce*Response;
float Travel=length(TrunkForce);
// Increase breeze response without letting the solid trunk escape collision.
// A soft knee keeps the peak from snapping against a hard clamp.
if (Travel>3.6)
    TrunkForce*=(3.6+2.4*tanh((Travel-3.6)/2.4))/Travel;
float3 Offset=Fronds*Response+TrunkForce*Scale*CrownMask*saturate(Enabled);
""",dict(ModelPosition=mesh_position(result,rest),UV=bindings['UV'],
            Origin=placed((0,0,0)),Up=placed((0,0,100)),SlowForce=(slow,'WorldPositionOffset'),
            Fronds=rooted,Enabled=enabled,Gain=response),(('Offset',3),))
        if not editing.connect_material_property(sway['Offset'],'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError('Cannot connect combined palm motion')
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(result,True):
            raise RuntimeError('Cannot compose palm exterior weather')
        for expression in editing.get_material_expressions(result):
            if isinstance(expression,unreal.MaterialExpressionScalarParameter) and str(expression.get_editor_property('parameter_name'))=='SurfaceResponseStrength':
                quiet(expression,'default_value',.85)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors:raise RuntimeError('Palm shader failed: '+str(errors))
    return result


def restore():
    session=getattr(unreal,STATE,None)
    if session:session.restore()
    setattr(unreal,STATE,None)


def prepare(directory):
    require_no_play_session('Preparing the palm study')
    folder=Path(directory).resolve()
    if 'reference' in {part.lower() for part in folder.parts}:
        raise ValueError('Use authored palm exports')
    data=json.loads((folder/'palm.mesh.json').read_bytes())
    if (data.get('schema')!='mattekar.authored-palm-study.v1' or data.get('spdx_license')!='MIT'
            or data.get('provenance')!='ProjectAuthored' or data.get('native_identity')!='020004B1'
            or len(data.get('lods',[]))!=4):
        raise ValueError('Invalid authored palm study')
    finish=material(folder)
    meshes=[]
    for geometry in data['lods']:
        meshes.append(create_mesh(geometry,finish,''))
    # Keep authored levels as separate fast-built transient meshes. The editor's
    # normal LOD-copy rebuild can discard a fast-built transient's render buffers.
    # Automatic saved-asset LODs belong to a later, accepted promotion.
    fingerprint=[((folder/name).stat().st_mtime_ns,(folder/name).stat().st_size)
                 for name in ('palm.mesh.json','palm.hlsl')]
    setattr(unreal,PREPARED,dict(folder=folder,fingerprint=fingerprint,meshes=meshes,finish=finish,data=data))
    print('BEACH_PALM_PREPARED',json.dumps(data['reports']))


def apply(directory,lod=0):
    if not 0<=lod<4:raise ValueError('Authored palm LOD must be 0 through 3')
    folder=Path(directory).resolve()
    prepared=getattr(unreal,PREPARED,None)
    fingerprint=[((folder/name).stat().st_mtime_ns,(folder/name).stat().st_size)
                 for name in ('palm.mesh.json','palm.hlsl')]
    if not prepared or prepared['folder']!=folder or prepared['fingerprint']!=fingerprint:
        raise RuntimeError('Stop PIE and run prepare with this export folder before applying')
    if not preview.world():raise RuntimeError('Start PIE at the beach before applying the palm study')
    meshes,finish,data=prepared['meshes'],prepared['finish'],prepared['data']
    mesh=meshes[lod]
    session=Nearby(dict(source_id='0x020004B1',mesh=mesh,materials={0:finish},lod=0))
    session.active_world=preview.world()
    targets=session.find()
    if not targets:raise RuntimeError('No tall native palms within 80 metres')
    session.prepare(targets)
    restore()
    setattr(unreal,STATE,session)
    session.resume()
    unreal._beach_palm_meshes=meshes
    unreal._beach_palm_material=finish
    print('BEACH_PALM_PREVIEW',json.dumps(dict(lod=lod,triangles=[len(g['triangles'])//3 for g in data['lods']],
        targets=sum(len(selected) for source,placements,selected in targets),status=session.status()),default=str))


def action(command):
    if command=='restore':
        restore()
        return
    session=getattr(unreal,STATE,None)
    if not session:raise RuntimeError('No active beach palm study')
    if command in ('baseline','replacement'):
        session.baseline=command=='baseline';session.settle_frames=0;session.state='settling'
    elif command=='status':print('BEACH_PALM_STATUS',json.dumps(session.status(),default=str))
    elif command=='camera-release':session.release_camera()
    elif command=='camera-lock':session.save_camera();session.lock_camera()
    else:raise ValueError('Unknown beach palm action '+command)


if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1]=='prepare':prepare(sys.argv[2])
    elif len(sys.argv)>1 and sys.argv[1]=='apply':apply(sys.argv[2],int(sys.argv[3]) if len(sys.argv)>3 else 0)
    else:action(sys.argv[1] if len(sys.argv)>1 else 'status')
