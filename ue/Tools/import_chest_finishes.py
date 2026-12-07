"""Authored weathered chest finishes. Run build() in the editor to import the family."""
from pathlib import Path
import unreal as u

import authored_roof_weather as weather
from preview_bottle_grapes import custom
from preview_oak_furniture import material as oak_base
from import_cottage_props import promote, require, save
from import_forged_chest import ROOT, import_piece, iron_texture

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Props'
mel = u.MaterialEditingLibrary
prop = u.MaterialProperty
props = prop


def load(name):
    return require(ROOT + name)


def texture(name):
    return load('T_chest_' + name)

def finish(shadow, rubbed, metal, rough):
    m = u.new_object(u.Material)
    def sample(name, uv_index, linear):
        tex=mel.create_material_expression(m,u.MaterialExpressionTextureSample)
        tex.texture=load(name)
        tex.sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR if linear else u.MaterialSamplerType.SAMPLERTYPE_COLOR
        uv=mel.create_material_expression(m,u.MaterialExpressionTextureCoordinate)
        uv.coordinate_index=uv_index
        mel.connect_material_expressions(uv,'',tex,'UVs')
        return tex
    hammer=sample('T_forged_chest_hammer',0,True)
    paint=sample('T_forged_chest_patina',1,False)
    v=mel.create_material_expression(m,u.MaterialExpressionVertexColor)
    nodes={'Hammer':hammer,'Paint':paint,'Edge':v}
    mix=custom(mel,m,'return saturate(.10+1.5*dot(Paint.rgb,float3(.28,.55,.17))+.30*Hammer.b+.95*max(0,Edge.r-.14));',nodes)
    def rgb(t):
        return 'float3('+','.join(map(str,t))+')'
    c=custom(mel,m,'return lerp('+rgb(shadow)+','+rgb(rubbed)+',Wear.x);',{'Wear':mix})
    n=custom(mel,m,'float2 n=(Hammer.rg*2-1)*float2(.76,-.76);return float3(n,sqrt(saturate(1-dot(n,n))));',{'Hammer':hammer})
    r=custom(mel,m,'return clamp('+str(rough)+'+.16*Hammer.r-.13*Wear.x,.24,.87);',{'Hammer':hammer,'Wear':mix})
    mt=mel.create_material_expression(m,u.MaterialExpressionConstant)
    mt.r=metal
    for node,p in [(c,prop.MP_BASE_COLOR),(n,prop.MP_NORMAL),(r,prop.MP_ROUGHNESS),(mt,prop.MP_METALLIC)]:
        mel.connect_material_property(node,'',p)
    mel.recompile_material(m)
    return m

def purple():
    m=oak_base()
    p=prop.MP_BASE_COLOR
    old=mel.get_material_property_input_node(m,p)
    c=custom(mel,m,'float g=saturate(2.8*dot(Grain.rgb,float3(.44,.48,.08))); return lerp(float3(.036,.006,.050),float3(.43,.095,.54),pow(g,.80));',{'Grain':old})
    mel.connect_material_property(c,'',p)
    mel.get_material_property_input_node(m,prop.MP_ROUGHNESS).r=.65
    mel.get_material_property_input_node(m,prop.MP_SPECULAR).r=.31
    mel.recompile_material(m)
    return m

COLORS = {
    'storage': ((.050,.018,.004),(.54,.235,.049),(.014,.030,.026),(.16,.225,.19)),
    'acid': ((.008,.050,.008),(.12,.65,.065),(.058,.012,.020),(.38,.12,.15)),
    'ice': ((.016,.052,.060),(.23,.61,.67),(.046,.042,.024),(.43,.40,.23)),
    'lightning': ((.054,.005,.074),(.57,.058,.65),(.011,.032,.021),(.14,.25,.14)),
    'fire': ((.069,.007,.006),(.64,.072,.045),(.012,.014,.045),(.16,.18,.38)),
    'rewards': ((.050,.044,.037),(.80,.76,.65),(.085,.045,.008),(.63,.38,.076)),
    'bonecrunch': ((.008,.049,.043),(.11,.65,.52),(.064,.011,.007),(.44,.094,.050)),
}
DYES = {
    'acid':      (.055, 1.00, .008),
    'ice':       (.024, .69, 1.00),
    'lightning': (.76, .006, 1.00),
    'fire':      (1.00, .014, .032),
    'bonecrunch':(.006, 1.00, .61),
    'chorizite': (.49, .009, 1.00),
}

FINISHES = {
    'acid':      ((.24,.017,.058),(.84,.23,.37)),
    'ice':       ((.22,.182,.081),(.69,.60,.33)),
    'lightning': ((.034,.162,.069),(.34,.71,.45)),
    'chorizite': ((.021,.142,.071),(.27,.61,.39)),
    'fire':      ((.030,.043,.21),(.21,.27,.81)),
    'bonecrunch':((.27,.010,.009),(.82,.086,.061)),
}

# The Forbidden Chest (#4948): retail draws the golden casino chest recoloured red over black by its palette, so its
# finish recolours the casino pieces' slots (AcChestFinish::SlotMaterials) in the coloured iron: (shade, highlight).
FORBIDDEN = {
    'shell':    ((.050,.003,.003),(.50,.022,.016)),
    'fittings': ((.004,.004,.004),(.035,.032,.032)),
    'gilt':     ((.11,.006,.005),(.72,.055,.040)),
    'recess':   ((.010,.001,.001),(.050,.004,.004)),
}
# Its oak lining, stained a deep oxblood in the stained oak: (shade, highlight, dye).
FORBIDDEN_LINING = ((.004,.0005,.0005),(.032,.002,.002),(.28,.003,.005))

def parameterize(material, custom, source_name, code, defaults):
    mel = u.MaterialEditingLibrary
    prop = u.MaterialProperty.MP_BASE_COLOR
    if 'Shade' in {str(n) for n in mel.get_vector_parameter_names(material)}:
        return
    former = mel.get_material_property_input_node(material, prop)
    source, = mel.get_inputs_for_material_expression(material, former)
    inputs = {source_name: source}
    for name, rgb in zip(('Shade','Highlight'),defaults):
        node = mel.create_material_expression(material,u.MaterialExpressionVectorParameter)
        node.set_editor_property('parameter_name',name)
        node.set_editor_property('default_value',u.LinearColor(*rgb,1))
        inputs[name] = node
    color = custom(mel,material,code,inputs)
    mel.connect_material_property(color,'',prop)
    mel.recompile_material(material)

def sample(mat,texture,index=0):
    s=mel.create_material_expression(mat,u.MaterialExpressionTextureSample)
    s.texture=texture
    s.sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR if not texture.get_editor_property('srgb') else u.MaterialSamplerType.SAMPLERTYPE_COLOR
    uv=mel.create_material_expression(mat,u.MaterialExpressionTextureCoordinate)
    uv.coordinate_index=index
    mel.connect_material_expressions(uv,'',s,'UVs')
    return s

def age_finishes(wood, iron):
    originals = {mat: {p: mel.get_material_property_input_node(mat, p) for p in
                  (prop.MP_BASE_COLOR, prop.MP_NORMAL)} for mat in (wood, iron)}
    def node(mat,code,**inputs):
        return custom(mel,mat,code,inputs)
    def bind(mat,prop,code,**inputs):
        out=node(mat,code,**inputs)
        if not mel.connect_material_property(out,'',prop):
            raise ValueError(str(prop))
    age=sample(wood,texture('age_response'))
    relief=sample(wood,texture('age_normals'))
    pos=mel.create_material_expression(wood,u.MaterialExpressionPreSkinnedPosition)
    # Pre-skinned position is passed explicitly to the pixel shader on rigid pieces.
    ip=mel.create_material_expression(wood,u.MaterialExpressionVertexInterpolator)
    if not mel.connect_material_expressions(pos,'',ip,''):
        raise ValueError('Local position interpolator has no input')
    lid=mel.create_material_expression(wood,u.MaterialExpressionScalarParameter)
    lid.set_editor_property('parameter_name','IsLid')
    lid.set_editor_property('use_custom_primitive_data',True)
    lid.set_editor_property('primitive_data_index',18)
    # Wood within a few centimetres of its straps collects dirt unevenly.
    edge=node(wood,
        'float rim = min(abs(P.z+19.8),abs(P.z-8.2)); '
        'float side = abs(P.x)>41 ? abs(abs(P.y)-16) : abs(abs(P.x)-35.7); '
        'float under = min(rim,side); '
        'float hoop = abs(abs(P.x)-34.7); '
        'float d = lerp(under,min(hoop,abs(P.z-7.2)),Lid.x); '
        'return exp(-d/(.83+2.7*Age.b))*(.48+.52*Age.b);',P=ip,Lid=lid,Age=age)
    color=originals[wood][props.MP_BASE_COLOR]
    # Use the actual oak grain for the variation between light and dark fibres.
    # Concentrated stain sinks into the wood; scuffed areas show the underlying oak.
    grain,_,_=mel.get_inputs_for_material_expression(wood,color)
    bind(wood,props.MP_BASE_COLOR,
        'float l=dot(Base.rgb,float3(.213,.715,.072)); '
        'float oakL=clamp(dot(Grain.rgb,float3(.28,.59,.13)),.012,.85); '
        'float thickness=smoothstep(.09,.56,Age.b); '
        'float3 timber=float3(.295,.192,.119)*pow(oakL/.22,.83); '
        'float3 dye=lerp(Base.rgb,l.xxx,.19)*float3(.97,.82,.73); '
        'float rubbed=smoothstep(.38,.78,Age.b)*(.11+.24*Age.g); '
        'float3 stain=lerp(dye,timber,.14+.08*(1-thickness)+.28*Age.g+rubbed); '
        'float clarity=clamp(pow(oakL/.22,.27),.61,1.28); '
        'float checking=smoothstep(.23,.97,Age.r); '
        'return stain*clarity*(.81+.16*Age.b)*(1-.26*checking)*(1-.38*Edge.x);',
        Base=color,Grain=grain,Age=age,Edge=edge)
    bind(wood,props.MP_NORMAL,
        'float2 n=Base.xy*1.08+(Relief.xy*2-1)*.47; return normalize(float3(n,1));',
        Base=originals[wood][props.MP_NORMAL],Relief=relief)
    bind(wood,props.MP_ROUGHNESS,
        'return clamp(.57+.14*Age.r+.10*Age.b+.12*Edge.x-.085*Age.g,.49,.88);',Age=age,Edge=edge)
    paint=sample(iron,load('T_forged_chest_patina'),1)
    packed=node(iron,'return Mask.x;',Mask=paint)
    mel.connect_material_expressions(paint,'A',packed,'Mask')
    vertex=mel.create_material_expression(iron,u.MaterialExpressionVertexColor)
    # Independent metal wear follows the patina atlas painted for each clasp, hoop and rail.
    weather=node(iron,
        'float oxide=saturate((Mask.x-.50196)*2.8); '
        'float fresh=saturate((.50196-Mask.x)*3); '
        'float l=dot(Paint.rgb,float3(.22,.67,.11)); '
        'float rubbed=saturate((l-.092)*6.0+max(0,Tint.r-.24)*2.1+fresh); '
        'return float3(oxide,rubbed,saturate((l-.035)*7));',Mask=packed,Paint=paint,Tint=vertex)
    bind(iron,props.MP_BASE_COLOR,
        'float l=dot(Base.rgb,float3(.24,.62,.14)); '
        'float3 steel=lerp(Base.rgb,l*float3(1.02,1,.96),.48)*lerp(.61,.93,W.b); '
        'float3 oxide=lerp(float3(.058,.040,.024),float3(.134,.081,.044),W.b); '
        'float3 lip=lerp(steel,float3(.24,.235,.213),.42); '
        'return lerp(lerp(steel,oxide,.72*W.r),lip,.53*W.g*(1-.62*W.r));',
        Base=originals[iron][props.MP_BASE_COLOR],W=weather)
    dressed=sample(iron,load('T_forged_chest_planishing'))
    bind(iron,props.MP_NORMAL,
        'float2 n=Base.xy*.18+(Fine.xy*2-1)*float2(.12,-.12); '
        'return normalize(float3(n,1));',Base=originals[iron][props.MP_NORMAL],Fine=dressed)
    bind(iron,props.MP_ROUGHNESS,'return clamp(.52+.14*(1-W.b)+.19*W.r-.15*W.g,.39,.86);',W=weather)
    bind(iron,props.MP_METALLIC,'return clamp(.79-.65*W.r+.13*W.g,.15,.95);',W=weather)


def dye_oak(mat):
    channel = prop.MP_BASE_COLOR
    base = mel.get_material_property_input_node(mat,channel)
    # The existing finish reads the grain, patina response and strap-contact mask.
    names = [str(n) for n in mel.get_material_expression_input_names(base)]
    src = dict(zip(names,mel.get_inputs_for_material_expression(mat,base)))
    aged = src['Age']
    dye = mel.create_material_expression(mat,u.MaterialExpressionVectorParameter)
    dye.set_editor_property('parameter_name','CandyHue')
    dye.set_editor_property('default_value',u.LinearColor(1,1,1,1))
    strength = mel.create_material_expression(mat,u.MaterialExpressionScalarParameter)
    strength.set_editor_property('parameter_name','CandyStrength')
    strength.set_editor_property('default_value',0)
    color = custom(mel,mat,
        'float peak=max(Finish.r,max(Finish.g,Finish.b)); '
        'float value=min(.95,1.19*pow(max(peak,.0001),.78)); '
        'float deposit=saturate(Strength.x*(.975-.29*Age.g)); '
        'return lerp(Finish.rgb,Hue.rgb*value,deposit);',
        {'Finish':base,'Age':aged,'Hue':dye,'Strength':strength})
    mel.connect_material_property(color,'',channel)
    mel.recompile_material(mat)


def tint_iron(parent):
    prop=u.MaterialProperty.MP_BASE_COLOR
    finished=mel.get_material_property_input_node(parent,prop)
    inputs=dict(zip(map(str,mel.get_material_expression_input_names(finished)),
                    mel.get_inputs_for_material_expression(parent,finished)))
    strength=mel.create_material_expression(parent,u.MaterialExpressionScalarParameter)
    strength.set_editor_property('parameter_name','AlloyColorStrength')
    strength.set_editor_property('default_value',0.)
    out=custom(mel,parent,
        'float peak=max(Alloy.r,max(Alloy.g,Alloy.b)); '
        'float3 hue=Alloy.rgb/max(peak,.001); '
        'float value=max(Finished.r,max(Finished.g,Finished.b)); '
        'float coverage=Amount.x*(1-.65*W.r)*(1-.19*W.g); '
        'return lerp(Finished.rgb,hue*value,coverage);',
        {'Finished':finished,'Alloy':inputs['Base'],'W':inputs['W'],'Amount':strength})
    if not mel.connect_material_property(out,'',prop):
        raise ValueError('Could not attach the colored alloy finish')
    mel.recompile_material(parent)


def reward_finishes():
    def channel(mat,target,code,**inputs):
        expr=custom(mel,mat,code,inputs)
        if not mel.connect_material_property(expr,'',target):
            raise ValueError(str(target))

    oak=oak_base()
    grain=mel.get_material_property_input_node(oak,prop.MP_BASE_COLOR)
    normal=mel.get_material_property_input_node(oak,prop.MP_NORMAL)
    age=sample(oak,texture('age_response'))
    relief=sample(oak,texture('age_normals'))
    # The white is a surface coating. Break through it along open grain and dents.
    wear=custom(mel,oak,
        'float fibre=dot(Grain.rgb,float3(.28,.59,.13)); '
        'float chip=smoothstep(.37,.94,Age.r*.56+Age.b*.19+(1-saturate(fibre*3.6))*.30); '
        'float value=clamp(pow(max(.015,fibre)/.22,.40),.54,1.26); '
        'return float3(chip,value,Age.g);',{'Age':age,'Grain':grain})
    channel(oak,prop.MP_BASE_COLOR,
        'float3 paint=float3(.84,.89,.96)*lerp(.68,1.0,saturate((W.y-.45)*1.32))*(1-.15*Age.r); '
        'float3 exposed=float3(.14,.134,.143)*W.y; '
        'return lerp(paint,exposed,W.x*.92);',W=wear,Age=age)
    channel(oak,prop.MP_ROUGHNESS,'return .69+.13*W.x-.055*W.z;',W=wear)
    channel(oak,prop.MP_NORMAL,'return normalize(float3(Base.xy*.88+(N.xy*2-1)*.45,1));',Base=normal,N=relief)
    mel.recompile_material(oak)

    gold=u.new_object(u.Material)
    atlas=sample(gold,load('T_forged_chest_patina'),1)
    hammer=sample(gold,load('T_forged_chest_hammer'))
    tint=mel.create_material_expression(gold,u.MaterialExpressionVertexColor)
    finish=custom(mel,gold,
        'float oxide=saturate((Alpha.x-.502)*2.45); '
        'float polish=saturate(.16+max(0,Tint.r-.19)*1.8+3.7*(dot(Paint.rgb,float3(.22,.65,.13))-.049)); '
        'return float3(oxide,polish,0);',{'Alpha':atlas,'Paint':atlas,'Tint':tint})
    mel.connect_material_expressions(atlas,'A',finish,'Alpha')
    channel(gold,prop.MP_BASE_COLOR,
        'float3 gold=lerp(float3(.65,.32,.045),float3(.99,.66,.18),W.y); '
        'return lerp(gold,float3(.20,.108,.032),.67*W.x);',W=finish)
    channel(gold,prop.MP_METALLIC,'return .72+.12*W.y-.34*W.x;',W=finish)
    channel(gold,prop.MP_ROUGHNESS,'return clamp(.46-.12*W.y+.20*W.x,.33,.66);',W=finish)
    channel(gold,prop.MP_NORMAL,'return normalize(float3((H.xy*2-1)*float2(.28,-.28),1));',H=hammer)
    mel.recompile_material(gold)
    return oak, gold

def master(mat, name, response):
    mel.delete_unused_expressions(mat)
    weather.compose_exterior(mat, {'response': response})
    mel.recompile_material(mat)
    return promote(mat, ROOT+'M_chest_'+name)


def instance(name, parent, vectors, scalars):
    asset_name = 'MI_chest_'+name
    mat = u.load_asset(ROOT+asset_name)
    if mat is None:
        mat = u.AssetToolsHelpers.get_asset_tools().create_asset(
            asset_name, ROOT.rstrip('/'), u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(mat, parent)
    for key, value in vectors.items():
        mel.set_material_instance_vector_parameter_value(mat, key, u.LinearColor(*value,1))
    for key, value in scalars.items():
        mel.set_material_instance_scalar_parameter_value(mat, key, value)
    mel.update_material_instance(mat)
    return save(mat)


def build():
    for name in ('age_response','age_normals'):
        iron_texture(SOURCE, 'chest-'+name.replace('_','-')+'.png', 'T_chest_'+name, True)
    lining = load('M_forged_chest_oak')
    plain = {'HoneyOak':lining, 'ForgedIron':load('M_forged_chest_iron')}
    casino = {'HoneyOak':lining}
    for slot, shadow, rubbed, metal, rough in [
        ('GiltShell',(.29,.105,.012),(.95,.61,.105),.78,.44),
        ('BrassFittings',(.19,.085,.011),(.78,.46,.068),.82,.38),
        ('BrightGilt',(.54,.245,.022),(1,.77,.24),.77,.32),
        ('AntiqueRecess',(.025,.012,.004),(.115,.046,.008),.54,.60)]:
        casino[slot] = master(finish(shadow,rubbed,metal,rough),slot,weather.IRON)
    wood = purple()
    iron = finish((.010,.032,.024),(.125,.245,.14),.64,.48)
    parameterize(wood,custom,'Grain',
        'float g=saturate(2.8*dot(Grain.rgb,float3(.44,.48,.08))); '
        'return lerp(Shade.rgb,Highlight.rgb,pow(g,.80));',((.036,.006,.05),(.43,.095,.54)))
    parameterize(iron,custom,'Wear','return lerp(Shade.rgb,Highlight.rgb,Wear.x);',
                 ((.010,.032,.024),(.125,.245,.14)))
    age_finishes(wood, iron)
    dye_oak(wood)
    tint_iron(iron)
    wood = master(wood,'stained_oak',weather.OAK)
    iron = master(iron,'colored_iron',weather.IRON)
    colors = dict(COLORS, chorizite=((.036,.006,.05),(.43,.095,.54),*FINISHES['chorizite']))
    for name, (shade, light, alloy, polished) in colors.items():
        if name == 'rewards':
            white, gold = reward_finishes()
            master(white,'rewards_wood',weather.OAK)
            master(gold,'rewards_metal',weather.IRON)
            continue
        timber = {'Shade':shade, 'Highlight':light, 'CandyHue':DYES.get(name,(1,1,1))}
        alloy, polished = FINISHES.get(name,(alloy,polished))
        plank = instance(name+'_wood', wood, timber, {'CandyStrength':float(name in DYES)})
        strap = instance(name+'_metal', iron, {'Shade':alloy,'Highlight':polished},
                         {'AlloyColorStrength':.92 if name in FINISHES else 0.})
        if name == 'storage':
            stained = {'PurpleOak':plank,'GreenIron':strap,'HoneyOak':lining}
    for name, (shade, light) in FORBIDDEN.items():
        instance('forbidden_'+name, iron, {'Shade':shade,'Highlight':light}, {'AlloyColorStrength':.92})
    shade, light, dye = FORBIDDEN_LINING
    instance('forbidden_lining', wood, {'Shade':shade,'Highlight':light,'CandyHue':dye}, {'CandyStrength':1.})
    for role in ('body','lid'):
        import_piece(SOURCE/('chest-'+role+'.fbx'),'chest-'+role,plain)
        slots = dict(casino)
        if role == 'body':
            del slots['BrightGilt'], slots['AntiqueRecess']
        import_piece(SOURCE/('chest-casino-'+role+'.fbx'),'chest-casino-'+role,slots)
        slots = dict(stained)
        if role == 'lid':
            del slots['HoneyOak']
        import_piece(SOURCE/('chest-stained-'+role+'.fbx'),'chest-stained-'+role,slots)
