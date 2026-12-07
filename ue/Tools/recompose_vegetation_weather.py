"""Re-compose every saved vegetation wet film from AcVegetationWeatherCode.h.

Run in the editor (not during PIE) after changing the vegetation wet shaders:

    py "<repo>/ue/Tools/recompose_vegetation_weather.py"

It finds the masters that hold the film node by scanning Content for the node's description
(scratch auditions under _LocalArtAuditions are skipped), keeps the film each already has (tree
or grass), composes the biome stone and bark masters with the glossy dressing lobe and every other
grass film with the foliage lobe (#3816), then saves the masters whose code changed. Review the
result with git; composing also touches the graph, so there is no in-session dry run.
"""

import os

import unreal

MARKER = b"Vegetation moving water film"
DRESSING = {"M_BiomeBark", "M_BiomeStone", "M_BiomeTundraStone", "M_ShrubStone"}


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
        tree = "Color.r" in before
        foliage = not tree and material.get_name() not in DRESSING
        if not library.compose_vegetation_weather(material, tree, foliage):
            failed.append(path)
            continue
        if film_nodes(material)[0].get_editor_property("code") == before:
            unchanged.append(path)
            continue
        changed.append("%s (%s)" % (path, "tree" if tree else "foliage" if foliage else "dressing"))
        unreal.MaterialEditingLibrary.recompile_material(material)
        unreal.EditorAssetLibrary.save_loaded_asset(material, False)
    for line in changed:
        unreal.log("recompose_vegetation_weather: changed %s" % line)
    for line in failed:
        unreal.log_error("recompose_vegetation_weather: FAILED %s" % line)
    unreal.log_warning("recompose_vegetation_weather: %d changed, %d unchanged, %d failed" % (
        len(changed), len(unchanged), len(failed)))


main()
