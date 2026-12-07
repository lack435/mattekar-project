"""Save the accepted tundra kit and painted terrain permutations before play."""
from pathlib import Path
import sys

import unreal as u


def author(payload):
    sys.path.insert(0, str(Path(__file__).parent))
    from author_tundra_region import SHARED, ROOT, ASSETS, EDIT, promote_material, save, save_slate
    from material_graph_edit import require_no_play_session
    from preview_tundra_cover import WIND_RESPONSE, colony_levels, colony_material, cover_levels
    from preview_tundra_slate import paint_variant

    require_no_play_session("Saving tundra cover")
    payload = Path(payload)
    names = ("ForkedLichen", "PaleLichen", "BranchLichen", "PocketWillow", "PocketThicket",
             "MossMat", "TrailingWillow", "HollowSedge", "FloweringCotton")
    plants = cover_levels(payload / "tundra_pocket_shrubs.json", (3, 4, 6))
    plants.update(cover_levels(payload / "tundra_hollow_sedge.json", (7, 8)))
    lichen = promote_material(colony_material(payload / "tundra_lichen_moss.png", SHARED), "M_TundraForkedLichen")
    base = u.load_asset("/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage")
    for kind, name in enumerate(names):
        if kind in plants:
            levels = plants[kind]
            path = SHARED + "/MI_Tundra" + name
            material = (u.load_asset(path) if ASSETS.does_asset_exist(path) else
                        u.AssetToolsHelpers.get_asset_tools().create_asset("MI_Tundra"+name, SHARED,
                            u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew()))
            EDIT.set_material_instance_parent(material, base)
            archetype, height, offset = WIND_RESPONSE[kind]
            for parameter, value in dict(BiomeRooted=1., BiomeRootHeightCm=height, BiomeMaximumOffsetCm=offset,
                                         BiomeMotionArchetype=archetype, BiomeMotionStrength=1.).items():
                EDIT.set_material_instance_scalar_parameter_value(material, parameter, value)
            EDIT.update_material_instance(material)
            save(material)
        else:
            levels = colony_levels((0, 1, 2, 5).index(kind))
            material = lichen
        save_slate("SM_Tundra"+name, levels, [len(level.triangles)//3 for level in levels], material,
                   100 if kind in plants else 200)
    master = None
    for quality in ("Off", "Low", "High", "Ultra"):
        native = u.load_asset(SHARED + "/MI_TundraTerrain_NoVolcanic_" + quality)
        trial = paint_variant(native)
        if not master:
            master = promote_material(trial.get_base_material(), "M_TundraPaint")
        for family in ("Common", "NoVolcanic"):
            name = "MI_TundraPaint_" + family + "_" + quality
            path = SHARED + "/" + name
            variant = (u.load_asset(path) if ASSETS.does_asset_exist(path) else
                       u.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, SHARED, native))
            EDIT.set_material_instance_parent(variant, master)
            EDIT.set_material_instance_scalar_parameter_value(variant, "TundraContactDetailUvScale",
                                                              1/145 if family == "Common" else 0.)
            EDIT.update_material_instance(variant)
            if errors := u.AcHoltburgPreviewLibrary.verify_material_shader_maps(variant):
                raise RuntimeError(str(errors))
            save(variant)
    print("Saved nine tundra cover meshes and eight terrain permutations in " + ROOT)


if __name__ == "__main__":
    author(sys.argv[1])
