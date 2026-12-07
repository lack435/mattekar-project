"""Bounded Sanctuary watchtower study using a supplied authored geometry JSON.

In the editor before PIE: prepare(path). In PIE at the tower: apply().
restore() removes the audition and restores native presentation. No saved asset
or global replacement route is modified.
"""
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import Session, valid, world
from import_trader_shack import create_mesh

STATE='_sanctuary_watchtower_study'
PREPARED='_sanctuary_watchtower_meshes'
STAIR_STATE='_sanctuary_watchtower_stair_study'
STAIR_PREPARED='_sanctuary_watchtower_stair_meshes'
FLOOR_STATE='_sanctuary_watchtower_floor_study'
UPPER_STATE='_sanctuary_watchtower_upper_study'
RAILING_STATE='_sanctuary_watchtower_railing_studies'
RAILING_PREPARED='_sanctuary_watchtower_railing_meshes'
ORIGIN=(2346000,-1935600,0)
STONE='/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Tower/M_Stone'
LINING='/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/M_1'
INTERIOR_FINISH='_sanctuary_watchtower_interior_finish'


def batches(data):
    """Fit the maintained transient mesh API's vertex budget."""
    count=len(data['vertices'])
    for channel,width in (('vertices',3),('colors',4),('uvs',2)):
        if len(data[channel])!=count or any(len(v)!=width or not all(math.isfinite(x) for x in v) for v in data[channel]):
            raise ValueError('Invalid authored vertex channel: '+channel)
    indices=data['triangles']
    if not indices or len(indices)%3 or any(type(i)!=int or not 0<=i<count for i in indices):
        raise ValueError('Invalid authored triangle indices')
    for start in range(0,len(indices),18000):
        chunk=dict(name=data['name'],vertices=[],colors=[],uvs=[],triangles=[])
        remap={}
        for original in indices[start:start+18000]:
            if original not in remap:
                remap[original]=len(remap)
                for channel in ('vertices','colors','uvs'):
                    chunk[channel].append(data[channel][original])
            chunk['triangles'].append(remap[original])
        yield chunk


def coastal_material():
    from preview_holtburg_tavern_patch import material
    from material_graph_edit import quiet
    from material_weather_intent import exterior
    import authored_roof_weather as weather
    texture=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')
    if not texture:
        raise RuntimeError('Missing shared Sanctuary mineral texture')
    source=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/SanctuaryWatchtower/coastal-interior.hlsl'
    def extend(candidate):
        editing=unreal.MaterialEditingLibrary
        surface=next(node for node in editing.get_material_expressions(candidate)
                     if isinstance(node,unreal.MaterialExpressionCustom) and 'CoastalSanctuary' in node.get_editor_property('code'))
        position=editing.create_material_expression(candidate,unreal.MaterialExpressionWorldPosition)
        quiet(position,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        editing.connect_material_expressions(position,'',surface,'P')
    candidate=material({'stone':{'base':texture}},source,1,model_space=True,extend=extend)
    # The tower's open lining sees the sky; the gated stage stays dry under its roof (#4596).
    exterior(candidate,weather.STONE)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:
        raise RuntimeError('; '.join(errors))
    return candidate


def refresh_interior():
    """Recompile the local surface study without rebuilding or moving geometry."""
    previous=getattr(unreal,INTERIOR_FINISH,None)
    saved=unreal.load_asset(LINING)
    meshes=[mesh for mesh in getattr(unreal,PREPARED,[]) if mesh.get_material(0) in (saved,previous)]
    if not meshes:
        raise RuntimeError('Prepare the tower geometry before refreshing its finish')
    candidate=coastal_material()
    for mesh in meshes:
        mesh.set_material(0,candidate)
    setattr(unreal,INTERIOR_FINISH,candidate)
    if world():
        apply()


def stair_materials():
    """Reuse the accepted smith timber/maps, rotating grain for each flight."""
    from gharundim_bazaar_materials import finish
    import authored_roof_weather as weather
    root='/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/M_smith_step_'
    result={role:unreal.load_asset(root+saved) for role,saved in
            (('tread_x','rail'),('tread_y','tread'),('peg','peg'),('stringer_east','stringer'))}
    shared='/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/T_bench_wood_'
    textures={channel:unreal.load_asset(shared+channel) for channel in ('base','relief','roughness')}
    if not all(result.values()) or not all(textures.values()):
        raise RuntimeError('Missing accepted smith stair finishes/maps')
    source=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Smith'
    for role,axis in (('stringer_west',[-1,0,.8]),('stringer_north',[0,-1,.8]),('stringer_south',[0,1,.8])):
        row={'shader':'step_timber.hlsl','specular':.25,'weather_response':weather.OAK,
             'inputs':{'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'},
                       'Vertex':{'semantic':'Vertex'},'Phase':{'semantic':'Packing'},
                       'Plate':{'texture':'base'},'Relief':{'texture':'relief'},
                       'Rough':{'texture':'roughness'},'Axis':axis,'Tint':[.78,.62,.41]}}
        result[role]=finish(source,'watchtower_'+role,row,textures)
    return result


def prepare_railings():
    """Fit the existing oak/iron post and open rail to the two setup wrappers."""
    source=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/CottageProps'
    root='/Game/Mattekar/Rendition/Holtburg/'
    materials={role:unreal.load_asset(root+path) for role,path in
               (('oak','Fixtures/Props/M_railing_oak'),('iron','Grocer/Interior/M_iron'),
                ('fitting','Grocer/Interior/M_fitting'))}
    if not all(materials.values()):
        raise RuntimeError('Missing saved oak and iron railing finishes')
    result={}
    for identity,pieces in ((0x020003B4,[('post',(0,0,50))]),
                            (0x020003B5,[('post',(-109,0,50)),('open-rail',(0,0,50))])):
        combined={role:dict(name=role,vertices=[],colors=[],uvs=[],triangles=[]) for role in materials}
        for name,offset in pieces:
            parts=json.loads((source/('railing-'+name+'.json')).read_text(encoding='ascii'))['parts']
            for role,data in parts.items():
                target=combined[role]
                start=len(target['vertices'])
                target['vertices'].extend([[a+b for a,b in zip(p,offset)] for p in data['vertices']])
                target['triangles'].extend(start+i for i in data['triangles'])
                for channel in ('colors','uvs'):
                    target[channel].extend(data[channel])
        result[identity]=[create_mesh(chunk,materials[role],'') for role,data in combined.items() for chunk in batches(data)]
    setattr(unreal,RAILING_PREPARED,result)


def prepare(path,stairs_path=None):
    if world():
        raise RuntimeError('Stop PIE before preparing study geometry')
    data=json.loads(Path(path).read_text(encoding='ascii'))
    if set(data)!={'watchtower_exterior','watchtower_lining'}:
        raise ValueError('Expected the two authored watchtower parts')
    interior=coastal_material()
    setattr(unreal,INTERIOR_FINISH,interior)
    meshes=[]
    for name,finish in (('watchtower_exterior',STONE),('watchtower_lining',interior)):
        material=unreal.load_asset(finish) if isinstance(finish,str) else finish
        if not material:
            raise RuntimeError('Missing shared Sanctuary finish: '+finish)
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError('; '.join(errors))
        for chunk in batches(data[name]):
            meshes.append(create_mesh(chunk,material,''))
    setattr(unreal,PREPARED,meshes)
    print('WATCHTOWER_PREPARED',[(m.get_name(),m.get_num_triangles(0)) for m in meshes])
    stairs=[]
    if stairs_path:
        data=json.loads(Path(stairs_path).read_text(encoding='ascii'))
        finishes=stair_materials()
        if set(data)!=set(finishes):
            raise ValueError('Expected the seven authored stair material groups')
        for role,geometry in data.items():
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finishes[role])
            if errors:
                raise RuntimeError('; '.join(errors))
            for chunk in batches(geometry):
                stairs.append(create_mesh(chunk,finishes[role],''))
    setattr(unreal,STAIR_PREPARED,stairs)
    if stairs:
        prepare_railings()
    print('WATCHTOWER_STAIRS_PREPARED',len(stairs),'batches')


class TowerSession(Session):
    def __init__(self,config,meshes):
        # These fast-built study meshes have one level. HISM's automatic
        # screen-size selection can cull it; explicitly draw that sole level.
        # Saved meshes with authored distance LODs keep automatic selection.
        if all(mesh.get_num_lods()==1 for mesh in meshes):
            config=dict(config,lod=0)
        super().__init__(config)
        self.additional_meshes=meshes[1:]

    def bind(self,targets):
        super().bind(targets)
        try:
            for pair in self.pairs:
                for mesh in self.additional_meshes:
                    clone=self.clone(pair['source'],mesh,pair['placements'],pair['selected'],True)
                    pair['clones'].append((clone,pair['selected']))
        except Exception:
            self.clear_bindings()
            raise


def restore():
    for session in getattr(unreal,RAILING_STATE,[]):
        session.restore()
    setattr(unreal,RAILING_STATE,[])
    for key in (STATE,STAIR_STATE,FLOOR_STATE,UPPER_STATE):
        session=getattr(unreal,key,None)
        if session:
            session.restore()
            delattr(unreal,key)


def apply():
    restore()
    meshes=getattr(unreal,PREPARED,None)
    if not meshes or not all(valid(mesh) for mesh in meshes):
        raise RuntimeError('Prepare the authored geometry before starting PIE')
    session=TowerSession(dict(source_id='0x01001106',at=ORIGIN,mesh=meshes[0]),meshes)
    setattr(unreal,STATE,session)
    session.resume()
    stairs=getattr(unreal,STAIR_PREPARED,[])
    if stairs:
        try:
            stair_session=TowerSession(dict(source_id='0x020003EC',at=ORIGIN,mesh=stairs[0]),stairs)
            setattr(unreal,STAIR_STATE,stair_session)
            stair_session.resume()
        except Exception:
            restore()
            raise
        try:
            for key,component in room_floor_sources().items():
                interior=getattr(unreal,INTERIOR_FINISH,None) or LINING
                floor_session=Session(dict(component=component.get_path_name(),at=ORIGIN,lod=0,
                                           materials={i:interior for i in range(component.get_num_materials())}))
                setattr(unreal,key,floor_session)
                floor_session.resume()
            apply_railings()
        except Exception:
            restore()
            raise
    print('WATCHTOWER_PREVIEW',session.status())


def status():
    session=getattr(unreal,STATE,None)
    result=session.status() if session else {'state':'restored'}
    stairs=getattr(unreal,STAIR_STATE,None)
    result['stairs']=stairs.status() if stairs else {'state':'restored'}
    floor=getattr(unreal,FLOOR_STATE,None)
    result['floor']=floor.status() if floor else {'state':'restored'}
    upper=getattr(unreal,UPPER_STATE,None)
    result['upper']=upper.status() if upper else {'state':'restored'}
    result['railings']=[session.status() for session in getattr(unreal,RAILING_STATE,[])]
    return result


def room_floor_sources():
    """Find both 03E3 cells; section 1 in the lower room is the ground floor."""
    current=world()
    origin=unreal.GameplayStatics.get_world_origin_location(current)
    expected={FLOOR_STATE:(4,(-400,-400,0,400,400,1480)),
              UPPER_STATE:(2,(-200,-400,1480,200,200,1520))}
    found={}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(current,unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if isinstance(component,unreal.InstancedStaticMeshComponent) or not component.static_mesh or component.component_tags:
                continue
            point=component.get_world_location()+unreal.Vector(origin.x,origin.y,origin.z)
            if any(abs(a-b)>1 for a,b in zip((point.x,point.y,point.z),ORIGIN)):
                continue
            bounds=component.get_local_bounds()
            actual=[v for p in bounds for v in (p.x,p.y,p.z)]
            for key,(slots,wanted) in expected.items():
                if component.get_num_materials()==slots and all(abs(a-b)<.1 for a,b in zip(actual,wanted)):
                    if key in found:
                        raise RuntimeError('Ambiguous 03E3 room at the tower')
                    found[key]=component
    if set(found)!=set(expected):
        raise RuntimeError('Expected both 03E3 rooms at the tower')
    return found


def apply_railings():
    current=world()
    origin=unreal.GameplayStatics.get_world_origin_location(current)
    meshes=getattr(unreal,RAILING_PREPARED)
    sessions=[]
    setattr(unreal,RAILING_STATE,sessions)
    for actor in unreal.GameplayStatics.get_all_actors_of_class(current,unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            identity=next((key for key in meshes if 'AcSource_0x%08X'%key in [str(t) for t in component.component_tags]),None)
            if identity is None:
                continue
            point=component.get_world_location()+unreal.Vector(origin.x,origin.y,origin.z)
            absolute=(point.x,point.y,point.z)
            if any(abs(a-b)>800 for a,b in zip(absolute[:2],ORIGIN[:2])) or abs(point.z-1525.5)>1:
                continue
            session=TowerSession(dict(source_id=identity,at=absolute,mesh=meshes[identity][0]),meshes[identity])
            sessions.append(session)
            session.resume()
    if len(sessions)!=4:
        raise RuntimeError('Expected four railing setups at the tower')


def camera(name):
    session=getattr(unreal,STATE,None)
    if not session:
        raise RuntimeError('Apply the tower study first')
    if name=='release':
        session.release_camera()
        return
    offset,target,fov={
        'front':((3300,0,1700),(0,0,970),60),
        'side':((1700,2800,1700),(0,0,1000),60),
        'roof':((1700,1700,3000),(0,0,1250),60),
        'inside':((450,0,170),(-100,0,200),90),
    }[name]
    rotation=unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*offset),unreal.Vector(*target))
    session.lock_camera(dict(position_cm=[a+b for a,b in zip(ORIGIN,offset)],
                             rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov))


if __name__=='__main__':
    print('Import this module, prepare(authored_json), start PIE, then apply().')
