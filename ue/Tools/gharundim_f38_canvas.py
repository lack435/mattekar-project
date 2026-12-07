"""Saved F38 canvas: accepted local wind, coarse weave and weathered dye."""
from pathlib import Path

import unreal
from material_graph_edit import batch, mesh_position, model_normal, quiet, surface_node


def build_canvas(roof_value, backing_value):
    root=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/BuildingF38'
    shader=root/'pavilion.hlsl'
    code=shader.read_text(encoding='ascii')
    wear=(root/'canvas_wear.hlsl').read_text(encoding='ascii')
    start=code.index('    float2 ClothUV = ')
    end=code.index('    float Fibre = ',start)
    code=code[:start]+'''    // Enlarge the accepted weave to 185 cm for coarse, weathered canvas.
    float3 Weight=pow(abs(ModelNormal),8);
    Weight/=max(dot(Weight,float3(1,1,1)),.0001);
    float3 WeaveP=ModelP+float3(Flecks-.5,Grit-.5,Broad-.5)*.25;
    float3 Canvas=Texture2DSample(CanvasBase,CanvasBaseSampler,WeaveP.yz/185).rgb*Weight.x
                 +Texture2DSample(CanvasBase,CanvasBaseSampler,WeaveP.xz/185).rgb*Weight.y
                 +Texture2DSample(CanvasBase,CanvasBaseSampler,WeaveP.xy/185).rgb*Weight.z;
'''+code[end:]
    roughness='Roughness = lerp(.97,.87,saturate(Fibre/.33));'
    if code.count(roughness)!=1:raise RuntimeError('Shared pavilion fibre recipe changed')
    code=code.replace(roughness,roughness+'\n'+(root/'canvas_age.hlsl').read_text(encoding='ascii'))
    pattern='float Pattern = (UV.y >= 1 || Role > 8.5) ? Band : 0;'
    if code.count(pattern)!=1:raise RuntimeError('Shared pavilion pattern recipe changed')
    code=code.replace(pattern,'float Pattern = CanopyRoof * Band;')
    panel='float2 Panel = Role > 8.5 ? frac(UV) : float2(UV.x, frac(UV.y));'
    if code.count(panel)!=1:raise RuntimeError('Shared pavilion panel recipe changed')
    code=code.replace(panel,'float2 Panel = frac(UV);')
    dye='Colour = lerp(float3(.19,.105,.042),float3(.035,.095,.036),Pattern);'
    if code.count(dye)!=1:raise RuntimeError('Shared pavilion dye recipe changed')
    # The accepted reed tent's sheltered linen palette distinguishes the side
    # cloth from the darker wedding-pavilion roof, retaining the same woven plate.
    code=code.replace(dye,'Colour = lerp(lerp(float3(.29,.215,.13),'
                      'float3(.19,.105,.042),CanopyRoof),float3(.035,.095,.036),Pattern);')
    # Follow the displaced surface when lighting its broad billow. Vertex
    # normals alone retain the undeformed flat panel's shading under WPO.
    code=code.replace('float3 N = normalize(NormalWS);',
                      'float3 N = normalize(cross(ddx(P),ddy(P))); '
                      'N *= dot(N,NormalWS) < 0 ? -1 : 1;')
    mat=unreal.new_object(unreal.Material)
    mel=unreal.MaterialEditingLibrary
    with batch(mat) as graph:
        for key,value in dict(two_sided=True,tangent_space_normal=False,blend_mode=unreal.BlendMode.BLEND_MASKED if backing_value else unreal.BlendMode.BLEND_OPAQUE,
                              used_with_instanced_static_meshes=True).items():
            quiet(mat,key,value)
        def node(cls):return mel.create_material_expression(mat,cls)
        def link(a,b,pin,output=''):
            if not mel.connect_material_expressions(a,output,b,pin):
                raise RuntimeError('Canvas material connection '+pin)
        tint=node(unreal.MaterialExpressionConstant4Vector)
        quiet(tint,'constant',unreal.LinearColor(0,0,0,.1))
        bindings=dict(Tint=tint,P=node(unreal.MaterialExpressionWorldPosition),
                      NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
                      Camera=node(unreal.MaterialExpressionCameraVectorWS))
        rest=node(unreal.MaterialExpressionWorldPosition)
        quiet(rest,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        # Keep the weave and dye attached to the cloth as its vertices move.
        bindings['ModelP']=mesh_position(mat,rest)
        uv=node(unreal.MaterialExpressionCustom)
        quiet(uv,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        # Keep derivatives unwrapped; frac before fwidth creates false green seams.
        # One accepted band pair centered in each fitted roof bay. The smaller
        # canopy lies on the negative-Y side in the imported mesh's frame.
        quiet(uv,'code','float Bay=ModelP.y < -350 ? (ModelP.x-250)/(500.0/3) : (ModelP.x-430)/180; '
              'return float2(Bay,.5);')
        pin=unreal.CustomInput();quiet(pin,'input_name','ModelP');quiet(uv,'inputs',[pin])
        link(bindings['ModelP'],uv,'ModelP');bindings['UV']=uv
        roof=node(unreal.MaterialExpressionScalarParameter)
        quiet(roof,'parameter_name','CanopyRoof');quiet(roof,'default_value',roof_value)
        bindings['CanopyRoof']=roof
        backing=node(unreal.MaterialExpressionScalarParameter)
        quiet(backing,'parameter_name','CanopyBacking');quiet(backing,'default_value',backing_value)
        cutout=node(unreal.MaterialExpressionCustom)
        quiet(cutout,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        quiet(cutout,'code','if (Backing < .5) return 1; if (Backing > 1.5 || Roof < .5) return 0; '
              'float Left=ModelP.y < -350 ? 250 : 430; '
              'float Right=ModelP.y < -350 ? 750 : 970; '
              'return ModelP.x < Left || ModelP.x > Right ? 1 : 0;')
        pins=[]
        for key,value in dict(Backing=backing,Roof=roof,ModelP=bindings['ModelP']).items():
            pin=unreal.CustomInput();quiet(pin,'input_name',key);pins.append(pin)
        quiet(cutout,'inputs',pins)
        for key,value in dict(Backing=backing,Roof=roof,ModelP=bindings['ModelP']).items():link(value,cutout,key)
        mel.connect_material_property(cutout,'',unreal.MaterialProperty.MP_OPACITY_MASK)
        rendition='/Game/Mattekar/Rendition/'
        for key,path in dict(WoodBase='Holtburg/Town/TraderShack/T_Rough_base',
                             WoodNormal='Holtburg/Town/TraderShack/T_Rough_normal',
                             LinenBase='Holtburg/Town/CanvasPavilion/T_LinenBase',
                             CanvasBase='WorldArt/WeddingPavilion/T_CanvasBase').items():
            texture=unreal.load_asset(rendition+path)
            if not texture:raise RuntimeError('Missing accepted texture '+path)
            binding=node(unreal.MaterialExpressionTextureObject)
            quiet(binding,'texture',texture);bindings[key]=binding
        outputs=[('Colour',3),('Normal',3),('Roughness',1),('Metallic',1),('AO',1),('Emission',3)]
        channels=surface_node(mat,'#define PAVILION_WEDDING 1\n'+wear+code,bindings,outputs)
        model_normal(mat)
        for key,prop in [('Colour','MP_BASE_COLOR'),('Normal','MP_NORMAL'),('Roughness','MP_ROUGHNESS'),
                         ('Metallic','MP_METALLIC'),('AO','MP_AMBIENT_OCCLUSION')]:
            mel.connect_material_property(channels[key],'',getattr(unreal.MaterialProperty,prop))
        spec=node(unreal.MaterialExpressionConstant);quiet(spec,'r',.18)
        mel.connect_material_property(spec,'',unreal.MaterialProperty.MP_SPECULAR)
        # Fitted grids carry the shared linear motion weight in vertex R. The
        # native remainder uses Backing=1, keeping its coarse vertices fixed.
        vertex=node(unreal.MaterialExpressionVertexColor)
        motion_tint=node(unreal.MaterialExpressionCustom)
        quiet(motion_tint,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        quiet(motion_tint,'code','return float4(Colour.r*(1-saturate(Backing)),0,0,.1);')
        pins=[]
        for key in ('Colour','Backing'):
            pin=unreal.CustomInput();quiet(pin,'input_name',key);pins.append(pin)
        quiet(motion_tint,'inputs',pins)
        link(vertex,motion_tint,'Colour');link(backing,motion_tint,'Backing')
        from canvas_pavilion_material import add_cloth_motion
        motion_bindings=dict(bindings,UV=node(unreal.MaterialExpressionTextureCoordinate))
        add_cloth_motion(mat,motion_tint,motion_bindings,shader.with_name('pavilion-wind.hlsl'))
        # Bow this canopy across each panel, preserving the shared gust, pin
        # and accessibility gates and the accepted roof response.
        motion=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        motion_code=str(motion.get_editor_property('code'))
        tail='return Offset * Mask * Strength * 10;'
        if motion_code.count(tail)!=1:raise RuntimeError('Shared pavilion wind recipe changed')
        quiet(motion,'code',motion_code.replace(tail,'''if (Roof < .5)
{
    float3 WallNormal = normalize(NormalWS);
    // Project wind pressure onto the cloth: either normal orientation gives
    // the same displacement, keeping inner and outer skins moving together.
    float Pressure = (100 * Wave + 5 * Flutter) * dot(WallNormal.xy,Direction);
    float3 SideBillow = WallNormal * Pressure + Offset * 2;
    return SideBillow * Mask * Strength;
}
float3 RoofNormal = normalize(NormalWS);
RoofNormal *= RoofNormal.z < 0 ? -1 : 1;
// Both skins lift outward together; storm recoil releases tension to rest.
float Lift = 100 * max(Wave,0) + 5 * Flutter;
float3 Billow = RoofNormal * Lift + float3(Offset.xy * 2,0);
return Billow * Mask * Strength;'''))
        pins=list(motion.get_editor_property('inputs'))
        pin=unreal.CustomInput();quiet(pin,'input_name','Roof');pins.append(pin)
        quiet(motion,'inputs',pins);link(roof,motion,'Roof')
        import canvas_pavilion_weather
        canvas_pavilion_weather.compose(mat)
        for expression in mel.get_material_expressions(mat):
            if isinstance(expression,unreal.MaterialExpressionScalarParameter):
                if str(expression.get_editor_property('parameter_name'))=='CanvasExterior':
                    quiet(expression,'default_value',1)
            elif isinstance(expression,unreal.MaterialExpressionCustom):
                if str(expression.get_editor_property('description'))=='Only exposed canvas and its hem absorb rain':
                    # All slots using this finish are cloth; the preview supplies
                    # native coverage and suppresses weather on sheltered cells.
                    quiet(expression,'code','return Exterior;')
    errors=list(graph.errors)+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat))
    if errors:raise RuntimeError('; '.join(errors))
    return mat
