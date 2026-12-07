"""Unsaved cloud-foliage imports using Mattekar's current weather and spring rig.

Prepare outside PIE, then apply one native placement. Native collision and
unselected placements stay with art_preview_session; no catalog is changed.
"""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import Session,world
from biome_motion_material import biome_motion_mf_state,world_art_pins
from material_graph_edit import quiet
from preview_holtburg_tavern_patch import material

ROOT = '/Game/_LocalArtAuditions/CloudVegetation'
PREPARED = '_cloud_vegetation_prepared'
STATE = '_cloud_vegetation_preview'
WEATHER = '/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather'
SOURCE_HASHES = {
    '020003F7':'a3ec7dccbcbdcfa7aecfef0507fcab092c2566210be71ec6985b9f2bad487590',
    '02001292':'6c3599ad05b30776385712492c34e5d8f703fea3ad1f2b14682c127585f6224a',
    '020007A6':'cd88304adb622b5f06054e488b0626d8b70f602adc9f44bcdbe49dc66a80f43d',
}


def custom(candidate,description,code,bindings,kind=unreal.CustomMaterialOutputType.CMOT_FLOAT3):
    editing = unreal.MaterialEditingLibrary
    result = editing.create_material_expression(candidate,unreal.MaterialExpressionCustom)
    quiet(result,'description',description)
    quiet(result,'output_type',kind)
    pins = []
    for name,_,_ in bindings:
        pin = unreal.CustomInput()
        quiet(pin,'input_name',name)
        pins.append(pin)
    quiet(result,'inputs',pins)
    quiet(result,'code',code)
    for name,node,output in bindings:
        if not editing.connect_material_expressions(node,output,result,name):
            raise RuntimeError('Cannot bind '+description+': '+name)
    return result


def spring_turn_code(record):
    angle = record['max_angle_radians']
    force_scale = record.get('force_scale_cm',35.0)
    return ('float A=length(Force.xy); float2 D=Force.xy/max(A,0.0001); '
        'return float4(-D.y,D.x,0,'+str(angle)+'*tanh(A/'+str(force_scale)+')*saturate(Mask));')


def pigment_tint_code(record):
    tint = record.get('pigment_tint')
    if not tint:
        return ''
    def vector(values):
        return 'float3('+','.join(format(float(v),'.6f') for v in values)+')'
    # Runtime alpha is the authored lengthwise motion mask, not display alpha.
    # It anchors the root shade to each blade through placement and wind.
    return ('Colour *= lerp('+vector(tint['root_linear'])+','+vector(tint['body_linear'])+
        ',smoothstep('+','.join(format(float(v),'.6f') for v in tint['fade_mask_range'])+',Vertex));\n')


def motion_parameters(record):
    return dict(Archetype=1,CalmBreeze=0,Rooted=1,
        RootHeightCm=max(1,record['source_bounds_m'][1][2]*100),
        MaximumOffsetCm=30,ContactResponse=-1 if record.get('contact_mode')=='ground' else 1,
        **world_art_pins('CloudLeaf'))


def ground_contact_turn(candidate,record,position,pivot_world,color,instance_world):
    editing = unreal.MaterialEditingLibrary
    forces = []
    for contact in (0,-1):
        motion = editing.create_material_expression(candidate,unreal.MaterialExpressionMaterialFunctionCall)
        motion.set_material_function(unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion'))
        pins = motion_parameters(record)
        pins.update(ContactResponse=contact,RawPush=0,MaximumOffsetCm=0)
        for name,value in pins.items():
            constant = editing.create_material_expression(candidate,unreal.MaterialExpressionConstant)
            quiet(constant,'r',value)
            if not editing.connect_material_expressions(constant,'',motion,name):
                raise RuntimeError('Cannot bind low-foliage contact: '+name)
        if not editing.connect_material_expressions(pivot_world,'',motion,'WindSamplePosition'):
            raise RuntimeError('Cannot bind low-foliage contact pivot')
        forces.append(motion)
    endpoints = []
    for point in ((0,0,0),(0,0,100)):
        constant = editing.create_material_expression(candidate,unreal.MaterialExpressionConstant3Vector)
        quiet(constant,'constant',unreal.LinearColor(*point,0))
        endpoints.append(instance_world(constant))
    # Isolate the existing grass parting/press offset. Convert it to a rotation
    # about each authored leaf root, preserving leaf length and planted roots.
    return custom(candidate,'Ground-foliage body contact rotation',
        'float Scale=length(Up-Origin)/100.0; float3 R=Position-Pivot; '
        'float3 Goal=R+(Pressed-Wind)*Scale; float3 Axis=cross(R,Goal); '
        'float A=length(Axis); float Angle=A>0.00001?atan2(A,dot(R,Goal)):0.0; '
        'return float4(Axis/max(A,0.0001),min(Angle,'+
        str(record['body_contact_max_angle_radians'])+')*smoothstep(0.0,0.12,Mask));',
        [('Pressed',forces[0],'WorldPositionOffset'),('Wind',forces[1],'WorldPositionOffset'),
         ('Position',position,''),('Pivot',pivot_world,''),('Mask',color,'A'),
         ('Origin',endpoints[0],''),('Up',endpoints[1],'')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT4)


def finish(path,record,level):
    maps = {}
    for channel in ('base','rough','normal'):
        task = unreal.AssetImportTask()
        for key,value in dict(filename=str(path/('lod'+str(level)+'_'+channel+'.png')),
                destination_path=ROOT+'/'+record['setup_id']+'/Maps',
                destination_name='T_Lod'+str(level)+'_'+channel,automated=True,
                replace_existing=True,save=False,factory=unreal.TextureFactory()).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = unreal.load_asset(task.destination_path+'/'+task.destination_name)
        if not texture:
            raise RuntimeError('Cloud foliage texture import failed')
        texture.set_editor_property('srgb',channel=='base')
        texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT
            if channel=='base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        texture.set_editor_property('never_stream',False)
        maps[channel] = texture
    return build_surface(maps,record)


def build_surface(maps,record):
    grounded = record.get('contact_mode')=='ground'
    code = '''
float3 Colour=Texture2DSample(LeafBase,LeafBaseSampler,UV.xy).rgb;
float3 N=Texture2DSample(LeafNormal,LeafNormalSampler,UV.xy).rgb*2.0-1.0;
N.y=-N.y;
float3 X=BasisX-Origin, Y=BasisY-Origin, Z=BasisZ-Origin;
float3 Normal=normalize(N.x*X/max(dot(X,X),0.0001)+N.y*Y/max(dot(Y,Y),0.0001)+N.z*Z/max(dot(Z,Z),0.0001));
float S=sin(Turn.w), C=cos(Turn.w);
Normal=normalize(Normal*C+cross(Turn.xyz,Normal)*S+Turn.xyz*dot(Turn.xyz,Normal)*(1-C));
float Roughness=Texture2DSample(LeafRough,LeafRoughSampler,UV.xy).r;
float AO=1.0, Metallic=0.0;
'''
    if grounded:
        code = code.replace('float S=sin(Turn.w), C=cos(Turn.w);',
            'float Bs=sin(BodyTurn.w), Bc=cos(BodyTurn.w);\n'
            'Normal=normalize(Normal*Bc+cross(BodyTurn.xyz,Normal)*Bs+'
            'BodyTurn.xyz*dot(BodyTurn.xyz,Normal)*(1-Bc));\n'
            'float S=sin(Turn.w), C=cos(Turn.w);')
    code += pigment_tint_code(record)
    def extend(candidate):
        editing = unreal.MaterialEditingLibrary
        def node(kind):
            return editing.create_material_expression(candidate,kind)
        def link(source,destination,pin,output=''):
            if not editing.connect_material_expressions(source,output,destination,pin):
                raise RuntimeError('Cannot bind cloud foliage '+pin)
        def instance_world(value):
            transform = node(unreal.MaterialExpressionTransformPosition)
            quiet(transform,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
            quiet(transform,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
            link(value,transform,'')
            return transform
        uv1 = node(unreal.MaterialExpressionTextureCoordinate)
        quiet(uv1,'coordinate_index',1)
        uv2 = node(unreal.MaterialExpressionTextureCoordinate)
        quiet(uv2,'coordinate_index',2)
        pivot = custom(candidate,'Authored leaf root in centimetres',
            'return float3(XY.xy,ZA.x)*100.0;',[('XY',uv1,''),('ZA',uv2,'')])
        pivot_world = instance_world(pivot)
        motion = node(unreal.MaterialExpressionMaterialFunctionCall)
        motion.set_material_function(unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion'))
        pins = motion_parameters(record)
        for name,value in pins.items():
            constant = node(unreal.MaterialExpressionConstant)
            quiet(constant,'r',value)
            link(constant,motion,name)
        link(pivot_world,motion,'WindSamplePosition')
        color = node(unreal.MaterialExpressionVertexColor)
        turn = custom(candidate,'Leaf spring axis and bounded angle',
            spring_turn_code(record),
            [('Force',motion,'WorldPositionOffset'),('Mask',color,'A')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        position = node(unreal.MaterialExpressionWorldPosition)
        offset_code = 'float3 R=Position-Pivot; '
        offset_bindings = [('Turn',turn,''),('Position',position,''),('Pivot',pivot_world,'')]
        if grounded:
            body_turn = ground_contact_turn(candidate,record,position,pivot_world,color,instance_world)
            offset_code += ('float Bs=sin(BodyTurn.w), Bc=cos(BodyTurn.w); '
                'float3 Bent=R*Bc+cross(BodyTurn.xyz,R)*Bs+BodyTurn.xyz*dot(BodyTurn.xyz,R)*(1-Bc); '
                'float S=sin(Turn.w), C=cos(Turn.w); '
                'return Bent*C+cross(Turn.xyz,Bent)*S+Turn.xyz*dot(Turn.xyz,Bent)*(1-C)-R;')
            offset_bindings.append(('BodyTurn',body_turn,''))
        else:
            offset_code += ('float S=sin(Turn.w), C=cos(Turn.w); '
                'return R*(C-1)+cross(Turn.xyz,R)*S+Turn.xyz*dot(Turn.xyz,R)*(1-C);')
        offset = custom(candidate,'Rooted leaf rotation',offset_code,offset_bindings)
        editing.connect_material_property(offset,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        interpolator = node(unreal.MaterialExpressionVertexInterpolator)
        link(turn,interpolator,'')
        surface = next(n for n in editing.get_material_expressions(candidate)
            if isinstance(n,unreal.MaterialExpressionCustom) and 'LeafBaseSampler' in n.get_editor_property('code'))
        surface_pins = list(surface.get_editor_property('inputs'))
        bindings = [('Turn',interpolator)]
        if grounded:
            body_interpolator = node(unreal.MaterialExpressionVertexInterpolator)
            link(body_turn,body_interpolator,'')
            bindings.append(('BodyTurn',body_interpolator))
        for name,point in (('Origin',(0,0,0)),('BasisX',(100,0,0)),('BasisY',(0,100,0)),('BasisZ',(0,0,100))):
            constant = node(unreal.MaterialExpressionConstant3Vector)
            quiet(constant,'constant',unreal.LinearColor(*point,0))
            bindings.append((name,instance_world(constant)))
        for name,_ in bindings:
            pin = unreal.CustomInput()
            quiet(pin,'input_name',name)
            surface_pins.append(pin)
        quiet(surface,'inputs',surface_pins)
        for name,value in bindings:
            link(value,surface,name)
        quiet(candidate,'shading_model',unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(candidate,'dithered_lod_transition',True)
        base = editing.get_material_property_input_node(candidate,unreal.MaterialProperty.MP_BASE_COLOR)
        editing.connect_material_property(base,'',unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(candidate,True):
            raise RuntimeError('Cannot compose current foliage weather')
        # These sources already have closed tissue. Drawing both faces exposes
        # the reduced back skin through the front and produces grey triangles.
        quiet(candidate,'two_sided',False)
    candidate = material({'leaf':maps},None,0,shader_code=code,extend=extend)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:
        raise RuntimeError('Cloud leaf shader: '+'; '.join(errors))
    return candidate


def prepare(directory):
    if world():
        raise RuntimeError('Stop PIE before importing cloud foliage')
    path = Path(directory).resolve()
    record = json.loads((path/'payload.json').read_bytes())
    setup = record['setup_id']
    if record['source_sha256']!=SOURCE_HASHES.get(setup):
        raise ValueError('Wrong approved cloud foliage source/version')
    if biome_motion_mf_state(WEATHER)!='current':
        raise RuntimeError('Resolve the saved biome motion function state before import')
    for name,digest in record['files'].items():
        item = (path/name).resolve()
        if not item.is_relative_to(path) or hashlib.sha256(item.read_bytes()).hexdigest()!=digest:
            raise ValueError('Cloud foliage payload integrity failed: '+name)
    assets_pipe = '/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf_pipe = '/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline = unreal.load_object(None,assets_pipe)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs',False)
    properties = pipeline.get_editor_property('common_meshes_properties')
    properties.set_editor_property('use_full_precision_u_vs',True)
    properties.set_editor_property('use_high_precision_tangent_basis',False)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    meshes,surfaces = [],[]
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    for level in range(4):
        destination = ROOT+'/'+setup+'/Lod'+str(level)
        params = unreal.ImportAssetParameters()
        params.set_editor_property('is_automated',True)
        params.set_editor_property('replace_existing',True)
        params.set_editor_property('override_pipelines',[unreal.SoftObjectPath(assets_pipe),unreal.SoftObjectPath(gltf_pipe)])
        if not manager.import_asset(destination,unreal.InterchangeManager.create_source_data(str(path/('lod'+str(level)+'.glb'))),params):
            raise RuntimeError('Cloud GLB import failed')
        manager.wait_until_all_tasks_done(False)
        candidates = [unreal.load_asset(a) for a in unreal.EditorAssetLibrary.list_assets(destination,recursive=True)]
        candidates = [a for a in candidates if isinstance(a,unreal.StaticMesh)]
        if len(candidates)!=1:
            raise RuntimeError('Expected one imported cloud leaf mesh per level')
        mesh = candidates[0]
        # Clear Interchange's fast-build path before installing the authored levels,
        # as the existing temperate tree importer does. Final rendering is non-Nanite.
        settings = mesh.get_editor_property('nanite_settings')
        settings.enabled = True
        mesh.set_editor_property('nanite_settings',settings)
        settings.enabled = False
        mesh.set_editor_property('nanite_settings',settings)
        editor.remove_collisions(mesh)
        meshes.append(mesh)
        surfaces.append(finish(path,record,level))
    mesh = meshes[0]
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=m,material_slot_name='LeafLOD'+str(i)) for i,m in enumerate(surfaces)])
    for level in range(1,4):
        if editor.set_lod_from_static_mesh(mesh,level,meshes[level],0,True)!=level:
            raise RuntimeError('Cannot install cloud leaf LOD '+str(level))
    for level in range(4):
        editor.set_lod_material_slot(mesh,level,level,0)
        build = editor.get_lod_build_settings(mesh,level)
        if not build.use_full_precision_u_vs or build.generate_lightmap_u_vs:
            raise RuntimeError('Cloud leaf pivot UV precision changed')
        if editor.get_num_uv_channels(mesh,level)!=3 or mesh.get_num_triangles(level)!=record['triangles'][level]:
            raise RuntimeError('Cloud leaf import lost topology or semantic UV channels')
    if not editor.set_lod_screen_sizes(mesh,record['screen_sizes']):
        raise RuntimeError('Cloud leaf LOD screen sizes failed')
    # Copying an imported level also appends its default material. Keep exactly
    # the four authored finishes after every section has its final slot.
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=m,
        material_slot_name='LeafLOD'+str(i)) for i,m in enumerate(surfaces)])
    if [editor.get_lod_material_slot(mesh,i,0) for i in range(4)]!=list(range(4)):
        raise RuntimeError('Cloud leaf LOD material mapping changed')
    bound = record['maximum_local_displacement_cm']
    mesh.set_editor_property('positive_bounds_extension',unreal.Vector(bound,bound,bound))
    mesh.set_editor_property('negative_bounds_extension',unreal.Vector(bound,bound,bound))
    validation = validate_import(mesh,record)
    prepared = getattr(unreal,PREPARED,{})
    prepared[setup] = dict(mesh=mesh,surfaces=surfaces,record=record,payload=str(path),validation=validation)
    setattr(unreal,PREPARED,prepared)
    print('CLOUD_FOLIAGE_PREPARED',setup,record['triangles'],'motion_bound_cm',bound)


def validate_import(mesh,record):
    expected_roots = [item['root_m'] for item in record['reports'] if item['lod']==0]
    expected_roots = [(p[0],-p[1],p[2]) for p in expected_roots]
    lo,hi = record['source_bounds_m']
    expected_bounds = [[lo[0]*100,-hi[1]*100,lo[2]*100],
                       [hi[0]*100,-lo[1]*100,hi[2]*100]]
    levels = []
    for level in range(4):
        description = mesh.get_static_mesh_description(level)
        if not description:
            raise RuntimeError('Cloud foliage lost its source description')
        roots = set()
        for index in range(description.get_vertex_instance_count()):
            identity = unreal.VertexInstanceID(index)
            xy = description.get_vertex_instance_uv(identity,1)
            za = description.get_vertex_instance_uv(identity,2)
            if not -.50001<=za.y<=.50001:
                raise RuntimeError('Cloud foliage rest angle conversion failed')
            roots.add((round(xy.x,6),round(xy.y,6),round(za.x,6)))
        if any(not any(all(abs(a-b)<.00001 for a,b in zip(root,wanted))
                for wanted in expected_roots) for root in roots):
            raise RuntimeError('Cloud foliage pivot frame changed during import')
        if any(not any(all(abs(a-b)<.00001 for a,b in zip(root,wanted))
                for root in roots) for wanted in expected_roots):
            raise RuntimeError('Cloud foliage reduction erased a leaf root')
        points = [description.get_vertex_position(unreal.VertexID(i))
                  for i in range(description.get_vertex_count())]
        actual = [[min(getattr(p,axis) for p in points) for axis in ('x','y','z')],
                  [max(getattr(p,axis) for p in points) for axis in ('x','y','z')]]
        error = max(abs(a-b) for row,wanted in zip(actual,expected_bounds) for a,b in zip(row,wanted))
        if error>.002:
            raise RuntimeError('Cloud foliage native envelope changed by more than 0.02 mm')
        levels.append(dict(lod=level,distinct_roots=len(roots),bounds_delta_cm=error))
    return levels


def restore():
    session = getattr(unreal,STATE,None)
    if session:
        session.restore()
    setattr(unreal,STATE,None)


def apply(setup,at):
    restore()
    prepared = getattr(unreal,PREPARED,{})[setup]
    session = Session(dict(source_id='0x'+setup,at=list(at),mesh=prepared['mesh'],lod=-1))
    setattr(unreal,STATE,session)
    session.resume()
    print('CLOUD_FOLIAGE_APPLIED',session.status())


def status():
    session = getattr(unreal,STATE,None)
    return session.status() if session else dict(state='restored')
