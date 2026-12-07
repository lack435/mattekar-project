"""Build the accepted painted-paper, timber and brass screen surface."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from material_graph_edit import batch, quiet
from material_weather_intent import exterior
import authored_roof_weather as weather


def build(source, texture):
    editing = unreal.MaterialEditingLibrary
    material = unreal.new_object(unreal.Material)
    with batch(material):
        quiet(material,'two_sided',False)
        quiet(material,'dithered_lod_transition',True)
        quiet(material,'used_with_instanced_static_meshes',True)
        def node(kind):
            return editing.create_material_expression(material,kind)
        def link(a,b,pin):
            if not editing.connect_material_expressions(a,'',b,pin):
                raise RuntimeError('Screen material connection failed: '+pin)
        uv = node(unreal.MaterialExpressionTextureCoordinate)
        role = node(unreal.MaterialExpressionVertexColor)
        tex = node(unreal.MaterialExpressionTextureObject)
        tex.set_editor_property('texture',texture)
        surface = node(unreal.MaterialExpressionCustom)
        quiet(surface,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        pins = []
        for name in ('UV','Role','Painting'):
            pin = unreal.CustomInput()
            quiet(pin,'input_name',name)
            pins.append(pin)
        quiet(surface,'inputs',pins)
        quiet(surface,'code',(source/'screen.hlsl').read_text(encoding='ascii'))
        quiet(surface,'description','Painted paper, stained timber and aged brass')
        for expression, name in ((uv,'UV'),(role,'Role'),(tex,'Painting')):
            link(expression,surface,name)
        for alpha, prop in ((False,unreal.MaterialProperty.MP_BASE_COLOR),
                            (True,unreal.MaterialProperty.MP_ROUGHNESS)):
            mask = node(unreal.MaterialExpressionComponentMask)
            for channel in ('r','g','b','a'):
                quiet(mask,channel,alpha if channel=='a' else not alpha)
            link(surface,mask,'')
            if not editing.connect_material_property(mask,'',prop):
                raise RuntimeError('Cannot bind screen material property')
        metal = node(unreal.MaterialExpressionCustom)
        pin = unreal.CustomInput()
        quiet(pin,'input_name','Role')
        quiet(metal,'inputs',[pin])
        quiet(metal,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        quiet(metal,'code','return Role.g>.5 ? .72 : 0.0;')
        link(role,metal,'Role')
        if not editing.connect_material_property(metal,'',unreal.MaterialProperty.MP_METALLIC):
            raise RuntimeError('Cannot bind screen brass response')
    # A placed screen can stand outdoors: the gated stage keeps it dry under a roof (#4596).
    exterior(material,weather.OAK)
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if problems:
        raise RuntimeError('Screen material compile failed: '+str(problems))
    return material
