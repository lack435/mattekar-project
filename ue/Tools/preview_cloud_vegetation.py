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
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art import cloud_scenery_catalog as catalog
from art_preview_session import Session,world
from biome_motion_material import REST_SLOTS,biome_motion_mf_state,world_art_pins
from material_graph_edit import quiet
from preview_holtburg_tavern_patch import material

ROOT = '/Game/_LocalArtAuditions/CloudVegetation'
PREPARED = '_cloud_vegetation_prepared'
STATE = '_cloud_vegetation_preview'
BODY_BEND = 'Stem lean from passing bodies'
WEATHER = '/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather'
FOLIAGE = ('020003F7','02001292','020007A6',*catalog.MOSS_BLOOMS,*catalog.SPOTTED_FANS,
           *catalog.MARSH_RUSHES,*catalog.MARSH_PARASOLS,*catalog.MARSH_SNAGS,*catalog.FLOWER_STALKS,
           *catalog.GARDEN,catalog.SILVER)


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
    # A strand hangs below its pivot, so the turn that leans a stem downwind would swing it upwind.
    axis = 'D.y,-D.x' if record.get('hanging') or record.get('bend_profile')=='fronds' else '-D.y,D.x'
    # Amplify excursions around the average wind push, keeping the same
    # angular ceiling. Taper the subtracted lean with the force so the
    # distance fade and reduced motion still come to rest at zero.
    push = 'float2 P=Force.xy; '
    if record.get('bend_profile')=='fronds':
        push = ('float Gale=smoothstep(.2,1,length(Wind.xy)); '
                'float2 P=Force.xy+1.18*Gale*(Force.xy-21.0*Wind.xy*saturate(length(Force.xy)/13.0)); ')
    elif 'spring_hz' in record and record.get('contact_mode')=='stem':
        push = ('float Speed=length(Wind.xy); '
                'float Mid=smoothstep(.15,.50,Speed)*(1-smoothstep(.50,.9,Speed)); '
                'float2 P=Force.xy+.40*Mid*(Force.xy-16.0*Wind.xy*saturate(length(Force.xy)/5.0)); ')
    return (push+'float A=length(P); float2 D=P/max(A,0.0001); '
        'return float4('+axis+',0,'+str(angle)+'*tanh(A/'+str(force_scale)+')*saturate(Mask));')


def rooted_turn_code(record):
    code = 'float3 R=Position-Pivot; float S=sin(Turn.w), C=cos(Turn.w); '
    if record.get('contact_mode')!='stem':
        return code+'return R*(C-1)+cross(Turn.xyz,R)*S+Turn.xyz*dot(Turn.xyz,R)*(1-C);'
    # The mask turns a stem's top further than its middle, which draws a hard lean out longer. Pull it
    # back to its own length; within the wind's own limit nothing changes.
    return code+('float Keep=1.0/(1.0+0.5*max(Turn.w*Turn.w-'+format(record['max_angle_radians']**2,'.4f')+',0.0)); '
        'return Keep*(R*C+cross(Turn.xyz,R)*S+Turn.xyz*dot(Turn.xyz,R)*(1-C))-R;')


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
    # The motion mask already shapes a stem's or strand's bend. Weighting its push by height above
    # ground too counted a rush's height twice and stilled the low ends of a hanging strand. Like the
    # wetland trees, these plants take the whole push. Bodies bend them in body_bend_turn: read per
    # vertex here, a body's push would kink a stem taller than it.
    whole = record.get('whole_push',False)
    pins = world_art_pins('CloudLeaf')
    if 'spring_hz' in record:
        pins['SpringHz'] = record['spring_hz']
    return dict(Archetype=1,CalmBreeze=0,Rooted=1,
        RootHeightCm=1 if whole else max(1,record['source_bounds_m'][1][2]*100),
        MaximumOffsetCm=30,ContactResponse=-1 if whole or record.get('contact_mode')=='ground' else 1,
        **pins)


def plant_response(candidate,record,node,position,pivot,color):
    """Keep the spring shared. Local masks protect the parts attached to wood or soil."""
    def parameter(name):
        value = node(unreal.MaterialExpressionCollectionParameter)
        value.set_editor_property('collection',unreal.load_asset(WEATHER))
        value.set_editor_property('parameter_name',name)
        return value

    # The garden atlas packs four strips. The last carries the soil under grain
    # and sunflowers, or the terminal twigs of the bare tree (V runs tip to base).
    profile = record.get('bend_profile')
    masks = {
        'stalk':'UV.x < .75 ? Load : 0',
        'twigs':'UV.x > .75 ? smoothstep(.06,1,1-UV.y) : 0',
        'fronds':'UV.x > .25 ? smoothstep(95,560,length(R.xy)) : 0',
        'crown':'Load*smoothstep(.20,.82,Load)',
        # Limit low leaves by clearance. Rosettes have one shared pivot, so never press them.
        'rosette':'min(Load,1.9*max(0,R.z)/max(1,length(R)))',
    }
    weight = masks.get(profile,'Load')
    mask = custom(candidate,'Flexible part of the plant',
        'float3 R=Position-Pivot; return (1-saturate(Reduced))*('+weight+');',
        [('Load',color,'A'),('UV',node(unreal.MaterialExpressionTextureCoordinate),''),
         ('Position',position,''),('Pivot',pivot,''),('Reduced',parameter('BiomeReducedMotion'),'')],
        unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    # Sample a little farther down the travelling front near the tips. At 12 m/s
    # the extra metre delays their response by 83 ms. Across a crown each branch
    # samples its own part of the same gust. Contact still uses the true root.
    wind = parameter('BiomeWind')
    sample = custom(candidate,'Travelling gust at the plant',
        'float2 R=Position.xy-Pivot.xy; return Pivot+float3(.32*R+Wind.xy*100*Flex,0);',
        [('Position',position,''),('Pivot',pivot,''),('Wind',wind,''),('Flex',mask,'')])
    return sample,(mask,''),wind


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


def body_bend_turn(candidate,record,wind_turn,position,pivot_world,mask):
    """Lean a whole stem or hanging strand from the bodies walking through it.

    Reads the footprints that part the grass (MF_AcBiomeMotion's character presses) once at the
    plant's root, as the flowering bushes do, so no stem kinks where a body's reach ends. The result
    replaces the wind's turn: a held plant feels less wind, so the two never add past either limit.
    """
    editing = unreal.MaterialEditingLibrary
    collection = unreal.load_asset(WEATHER)

    def parameter(name):
        node = editing.create_material_expression(candidate,unreal.MaterialExpressionCollectionParameter)
        # Set with notification: the node resolves the parameter's id from these.
        node.set_editor_property('collection',collection)
        node.set_editor_property('parameter_name',name)
        return node

    limit = str(float(record['body_contact_max_angle_radians']))
    if record['contact_mode']=='strand':
        # The mask grows along a strand as t^1.42, which gives the strand's length at every vertex.
        # Only a strand that hangs below a body's shoulders is touched; its end swings about a body's
        # half width, whatever its length.
        reach,axis = 40,'Lean.y,-Lean.x'
        shape = ('float Strand=length(Position-Pivot)/max(pow(saturate(Mask),0.704),0.05);\n'
                 'float Angle=min('+limit+',45.0/max(Strand,1.0))*saturate(Mask);\n')
        gate = '(1.0-smoothstep(145.0,185.0,Pivot.z-Strand-(C).z))*step((C).z,Pivot.z)'
    else:
        # A clump about 60 cm across its root leans as one.
        reach,axis = 60,'-Lean.y,Lean.x'
        shape = 'float Angle='+limit+'*saturate(Mask);\n'
        gate = '(1.0-smoothstep(100.0,160.0,abs(Pivot.z-(C).z)))'
    code = 'const float Reach='+str(float(reach))+';\n'+'''
float2 FromBounds=Pivot.xy-Bounds.xy;
[branch] if (Bounds.w<=0.0 || dot(FromBounds,FromBounds)>(Bounds.z+Reach)*(Bounds.z+Reach)) return Wind;
'''+shape+'''
float2 Lean=float2(0.0,0.0); float Most=0.0;
#define BODY_BEND(C,E) [branch] if ((E).z>0.0 && (E).w>0.0) { \\
    float2 Rel=Pivot.xy-(C).xy; float Near=(E).x+(E).y+Reach; \\
    [branch] if (dot(Rel,Rel)<Near*Near) { \\
        float Cs=cos((C).w), Sn=sin((C).w); \\
        float2 Box=float2(dot(Rel,float2(Cs,Sn)),dot(Rel,float2(-Sn,Cs))); \\
        float2 Half=max((E).xy,1.0); float Gap=length(Box-clamp(Box,-Half,Half)); \\
        float Along=(clamp(Box.x,-Half.x,Half.x)+Half.x)/(2.0*Half.x); \\
        float Held=(1.0-smoothstep(0.0,Reach,Gap))*saturate((E).z)*lerp(saturate((E).w-1.0),1.0,Along)*GATE; \\
        float2 Away=normalize(float2(0.5,clamp(Box.y/Half.y,-1.5,1.5))); \\
        Lean+=Held*(Away.x*float2(Cs,Sn)+Away.y*float2(-Sn,Cs)); Most=max(Most,Held); } }
'''.replace('GATE',gate)
    code += '\n'.join(f'BODY_BEND(Rest{i},Extent{i})' for i in range(REST_SLOTS))
    code += '''
#undef BODY_BEND
[branch] if (Most<=0.0) return Wind;
Lean*=Most/max(length(Lean),Most);
float3 Total=Wind.xyz*Wind.w*(1.0-length(Lean))+float3('''+axis+''',0.0)*Angle;
float Size=length(Total);
return float4(Total/max(Size,0.0001),Size);'''
    bindings = [('Wind',wind_turn,''),('Position',position,''),('Pivot',pivot_world,''),('Mask',*mask),
                ('Bounds',parameter('BiomeRestBounds'),'')]
    for index in range(REST_SLOTS):
        bindings.extend([(f'Rest{index}',parameter(f'BiomeRest{index}'),''),
                         (f'Extent{index}',parameter(f'BiomeRestExtent{index}'),'')])
    return custom(candidate,BODY_BEND,code,bindings,unreal.CustomMaterialOutputType.CMOT_FLOAT4)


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


def growth_seed(candidate,node,link,instance_world):
    """Anchor colour variation at the instance root, before any wind or LOD motion."""
    import precision_field
    origin = precision_field.add_world_origin_cm(
        lambda cls,x,y: node(cls),'/Game/Mattekar/RuntimeContent/MPC_AcWorld',0,0)
    absolute = node(unreal.MaterialExpressionAdd)
    zero = node(unreal.MaterialExpressionConstant3Vector)
    quiet(zero,'constant',unreal.LinearColor(0,0,0,0))
    link(instance_world(zero),absolute,'A')
    link(origin,absolute,'B')
    seed = custom(candidate,'Tidal placement pigment', '''
float3 Wrapped = WSFracDemote(WSMultiplyByPow2(LWCAnchor,1.0/262144.0));
return AcHash33(floor(Wrapped*16384.0));
''',[('Anchor',absolute,'')])
    quiet(seed,'include_file_paths',[precision_field.INCLUDE])
    interpolator = node(unreal.MaterialExpressionVertexInterpolator)
    link(seed,interpolator,'')
    return interpolator


# Only drift the periodic skin. The lining occupies its own fixed atlas strip.
# Derivatives before the wrap prevent a pale mip seam through the crest.
FIN_SKIN = '''
float2 Skin = UV.xy;
float Face = 1.0-step(.808,Skin.x);
float U = saturate((Skin.x-.008)/.79);
float T = saturate((.992-Skin.y)/.984);
float3 Vary = 2.0*Placement-1.0;
float Warp = U + .22*U*(1.0-U)*(1.0-2.0*U)*Vary.y + Placement.x;
float Bleach = saturate((T-.33)*1.49254);
Skin.y -= Face*.31*Vary.z*Bleach*(1.0-Bleach);
Skin.x = lerp(Skin.x,.008+.79*Warp,Face);
float2 Dx = ddx(Skin), Dy = ddy(Skin);
Skin.x -= Face*.79*floor(Warp);
float3 Colour=Texture2DSampleGrad(LeafBase,LeafBaseSampler,Skin,Dx,Dy).rgb;
float3 N=Texture2DSampleGrad(LeafNormal,LeafNormalSampler,Skin,Dx,Dy).rgb*2.0-1.0;
float Rim = (1.0-Face)*saturate(1.15-8.0*min(Skin.y,1.0-Skin.y));
Colour *= 1.0 + Rim*(.5*Vary.y-.21);
Colour *= 1.0 + Face*Bleach*Vary.x*float3(.45,.17,.38);
'''


def build_surface(maps,record,*,reef_code=None):
    grounded = record.get('contact_mode')=='ground'
    snag = record['setup_id'] in catalog.MARSH_SNAGS
    # Ice keeps its cyan pigment under frost. Wall vines freshen and age
    # with the standing herbs and remain rooted along their walls in winter.
    standing = (snag or record['setup_id'] in catalog.SPOTTED_FANS or record['setup_id']=='02000E8F'
                or record['setup_id'] in catalog.GARDEN)
    vine = record['setup_id'] in ('020003F9','0100113C')
    marsh = record['setup_id'] in catalog.MARSH_RUSHES or record['setup_id'] in catalog.MARSH_PARASOLS
    tangent_space = standing or marsh or vine
    fin = record['setup_id']=='020017E8'
    code = FIN_SKIN if fin else '''
float3 Colour=Texture2DSample(LeafBase,LeafBaseSampler,UV.xy).rgb;
float3 N=Texture2DSample(LeafNormal,LeafNormalSampler,UV.xy).rgb*2.0-1.0;
'''
    if reef_code is not None:
        code = reef_code
    elif tangent_space:
        # Local relief follows the sweep of each blade.
        code += 'float3 Normal=normalize(TransformTangentVectorToWorld(Parameters.TangentToWorld,N));\n'
    else:
        code += '''
N.y=-N.y;
float3 X=BasisX-Origin, Y=BasisY-Origin, Z=BasisZ-Origin;
float3 Normal=normalize(N.x*X/max(dot(X,X),0.0001)+N.y*Y/max(dot(Y,Y),0.0001)+N.z*Z/max(dot(Z,Z),0.0001));
'''
    code += '''
float S=sin(Turn.w), C=cos(Turn.w);
Normal=normalize(Normal*C+cross(Turn.xyz,Normal)*S+Turn.xyz*dot(Turn.xyz,Normal)*(1-C));
float AO=1.0, Metallic=0.0;
'''
    if reef_code is None:
        code += ('float Roughness=Texture2DSampleGrad(LeafRough,LeafRoughSampler,Skin,Dx,Dy).r;\n' if fin
                 else 'float Roughness=Texture2DSample(LeafRough,LeafRoughSampler,UV.xy).r;\n')
    else:
        code += 'AO = ReefOcclusion;\n'
    if grounded:
        code = code.replace('float S=sin(Turn.w), C=cos(Turn.w);',
            'float Bs=sin(BodyTurn.w), Bc=cos(BodyTurn.w);\n'
            'Normal=normalize(Normal*Bc+cross(BodyTurn.xyz,Normal)*Bs+'
            'BodyTurn.xyz*dot(BodyTurn.xyz,Normal)*(1-Bc));\n'
            'float S=sin(Turn.w), C=cos(Turn.w);')
    if reef_code is None:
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
        if record.get('bend_profile')=='fronds':
            # The hanging blades spring from the neck of the palm.
            pivot = custom(candidate,'Palm neck','return Root+float3(0,0,670);',[('Root',pivot,'')])
        pivot_world = instance_world(pivot)
        motion = node(unreal.MaterialExpressionMaterialFunctionCall)
        motion.set_material_function(unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion'))
        pins = motion_parameters(record)
        for name,value in pins.items():
            constant = node(unreal.MaterialExpressionConstant)
            quiet(constant,'r',value)
            link(constant,motion,name)
        color = node(unreal.MaterialExpressionVertexColor)
        position = node(unreal.MaterialExpressionWorldPosition)
        sample,mask = pivot_world,(color,'A')
        wind_pins = []
        if 'spring_hz' in record:
            sample,mask,wind = plant_response(candidate,record,node,position,pivot_world,color)
            if record.get('bend_profile')=='fronds' or record.get('contact_mode')=='stem':
                wind_pins.append(('Wind',wind,''))
        link(sample,motion,'WindSamplePosition')
        turn = custom(candidate,'Leaf spring axis and bounded angle',
            spring_turn_code(record),
            [('Force',motion,'WorldPositionOffset'),('Mask',*mask)]+wind_pins,
            unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        if record.get('contact_mode') in ('stem','strand'):
            turn = body_bend_turn(candidate,record,turn,position,pivot_world,mask)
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
            offset_code = rooted_turn_code(record)
        offset = custom(candidate,'Rooted leaf rotation',offset_code,offset_bindings)
        if reef_code is not None and record['setup_id'] in ('020014AA','020014AE'):
            # Bury just the heel. Keep the rest of the pivot and bend unchanged.
            offset = custom(candidate,'Settle reef foot into grade',
                'return Motion-float3(0,0,2.5*(1-smoothstep(0,6,Position.z-Pivot.z)));',
                [('Motion',offset,''),('Position',position,''),('Pivot',pivot_world,'')])
        editing.connect_material_property(offset,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        interpolator = node(unreal.MaterialExpressionVertexInterpolator)
        link(turn,interpolator,'')
        surface = next(n for n in editing.get_material_expressions(candidate)
            if isinstance(n,unreal.MaterialExpressionCustom) and 'LeafBaseSampler' in n.get_editor_property('code'))
        surface_pins = list(surface.get_editor_property('inputs'))
        bindings = [('Turn',interpolator)]
        if reef_code is not None:
            # Physical metres before wind. All trial plants have one pivot at grade.
            relative = custom(candidate,'Reef growth coordinates',
                'return float4((Position-Pivot)*0.01,Pivot.z*0.01);',
                [('Position',position,''),('Pivot',pivot_world,'')],
                unreal.CustomMaterialOutputType.CMOT_FLOAT4)
            growth = node(unreal.MaterialExpressionVertexInterpolator)
            link(relative,growth,'')
            bindings.append(('ReefMetres',growth))
            # The trial stone needs the same local winter input as the fans.
            # Keep the frost mask in the surface node, where the lips are known.
            import seasonal_vegetation_material as seasonal
            winter,cover = seasonal.season_inputs(candidate,2500,1900)
            affinity = seasonal._wetland_static_affinity(candidate,editing)
            bindings.extend([('ReefWinter',winter),('ReefCover',cover),('ReefAffinity',affinity)])
            if 'ReefPigment' in reef_code:
                pigment = node(unreal.MaterialExpressionScalarParameter)
                quiet(pigment,'parameter_name','ReefPigment')
                quiet(pigment,'use_custom_primitive_data',True)
                quiet(pigment,'primitive_data_index',10)  # AcPrimitiveDataSlots::ReefPigment
                bindings.append(('ReefPigment',pigment))
            if 'ReefBearing' in reef_code:
                point = node(unreal.MaterialExpressionConstant3Vector)
                quiet(point,'constant',unreal.LinearColor(100,0,0,0))
                bearing = custom(candidate,'Reef placement bearing',
                    'return (Tip.xy-Base.xy)*0.01;',
                    [('Tip',instance_world(point),''),('Base',pivot_world,'')],
                    unreal.CustomMaterialOutputType.CMOT_FLOAT2)
                heading = node(unreal.MaterialExpressionVertexInterpolator)
                link(bearing,heading,'')
                bindings.append(('ReefBearing',heading))
        if fin:
            bindings.append(('Placement',growth_seed(candidate,node,link,instance_world)))
        if grounded:
            body_interpolator = node(unreal.MaterialExpressionVertexInterpolator)
            link(body_turn,body_interpolator,'')
            bindings.append(('BodyTurn',body_interpolator))
        basis = (('Origin',(0,0,0)),('BasisX',(100,0,0)),('BasisY',(0,100,0)),('BasisZ',(0,0,100)))
        for name,point in (() if tangent_space else basis):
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
        if snag:
            # Roughness G splits the closed moss bundles into individual cords.
            # Bark fills that channel so the standing wood stays opaque.
            candidate.set_editor_property('blend_mode',unreal.BlendMode.BLEND_MASKED)
            candidate.set_editor_property('opacity_mask_clip_value',.38)
            coverage = node(unreal.MaterialExpressionTextureSample)
            coverage.set_editor_property('texture',maps['rough'])
            coverage.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            if not editing.connect_material_property(coverage,'G',unreal.MaterialProperty.MP_OPACITY_MASK):
                raise RuntimeError('Cannot bind marsh strand coverage')
        elif reef_code is None:
            quiet(candidate,'shading_model',unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(candidate,'dithered_lod_transition',True)
        base = editing.get_material_property_input_node(candidate,unreal.MaterialProperty.MP_BASE_COLOR)
        if reef_code is None and (tangent_space or record.get('seasonal_response')=='moss_bloom' or record['setup_id']==catalog.SILVER):
            import seasonal_vegetation_material
            tint = (seasonal_vegetation_material.yellow_wall_vine if vine else
                    seasonal_vegetation_material.standing_frost if standing else
                    seasonal_vegetation_material.marsh_rush if marsh else seasonal_vegetation_material.moss_bloom)
            base = tint(candidate,base)
            if not editing.connect_material_property(base,'',unreal.MaterialProperty.MP_BASE_COLOR):
                raise RuntimeError('Cannot bind foliage seasons')
        if not snag and reef_code is None:
            editing.connect_material_property(base,'',unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(candidate,True):
            raise RuntimeError('Cannot compose current foliage weather')
        if record['setup_id'] in ('020007A5','020007A6'):
            import winter_ground_flowers
            winter_ground_flowers.apply(candidate, authored=True)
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
    if setup not in FOLIAGE or record['source_sha256']!=catalog.SOURCE_HASHES[setup]:
        raise ValueError('Wrong approved cloud foliage source/version')
    if setup in catalog.MOSS_BLOOMS:
        record['seasonal_response'] = 'moss_bloom'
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
        if level<catalog.atlas_count(setup):
            surfaces.append(finish(path,record,level))
    mesh = meshes[0]
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=m,material_slot_name='LeafLOD'+str(i)) for i,m in enumerate(surfaces)])
    for level in range(1,4):
        if editor.set_lod_from_static_mesh(mesh,level,meshes[level],0,True)!=level:
            raise RuntimeError('Cannot install cloud leaf LOD '+str(level))
    slots = [0]*4 if len(surfaces)==1 else list(range(4))
    for level,slot in enumerate(slots):
        editor.set_lod_material_slot(mesh,slot,level,0)
        build = editor.get_lod_build_settings(mesh,level)
        if not build.use_full_precision_u_vs or build.generate_lightmap_u_vs:
            raise RuntimeError('Cloud leaf pivot UV precision changed')
        if editor.get_num_uv_channels(mesh,level)!=3 or mesh.get_num_triangles(level)!=record['triangles'][level]:
            raise RuntimeError('Cloud leaf import lost topology or semantic UV channels')
    if not editor.set_lod_screen_sizes(mesh,record['screen_sizes']):
        raise RuntimeError('Cloud leaf LOD screen sizes failed')
    # Copying an imported level also appends its default material. Keep exactly
    # the authored finishes after every section has its final slot.
    mesh.set_editor_property('static_materials',[unreal.StaticMaterial(material_interface=m,
        material_slot_name='LeafLOD'+str(i)) for i,m in enumerate(surfaces)])
    if [editor.get_lod_material_slot(mesh,i,0) for i in range(4)]!=slots:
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
    lo,hi = record['source_bounds_m']
    expected_bounds = [[lo[0]*100,-hi[1]*100,lo[2]*100],
                       [hi[0]*100,-lo[1]*100,hi[2]*100]]
    levels = []
    for level in range(4):
        # A level can have its own fit to the native bounds, including its pivots.
        expected_roots = [item['root_m'] for item in record['reports'] if item['lod']==level]
        expected_roots = [(p[0],-p[1],p[2]) for p in expected_roots]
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
