"""Bounded, reversible PBR texture audition across the tavern architecture.

Imports local candidate maps into unsaved /Game/_LocalArtAuditions assets.
The normal interior preview remains responsible for streaming/lifetime.
"""
from pathlib import Path
import re
import sys
import time
import unreal
from material_graph_edit import batch, interpolated, mesh_position, quiet, surface_node, surface_tail

# The locals a surface shader body declares, Colour first (the node's return
# value). Its node's code ends in the one line SURFACE_TAIL, so a body swap
# keeps the final line of the existing code.
SURFACE_OUTPUTS=(('Colour',3),('Normal',3),('Roughness',1),('AO',1),('Metallic',1))
SURFACE_TAIL=surface_tail(SURFACE_OUTPUTS)

# Measured architectural component bounds, including foreground, bar partitions,
# upper timber and the rear room. Exact centres exclude neighbouring buildings.
TAVERN_CENTRES = (
    (3254950, -3459600, 9850), (3255550, -3459600, 9555),
    (3255775, -3459600, 9590), (3255775, -3459600, 9900),
    (3255325, -3459600, 9900), (3255325, -3459600, 9590),
    (3256200, -3459600, 9850), (3255000, -3460075, 9555),
    (3255345, -3460387.5, 9555),
    (3255895, -3460075, 9555),
    (3256325, -3458850, 9555),
    (3256020, -3458630, 9555),
    (3255550, -3458630, 9555),
    (3255715, -3458630, 9557.5),
    (3255770, -3458630, 9730),
    (3255550, -3458925, 9555),
    (3255205, -3459125, 9525),
    (3255550, -3459125, 9525),
    (3255895, -3459125, 9525),
    (3255205, -3458730, 9555),
    (3256625, -3459600, 9525), (3254575, -3459600, 9525),
) + tuple((3255562.5+25*i, -3458630, 9737.5-25*i) for i in range(14))


def valid(obj):
    try: return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError): return False


def restore():
    state=getattr(unreal,'_holtburg_tavern_patch',None)
    if not state: return
    camera_collision=getattr(unreal,'_tavern_camera_collision',None)
    if camera_collision and camera_collision['patch'] is state: camera_collision['restore']()
    balcony_rim=getattr(unreal,'_tavern_balcony_rim',None)
    if balcony_rim and balcony_rim['patch'] is state: balcony_rim['restore']()
    roof=getattr(unreal,'_tavern_roof',None)
    if roof and roof['patch'] is state: roof['restore']()
    foundation=getattr(unreal,'_tavern_foundation',None)
    if foundation and foundation['patch'] is state: foundation['restore']()
    countertop=getattr(unreal,'_tavern_countertop',None)
    if countertop and countertop['patch'] is state: countertop['restore']()
    loft_floor=getattr(unreal,'_tavern_loft_floor',None)
    if loft_floor and loft_floor['patch'] is state: loft_floor['restore']()
    inner_gables=getattr(unreal,'_tavern_inner_gables',None)
    if inner_gables and inner_gables['patch'] is state: inner_gables['restore']()
    junction=getattr(unreal,'_tavern_junction_trim',None)
    if junction and junction['patch'] is state: junction['restore']()
    exterior=getattr(unreal,'_tavern_exterior',None)
    if exterior and exterior['patch'] is state: exterior['restore']()
    entry=getattr(unreal,'_tavern_entry',None)
    if entry and entry['patch'] is state: entry['restore']()
    gable=getattr(unreal,'_tavern_gable',None)
    if gable and gable['patch'] is state: gable['restore']()
    ceiling=getattr(unreal,'_tavern_ceiling',None)
    if ceiling and ceiling['patch'] is state: ceiling['restore']()
    beams=getattr(unreal,'_tavern_beams',None)
    if beams and beams['patch'] is state: beams['restore']()
    relief=getattr(unreal,'_tavern_relief',None)
    if relief and relief['patch'] is state: relief['restore']()
    if state['tick'] is not None: unreal.unregister_slate_post_tick_callback(state['tick'])
    trim=getattr(unreal,'_holtburg_tavern_trim',None)
    if trim and trim['material'] in state['materials'].values() and 'restore' in trim:
        trim['restore']()
    interiors=state['interiors']
    interiors.pop('patch_overrides',None)
    for c,slot,old,new in state['originals']:
        if valid(c) and c.get_material(slot)==new: c.set_material(slot,old)
    unreal._holtburg_tavern_patch=None


def import_maps(path):
    files=[Path(path)/f'{family}_{channel}.png' for family in ('floor','wall','stone') for channel in ('base','normal','orm')]
    fingerprint=tuple((str(p),p.stat().st_mtime_ns,p.stat().st_size) for p in files)
    cache=getattr(unreal,'_tavern_texture_cache',None)
    if cache and cache.get('fingerprint')==fingerprint: return cache['textures']
    result={}
    for family in ('floor','wall','stone'):
        result[family]={}
        for channel in ('base','normal','orm'):
            name=f'{family}_{channel}'
            task=unreal.AssetImportTask()
            for key,value in dict(filename=str(Path(path)/(name+'.png')),
                                  destination_path='/Game/_LocalArtAuditions/Tavern',
                                  destination_name=name,automated=True,replace_existing=True,save=False).items():
                task.set_editor_property(key,value)
            task.set_editor_property('factory',unreal.TextureFactory())
            unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
            tex=unreal.load_asset('/Game/_LocalArtAuditions/Tavern/'+name)
            if tex is None: raise RuntimeError('Missing '+name)
            tex.set_editor_property('srgb',channel=='base')
            # Keep sampled normals encoded in RGB, decoded explicitly in HLSL.
            compression=unreal.TextureCompressionSettings.TC_DEFAULT if channel=='base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP
            tex.set_editor_property('compression_settings',compression)
            tex.set_editor_property('address_x',unreal.TextureAddress.TA_WRAP)
            tex.set_editor_property('address_y',unreal.TextureAddress.TA_WRAP)
            # This bounded preview uses custom atlas coordinates that the texture
            # streaming analyzer cannot infer from the source mesh's UV density.
            tex.set_editor_property('never_stream',True)
            if channel=='base': tex.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_SHARPEN4)
            result[family][channel]=tex
    unreal._tavern_texture_cache=dict(fingerprint=fingerprint,textures=result)
    return result


def material(textures,shader_path,kind,*,roof_weather=False,exterior_weather=None,model_space=False,
             shader_code=None,extend=None):
    # The whole graph, and extend(mat) when a caller adds to it, is built in one
    # batch: it compiles once, complete (#2522, #2547).
    # exterior_weather: compose() keyword arguments for an authored kit's exterior finish, whose
    # response its owner enables on the bound wrapper (authored_roof_weather.EXTERIOR_GATE).
    mat=unreal.new_object(unreal.Material)
    with batch(mat):
        _graph(mat,textures,shader_path,kind,roof_weather,exterior_weather,model_space,shader_code)
        if extend: extend(mat)
    return mat


def _graph(mat,textures,shader_path,kind,roof_weather,exterior_weather,model_space,shader_code):
    quiet(mat,'two_sided',True)
    quiet(mat,'tangent_space_normal',False)
    quiet(mat,'used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    def node(cls): return mel.create_material_expression(mat,cls)
    def link(source,dest,pin):
        if not mel.connect_material_expressions(source,'',dest,pin): raise RuntimeError(pin)
    code=Path(shader_path).read_text(encoding='ascii') if shader_code is None else shader_code
    def stable(name,position):
        # Interpolated when the shader reads it: shaders build planar projection frames from
        # ddx/ddy of these. Every bound input is compiled, so an unread one would only spend
        # interpolator slots a vertex-animated material needs (16 scalars in all).
        return interpolated(mat,position) if re.search(r'\b'+name+r'\b',code) else position
    bindings={}
    bindings['UV']=node(unreal.MaterialExpressionTextureCoordinate)
    bindings['P']=node(unreal.MaterialExpressionWorldPosition)
    center=node(unreal.MaterialExpressionObjectPositionWS)
    local=node(unreal.MaterialExpressionSubtract); link(bindings['P'],local,'A'); link(center,local,'B')
    bindings['Local']=stable('Local',local)
    if model_space:
        # Each placed mesh's own frame, also for instanced components (#2531).
        bindings['Model']=stable('Model',mesh_position(mat,bindings['P']))
        bounds=node(unreal.MaterialExpressionObjectLocalBounds)
        bindings['BoundsMin']=(bounds,'Min')
        bindings['BoundsMax']=(bounds,'Max')
    bindings['Extent']=node(unreal.MaterialExpressionObjectBounds)
    bindings['Camera']=node(unreal.MaterialExpressionCameraVectorWS)
    bindings['Vertex']=node(unreal.MaterialExpressionVertexColor)
    role=node(unreal.MaterialExpressionConstant); quiet(role,'r',kind); bindings['Kind']=role
    for family,maps in textures.items():
        for channel,tex in maps.items():
            # Notified: the expression derives its sampler type from the texture.
            obj=node(unreal.MaterialExpressionTextureObject); obj.set_editor_property('texture',tex)
            bindings[family.title()+channel.title()]=obj
    bindings['Vertex']=(bindings['Vertex'],'A')
    surface=surface_node(mat,code,bindings,SURFACE_OUTPUTS)
    for output,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),('Normal',unreal.MaterialProperty.MP_NORMAL),
                        ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),('AO',unreal.MaterialProperty.MP_AMBIENT_OCCLUSION),
                        ('Metallic',unreal.MaterialProperty.MP_METALLIC)):
        mel.connect_material_property(surface[output],'',prop)
    spec=node(unreal.MaterialExpressionConstant); quiet(spec,'r',.25)
    mel.connect_material_property(spec,'',unreal.MaterialProperty.MP_SPECULAR)
    if roof_weather:
        from authored_roof_weather import compose
        compose(mat)
    elif exterior_weather is not None:
        from authored_roof_weather import compose_exterior
        compose_exterior(mat, exterior_weather)


def preview(path,shader_path):
    restore()
    interiors=getattr(unreal,'_holtburg_interiors',None)
    if not interiors: raise RuntimeError('Apply the interior audition first')
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not w: raise RuntimeError('Start PIE first')
    o=unreal.GameplayStatics.get_world_origin_location(w)
    textures=import_maps(path)
    # Kind 7 is authored joinery with an explicit vertex-alpha iron mask.
    # Source timber (kind 6) must not interpret unrelated source vertex colours.
    materials={k:material(textures,shader_path,k) for k in (0,1,5,6,7)}
    state=dict(interiors=interiors,originals=[],materials=materials,textures=textures,tick=None,restore=restore)
    unreal._holtburg_tavern_patch=state
    overrides={}
    try:
        def scan():
            o=unreal.GameplayStatics.get_world_origin_location(w)
            state['originals']=[entry for entry in state['originals'] if valid(entry[0])]
            overrides.clear()
            overrides.update({(c.get_path_name(),slot):new for c,slot,old,new in state['originals']})
            candidates=list(interiors['originals'])
            # Doorway connectors can be absent from the older cell survey.
            # Admit their named surfaces by the same bounded component selection.
            for actor in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
                for c in actor.get_components_by_class(unreal.StaticMeshComponent):
                    if not c.static_mesh: continue
                    center,extent,_=unreal.SystemLibrary.get_component_bounds(c)
                    if any(abs(center.x+o.x-x)<3 and abs(center.y+o.y-y)<3 and abs(center.z+o.z-z)<3
                           for x,y,z in TAVERN_CENTRES):
                        candidates.extend((c,i,c.get_material(i)) for i in range(c.get_num_materials()))
            for c,slot,_ in candidates:
                if not valid(c): continue
                identity=(c.get_path_name(),slot)
                if identity in overrides: continue
                center,extent,_=unreal.SystemLibrary.get_component_bounds(c)
                if not any(abs(center.x+o.x-x)<3 and abs(center.y+o.y-y)<3 and abs(center.z+o.z-z)<3
                           for x,y,z in TAVERN_CENTRES): continue
                old=c.get_material(slot)
                kind=next((i for i,m in enumerate(interiors['materials']) if old==m),-1)
                if kind==-1:
                    names=c.get_material_slot_names()
                    kind={'surface_0x0800032A':0,'surface_0x080006E8':0,
                          'surface_0x08000371':1,'surface_0x080006E7':5,
                          'surface_0x080007E4':5,'surface_0x080007E3':6,
                          'surface_0x080008DE':6,'surface_0x080002D2':0,
                          'surface_0x08000753':0}.get(str(names[slot]) if slot<len(names) else '',-1)
                if kind==4 and str(c.get_material_slot_names()[slot]) in ('surface_0x080002D2','surface_0x08000753'):
                    kind=0
                if kind not in materials: continue
                new=materials[kind]
                overrides[identity]=new
                state['originals'].append((c,slot,old,new)); c.set_material(slot,new)
        scan()
        if not state['originals']: raise RuntimeError('Tavern patch is not loaded')
        interiors['patch_overrides']=overrides
        state['next_scan']=time.monotonic()+2
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_interiors',None) is not interiors:
                restore(); return
            if time.monotonic()>=state['next_scan']:
                scan(); state['next_scan']=time.monotonic()+2
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        # Later geometry auditions are discovered by the same bounded owner scan.
        import runpy
        runpy.run_path(str(Path(__file__).with_name('preview_holtburg_camera_collision.py')))['install']()
        print('TAVERN_PATCH',len(state['originals']),'slots, textures unsaved, lights unchanged')
    except Exception:
        restore(); raise


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(*sys.argv[1:])
