"""Re-compose every saved vegetation wet film from AcVegetationWeatherCode.h.

Run in the editor (not during PIE) after changing a custom node's wrapper or
inputs, or to migrate tree masters built before the shared rain film:

    py "<repo>/ue/Tools/recompose_vegetation_weather.py"

Tree nodes include /Plugin/AcBridge/Private/AcTreeRainFilm.ush. Changes to the
function body alone invalidate the shaders without a material re-save.

It finds the masters that hold the film node by scanning Content for the node's description
(scratch auditions under _LocalArtAuditions are skipped), keeps the film each already has (tree
or grass, and for grass the glossy dressing lobe or the foliage lobe), with the biome stone and bark
masters always on the dressing lobe (#3816) and the bark-less tree masters in ALL_LEAF always on the
leaf film, then saves the masters whose code changed or whose tier gate it moved off stale dry shading
(#8229). Review the
result with git; composing also touches the graph, so there is no in-session dry run.
"""

import os

import unreal

MARKER = b"Vegetation moving water film"
DRESSING = {"M_BiomeBark", "M_BiomeStone", "M_BiomeTundraStone", "M_ShrubStone"}
# GrassWetDressing's specular line: stone masters copied from the biome stone (M_MountainSlate,
# M_TundraSlate) carry the dressing lobe under their own names.
DRESSING_LOBE = "WetSpecular = lerp(DrySpecular, 0.75, Film);"
# Tree masters with no bark: their vertex colour is a pigment or white, not a leaf mask, so the
# colour rule read their fronds as bark and gave them the glossy bark film.
ALL_LEAF = {"M_AcademyFern", "M_AcademyRosette", "M_AcademyYellowFlower", "M_CandethCanopyLeaf",
            "M_CandethSunlitLeaf", "M_ForestTallFern", "M_GiantFern", "M_ShorelineCattails",
            "M_SwampGreenSprayLeaves", "M_SwampYellowSprayLeaves",
            "M_WaterOvalSprayLeaves", "M_RedBoleSprayLeaves"}
ALL_LEAF_LINE = "float Leaf = 1.0; // AllLeaf"


def film_nodes(material):
    return [e for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
            if e.get_outer() == material and e.get_editor_property("description") == MARKER.decode()]


def candidate_paths(content_dir):
    for root, dirs, files in os.walk(content_dir):
        dirs[:] = [d for d in dirs if d != "_LocalArtAuditions"]
        for name in files:
            if not name.endswith(".uasset"):
                continue
            path = os.path.join(root, name)
            with open(path, "rb") as handle:
                if MARKER not in handle.read():
                    continue
            relative = os.path.relpath(path, content_dir).replace("\\", "/")[:-len(".uasset")]
            yield "/Game/%s.%s" % (relative, os.path.basename(relative))


def main():
    library = unreal.AcSurfaceMaterialGeneratorLibrary
    changed, unchanged, failed = [], [], []
    for path in sorted(candidate_paths(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()))):
        material = unreal.load_asset(path)
        nodes = film_nodes(material) if isinstance(material, unreal.Material) else []
        if len(nodes) != 1:
            failed.append("%s (%d film nodes)" % (path, len(nodes)))
            continue
        before = nodes[0].get_editor_property("code")
        # A stale tier gate (#8229) is repaired by composing without changing the film's code.
        weather = unreal.AcWorldMaterialWeatherLibrary
        stale = weather.has_stale_vegetation_off_tier(material)
        tree = "BarkWet" in before
        foliage = not tree and material.get_name() not in DRESSING and DRESSING_LOBE not in before
        all_leaf = tree and (material.get_name() in ALL_LEAF or ALL_LEAF_LINE in before)
        if not library.compose_vegetation_weather(material, tree, foliage, all_leaf):
            failed.append(path)
            continue
        repaired = stale and not weather.has_stale_vegetation_off_tier(material)
        if not repaired and film_nodes(material)[0].get_editor_property("code") == before:
            unchanged.append(path)
            continue
        changed.append("%s (%s)" % (path, ("leaf tree" if all_leaf else "tree") if tree else "foliage" if foliage else "dressing"))
        unreal.MaterialEditingLibrary.recompile_material(material)
        unreal.EditorAssetLibrary.save_loaded_asset(material, False)
    for line in changed:
        unreal.log("recompose_vegetation_weather: changed %s" % line)
    for line in failed:
        unreal.log_error("recompose_vegetation_weather: FAILED %s" % line)
    unreal.log_warning("recompose_vegetation_weather: %d changed, %d unchanged, %d failed" % (
        len(changed), len(unchanged), len(failed)))


main()
