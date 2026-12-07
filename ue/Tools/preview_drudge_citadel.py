"""Bounded Drudge Hideout room/passage audition using the shared preview lifecycle.

Execute run(source_root) in PIE. Restore through art_preview_session.current().restore().
The shallow lining follows the permanent SourceProxy lighting policy: retained native
indirect shell, no replacement DF/cards, normal shadows and dungeon ambient channel.
No collision, gameplay, grading, fixture or console-variable changes. The session adds one
light of its own, daylight under the oculus, and removes it on restore.
"""
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(unreal.Paths.project_dir()).resolve()/'Tools'))
import art_preview_session as preview
import drudge_citadel_materials as saved_finishes
from material_graph_edit import batch, quiet, surface_node
from material_weather_intent import exempt


def textures(folder):
    result={}
    for kind in ('stone','timber','iron','floor','weathering','forged','cleft','flag','rockface'):
        roles=('normal','response') if kind=='weathering' else ('albedo','normal','roughness')
        if kind in ('timber','iron','forged'):roles=('albedo','normal','response')
        for role in roles:
            filename_kind='floor-r4' if kind=='floor' else kind
            if kind in ('timber','iron'):filename_kind=kind+('-r12' if kind=='timber' else '-r10')
            if kind=='forged':filename_kind='iron-r20'
            if kind=='cleft':filename_kind='cleft-r26'
            if kind=='flag':filename_kind='flag-r27'
            if kind=='rockface':filename_kind='rockface-r29'
            task=unreal.AssetImportTask()
            task.filename=str(folder/(filename_kind+'-'+role+'.png'))
            task.destination_path='/Game/Mattekar/ArtPreview/DrudgeCitadel'
            task.destination_name='T_'+filename_kind.replace('-','_')+'_'+role
            task.automated=True;task.replace_existing=True;task.save=False
            task.factory=unreal.TextureFactory()
            unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
            texture=unreal.load_asset(task.destination_path+'/'+task.destination_name)
            if not texture:raise RuntimeError('Missing imported '+task.filename)
            texture.set_editor_property('srgb',role=='albedo')
            texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT
                                        if role=='albedo' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
            texture.set_editor_property('address_x',unreal.TextureAddress.TA_WRAP)
            texture.set_editor_property('address_y',unreal.TextureAddress.TA_WRAP)
            # Transient custom-node auditions have no saved streaming analysis yet.
            # Resident only for review; permanent materials need normal tier/streaming build.
            texture.set_editor_property('never_stream',True)
            result[kind.title()+role.title()]=texture
    # Curb and ceiling trim retain the first-pass mineral plate during the floor audition.
    task=unreal.AssetImportTask()
    task.filename=str(folder/'floor-albedo.png');task.destination_path='/Game/Mattekar/ArtPreview/DrudgeCitadel'
    task.destination_name='T_trim_albedo';task.automated=True;task.replace_existing=True;task.save=False
    task.factory=unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result['TrimAlbedo']=unreal.load_asset(task.destination_path+'/'+task.destination_name)
    result['TrimAlbedo'].set_editor_property('never_stream',True)
    task=unreal.AssetImportTask()
    task.filename=str(folder/'violet-base.png');task.destination_path='/Game/Mattekar/ArtPreview/DrudgeCitadel'
    task.destination_name='T_violet';task.automated=True;task.replace_existing=True;task.save=False
    task.factory=unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result['Violet']=unreal.load_asset(task.destination_path+'/'+task.destination_name)
    result['Violet'].set_editor_property('never_stream',True)
    return result


# The saved kit and this audition share one surface shader and one shaft shader (finish.hlsl,
# shaft.hlsl beside the kit's payload). The saved daylight under the oculus is
# AcDrudgeOculusComponent.cpp; the OCULUS_* values below drive only this audition.
KIT=Path(unreal.Paths.project_dir()).resolve()/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel'
SHADER=saved_finishes.read_shader('finish.hlsl')


OCULUS_GLOW=30.0
OCULUS_SPILL=750.0
OCULUS_RIM=560.0
# The lights under the oculus, just below the stone rim (cm, candelas, degrees).
# The shaft is a small source with long barn doors: it lands a pale pool in the middle of the
# floor and leaves the walls to the torches. Its bounce does not reach the beam fronts or the
# walls above them (measured), so a faint undoored spill as wide as the glass does that. The
# spill is a near-neutral rose, not violet: it is all the light the beam fronts get, and wood
# lit only by violet reads mauve.
# The spill alone at 1300 cd and a saturated violet washed the room and turned the wood mauve.
# The glowing air (OCULUS_SHAFT) is what shows the shaft, so the shaft light only has to put a
# pool on the floor: it came down from 1100 cd once the air was in.
OCULUS_HEIGHT=532.0
OCULUS_LIGHTS=({'size':160.0,'candelas':650.0,'colour':(.86,.78,1.0),'reach':1400.0,'door_angle':15.0,'door_length':200.0},
               {'size':300.0,'candelas':OCULUS_SPILL,'colour':(1.0,.86,.92),'reach':1400.0,'door_angle':88.0,'door_length':20.0},
               # The glass's glow and the lit floor's bounce on the carved rim and the slopes round it:
               # the two lights above point down and never reach them. It looks up and casts no shadow.
               {'size':140.0,'candelas':OCULUS_RIM,'colour':(.84,.74,1.0),'reach':520.0,'door_angle':88.0,'door_length':20.0,
                'height':430.0,'up':True})


def material(maps):
    if 'PassageAlbedo' in SHADER:
        maps = dict(maps)
        for binding, filename in saved_finishes.PASSAGE_TEXTURES.items():
            maps[binding] = unreal.load_asset(saved_finishes.ROOT+'Textures/T_'+Path(filename).stem.replace('-','_'))
    result=unreal.new_object(unreal.Material)
    editing=unreal.MaterialEditingLibrary
    with batch(result) as compiled:
        quiet(result,'two_sided',False)
        quiet(result,'used_with_instanced_static_meshes',True)
        vertex=editing.create_material_expression(result,unreal.MaterialExpressionVertexColor)
        rgba=editing.create_material_expression(result,unreal.MaterialExpressionAppendVector)
        if not editing.connect_material_expressions(vertex,'',rgba,'A') or not editing.connect_material_expressions(vertex,'A',rgba,'B'):
            raise RuntimeError('Cannot bind surface wear alpha')
        bindings={'Blend':rgba,'UV':editing.create_material_expression(result,unreal.MaterialExpressionTextureCoordinate)}
        # The mesh's own space: small numbers, so the stone projected along the axes stays crisp.
        place=editing.create_material_expression(result,unreal.MaterialExpressionTransformPosition)
        quiet(place,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        quiet(place,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
        if not editing.connect_material_expressions(editing.create_material_expression(result,unreal.MaterialExpressionWorldPosition),'',place,''):
            raise RuntimeError('Cannot bind surface position')
        bindings['Place']=place
        for name,texture in maps.items():
            node=editing.create_material_expression(result,unreal.MaterialExpressionTextureObject)
            node.set_editor_property('texture',texture);bindings[name]=node
        outputs=surface_node(result,SHADER.replace('float3(.62,.42,1.0)*30.0','float3(.62,.42,1.0)*'+repr(float(OCULUS_GLOW))),bindings,(('Colour',3),('Normal',3),('Roughness',1),('Metallic',1),('AO',1),('Specular',1),('Emissive',3)))
        for name,prop in [('Colour',unreal.MaterialProperty.MP_BASE_COLOR),('Normal',unreal.MaterialProperty.MP_NORMAL),
                          ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),('Metallic',unreal.MaterialProperty.MP_METALLIC),
                          ('AO',unreal.MaterialProperty.MP_AMBIENT_OCCLUSION),
                          ('Specular',unreal.MaterialProperty.MP_SPECULAR),
                          ('Emissive',unreal.MaterialProperty.MP_EMISSIVE_COLOR)]:
            if not editing.connect_material_property(outputs[name],'',prop):raise RuntimeError('Cannot bind '+name)
    errors=compiled.errors+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result))
    if errors:raise RuntimeError(str(errors))
    return exempt(result,'interior')


# The visible shaft: glowing air, not light. A tapered column from the oculus to the floor, drawn
# on a sphere's inside faces without a depth test like the haze lenses (AcGlow.ush): each pixel
# gathers the haze along its view ray and stops at the scene, so the column meets the floor and
# the beams softly. It lights nothing, so its look is tuned apart from the two real lights.
# Radii and height in cm; strength is exposure-relative like M_AcRemasteredHaze. The shaft leans:
# 'lean' is how far its foot stands from under the glass (UE world x, y), so it is not a perfect
# noon column, and it opens to a cone at the floor (the user's direction, 2026-11-15). It is
# dusty air that moves: 'drift' is the clock's rate and 'motes' how bright the specks are.
OCULUS_SHAFT={'top_radius':115.0,'floor_radius':270.0,'height':545.0,'lean':(128.0,-43.0),'strength':.28,'tint':(.62,.40,1.0),'drift':1.0,'motes':1.5}
SHAFT_CODE=(KIT/'shaft.hlsl').read_text(encoding='ascii')


def shaft_material():
    result=unreal.new_object(unreal.Material)
    editing=unreal.MaterialEditingLibrary
    def node(kind,**values):
        expression=editing.create_material_expression(result,kind)
        for key,value in values.items():quiet(expression,key,value)
        return expression
    look=OCULUS_SHAFT
    with batch(result) as compiled:
        quiet(result,'shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(result,'blend_mode',unreal.BlendMode.BLEND_ADDITIVE)
        quiet(result,'two_sided',True)
        quiet(result,'disable_depth_test',True)
        quiet(result,'used_with_instanced_static_meshes',True)
        origin=node(unreal.MaterialExpressionTransformPosition,
            transform_source_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL,
            transform_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        editing.connect_material_expressions(node(unreal.MaterialExpressionConstant3Vector),'',origin,'')
        drift=node(unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(node(unreal.MaterialExpressionTime),'',drift,'A')
        editing.connect_material_expressions(node(unreal.MaterialExpressionConstant,r=look['drift']),'',drift,'B')
        nodes=surface_node(result,SHAFT_CODE,dict(
            FaceSign=node(unreal.MaterialExpressionTwoSidedSign),
            Tint=node(unreal.MaterialExpressionConstant3Vector,constant=unreal.LinearColor(*look['tint'],1.0)),
            Strength=node(unreal.MaterialExpressionConstant,r=look['strength']),
            Shape=node(unreal.MaterialExpressionConstant3Vector,
                       constant=unreal.LinearColor(look['top_radius'],look['floor_radius'],look['height'],1.0)),
            Camera=node(unreal.MaterialExpressionCameraPositionWS),
            Pixel=node(unreal.MaterialExpressionWorldPosition),
            Center=origin,
            Lean=node(unreal.MaterialExpressionConstant3Vector,constant=unreal.LinearColor(look['lean'][0],look['lean'][1],look['motes'],1.0)),
            SceneDepth=node(unreal.MaterialExpressionSceneDepth),
            Drift=drift),(('Glow',3),))
        nodes['Glow'].set_editor_property('include_file_paths',['/Plugin/AcBridge/Private/AcGlow.ush'])
        exposed=node(unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(nodes['Glow'],'',exposed,'A')
        editing.connect_material_expressions(node(unreal.MaterialExpressionEyeAdaptationInverse),'',exposed,'B')
        if not editing.connect_material_property(exposed,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR):raise RuntimeError('Cannot bind shaft glow')
    errors=compiled.errors+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result))
    if errors:raise RuntimeError(str(errors))
    return exempt(result,'interior')


def meshes(folder,finish):
    manifest=json.loads((folder/'manifest.json').read_text())
    if manifest['schema']!='mattekar.drudge-citadel.preview.v1':raise ValueError('Wrong source manifest')
    result={}
    for piece in manifest['pieces']:
        built=[]
        for filename in piece['chunks']:
            data=json.loads((folder/filename).read_text())
            level=unreal.AcPreviewMeshLod()
            level.vertices=[unreal.Vector(x,-y,z) for x,y,z in data['vertices']]
            # Reflect handedness, then UE's clockwise exterior convention.
            # Those two reversals cancel the source's ordinary CCW indices.
            level.triangles=data['triangles']
            # The packed roles are authored values. create_preview_mesh_lods delivers
            # them to VertexColor unchanged under its default Authored encoding (#4143).
            level.colors=[unreal.LinearColor(*color[:4]) for color in data['colors']]
            level.u_vs=[unreal.Vector2D(*uv) for uv in data['uvs']]
            level.screen_size=1.0
            mesh=unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods([level],finish,0)
            if not mesh:raise RuntimeError('Failed preview mesh '+filename)
            built.append(mesh)
        result[piece['name']]=built
    return result,manifest


def identify(component, origin):
    p=component.get_world_location()
    absolute=(p.x+origin.x,p.y+origin.y,p.z+origin.z)
    if 'AcSource_0x020001E7' in [str(t) for t in component.component_tags]:
        for x,y in ((19714.472,-3029601.31),(19200,-3029801.5)):
            if abs(absolute[0]-x)<.2 and abs(absolute[1]-y)<.2 and abs(absolute[2])<.2:
                return 'door-frame'
        return None
    low,high=component.get_local_bounds()
    if abs(absolute[1]+3029600)>.2 or abs(absolute[2])>.2:return None
    if abs(absolute[0]-20200)<.2:
        if high.z>500:return 'room-roof'
        if high.x-low.x>800:return 'room-shell'
        if high.x< -400:return 'room-west'
        if low.x>400:return 'room-east'
        if high.y< -400:return 'room-north'
    if abs(absolute[0]-19200)<.2:
        if low.x< -400:return 'passage-main'
        if high.y< -160:return 'passage-branch'
    return None


class CitadelSession(preview.Session):
    def __init__(self,pieces,finish,manifest):
        super().__init__({'component':'drudge-first-slice','mesh':pieces['room-shell'][0],'materials':{0:finish}})
        self.pieces=pieces;self.manifest=manifest;self.identified={};self.shaft=shaft_material()

    def find(self):
        origin=unreal.GameplayStatics.get_world_origin_location(self.active_world)
        targets=[];found=set();frames=0
        for actor in unreal.GameplayStatics.get_all_actors_of_class(self.active_world,unreal.Actor):
            if actor.hidden or preview.TAG in [str(t) for t in actor.tags]:continue
            for component in actor.get_components_by_class(unreal.StaticMeshComponent):
                tags=[str(t) for t in component.component_tags]
                if 'MattekarDungeonShell' not in tags and 'AcSource_0x020001E7' not in tags:continue
                if not component.is_visible() or component.get_editor_property('hidden_in_game'):continue
                role=identify(component,origin)
                if not role:continue
                if role in found and role!='door-frame':raise RuntimeError('Ambiguous native piece: '+role)
                found.add(role);self.identified[component]=role
                if role=='door-frame':frames+=1
                targets.append((component,preview.transforms(component),[0]))
        if found and found!=set(self.pieces):raise RuntimeError('Stream the full first slice before applying: '+str(found))
        if found and frames!=2:raise RuntimeError('Stream both structural door frames before applying')
        return targets

    def clone(self,source,mesh,placements,indices,replacement):
        if not replacement:return super().clone(source,mesh,placements,indices,False)
        clones=[]
        try:
            for piece in self.pieces[self.identified[source]]:
                clone=super().clone(source,piece,placements,indices,True)
                clones.append(clone)
                channels=clone.get_editor_property('lighting_channels');channels.set_editor_property('channel1',True)
                clone.set_editor_property('lighting_channels',channels)
                clone.set_editor_property('affect_distance_field_lighting',False)
                clone.set_editor_property('affect_dynamic_indirect_lighting',False)
        except Exception:
            for clone in clones:
                if preview.valid(clone):clone.get_owner().destroy_actor()
            raise
        self.pairs[-1]['clones'].extend((clone,indices) for clone in clones[1:])
        return clones[0]

    def bind(self,targets):
        super().bind(targets)
        for pair in self.pairs:
            source=pair['source']
            pair['proxy_indirect']=source.get_editor_property('affect_indirect_lighting_while_hidden')
            pair['proxy_shadow']=source.get_editor_property('cast_shadow')
            if self.identified.get(source)=='room-roof':self.light_oculus(source)

    def light_oculus(self,roof):
        """Daylight through the violet oculus: glowing air for the shaft, two real lights for surfaces.

        The user's direction (2026-11-15): the disc is an opening to the outside. It lights the
        beam fronts and upper walls, which the pooled torches below the beam line do not reach.
        A saved kit would own this light; here it lives and dies with the session.
        """
        self.clear_oculus()
        place=roof.get_world_location()
        lean=OCULUS_SHAFT['lean'];reach=math.hypot(*lean)
        for index,look in enumerate(OCULUS_LIGHTS):
            # The shaft light leans with the glowing air, so its pool lies at the shaft's foot.
            aim=unreal.Rotator(roll=0,pitch=-math.degrees(math.atan2(OCULUS_SHAFT['height'],reach)),
                               yaw=math.degrees(math.atan2(lean[1],lean[0]))) if index==0 else unreal.Rotator(roll=0,pitch=90 if look.get('up') else -90,yaw=0)
            light=unreal.AcHoltburgPreviewLibrary.create_preview_rect_light(self.active_world,unreal.Transform(
                unreal.Vector(place.x,place.y,place.z+look.get('height',OCULUS_HEIGHT)),aim,unreal.Vector(1,1,1)))
            if not light:raise RuntimeError('Oculus light creation failed')
            light.get_owner().tags=[preview.TAG];self.oculus.append(light)
            light.set_intensity_units(unreal.LightUnits.CANDELAS);light.set_intensity(look['candelas'])
            light.set_light_color(unreal.LinearColor(*look['colour'],1.0),False)
            light.set_source_width(look['size']);light.set_source_height(look['size'])
            light.set_barn_door_angle(look['door_angle']);light.set_barn_door_length(look['door_length'])
            light.set_attenuation_radius(look['reach']);light.set_cast_shadows(not look.get('up'))
        # The visible shaft, on a sphere stretched to hold the column (the engine sphere is 50 cm).
        sphere=unreal.load_asset('/Engine/BasicShapes/Sphere.Sphere')
        air=unreal.AcHoltburgPreviewLibrary.create_grass_preview(self.active_world,sphere,[unreal.Transform()],False,0)
        if not air:raise RuntimeError('Oculus shaft creation failed')
        air.get_owner().tags=[preview.TAG];self.oculus.append(air)
        wide,tall=(OCULUS_SHAFT['floor_radius']+reach*.5)*1.5/50,OCULUS_SHAFT['height']*.75/50
        air.get_owner().set_actor_transform(unreal.Transform(unreal.Vector(place.x+lean[0]*.5,place.y+lean[1]*.5,place.z+OCULUS_SHAFT['height']*.5),
            unreal.Rotator(roll=0,pitch=0,yaw=0),unreal.Vector(wide,wide,tall)),False,False)
        air.set_material(0,self.shaft);air.set_cast_shadow(False)
        air.set_editor_property('affect_dynamic_indirect_lighting',False);air.set_editor_property('affect_distance_field_lighting',False)

    def clear_oculus(self):
        for light in getattr(self,'oculus',[]):
            if preview.valid(light):light.get_owner().destroy_actor()
        self.oculus=[]

    def advance(self):
        # Same SourceProxy behavior as UAcHoltburgPresentationComponent::Present.
        for pair in self.pairs:
            source=pair['source']
            if preview.valid(source) and 'proxy_indirect' in pair:
                source.set_editor_property('affect_indirect_lighting_while_hidden',pair['proxy_indirect'] if self.baseline else True)
                source.set_cast_shadow(pair['proxy_shadow'] if self.baseline else False)
        super().advance()

    def clear_bindings(self):
        for pair in self.pairs:
            if preview.valid(pair['source']) and 'proxy_indirect' in pair:
                pair['source'].set_editor_property('affect_indirect_lighting_while_hidden',pair['proxy_indirect'])
                pair['source'].set_cast_shadow(pair['proxy_shadow'])
        self.clear_oculus()
        super().clear_bindings()


def run(source_root):
    root=Path(source_root).resolve()
    finish=material(textures(root/'source/assets/dungeons/drudge-citadel-v1/textures'))
    pieces,manifest=meshes(root/'exports/drudge-citadel-v1',finish)
    candidate=CitadelSession(pieces,finish,manifest)
    candidate.active_world=preview.world()
    if not candidate.active_world:raise ValueError('Start PIE before applying')
    candidate.prepare(candidate.find())
    previous=getattr(unreal,preview.STATE,None)
    if previous:previous.restore()
    setattr(unreal,preview.STATE,candidate)
    candidate.resume()
    print('DRUDGE_PREVIEW '+json.dumps(candidate.status()))
    return candidate
