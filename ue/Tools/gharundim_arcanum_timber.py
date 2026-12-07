"""Local beam mapping over the accepted timber maps, including its normal map."""
from pathlib import Path
import uuid


def configure(material, position):
    import unreal
    from material_graph_edit import quiet
    editing=unreal.MaterialEditingLibrary
    nodes=list(editing.get_material_expressions(material))
    samples={n.texture.get_name():n for n in nodes
             if isinstance(n,unreal.MaterialExpressionTextureSample)
             and n.texture and n.texture.get_name().startswith('T_timber_')}
    assert set(samples)=={'T_timber_base','T_timber_normal','T_timber_orm'}

    def custom(code, inputs, description):
        node=editing.create_material_expression(material,unreal.MaterialExpressionCustom)
        quiet(node,'description',description)
        quiet(node,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        pins=[]
        for name in inputs:
            pin=unreal.CustomInput();quiet(pin,'input_name',name);pins.append(pin)
        quiet(node,'inputs',pins)
        quiet(node,'code',code)
        for name,source in inputs.items():
            assert editing.connect_material_expressions(source,'',node,name)
        return node

    uv=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
    mapped=custom(((Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Arcanum25E3')/'timber_uv.hlsl').read_text(encoding='ascii'),
                  {'Model':position,'UV':uv},'Arcanum gable beam coordinates')
    masks=[]
    for active in (False,True):
        node=editing.create_material_expression(material,unreal.MaterialExpressionComponentMask)
        for channel,on in (('r',not active),('g',not active),('b',active),('a',False)):
            quiet(node,channel,on)
        assert editing.connect_material_expressions(mapped,'',node,'')
        masks.append(node)
    for sample in samples.values():
        assert editing.connect_material_expressions(masks[0],'',sample,'UVs')

    # Reconstruct the mapped tangent directions from world-space derivatives.
    # The old mesh UV tangents no longer describe the rotated grain.
    world=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
    camera=editing.create_material_expression(material,unreal.MaterialExpressionCameraVectorWS)
    normal=custom('''
float3 Dx=ddx(P), Dy=ddy(P);
float2 Ux=ddx(UV), Uy=ddy(UV);
float Det=Ux.x*Uy.y-Ux.y*Uy.x;
float Hand=Det<0?-1.0:1.0;
float3 N=normalize(cross(Dy,Dx));
N=dot(N,Camera)<0?-N:N;
float3 T=(Dx*Uy.y-Dy*Ux.y)*Hand;
float3 B=(Dy*Ux.x-Dx*Uy.x)*Hand;
T=normalize(T-N*dot(T,N));
B=normalize(B-N*dot(B,N));
return normalize(T*Sample.x+B*Sample.y+N*Sample.z);
''',{'P':world,'UV':masks[0],'Camera':camera,'Sample':samples['T_timber_normal']},
                  'Arcanum mapped timber normal')
    tangent=editing.create_material_expression(material,unreal.MaterialExpressionTransform)
    quiet(tangent,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
    quiet(tangent,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
    assert editing.connect_material_expressions(normal,'',tangent,'')
    blended=editing.create_material_expression(material,unreal.MaterialExpressionLinearInterpolate)
    for source,pin in ((samples['T_timber_normal'],'A'),(tangent,'B'),(masks[1],'Alpha')):
        assert editing.connect_material_expressions(source,'',blended,pin)
    weather=next(n for n in nodes if isinstance(n,unreal.MaterialExpressionCustom)
                 and n.get_editor_property('description')=='Authored roof normal plus rain film')
    assert material.get_editor_property('tangent_space_normal')
    assert editing.connect_material_expressions(blended,'',weather,'Dry')


def copy(source):
    import unreal
    from material_graph_edit import batch,mesh_position
    material=unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
        'M_beam_timber','/Game/_LocalArtAuditions/Arcanum_'+uuid.uuid4().hex[:8],source)
    with batch(material) as compiled:
        world=unreal.MaterialEditingLibrary.create_material_expression(
            material,unreal.MaterialExpressionWorldPosition)
        configure(material,mesh_position(material,world))
    errors=list(compiled.errors)+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if errors:raise RuntimeError('; '.join(errors))
    return material
