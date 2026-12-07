"""Saved copies of accepted plaster with the fitted roundel aperture mask."""
from pathlib import Path
import uuid
import unreal
from material_graph_edit import batch,mesh_position,quiet


def prepare(finishes):
    root=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/BuildingF38'
    destination='/Game/Mattekar/Rendition/WorldArt/Gharundim/BuildingF38'
    mel=unreal.MaterialEditingLibrary
    result={}
    for role in ('plaster','rough_plaster'):
        source=finishes[role]
        assert isinstance(source,unreal.Material),'Expected saved plaster master'
        material=unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
            'M_'+role,'/Game/_LocalArtAuditions/F38Build_'+uuid.uuid4().hex[:8],source)
        with batch(material) as graph:
            quiet(material,'blend_mode',unreal.BlendMode.BLEND_MASKED)
            old=mel.get_material_property_input_node(material,unreal.MaterialProperty.MP_OPACITY_MASK)
            mask=mel.create_material_expression(material,unreal.MaterialExpressionCustom)
            quiet(mask,'description','F38 fitted round shutter openings')
            quiet(mask,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            pin=unreal.CustomInput();quiet(pin,'input_name','Model');quiet(mask,'inputs',[pin])
            quiet(mask,'code',(root/'shutter_mask.hlsl').read_text(encoding='ascii'))
            world=mel.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
            model=mesh_position(material,world)
            assert mel.connect_material_expressions(model,'',mask,'Model')
            output=mask
            if old:
                output=mel.create_material_expression(material,unreal.MaterialExpressionMultiply)
                assert mel.connect_material_expressions(old,'',output,'A')
                assert mel.connect_material_expressions(mask,'',output,'B')
            assert mel.connect_material_property(output,'',unreal.MaterialProperty.MP_OPACITY_MASK)
        errors=list(graph.errors)+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
        if errors:raise RuntimeError('; '.join(errors))
        if role=='rough_plaster':
            from material_weather_intent import exempt
            exempt(material,'interior')
        from import_cottage_props import promote
        result['shutter_'+role]=promote(material,destination+'/M_shutter_'+role)
    return result
