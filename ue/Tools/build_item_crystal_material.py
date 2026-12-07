"""Build M_ItemCrystal, the Remastered crystal: the material AcItemReplacement draws a payload's parts with where they
stand in for a translucent retail surface (an Atlan crystal, the Assault set's limbs, the Weeping gems).

Retail draws those crystals as a flat 75-90% opaque tint. This is lit glass instead, from the payload's own maps:
forward-shaded translucency so the facets catch sharp highlights, opacity rising from the clear face to near-solid
edges (Fresnel), and a glowing core in the crystal's colour. AcItemReplacement seeds FaceOpacity and GlowScale from
the retail surface; the rest are the look's defaults.

Run in UE with PIE stopped: py <absolute path to this file>.
"""
import importlib
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_creature_pilot_material as pbr
from material_graph_edit import batch, quiet, clear_expressions
# The editor's interpreter keeps sys.modules across runs; use the helper's current source.
importlib.reload(pbr)

NAME = 'M_ItemCrystal'


def build():
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    edit = unreal.MaterialEditingLibrary
    neutral = pbr.neutral_data_texture()
    material = unreal.load_asset(pbr.ROOT + '/' + NAME)
    if material is None:
        material = tools.create_asset(NAME, pbr.ROOT, unreal.Material, unreal.MaterialFactoryNew())
    # One batch: the graph compiles once, complete, when it ends (#2547).
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        # Forward shading lights each translucent pixel with the scene's lights and reflections, so facets glint.
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        # The payload winding is the opaque master's: two-sided, with the normal turned to the visible side.
        quiet(material, 'two_sided', True)
        quiet(material, 'tangent_space_normal', False)
        samples, facing, _, colour = pbr.authored_pbr_graph(material, neutral)
        if not edit.connect_material_property(colour, '', unreal.MaterialProperty.MP_BASE_COLOR):
            raise RuntimeError('Failed base colour connection')
        if not edit.connect_material_property(facing, '', unreal.MaterialProperty.MP_NORMAL):
            raise RuntimeError('Failed normal connection')
        # Polished, non-metal: Meshy's roughness map scaled down, a full dielectric highlight.
        roughness = pbr.node(material, unreal.MaterialExpressionMultiply, 40, 440)
        pbr.wire(samples['RoughnessMap'], 'R', roughness, 'A')
        pbr.wire(pbr.scalar(material, 'CrystalRoughness', 0.35, -220, 520), '', roughness, 'B')
        metallic = pbr.node(material, unreal.MaterialExpressionConstant, 40, 600)
        for prop, source in ((unreal.MaterialProperty.MP_ROUGHNESS, roughness),
                             (unreal.MaterialProperty.MP_METALLIC, metallic),
                             (unreal.MaterialProperty.MP_SPECULAR,
                              pbr.scalar(material, 'CrystalSpecular', 0.6, 40, 680))):
            if not edit.connect_material_property(source, '', prop):
                raise RuntimeError('Failed material property: ' + str(prop))
        # 0 face-on, 1 at the silhouette, by the shaded (mapped) normal so each facet has its own.
        fresnel = pbr.node(material, unreal.MaterialExpressionFresnel, 560, 760)
        pbr.wire(facing, '', fresnel, 'Normal')
        pbr.wire(pbr.scalar(material, 'EdgeExponent', 2.5, 360, 760), '', fresnel, 'ExponentIn')
        pbr.wire(pbr.scalar(material, 'EdgeReflect', 0.0, 360, 840), '', fresnel, 'BaseReflectFractionIn')
        opacity = pbr.node(material, unreal.MaterialExpressionLinearInterpolate, 800, 760)
        pbr.wire(pbr.scalar(material, 'FaceOpacity', 0.5, 600, 920), '', opacity, 'A')
        pbr.wire(pbr.scalar(material, 'EdgeOpacity', 0.95, 600, 1000), '', opacity, 'B')
        pbr.wire(fresnel, '', opacity, 'Alpha')
        if not edit.connect_material_property(opacity, '', unreal.MaterialProperty.MP_OPACITY):
            raise RuntimeError('Failed opacity connection')
        # A core glow in the crystal's own colour, fading toward the edges, where the highlights read instead.
        falloff = pbr.node(material, unreal.MaterialExpressionLinearInterpolate, 800, 1100)
        one = pbr.node(material, unreal.MaterialExpressionConstant, 600, 1100)
        one.set_editor_property('r', 1.0)
        pbr.wire(one, '', falloff, 'A')
        pbr.wire(pbr.scalar(material, 'EdgeGlow', 0.35, 600, 1180), '', falloff, 'B')
        pbr.wire(fresnel, '', falloff, 'Alpha')
        tint = pbr.node(material, unreal.MaterialExpressionMultiply, 800, 1260)
        pbr.wire(colour, '', tint, 'A')
        pbr.wire(pbr.scalar(material, 'GlowScale', 0.0, 600, 1260), '', tint, 'B')
        core = pbr.node(material, unreal.MaterialExpressionMultiply, 1000, 1180)
        pbr.wire(tint, '', core, 'A')
        pbr.wire(falloff, '', core, 'B')
        # The occupant ambient the retail crystal it stands in for gets (pbr.occupant_ambient, #3204).
        emissive = pbr.node(material, unreal.MaterialExpressionAdd, 1200, 1220)
        pbr.wire(core, '', emissive, 'A')
        pbr.wire(pbr.occupant_ambient(material, colour), '', emissive, 'B')
        if not edit.connect_material_property(emissive, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Failed emissive connection')
    if graph.errors:
        raise RuntimeError('Crystal material compile failed: ' + str(graph.errors))
    unreal.EditorAssetLibrary.save_loaded_asset(material)
    print('ITEM_CRYSTAL_MASTER_READY ' + material.get_path_name())


if __name__ == '__main__':
    build()
