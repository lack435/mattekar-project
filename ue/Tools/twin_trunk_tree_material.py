"""Build the accepted twin-trunk tree finish and stronger branch spring."""
from pathlib import Path
import unreal
from material_graph_edit import batch, quiet


def build(material):
    from autumn_birch_material import build as build_base
    editing=unreal.MaterialEditingLibrary
    with batch(material) as graph:
        build_base(material)
        expressions=editing.get_material_expressions(material)
        vertex=next(n for n in expressions if isinstance(n,unreal.MaterialExpressionVertexColor))
        changed=set()
        for node in expressions:
            if not isinstance(node,unreal.MaterialExpressionCustom):continue
            description=node.get_editor_property('description')
            if description=='Ivory bark with horizontal lenticels; autumn leaf veins':
                position=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
                local=editing.create_material_expression(material,unreal.MaterialExpressionTransformPosition)
                quiet(local,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
                quiet(local,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
                assert editing.connect_material_expressions(position,'',local,'')
                inputs=list(node.get_editor_property('inputs'))
                for name in ('LocalPosition','MotionMask'):
                    pin=unreal.CustomInput();quiet(pin,'input_name',name);inputs.append(pin)
                quiet(node,'inputs',inputs)
                assert editing.connect_material_expressions(local,'',node,'LocalPosition')
                assert editing.connect_material_expressions(vertex,'A',node,'MotionMask')
                quiet(node,'code',Path(__file__).with_name('twin_trunk_tree_fields.hlsl').read_text(encoding='ascii'))
                quiet(node,'description','Old corky swamp bark, damp moss and green leaf veins')
                changed.add('pigment')
            elif description=='Rooted branch spring turn':
                code=node.get_editor_property('code')
                original='.20*tanh(A/45.0)'
                if original not in code:raise RuntimeError('Base tree spring expression changed')
                quiet(node,'code',code.replace(original,'.30*tanh(A/28.0)'))
                changed.add('wind')
        if changed!={'pigment','wind'}:raise RuntimeError('Missing base tree material expressions')
    if graph.errors:raise RuntimeError('Twin-trunk tree shaders: '+str(graph.errors))
