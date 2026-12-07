"""Outdoor puddles on both exposed walking decks of the tavern prefab."""
import unreal

from material_graph_edit import mesh_position


MASK_DESCRIPTION = 'Exposed tavern decks, above the indoor rooms'
MASK_CODE = '''
float3 Q=float3(-Local.y,Local.x,Local.z);
float3 N=normalize(cross(ddy(P),ddx(P)));
N*=dot(N,Camera)<0?-1:1;
float DeckHeight=1-smoothstep(1,3,abs(Q.z-350));
float Rear=smoothstep(600,625,-Q.y);
float Corner=smoothstep(600,625,min(Q.x,Q.y));
return DeckHeight*max(Rear,Corner)*smoothstep(.90,.99,N.z)*saturate(Enabled);
'''


def refresh_mask(mat):
    """Update a composed material in place without stacking weather graphs."""
    masks = [n for n in unreal.MaterialEditingLibrary.get_material_expressions(mat)
             if isinstance(n,unreal.MaterialExpressionCustom) and str(
                 n.get_editor_property('description')) in
             (MASK_DESCRIPTION,'Exposed balcony, above the indoor room')]
    if len(masks) != 1:
        raise RuntimeError('Expected one tavern deck exposure mask')
    masks[0].set_editor_property('code',MASK_CODE)
    masks[0].set_editor_property('description',MASK_DESCRIPTION)


TIER_GATES = ('SurfaceTierEnabled', 'SurfaceTierHigh')


def connect_tier_gates(mat):
    """Add the surface tier gates over a composed deck (issue #2770), matching compose_wet_only:
    SurfaceTierEnabled off restores every dry channel, SurfaceTierHigh off keeps the wet colour,
    roughness and specular but drops the rain normal. Already gated materials are left alone."""
    mel = unreal.MaterialEditingLibrary
    mp = unreal.MaterialProperty
    if set(TIER_GATES) <= {str(n) for n in mel.get_static_switch_parameter_names(mat)}:
        return

    def switch(name, enabled, disabled):
        n = mel.create_material_expression(mat, unreal.MaterialExpressionStaticSwitchParameter)
        n.set_editor_property('parameter_name', name)
        n.set_editor_property('default_value', True)
        if not (mel.connect_material_expressions(enabled, '', n, 'True') and
                mel.connect_material_expressions(disabled, '', n, 'False')):
            raise RuntimeError('Deck weather tier gate connection failed: ' + name)
        return n

    for prop in (mp.MP_BASE_COLOR, mp.MP_ROUGHNESS, mp.MP_SPECULAR, mp.MP_NORMAL):
        blend = mel.get_material_property_input_node(mat, prop)
        if not isinstance(blend, unreal.MaterialExpressionLinearInterpolate):
            raise RuntimeError('Deck weather tier gates need the composed deck blend on ' + str(prop))
        dry = mel.get_inputs_for_material_expression(mat, blend)[0]
        weather = switch('SurfaceTierHigh', blend, dry) if prop == mp.MP_NORMAL else blend
        if not mel.connect_material_property(switch('SurfaceTierEnabled', weather, dry), '', prop):
            raise RuntimeError('Deck weather tier gate output failed')


def compose(mat):
    mel = unreal.MaterialEditingLibrary
    mp = unreal.MaterialProperty
    dry = {name: mel.get_material_property_input_node(mat, prop) for name, prop in (
        ('color',mp.MP_BASE_COLOR),('rough',mp.MP_ROUGHNESS),
        ('spec',mp.MP_SPECULAR),('normal',mp.MP_NORMAL))}
    if not all(dry.values()) or mat.get_editor_property('tangent_space_normal'):
        raise RuntimeError('Deck weather requires the complete authored world-space material')

    def node(cls):
        return mel.create_material_expression(mat, cls)

    def link(source, target, pin='', output=''):
        if not mel.connect_material_expressions(source, output, target, pin):
            raise RuntimeError('Deck weather connection failed: '+pin)

    def constant(value):
        n = node(unreal.MaterialExpressionConstant)
        n.set_editor_property('r',value)
        return n

    def parameter(name,value):
        n = node(unreal.MaterialExpressionScalarParameter)
        n.set_editor_property('parameter_name',name)
        n.set_editor_property('default_value',value)
        return n

    def custom(code, bindings, vector=False):
        n = node(unreal.MaterialExpressionCustom)
        n.set_editor_property('code',code)
        n.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3
                              if vector else unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        inputs = []
        for name in bindings:
            entry = unreal.CustomInput()
            entry.set_editor_property('input_name',name)
            inputs.append(entry)
        n.set_editor_property('inputs',inputs)
        for name,(source,pin) in bindings.items():
            link(source,n,name,pin)
        return n

    position = node(unreal.MaterialExpressionWorldPosition)
    local = mesh_position(mat, position)
    camera = node(unreal.MaterialExpressionCameraVectorWS)
    enabled = parameter('DeckWeatherEnabled',1)
    # Model -> the same +90-degree comparison frame as the saved tavern parts.
    # Both decks are at Z=350. Rear boards extend beyond Y=-500; the opposite
    # corner lies beyond both X=500 and Y=500. Keep a metre under each eave dry,
    # followed by a 25 cm soft edge. Local coordinates follow every placement.
    # Height and upward-facing gates also exclude the room below and the fascia.
    exposed = custom(MASK_CODE,
        dict(Local=(local,''),P=(position,''),Camera=(camera,''),Enabled=(enabled,'')))
    exposed.set_editor_property('description',MASK_DESCRIPTION)
    call = node(unreal.MaterialExpressionMaterialFunctionCall)
    function = unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcSurfaceWeather')
    if not function or not call.set_material_function(function):
        raise RuntimeError('Missing shared outdoor puddle function')
    for name,source in dict(BaseColor=dry['color'],Roughness=dry['rough'],SkyOpen=exposed,
            WaterMask=constant(0),PuddleStrength=parameter('DeckPuddleStrength',1),
            PuddleAffinity=parameter('DeckPuddleAffinity',1),
            ResponseStrength=parameter('DeckWetStrength',1.4),SnowDepth=constant(0),
            CollectionMask=constant(1),SlopeFeather=constant(1),UseSlopeFeather=constant(1),
            RunoffX=constant(.5),RunoffY=constant(.5)).items():
        link(source,call,name)
    spec = node(unreal.MaterialExpressionMax)
    link(dry['spec'],spec,'A')
    link(call,spec,'B','Specular')
    normal = custom('''
float Pool=1-smoothstep(.05,.50,Roughness);
return normalize(float3(Dry.xy*(1-.90*Pool)+Rain.xy,Dry.z*Rain.z));
''',dict(Dry=(dry['normal'],''),Rain=(call,'Normal'),Roughness=(call,'Roughness')),True)
    # The function's dry specular is tailored to terrain. Explicitly preserve
    # every original channel outside the deck, including the covered threshold.
    for prop,original,weather,pin in (
            (mp.MP_BASE_COLOR,dry['color'],call,'BaseColor'),
            (mp.MP_ROUGHNESS,dry['rough'],call,'Roughness'),
            (mp.MP_SPECULAR,dry['spec'],spec,''),
            (mp.MP_NORMAL,dry['normal'],normal,'')):
        blend = node(unreal.MaterialExpressionLinearInterpolate)
        link(original,blend,'A')
        link(weather,blend,'B',pin)
        link(exposed,blend,'Alpha')
        if not mel.connect_material_property(blend,'',prop):
            raise RuntimeError('Deck weather output failed')
    connect_tier_gates(mat)
