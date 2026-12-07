"""Accepted log-cottage finishes shared by preview and permanent import."""
from pathlib import Path
import unreal
from preview_holtburg_tavern_patch import material
from material_graph_edit import quiet


def log_material(source, sheltered):
    wood = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_floor_base')
    if not wood:
        raise RuntimeError('Missing accepted wood plate')
    def finish(result):
        editing = unreal.MaterialEditingLibrary
        normal = editing.create_material_expression(result,unreal.MaterialExpressionVertexNormalWS)
        for node in editing.get_material_expressions(result):
            if isinstance(node,unreal.MaterialExpressionCustom):
                pin = unreal.CustomInput()
                pin.set_editor_property('input_name','MeshNormal')
                quiet(node,'inputs',[*node.get_editor_property('inputs'),pin])
                editing.connect_material_expressions(normal,'',node,'MeshNormal')
        if not sheltered:
            from fortification_weather import compose
            payload = Path(unreal.Paths.project_dir()).resolve()/'SourceArt/Mattekar/Rendition/WorldArt/SharedFortifications'
            compose(result,payload)
            for node in editing.get_material_expressions(result):
                if isinstance(node,unreal.MaterialExpressionCustom):
                    quiet(node,'code',node.get_editor_property('code').replace('floor(UV.x+.0001)','2.0'))
    result = material({'floor':{'base':wood}},source/'logs.hlsl',2,extend=finish)
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if problems:
        raise RuntimeError('Log finish: '+'; '.join(problems))
    return result

