"""Saved F06 canvas: shared authored textures, weather field and pinned panel billow."""
import unreal
from material_graph_edit import batch, mesh_position, quiet, surface_node
from canvas_pavilion_material import add_cloth_motion


def material(source):
    mat=unreal.new_object(unreal.Material)
    mel=unreal.MaterialEditingLibrary
    with batch(mat) as graph:
        for key,value in dict(two_sided=True,tangent_space_normal=False,used_with_instanced_static_meshes=True).items():
            quiet(mat,key,value)
        def node(cls):
            return mel.create_material_expression(mat,cls)
        def link(a,b,pin,output=''):
            if not mel.connect_material_expressions(a,output,b,pin):
                raise RuntimeError('Tent material connection '+pin)
        colour=node(unreal.MaterialExpressionVertexColor)
        tint=node(unreal.MaterialExpressionAppendVector)
        link(colour,tint,'A');link(colour,tint,'B','A')
        bindings=dict(Tint=tint,UV=node(unreal.MaterialExpressionTextureCoordinate),
                      P=node(unreal.MaterialExpressionWorldPosition),
                      NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
                      Camera=node(unreal.MaterialExpressionCameraVectorWS))
        rest=node(unreal.MaterialExpressionWorldPosition)
        quiet(rest,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        bindings['RestP']=rest
        bindings['ModelP']=mesh_position(mat,rest)
        rendition='/Game/Mattekar/Rendition/'
        for name,path in dict(WoodBase='Holtburg/Town/TraderShack/T_Rough_base',
                              LinenBase='Holtburg/Town/CanvasPavilion/T_LinenBase',
                              CanvasBase='WorldArt/WeddingPavilion/T_CanvasBase',
                              ThatchBase='Holtburg/Grocer/T_Thatch_base').items():
            texture=unreal.load_asset(rendition+path)
            if not texture:
                raise RuntimeError('Missing shared authored texture '+path)
            binding=node(unreal.MaterialExpressionTextureObject)
            binding.set_editor_property('texture',texture)
            bindings[name]=binding
        outputs=[('Colour',3),('Normal',3),('Roughness',1),('Metallic',1),('AO',1),('Emission',3)]
        channels=surface_node(mat,(source/'surface.hlsl').read_text(encoding='ascii'),bindings,outputs)
        for key,prop in [('Colour','MP_BASE_COLOR'),('Normal','MP_NORMAL'),('Roughness','MP_ROUGHNESS'),
                         ('Metallic','MP_METALLIC'),('AO','MP_AMBIENT_OCCLUSION')]:
            mel.connect_material_property(channels[key],'',getattr(unreal.MaterialProperty,prop))
        spec=node(unreal.MaterialExpressionConstant);quiet(spec,'r',.18)
        mel.connect_material_property(spec,'',unreal.MaterialProperty.MP_SPECULAR)
        add_cloth_motion(mat,tint,bindings,source/'wind.hlsl')
        import canvas_pavilion_weather
        canvas_pavilion_weather.compose(mat)
        # F06 has a separate outer owner; its cloth UVs span 0..1.
        masks=[e for e in mel.get_material_expressions(mat)
               if isinstance(e,unreal.MaterialExpressionCustom)
               and str(e.get_editor_property('description'))=='Only exposed canvas and its hem absorb rain']
        if len(masks)!=1:
            raise RuntimeError('Missing canvas exterior weather mask')
        quiet(masks[0],'code','float Role=floor(RoleValue*10+.5); return Exterior*(Role==1 || Role==6 ? 1 : 0);')
    errors=list(graph.errors)+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat))
    if errors:
        raise RuntimeError('; '.join(errors))
    return mat
