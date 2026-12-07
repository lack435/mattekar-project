"""Build the accepted fieldstone finish from public inputs in a bounded frame."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art.temperate_tree_catalog import SHRUB_STONE_MATERIAL, validate_shrub_stone_surface


def build(source):
    validate_shrub_stone_surface(source)
    material = unreal.load_asset(SHRUB_STONE_MATERIAL)
    if not material:
        material = unreal.EditorAssetLibrary.duplicate_asset(
            '/Game/Mattekar/Rendition/Biome/P2/M_BiomeStone',SHRUB_STONE_MATERIAL)
    if not material:
        raise RuntimeError('Could not create the shrub stone master')
    editing = unreal.MaterialEditingLibrary
    nodes = [node for node in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
             if node.get_outer() == material and
             node.get_editor_property('description').startswith('Original layered fieldstone')]
    if len(nodes) != 1:
        raise RuntimeError('Shrub stone finish requires one fieldstone node')
    stone = nodes[0]
    position = next(node for node in unreal.ObjectIterator(unreal.MaterialExpressionWorldPosition)
                    if node.get_outer() == material)
    subtraction = next((node for node in unreal.ObjectIterator(unreal.MaterialExpressionSubtract)
                        if node.get_outer() == material and
                        node.get_editor_property('desc') == 'Stone bounded local frame'),None)
    if not subtraction:
        subtraction = editing.create_material_expression(material,unreal.MaterialExpressionSubtract,-420,-300)
        subtraction.set_editor_property('desc','Stone bounded local frame')
        origin = editing.create_material_expression(material,unreal.MaterialExpressionObjectPositionWS,-650,-300)
        assert editing.connect_material_expressions(position,'',subtraction,'A')
        assert editing.connect_material_expressions(origin,'',subtraction,'B')
    assert editing.connect_material_expressions(subtraction,'',stone,'PositionCm')
    stone.set_editor_property('code',(Path(source)/'shrub-stone.hlsl').read_text())
    editing.recompile_material(material)
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if problems:
        raise RuntimeError('Shrub stone shader compilation failed: '+str(problems))
    assert unreal.EditorAssetLibrary.save_loaded_asset(material,only_if_is_dirty=False)
    return material
