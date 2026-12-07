"""One reversible authored flame-pillar trial; native Part00 owns its rotation."""
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import art_preview_session as preview
import authored_roof_weather as weather
from import_trader_shack import create_mesh
from material_graph_edit import batch,mesh_position,quiet,require_no_play_session,surface_node

PREPARED='_flame_pillar_prepared'
DEFAULT_AT=[2510350,-1780850,200]


class FlamePillarSession(preview.Session):
    """The audition actor owns its light; ordinary restore destroys both."""
    def attach_part(self,source,index,mesh):
        from editor_toolset.toolsets.actor import ActorTools
        clone=super().attach_part(source,index,mesh)
        try:
            light=ActorTools.add_component(clone.get_owner(),unreal.PointLightComponent.static_class(),'FlamePillarGlow')
            light.set_mobility(unreal.ComponentMobility.MOVABLE)
            snap=unreal.AttachmentRule.SNAP_TO_TARGET
            light.attach_to_component(clone,'',snap,snap,snap,False)
            light.set_relative_location(unreal.Vector(0,0,700),False,False)
            light.set_relative_rotation(unreal.Rotator(pitch=90,yaw=0,roll=0),False,False)
            light.set_light_color(unreal.LinearColor(1,.012,.002,1))
            light.set_intensity_units(unreal.LightUnits.LUMENS)
            light.set_intensity(240000)
            light.set_attenuation_radius(2800)
            light.set_source_radius(55)
            light.set_source_length(650)
            light.set_cast_shadows(False)
            light.set_editor_property('specular_scale',0)
            light.set_editor_property('affect_translucent_lighting',False)
            light.set_editor_property('volumetric_scattering_intensity',0)
            return clone
        except Exception:
            clone.get_owner().destroy_actor()
            raise

    def tick(self,delta):
        super().tick(delta)
        if self.state not in ('settling','ready'):return
        try:
            time=unreal.GameplayStatics.get_time_seconds(self.active_world)
            intensity=240000*(1+.18*math.sin(time*7.3)+.12*math.sin(time*15.1+1.7))
            for pair in self.pairs:
                for clone,_ in pair['clones']:
                    for light in clone.get_owner().get_components_by_class(unreal.PointLightComponent):
                        light.set_visibility(not self.baseline and clone.get_editor_property('visible'))
                        light.set_intensity(intensity)
        except Exception as error:
            self.error=str(error)
            self.restore('failed')
            print('FLAME_PILLAR_LIGHT_FAILED',self.error)


def validate(folder):
    if 'reference' in {p.lower() for p in folder.parts}:raise ValueError('Use authored exports only')
    data=json.loads((folder/'flame-pillar.mesh.json').read_bytes())
    if (data.get('schema')!='mattekar.flame-pillar-study.v1' or data.get('native_identity')!='02000BBF'
            or data.get('part')!=0 or data.get('spdx_license')!='MIT' or data.get('provenance')!='ProjectAuthored'
            or len(data.get('lods',[]))!=3):raise ValueError('Wrong flame-pillar source')
    for geometry in data['lods']:
        count=len(geometry['vertices']);indices=geometry['triangles']
        if not count or not indices or len(indices)%3 or len(indices)>24000:raise ValueError('Invalid pillar triangle budget')
        if any(type(i)!=int or not 0<=i<count for i in indices):raise ValueError('Invalid pillar indices')
        for channel,width in (('vertices',3),('colors',4),('uvs',2)):
            if len(geometry[channel])!=count or any(len(row)!=width or not all(math.isfinite(v) for v in row)
                                                  for row in geometry[channel]):raise ValueError('Invalid pillar '+channel)
        if any(not(-105<=x<=105 and -105<=y<=105 and 109<=z<=1320) for x,y,z in geometry['vertices']):
            raise ValueError('Pillar exceeds its authored fit envelope')
    return data


def material(folder):
    result=unreal.new_object(unreal.Material);editing=unreal.MaterialEditingLibrary
    with batch(result):
        quiet(result,'used_with_instanced_static_meshes',True)
        quiet(result,'tangent_space_normal',False)
        def node(kind):return editing.create_material_expression(result,kind)
        world=node(unreal.MaterialExpressionWorldPosition)
        surface=surface_node(result,(folder/'flame-pillar.hlsl').read_text(encoding='ascii'),
            dict(UV=node(unreal.MaterialExpressionTextureCoordinate),Color=node(unreal.MaterialExpressionVertexColor),
                 P=mesh_position(result,world),World=world,NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
                 T=node(unreal.MaterialExpressionTime)),
            (('Colour',3),('Roughness',1),('Metallic',1),('Emission',3),('Normal',3)))
        for output,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),
                            ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                            ('Metallic',unreal.MaterialProperty.MP_METALLIC),
                            ('Emission',unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                            ('Normal',unreal.MaterialProperty.MP_NORMAL)):
            if not editing.connect_material_property(surface[output],'',prop):raise RuntimeError('Cannot connect pillar '+output)
        weather.compose_exterior(result,{'response':weather.STONE})
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors:raise RuntimeError('Pillar material failed: '+str(errors))
    return result


def fingerprint(folder):
    return [(p.stat().st_size,p.stat().st_mtime_ns) for p in (folder/'flame-pillar.mesh.json',folder/'flame-pillar.hlsl')]


def prepare(directory):
    require_no_play_session('Preparing the flame-pillar study')
    folder=Path(directory).resolve();data=validate(folder);finish=material(folder)
    meshes=[create_mesh(geometry,finish,'') for geometry in data['lods']]
    setattr(unreal,PREPARED,dict(folder=folder,fingerprint=fingerprint(folder),finish=finish,meshes=meshes))
    print('FLAME_PILLAR_PREPARED',json.dumps(data['reports']))


def apply(directory,lod=0):
    folder=Path(directory).resolve();prepared=getattr(unreal,PREPARED,None)
    if not prepared or prepared['folder']!=folder or prepared['fingerprint']!=fingerprint(folder):
        raise RuntimeError('Stop PIE and prepare the current authored exports first')
    if lod not in range(3):raise ValueError('Pillar level must be 0 through 2')
    candidate=FlamePillarSession(dict(source_id='0x02000BBF',at=DEFAULT_AT,parts={0:prepared['meshes'][lod]},lod=-1))
    candidate.active_world=preview.world()
    if not candidate.active_world:raise ValueError('Start PIE first')
    candidate.prepare(candidate.find())
    previous=getattr(unreal,preview.STATE,None)
    if previous:
        candidate.bookmark=previous.bookmark
        previous.restore()
    setattr(unreal,preview.STATE,candidate)
    candidate.resume()
    print('FLAME_PILLAR_PREVIEW',json.dumps(preview.current().status(),default=str))


def camera():
    session=preview.current()
    if not session.pairs:raise RuntimeError('Apply the pillar trial first')
    origin=unreal.GameplayStatics.get_world_origin_location(preview.world())
    base=unreal.Vector(*DEFAULT_AT)-unreal.Vector(origin.x,origin.y,origin.z)
    eye=base+unreal.Vector(1600,-2800,900);focus=base+unreal.Vector(0,0,710)
    rotation=unreal.MathLibrary.find_look_at_rotation(eye,focus)
    session.lock_camera(dict(position_cm=[eye.x+origin.x,eye.y+origin.y,eye.z+origin.z],
                             rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=48))


if __name__=='__main__':
    action=sys.argv[1]
    if action=='prepare':prepare(sys.argv[2])
    elif action=='apply':apply(sys.argv[2],int(sys.argv[3]) if len(sys.argv)>3 else 0)
    elif action=='camera':camera()
    elif action=='end':
        session=getattr(unreal,preview.STATE,None)
        if session:session.restore()
        setattr(unreal,preview.STATE,None)
    else:raise ValueError('Use prepare, apply, camera or end')
