"""Shared Gharu'ndim worked finishes, reconstructed from the public recipe."""
import unreal

from material_graph_edit import batch, interpolated, quiet, mesh_position, surface_node
from material_weather_intent import exempt
import authored_roof_weather as weather


def expression(material, kind, **values):
    node=unreal.MaterialEditingLibrary.create_material_expression(material,kind)
    for key,value in values.items():
        quiet(node,key,value)
    return node


def native_timber(material,textures):
    editing=unreal.MaterialEditingLibrary
    prop=unreal.MaterialProperty
    nodes={}
    for channel,sampler in (('base',unreal.MaterialSamplerType.SAMPLERTYPE_COLOR),
                            ('normal',unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL),
                            ('orm',unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)):
        node=expression(material,unreal.MaterialExpressionTextureSample)
        node.set_editor_property('texture',textures['timber_'+channel])
        node.set_editor_property('sampler_type',sampler)
        nodes[channel]=node
    editing.connect_material_property(nodes['base'],'RGB',prop.MP_BASE_COLOR)
    editing.connect_material_property(nodes['normal'],'RGB',prop.MP_NORMAL)
    for channel,output in (('r',prop.MP_AMBIENT_OCCLUSION),('g',prop.MP_ROUGHNESS),('b',prop.MP_METALLIC)):
        mask=expression(material,unreal.MaterialExpressionComponentMask,
                        r=channel=='r',g=channel=='g',b=channel=='b',a=False)
        editing.connect_material_expressions(nodes['orm'],'RGB',mask,'')
        editing.connect_material_property(mask,'',output)


def finish(directory,role,row,textures):
    editing=unreal.MaterialEditingLibrary
    prop=unreal.MaterialProperty
    material=unreal.new_object(unreal.Material)
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True)
        if row.get('hidden'):
            quiet(material,'blend_mode',unreal.BlendMode.BLEND_MASKED)
            zero=expression(material,unreal.MaterialExpressionConstant,r=0.)
            editing.connect_material_property(zero,'',prop.MP_OPACITY_MASK)
            exempt(material,'marker')
        elif row.get('native_timber'):
            native_timber(material,textures)
        else:
            quiet(material,'tangent_space_normal',False)
            world=expression(material,unreal.MaterialExpressionWorldPosition)
            # Interpolated: finishes derive their face frames from ddx/ddy of Model.
            position=interpolated(material,mesh_position(material,world))
            vertex=expression(material,unreal.MaterialExpressionVertexColor)
            normal=expression(material,unreal.MaterialExpressionVertexNormalWS)
            local=expression(material,unreal.MaterialExpressionTransform,
                             transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                             transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
            editing.connect_material_expressions(normal,'',local,'')
            semantics={'Model':position,'ModelNormal':local,'Vertex':vertex,'Packing':(vertex,'A')}
            bindings={}
            for key,value in row['inputs'].items():
                if isinstance(value,dict) and 'semantic' in value:
                    semantic=value['semantic']
                    if semantic=='View':
                        camera=expression(material,unreal.MaterialExpressionCameraVectorWS)
                        view=expression(material,unreal.MaterialExpressionTransform,
                            transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                            transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
                        editing.connect_material_expressions(camera,'',view,'')
                        bindings[key]=view
                    elif semantic=='CameraDistance':
                        camera=expression(material,unreal.MaterialExpressionCameraPositionWS)
                        distance=expression(material,unreal.MaterialExpressionDistance)
                        editing.connect_material_expressions(camera,'',distance,'A')
                        editing.connect_material_expressions(world,'',distance,'B')
                        bindings[key]=distance
                    elif semantic=='HighQualityDepth':
                        high=expression(material,unreal.MaterialExpressionConstant,r=value['metres'])
                        low=expression(material,unreal.MaterialExpressionConstant,r=0.)
                        gate=expression(material,unreal.MaterialExpressionStaticSwitchParameter,
                                        parameter_name='SurfaceTierHigh',default_value=True)
                        if not (editing.connect_material_expressions(high,'',gate,'True') and
                                editing.connect_material_expressions(low,'',gate,'False')):
                            raise RuntimeError('Cannot connect authored depth tier gate')
                        bindings[key]=gate
                    else:
                        bindings[key]=semantics[semantic]
                elif isinstance(value,dict):
                    node=expression(material,unreal.MaterialExpressionTextureObject)
                    node.set_editor_property('texture',textures[value['texture']])
                    bindings[key]=node
                elif isinstance(value,list):
                    bindings[key]=expression(material,unreal.MaterialExpressionConstant3Vector,
                                             constant=unreal.LinearColor(*value,1))
                else:
                    bindings[key]=expression(material,unreal.MaterialExpressionConstant,r=value)
            outputs=surface_node(material,(directory/row['shader']).read_text(encoding='ascii'),bindings,
                                 [('Base',3),('Roughness',1),('Normal',3),('Occlusion',1)])
            for name,output in (('Base',prop.MP_BASE_COLOR),('Roughness',prop.MP_ROUGHNESS),('Occlusion',prop.MP_AMBIENT_OCCLUSION)):
                editing.connect_material_property(outputs[name],'',output)
            transformed=expression(material,unreal.MaterialExpressionTransform,
                                   transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
                                   transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
            editing.connect_material_expressions(outputs['Normal'],'',transformed,'')
            editing.connect_material_property(transformed,'',prop.MP_NORMAL)
            if row.get('mask'):
                quiet(material,'blend_mode',unreal.BlendMode.BLEND_MASKED)
                pin=unreal.CustomInput();pin.set_editor_property('input_name','Model')
                mask=expression(material,unreal.MaterialExpressionCustom,code=row['mask'],inputs=[pin],
                                output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1)
                editing.connect_material_expressions(position,'',mask,'Model')
                editing.connect_material_property(mask,'',prop.MP_OPACITY_MASK)
        if not row.get('hidden'):
            for output,value in ((prop.MP_SPECULAR,row.get('specular',.25)),(prop.MP_METALLIC,row.get('metallic',0))):
                node=expression(material,unreal.MaterialExpressionConstant,r=value)
                editing.connect_material_property(node,'',output)
            # Native coverage decides which exterior faces are exposed. The
            # open arcade ceiling band stays sheltered under its native roof.
            weather_role=row.get('weather_role',role)
            # weather_response names the response outright where the role name does not say it.
            response=row.get('weather_response') or (weather.PLASTER if 'plaster' in weather_role else weather.OAK if 'timber' in weather_role else weather.IRON if 'iron' in weather_role else weather.STONE)
            if row.get('weather_exemption'):
                exempt(material,row['weather_exemption'])
            else:
                weather.compose_exterior(material,{'response':response})
    if compiled.errors:
        raise RuntimeError(role+': '+str(compiled.errors))
    return material
