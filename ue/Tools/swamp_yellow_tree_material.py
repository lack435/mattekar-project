"""Saved wetland tree surfaces: one-sample leaf detail and the accepted bark finish."""
import unreal
from material_graph_edit import batch, quiet


def build(material,role,bark_texture,leaf_texture,bark_code):
    from autumn_birch_material import build as build_tree
    if role not in ('Bark','Leaves'):
        raise ValueError('Unknown wetland tree surface: '+role)
    editing=unreal.MaterialEditingLibrary
    with batch(material) as graph:
        build_tree(material)
        if role=='Bark':quiet(material,'shading_model',unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        for node in editing.get_material_expressions(material):
            if not isinstance(node,unreal.MaterialExpressionCustom):continue
            description=node.get_editor_property('description')
            if description=='Ivory bark with horizontal lenticels; autumn leaf veins':
                bindings={}
                texture=editing.create_material_expression(material,unreal.MaterialExpressionTextureObject)
                quiet(texture,'texture',leaf_texture if role=='Leaves' else bark_texture)
                quiet(texture,'sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
                      if role=='Leaves' else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
                bindings['LeafDetail' if role=='Leaves' else 'BarkTex']=(texture,'')
                if role=='Leaves':
                    code=('float4 A=Texture2DSample(LeafDetail,LeafDetailSampler,UV); '
                          'return Color.rgb*A.r*1.125+A.g*float3(.014,.013,.001);')
                    output=unreal.CustomMaterialOutputType.CMOT_FLOAT3
                else:
                    position=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
                    local=editing.create_material_expression(material,unreal.MaterialExpressionTransformPosition)
                    quiet(local,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
                    quiet(local,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
                    assert editing.connect_material_expressions(position,'',local,'')
                    normal=editing.create_material_expression(material,unreal.MaterialExpressionVertexNormalWS)
                    normal_local=editing.create_material_expression(material,unreal.MaterialExpressionTransform)
                    quiet(normal_local,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
                    quiet(normal_local,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
                    assert editing.connect_material_expressions(normal,'',normal_local,'')
                    vertex=next(n for n in editing.get_material_expressions(material)
                                if isinstance(n,unreal.MaterialExpressionVertexColor))
                    bindings.update(LocalPosition=(local,''),NormalInstance=(normal_local,''),MotionMask=(vertex,'A'))
                    code=bark_code
                    output=unreal.CustomMaterialOutputType.CMOT_FLOAT4
                inputs=list(node.get_editor_property('inputs'))
                for name in bindings:
                    pin=unreal.CustomInput();quiet(pin,'input_name',name);inputs.append(pin)
                quiet(node,'inputs',inputs)
                for name,(source,pin) in bindings.items():
                    assert editing.connect_material_expressions(source,pin,node,name)
                quiet(node,'code',code);quiet(node,'output_type',output)
                quiet(node,'description','Wetland '+role+' saved surface')
            elif description=='Rooted branch spring turn':
                quiet(node,'code',node.get_editor_property('code').replace('.20*tanh(A/45.0)','.30*tanh(A/28.0)'))
            elif description=='Fine bark relief follows pigment features':
                if role=='Leaves':
                    code='return normalize(Normal);'
                else:
                    code=('float3 N=normalize(Normal); float3 X=ddx(P),Y=ddy(P); '
                          'float3 S=cross(Y,N),T=cross(N,X); float D=dot(X,S); '
                          'float H=Pigment.a; '
                          'float3 G=(S*ddx(H)+T*ddy(H))*sign(D)/max(abs(D),.0001); '
                          'return normalize(N-G);')
                quiet(node,'code',code)
                quiet(node,'description','Wetland '+role+' normal')
            elif description=='Only leaves transmit light' and role=='Bark':
                quiet(node,'code','return float3(0,0,0);')
    if graph.errors:raise RuntimeError('Wetland '+role+' shaders: '+str(graph.errors))
    return material
