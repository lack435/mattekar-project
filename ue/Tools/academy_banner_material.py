"""Striped pelt and solid fittings, driven by the shared pavilion cloth wind."""
from pathlib import Path

import unreal

from canvas_pavilion_material import add_cloth_motion
from hanging_cloth_motion import room_drift
from material_graph_edit import batch, clear_expressions, quiet
from volcanic_conifer_material import custom


def build(material, textures, recipe):
    editing = unreal.MaterialEditingLibrary
    with batch(material) as graph:
        clear_expressions(material)
        for name, value in dict(two_sided=True, used_with_instanced_static_meshes=True,
                dithered_lod_transition=True, shading_model=unreal.MaterialShadingModel.MSM_DEFAULT_LIT).items():
            quiet(material, name, value)

        def node(kind):
            return editing.create_material_expression(material, kind)

        def prop(source, target, output=''):
            if not editing.connect_material_property(source, output, target):
                raise RuntimeError('Cannot bind banner surface '+str(target))

        samples = {}
        for kind, sampler in (('Albedo', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR),
                ('Normal', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL),
                ('Roughness', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS),
                ('Mark', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)):
            sample = node(unreal.MaterialExpressionTextureSample)
            quiet(sample, 'texture', textures[kind])
            quiet(sample, 'sampler_type', sampler)
            samples[kind] = sample
        vertex_color = node(unreal.MaterialExpressionVertexColor)
        color = node(unreal.MaterialExpressionAppendVector)
        if not (editing.connect_material_expressions(vertex_color, '', color, 'A') and
                editing.connect_material_expressions(vertex_color, 'A', color, 'B')):
            raise RuntimeError('Cannot bind banner vertex roles')
        prefix = 'float Role=floor(Color.a*10+.5);float V=Color.r;'
        surface = recipe['surface']
        hide = 'float Gray=dot(Albedo,float3(.2126,.7152,.0722));float3 Hide=lerp(Albedo,Gray.xxx,'+str(float(surface['desaturation']))+')*float3('+','.join(str(float(v)) for v in surface['tint_linear'])+');'
        pigment = custom(material, 'Original striped pelt, iron and aged bronze', prefix+
            hide+'if(Role==1)return Hide*(1-.82*'+str(float(recipe['inverted_axe']['opacity']))+'*Mark);'
            'if(Role==2)return lerp(float3(.022,.025,.022),float3(.065,.058,.038),V);'
            'if(Role==3)return lerp(float3(.075,.045,.018),float3(.032,.085,.066),smoothstep(.35,.8,V));'
            'if(Role==5)return lerp(float3(.12,.15,.13),float3(.20,.22,.19),V);'
            'return float3(.045,.025,.012)*(1+.2*V);',
            [('Color', color, ''), ('Albedo', samples['Albedo'], 'RGB'),('Mark',samples['Mark'],'R')])
        prop(pigment, unreal.MaterialProperty.MP_BASE_COLOR)
        normal = custom(material, 'Pelt grain normal',
            'return floor(Color.a*10+.5)==1?Normal:float3(0,0,1);',
            [('Color', color, ''), ('Normal', samples['Normal'], 'RGB')])
        prop(normal, unreal.MaterialProperty.MP_NORMAL)
        for label, code, target in (
                ('Pelt roughness', 'return Role==1?Roughness:(Role==5?.42:.67);', unreal.MaterialProperty.MP_ROUGHNESS),
                ('Solid metal fittings', 'return Role==2||Role==3||Role==5?1:0;', unreal.MaterialProperty.MP_METALLIC),
                ('Restrained pelt specular', 'return Role==1?.22:.3;', unreal.MaterialProperty.MP_SPECULAR)):
            value = custom(material, label, prefix+code,
                [('Color', color, ''), ('Roughness', samples['Roughness'], 'R')],
                unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            prop(value, target)

        # Pavilion consumes sRGB-packed weight in R and linear role in A; the
        # mesh delivers its authored linear weight (#4143), so pack it here.
        tint = custom(material, 'Pavilion cloth vertex binding',
            'float R=Color.r;R=R<=.0031308?12.92*R:1.055*pow(R,1.0/2.4)-.055;'
            'return float4(R,0,0,Color.a);', [('Color', color, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        bindings = dict(UV=node(unreal.MaterialExpressionTextureCoordinate),
            P=node(unreal.MaterialExpressionWorldPosition), NormalWS=node(unreal.MaterialExpressionVertexNormalWS))
        wind = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/Holtburg/CanvasPavilion/pavilion-wind.hlsl'
        add_cloth_motion(material, tint, bindings, wind)
        motion = next(expression for expression in editing.get_material_expressions(material)
            if isinstance(expression, unreal.MaterialExpressionCustom)
            and expression.get_editor_property('description') == 'Pinned canvas follows weather gusts')
        scaled = custom(material, 'Heavy pelt wind allowance',
            'return Motion*'+str(float(recipe['maximum_wind_offset_cm'])/40.0)+';', [('Motion', motion, '')])
        prop(room_drift(material, scaled, tint), unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    if graph.errors:
        raise RuntimeError('Banner shader errors: '+str(graph.errors))
