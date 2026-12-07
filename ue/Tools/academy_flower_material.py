"""Original wildflower pigment, veins and shared rooted vegetation motion."""
import unreal

from material_graph_edit import batch, clear_expressions, quiet
from volcanic_conifer_material import custom


def build(material, *, pigment_code=None, roughness_code=None):
    editing = unreal.MaterialEditingLibrary
    with batch(material) as graph:
        clear_expressions(material)
        for name, value in dict(two_sided=True, used_with_instanced_static_meshes=True,
                dithered_lod_transition=True, shading_model=unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE).items():
            quiet(material, name, value)
        def node(kind):
            return editing.create_material_expression(material, kind)
        def scalar(value):
            result = node(unreal.MaterialExpressionConstant)
            quiet(result, 'r', value)
            return result
        def link(source, target, pin, output=''):
            assert editing.connect_material_expressions(source, output, target, pin)
        def prop(source, target, output=''):
            assert editing.connect_material_property(source, output, target)
        color = node(unreal.MaterialExpressionVertexColor)
        uv = node(unreal.MaterialExpressionTextureCoordinate)
        pigment = custom(material, 'Cattail seed florets and blade fibers' if pigment_code else 'Authored flower pigment and fine blade veins',
            pigment_code or 'float3 C=Color.rgb;'
            'float2 P=float2(UV.x,1-UV.y);float Role=floor(P.y);float V=frac(P.y);'
            'float Petal=1-step(2.0,Role);float Leaf=step(2.0,Role)*(1-step(4.0,Role));'
            'float X=abs(P.x-.5);float Midrib=exp(-X*100);'
            'float Veins=pow(abs(cos((V*9-X*4)*3.14159265)),22);'
            'float PetalVeins=pow(abs(cos((P.x-.5)*(20-8*V))),28);'
            'return C*(1+Leaf*(.16*Midrib-.07*Veins)-Petal*.11*PetalVeins);',
            [('Color', color, ''), ('UV', uv, '')])
        prop(pigment, unreal.MaterialProperty.MP_BASE_COLOR)
        transmission = custom(material, 'Restrained petal and leaf transmission',
            'float Role=floor(1-UV.y);return Color*.24*(1-step(4.0,Role));',
            [('Color', pigment, ''), ('UV', uv, '')])
        prop(transmission, unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
        roughness = custom(material, 'Cattail surface roughness' if roughness_code else 'Petal satin and rough leaf surfaces',
            roughness_code or 'return lerp(.72,.56,1-step(2.0,floor(1-UV.y)));', [('UV', uv, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        prop(roughness, unreal.MaterialProperty.MP_ROUGHNESS)
        prop(scalar(.23), unreal.MaterialProperty.MP_SPECULAR)
        prop(scalar(.65), unreal.MaterialProperty.MP_OPACITY)
        normal = custom(material, 'Shallow correlated petal and leaf vein normals',
            'float2 P=float2(UV.x,1-UV.y);float Role=floor(P.y),V=frac(P.y);'
            'float Petal=1-step(2.0,Role),Leaf=step(2.0,Role)*(1-step(4.0,Role));'
            'float X=P.x-.5;float N=Petal*.10*sin(X*(20-8*V))+'
            'Leaf*(.06*sin((V*9-abs(X)*4)*6.2831853)+.09*sign(X)*exp(-abs(X)*90));'
            'return normalize(float3(N,Leaf*.02*cos(V*56),1));', [('UV', uv, '')])
        prop(normal, unreal.MaterialProperty.MP_NORMAL)
        root_local = node(unreal.MaterialExpressionConstant3Vector)
        quiet(root_local, 'constant', unreal.LinearColor(0, 0, 0, 0))
        root = node(unreal.MaterialExpressionTransformPosition)
        quiet(root, 'transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        quiet(root, 'transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        link(root_local, root, '')
        motion = node(unreal.MaterialExpressionMaterialFunctionCall)
        function = unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion')
        if not function:
            raise RuntimeError('Shared biome motion is missing')
        motion.set_material_function(function)
        for name, value in dict(Archetype=.1, CalmBreeze=0, Rooted=1, RootHeightCm=1,
                MaximumOffsetCm=12, ContactResponse=1, RawPush=1, SpringHz=1.3, MotionStrength=1).items():
            link(scalar(value), motion, name)
        link(root, motion, 'WindSamplePosition')
        position = node(unreal.MaterialExpressionWorldPosition)
        offset = custom(material, 'Rooted flower sway bounded to 0.07 radians',
            'float Amount=length(Force.xy);float2 D=Force.xy/max(Amount,.0001);'
            'float3 Axis=float3(-D.y,D.x,0),R=Position-Root;'
            'float A=.07*tanh(Amount/20.0)*saturate(Weight),S=sin(A),C=cos(A);'
            'return R*(C-1)+cross(Axis,R)*S+Axis*dot(Axis,R)*(1-C);',
            [('Force', motion, 'WorldPositionOffset'), ('Position', position, ''),
             ('Root', root, ''), ('Weight', color, 'A')])
        prop(offset, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True):
            raise RuntimeError('Cannot compose the shared vegetation weather response')
    if graph.errors:
        raise RuntimeError('Wildflower shader errors: ' + str(graph.errors))
