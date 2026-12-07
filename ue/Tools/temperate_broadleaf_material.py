"""Broadleaf-only crown palette and directional branch response."""
import unreal

ROTATION_CODE = """
// The local gust, including storm pullback, determines the exposed side.
// At zero force the loads vanish, so direction changes cross through neutral.
float3 Rest=normalize(End-Pivot);
float2 WindDir=Force.xy/max(length(Force.xy),0.0001);
float Facing=dot(Rest.xy,WindDir);
float Windward=pow(saturate(-Facing),2.0);
float Leeward=pow(saturate(Facing),2.0);
float Drive=dot(Force.xy,WindDir);
float Seed=dot(Rest.xy,float2(7.13,11.79));
// The flanks bend with the wind; axial branches receive little lateral torque.
float2 Lateral=Force.xy-Rest.xy*dot(Force.xy,Rest.xy);
Lateral*=lerp(1.0,0.12,Leeward);
// Exposed axial boughs lift/dip. Sheltered boughs retain only a small shake.
// Keep the lift envelope positive: an independent sign change would pitch
// windward tips against the current gust, including a reversed storm pullback.
float Lift=Drive*Windward*(0.65+0.30*sin(Time*2.1+Seed));
float Shake=Drive*Leeward*0.07*sin(Time*6.2+Seed);
float3 Load=float3(Lateral+float2(-WindDir.y,WindDir.x)*Shake,
                  0.5*(Lift+Drive*Leeward*0.04*sin(Time*3.7+Seed)));
float3 Torque=cross(Rest,Load);
float Amount=length(Torque);
float3 Axis=Torque/max(Amount,0.0001);
float Angle=0.5*min(Amount/350.0,0.22)*saturate(Mask);
float3 R=Position-Pivot;
float S=sin(Angle), C=cos(Angle);
return R*(C-1)+cross(Axis,R)*S+Axis*dot(Axis,R)*(1-C);
"""
PALETTE_CODE = """
float Leaf=step(Color.r+0.001,Color.g);
float Height=smoothstep(260.0,710.0,Local.z);
float Variation=lerp(0.72,1.12,saturate((Color.g-0.06)/0.14));
float3 Green=lerp(float3(0.009,0.029,0.008),float3(0.080,0.086,0.014),Height);
return lerp(Color.rgb,Green*Variation,Leaf);
"""


def apply(material):
    mel=unreal.MaterialEditingLibrary
    # The live graph only. The importer clears the saved graph first, and deleted
    # expressions stay outered to this material until GC; unreal.ObjectIterator still
    # returns them, so a re-import would wire into the dead graph (#1593).
    nodes=list(mel.get_material_expressions(material))
    color=next(n for n in nodes if isinstance(n,unreal.MaterialExpressionVertexColor))
    local=next(n for n in nodes if isinstance(n,unreal.MaterialExpressionLocalPosition))
    palette=next((n for n in nodes if isinstance(n,unreal.MaterialExpressionCustom)
                  and n.get_editor_property('description')=='Broadleaf crown gradient'),None)
    if palette is None:
        palette=mel.create_material_expression(material,unreal.MaterialExpressionCustom,-800,-900)
        palette.set_editor_property('description','Broadleaf crown gradient')
        pins=[]
        for name in ('Color','Local'):
            pin=unreal.CustomInput()
            pin.set_editor_property('input_name',name)
            pins.append(pin)
        palette.set_editor_property('inputs',pins)
    palette.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    palette.set_editor_property('code',PALETTE_CODE)
    assert mel.connect_material_expressions(color,'',palette,'Color')
    assert mel.connect_material_expressions(local,'',palette,'Local')
    # Every target is required: a shared builder that renames or rewrites one must
    # fail the import, not silently ship a broadleaf without that override.
    customs=[n for n in nodes if isinstance(n,unreal.MaterialExpressionCustom)]
    rotate=next(n for n in customs
                if n.get_editor_property('description')=='Bough rotation about fixed trunk attachment')
    pins=list(rotate.get_editor_property('inputs'))
    for name in ('Wind','Time'):
        if not any(str(pin.get_editor_property('input_name'))==name for pin in pins):
            pin=unreal.CustomInput()
            pin.set_editor_property('input_name',name)
            pins.append(pin)
    rotate.set_editor_property('inputs',pins)
    wind=next((v for v in nodes if isinstance(v,unreal.MaterialExpressionCollectionParameter)
               and str(v.get_editor_property('parameter_name'))=='BiomeWind'),None)
    if wind is None:
        wind=mel.create_material_expression(material,unreal.MaterialExpressionCollectionParameter,-300,1250)
        wind.set_editor_property('collection',unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather'))
        wind.set_editor_property('parameter_name','BiomeWind')
    time=next((v for v in nodes if isinstance(v,unreal.MaterialExpressionTime)),None)
    if time is None:
        time=mel.create_material_expression(material,unreal.MaterialExpressionTime,-300,1350)
    assert mel.connect_material_expressions(wind,'',rotate,'Wind')
    assert mel.connect_material_expressions(time,'',rotate,'Time')
    rotate.set_editor_property('code',ROTATION_CODE)
    bark=next(n for n in customs if 'struct BarkNoise' in n.get_editor_property('code'))
    code=bark.get_editor_property('code')
    assert 'crack)*.72' in code or 'crack)*.48' in code, 'Shared bark gain changed; review broadleaf override'
    bark.set_editor_property('code',code.replace('crack)*.72','crack)*.48'))
    assert mel.connect_material_expressions(palette,'',bark,'Color')
    # Leaf transmission tints with the palette; MaskColor keeps classifying on raw
    # vertex colour, as it does for the bark.
    transmission=mel.get_material_property_input_node(material,unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    assert transmission.get_editor_property('code')=='return Color.rgb*step(MaskColor.r,MaskColor.g);', \
        'Shared leaf transmission changed; review broadleaf override'
    assert mel.connect_material_expressions(palette,'',transmission,'Color')
    mel.recompile_material(material)
