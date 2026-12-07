"""World-scaled obsidian for the bounded pillar family, using the shared weather owner."""

import unreal
from material_graph_edit import clear_expressions
import precision_field


def build(tools, maps, runtime_root, coverage):
    import surface_weather_graph as weather
    from volcanic_surface_sampling import build_volcanic_sample
    mel=unreal.MaterialEditingLibrary
    name='M_AcVolcanicPillarGlass'
    path=f'{runtime_root}/{name}'
    mat=unreal.load_asset(path)
    if mat is None:
        mat=tools.create_asset(name,runtime_root,unreal.Material,unreal.MaterialFactoryNew())
    for prop in (unreal.MaterialProperty.MP_BASE_COLOR,unreal.MaterialProperty.MP_ROUGHNESS,
                 unreal.MaterialProperty.MP_SPECULAR,unreal.MaterialProperty.MP_NORMAL,
                 unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        mel.disconnect_material_property(mat,prop)
    clear_expressions(mat)

    def expr(kind):
        return mel.create_material_expression(mat,kind)

    def scalar(value):
        node=expr(unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value)
        return node

    def custom(description,sources,code,kind):
        node=expr(unreal.MaterialExpressionCustom)
        node.set_editor_property('description',description)
        node.set_editor_property('output_type',kind)
        inputs=[]
        for key in sources:
            field=unreal.CustomInput()
            field.set_editor_property('input_name',key)
            inputs.append(field)
        node.set_editor_property('inputs',inputs)
        node.set_editor_property('code',code)
        for key,(source,pin) in sources.items():
            if not mel.connect_material_expressions(source,pin,node,key):
                raise RuntimeError('pillar material connection failed: '+key)
        return node

    position=expr(unreal.MaterialExpressionWorldPosition)
    # Large-world absolute position; the projection subtracts the centre from its exact form (#3975).
    absolute=precision_field.add_world_position_cm(
        lambda cls,x,y: mel.create_material_expression(mat,cls,x,y),f'{runtime_root}/MPC_AcWorld',0,0)
    center=expr(unreal.MaterialExpressionVectorParameter)
    center.set_editor_property('parameter_name','PillarProjectionCenterCm')
    center.set_editor_property('default_value',unreal.LinearColor(3560000,-4630000,0,0))
    vertex_normal=expr(unreal.MaterialExpressionVertexNormalWS)
    normal=custom('Pillar geometric fracture faces',{'P':(position,''),'N':(vertex_normal,'')},
        'float3 F=normalize(cross(ddx(P),ddy(P))); return F*(dot(F,N)<0 ? -1 : 1);',
        unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    scale=scalar(1/600)
    uv=custom('Pillar fixed XY projection',{'P':(absolute,''),'Center':(center,''),'Scale':(scale,'')},
              'return WSDemote(WSSubtract(LWCP, WSPromote(float3(Center.xy, 0.0)))).xy*Scale;',unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    samples={}
    for i,role in enumerate(('base_color','normal','surface')):
        samples[role]=build_volcanic_sample(mat,'PillarObsidian'+role,maps[role],uv,i*400,
            unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if role=='normal' else
            unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if role=='base_color' else
            unreal.MaterialSamplerType.SAMPLERTYPE_MASKS,
            scale,absolute,normal,scalar(1),center)
    color=custom('Pillar obsidian body',{'Color':(samples['base_color'],'RGB')},
                 'return Color*float3(4.2,3.5,5.0);',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    rough=custom('Pillar polished faces and rough fractures',{'Surface':(samples['surface'],'RGB')},
                 'return lerp(0.52,0.14,1-smoothstep(0.20,0.52,Surface.r));',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    spec=custom('Pillar dielectric glass response',{'Surface':(samples['surface'],'RGB')},
                'return lerp(0.08,0.52,1-smoothstep(0.20,0.52,Surface.r));',
                unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    weather.compose_wet_only(mat,color,'',f'{runtime_root}/MF_AcSurfaceWeather',
        f'{runtime_root}/MPC_AcWorld',coverage,dry_roughness_source=rough,dry_specular_source=spec)
    wet_normal=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_NORMAL)
    combined=custom('Pillar fracture and weather normals',{'Fracture':(samples['normal'],'RGB'),'Weather':(wet_normal,'')},
        'return normalize(float3(Fracture.xy+Weather.xy,Fracture.z*Weather.z));',
        unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    mel.connect_material_property(combined,'',unreal.MaterialProperty.MP_NORMAL)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mat.set_editor_property('used_with_static_mesh',True)
    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mat)
    return mat
