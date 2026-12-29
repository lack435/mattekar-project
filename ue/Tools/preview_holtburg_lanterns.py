"""Transient lantern/smoke audition on loaded Holtburg fixtures. No collision writes.
Pass an authored source directory or restore. End PIE or restore before changing modes.
"""
from pathlib import Path
import runpy
import sys
import math
import json
import unreal
from material_graph_edit import clear_expressions, pivot_position
from glow_gain_graph import connect_emission


# The lamp's own light on its housing (#10201): iron this close to a flame is lit far past what the setup light, an
# emitter as wide as the lamp, gives it. FixtureGlow is UAcSetupLightService's: 0 while the lamp is dark. The flame's middle
# stands 174 cm over the foot; Head keeps the glow off the post.
HOUSING_GLOW = """
float3 ToFlame = float3(0, 0, 174) - Position;
float Distance2 = dot(ToFlame, ToFlame);
float Facing = saturate(dot(normalize(Normal), ToFlame * rsqrt(max(Distance2, 1))));
float Head = smoothstep(149, 157, Position.z);
float3 Lit = (Iron + float3(.022, .016, .010)) * float3(1, .50, .17);
return Lit * (Facing + .1) * 576 / (Distance2 + 60) * Head * FixtureGlow;"""


def connect_housing_glow(m, iron, position):
    mel = unreal.MaterialEditingLibrary
    glow = mel.create_material_expression(m, unreal.MaterialExpressionScalarParameter)
    glow.set_editor_property('parameter_name', 'FixtureGlow')
    glow.set_editor_property('default_value', 0)
    glow.set_editor_property('use_custom_primitive_data', True)
    glow.set_editor_property('primitive_data_index', 0)
    lit = mel.create_material_expression(m, unreal.MaterialExpressionCustom)
    lit.set_editor_property('code', HOUSING_GLOW)
    lit.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    sources = {'Position': position, 'Iron': iron, 'FixtureGlow': glow,
               'Normal': mel.create_material_expression(m, unreal.MaterialExpressionPixelNormalWS)}
    inputs = []
    for name in sources:
        pin = unreal.CustomInput()
        pin.set_editor_property('input_name', name)
        inputs.append(pin)
    lit.set_editor_property('inputs', inputs)
    for name, source in sources.items():
        mel.connect_material_expressions(source, '', lit, name)
    mel.connect_material_property(lit, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)


def material(code,kind,asset_path=None):
    m=((unreal.load_asset(asset_path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        asset_path.rsplit('/',1)[1],asset_path.rsplit('/',1)[0],unreal.Material,unreal.MaterialFactoryNew())
        ) if asset_path else unreal.new_object(unreal.Material))
    if asset_path: clear_expressions(m)
    m.set_editor_property('two_sided',True)
    m.set_editor_property('used_with_instanced_static_meshes',True)
    if kind!='iron':
        m.set_editor_property('blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
        m.set_editor_property('translucency_lighting_mode',unreal.TranslucencyLightingMode.TLM_SURFACE)
    if kind=='flame':
        m.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
    mel=unreal.MaterialEditingLibrary
    e=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
    e.set_editor_property('code',code)
    e.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings={'Position':unreal.MaterialExpressionWorldPosition,'Anchor':unreal.MaterialExpressionActorPositionWS,
        'Camera':unreal.MaterialExpressionCameraPositionWS,'Time':unreal.MaterialExpressionTime,
        'UV':unreal.MaterialExpressionTextureCoordinate,'Color':unreal.MaterialExpressionVertexColor}
    inputs=[]
    for name in bindings:
        i=unreal.CustomInput();i.set_editor_property('input_name',name);inputs.append(i)
    e.set_editor_property('inputs',inputs)
    outputs=[]
    for name,size in ([('Opacity',1)] if kind!='iron' else []):
        out=unreal.CustomOutput();out.set_editor_property('output_name',name)
        out.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3 if size==3 else unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        outputs.append(out)
    e.set_editor_property('additional_outputs',outputs)
    for name,cls in bindings.items():
        n=mel.create_material_expression(m,cls)
        if name=='Position' and kind=='iron':
            n=pivot_position(m,n)  # the rust stays put between visits (#9416)
            connect_housing_glow(m,e,n)
        mel.connect_material_expressions(n,'',e,name)
    if kind=='flame': connect_emission(m,e)  # follows the night glow gain (#2998)
    else: mel.connect_material_property(e,'',unreal.MaterialProperty.MP_BASE_COLOR)
    if kind!='iron': mel.connect_material_property(e,'Opacity',unreal.MaterialProperty.MP_OPACITY)
    for prop,value in [(unreal.MaterialProperty.MP_ROUGHNESS,.72 if kind=='iron' else .3),
        (unreal.MaterialProperty.MP_METALLIC,.7 if kind=='iron' else 0)]:
        n=mel.create_material_expression(m,unreal.MaterialExpressionConstant);n.set_editor_property('r',value)
        mel.connect_material_property(n,'',prop)
    if asset_path and kind == 'iron':
        import surface_weather_graph as swg
        rough = mel.create_material_expression(m, unreal.MaterialExpressionConstant)
        rough.set_editor_property('r', .72)
        root = '/Game/Mattekar/RuntimeContent'
        swg.compose_wet_only(m, e, '', root + '/MF_AcSurfaceWeather',
                            root + '/MPC_AcWorld', root + '/T_AcCoverageDefault',
                            dry_roughness_source=rough)
    mel.recompile_material(m)
    return m


def smoke_material(profile,asset_path=None):
    m=((unreal.load_asset(asset_path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        asset_path.rsplit('/',1)[1],asset_path.rsplit('/',1)[0],unreal.Material,unreal.MaterialFactoryNew())
        ) if asset_path else unreal.new_object(unreal.Material))
    if asset_path: clear_expressions(m)
    m.set_editor_property('two_sided',True)
    m.set_editor_property('used_with_instanced_static_meshes',True)
    m.set_editor_property('blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('translucency_lighting_mode',unreal.TranslucencyLightingMode.TLM_VOLUMETRIC_NON_DIRECTIONAL)
    mel=unreal.MaterialEditingLibrary
    color=mel.create_material_expression(m,unreal.MaterialExpressionConstant3Vector)
    color.set_editor_property('constant',unreal.LinearColor(*profile['color_linear']))
    dark=mel.create_material_expression(m,unreal.MaterialExpressionConstant3Vector)
    dark.set_editor_property('constant',unreal.LinearColor(*profile['dark_color_linear']))
    tone=mel.create_material_expression(m,unreal.MaterialExpressionPerInstanceCustomData)
    tone.set_editor_property('data_index',1)
    tone_interp=mel.create_material_expression(m,unreal.MaterialExpressionVertexInterpolator)
    mel.connect_material_expressions(tone,'',tone_interp,'')
    mix=mel.create_material_expression(m,unreal.MaterialExpressionLinearInterpolate)
    mel.connect_material_expressions(color,'',mix,'A')
    mel.connect_material_expressions(dark,'',mix,'B')
    mel.connect_material_expressions(tone_interp,'',mix,'Alpha')
    mel.connect_material_property(mix,'',unreal.MaterialProperty.MP_BASE_COLOR)
    vertex=mel.create_material_expression(m,unreal.MaterialExpressionVertexColor)
    fade=mel.create_material_expression(m,unreal.MaterialExpressionPerInstanceCustomData)
    fade.set_editor_property('data_index',0)
    interp=mel.create_material_expression(m,unreal.MaterialExpressionVertexInterpolator)
    mel.connect_material_expressions(fade,'',interp,'')
    mul=mel.create_material_expression(m,unreal.MaterialExpressionMultiply)
    mel.connect_material_expressions(vertex,'R',mul,'A')
    mel.connect_material_expressions(interp,'',mul,'B')
    mel.connect_material_property(mul,'',unreal.MaterialProperty.MP_OPACITY)
    mel.recompile_material(m)
    return m


def restore():
    state=getattr(unreal,'_lantern_study',None)
    if not state: return
    if state.get('tick') is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for c,hidden in state['hidden'].values():
        if unreal.SystemLibrary.is_valid(c): c.set_hidden_in_game(hidden,False)
    for a in state['actors']:
        if unreal.SystemLibrary.is_valid(a): a.destroy_actor()
    unreal._lantern_study=None
    print('LANTERN_STUDY restored')


def preview(directory):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world: raise RuntimeError('Start PIE first')
    directory=Path(directory)
    data=runpy.run_path(str(directory/'lantern.py'))['build']()
    profile=json.loads((directory/'smoke.json').read_text())
    actors=unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    def near(a,x,y):
        p=a.get_actor_location()
        return abs(p.x+origin.x-3244800-x)<2 and abs(-p.y-origin.y-3456000-y)<2
    lamp=next(a for a in actors if near(a,10599.2,1717.12))
    chimney=next(a for a in actors if near(a,12377.9,1182.24))
    lamp_mesh=lamp.get_component_by_class(unreal.StaticMeshComponent).static_mesh
    smoke_mesh=chimney.get_component_by_class(unreal.StaticMeshComponent).static_mesh
    state=dict(actors=[],hidden={},targets=[],materials=[],smoke=[],clock=0)
    mpc=unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather')
    unreal._lantern_study=state
    meshes={}
    for kind,p in data.items():
        mat=smoke_material(profile) if kind=='smoke' else material((directory/(kind+'.hlsl')).read_text(),kind)
        state['materials'].append(mat)
        meshes[kind]=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in p['vertices']],p['triangles'],
            [unreal.LinearColor(*c) for c in p['colors']],[unreal.Vector2D(*v) for v in p['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not meshes[kind]: raise RuntimeError('Could not create '+kind)
    from editor_toolset.toolsets.actor import ActorTools
    counts={'lanterns':0,'chimneys':0}
    for a in actors:
        c=a.get_component_by_class(unreal.StaticMeshComponent)
        p=a.get_actor_location();x,y=p.x+origin.x-3244800,-p.y-origin.y-3456000
        if not c or not (0<x<19200 and 0<y<19200) or not a.get_component_by_class(unreal.AcStaticParticleComponent): continue
        kind='lamp' if c.static_mesh==lamp_mesh else 'smoke' if c.static_mesh==smoke_mesh else None
        if not kind: continue
        state['targets'].append((a,kind))
        counts['lanterns' if kind=='lamp' else 'chimneys']+=1
        for part in (('iron','glass','flame') if kind=='lamp' else ('smoke',)):
            clone=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,meshes[part],[a.get_actor_transform()])
            clone.set_cast_shadow(part=='iron')
            clone.set_editor_property('bounds_scale',5 if part=='smoke' else 1)
            clone.get_owner().tags=['HoltburgLanternAudition']
            # Keep animated puffs in an ordinary instance batch; source anchors stay intact.
            if part=='smoke':
                root=clone
                root.clear_instances()
                clone=ActorTools.add_component(root.get_owner(),unreal.InstancedStaticMeshComponent.static_class(),'SmokePuffs')
                clone.set_static_mesh(meshes[part])
                clone.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
                clone.set_cast_shadow(False)
                for _ in range(profile['puff_count']): clone.add_instance(unreal.Transform(),False)
                clone.set_num_custom_data_floats(2)
                state['smoke'].append((clone,a))
            state['actors'].append(clone.get_owner())
        if kind=='lamp':
            light=ActorTools.add_component(state['actors'][-1],unreal.PointLightComponent.static_class(),'LanternLight')
            light.set_world_location(p+unreal.Vector(0,0,174),False,False)
            light.set_light_color(unreal.LinearColor(1,.55,.20),False)
            light.set_intensity_units(unreal.LightUnits.LUMENS)
            light.set_intensity(100)
            light.set_attenuation_radius(420)
            light.set_cast_shadows(False)
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            restore();return
        state['clock']+=min(_delta,.1)
        pc=unreal.GameplayStatics.get_player_controller(world,0)
        cam=pc.get_view_target().get_actor_location()
        wind=unreal.MaterialLibrary.get_vector_parameter_value(world,mpc,'BiomeWind')
        for clone,owner in state['smoke']:
            if not unreal.SystemLibrary.is_valid(owner):
                clone.set_hidden_in_game(True,False);continue
            p=owner.get_actor_location()
            transforms=[]
            for i in range(profile['puff_count']):
                age=(state['clock']/profile['lifetime_seconds']+i/profile['puff_count'])%1
                seed=i*2.399963
                center=p+unreal.Vector(age*age*wind.r*profile['wind_drift_cm']+math.sin(age*9+seed)*age*35,
                    age*age*wind.g*profile['wind_drift_cm']+math.cos(age*7+seed)*age*25,age*profile['rise_cm'])
                direction=cam-center
                yaw=math.degrees(math.atan2(direction.y,direction.x))
                pitch=math.degrees(math.atan2(direction.z,math.hypot(direction.x,direction.y)))
                radius=profile['initial_radius_cm']+age*profile['radius_growth_cm']
                transforms.append(unreal.Transform(location=center,rotation=unreal.Rotator(pitch=pitch,yaw=yaw,roll=seed*30),scale=unreal.Vector(radius,radius,radius)))
                alpha=min(age/.08,1)*max(0,min((1-age)/.45,1))*profile['maximum_opacity']
                clone.set_custom_data_value(i,0,alpha,False)
                # Stable groups of light and dark puffs travel with the plume.
                tone=max(0,min(1,.5+.65*math.sin(i*.73)+.2*math.sin(i*1.91)))
                clone.set_custom_data_value(i,1,tone,i==profile['puff_count']-1)
            clone.batch_update_instances_transforms(0,transforms,True,True,True)
        for a,kind in state['targets']:
            if not unreal.SystemLibrary.is_valid(a): continue
            for c in a.get_components_by_class(unreal.SceneComponent):
                if isinstance(c,unreal.PrimitiveComponent) or isinstance(c,unreal.LightComponent):
                    key=c.get_path_name()
                    if key not in state['hidden']: state['hidden'][key]=(c,c.get_editor_property('hidden_in_game'))
                    c.set_hidden_in_game(True,False)
    unreal._lantern_study=state
    state['tick']=unreal.register_slate_post_tick_callback(tick)
    tick(0)
    print('LANTERN_STUDY',counts)


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
