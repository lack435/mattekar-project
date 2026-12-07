"""Author the shared canyon surface kit from Northern Direlands art-lab sources."""
from pathlib import Path
import runpy
import sys
from types import SimpleNamespace

import unreal as u


def author(source):
    tools = Path(__file__).parent
    sys.path.insert(0, str(tools))
    from canyon_terrain_material import terrain_variants
    from canyon_kit_assets import Packager

    root = "/Game/Mattekar/Rendition/WorldArt/NorthernDirelands"
    writer = Packager(root)
    world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    layout = dict(bounds=[0, 198, 0, 198], levels=list(range(12, 330, 15)), bench_m=0, phase=.84,
                  wash_gravel={}, pavement_region=dict(texture="CanyonPaint", slope_texture="CanyonBanks",
                  region_texture="CanyonWeight", revision="", slope_revision="", region_revision=""))
    recipe = runpy.run_path(str(source / "ground_material.py"), init_globals=dict(
        trial_layout=layout, mask_directory=source, author_world=world, continuous_chunk=True, shared_fields=True))
    master = writer.material(recipe["mat"], "Shared/M_Rock")
    for mode, suffix in ((3, "3"), (4, "4"), (-4, "N4")):
        instance = u.MaterialLibrary.create_dynamic_material_instance(world, master)
        instance.set_scalar_parameter_value("Shelf", mode)
        writer.material(instance, "Shared/MI_Rock_" + suffix)
    variants = terrain_variants(SimpleNamespace(recipe=recipe, path=Path("Shared"), packager=writer))
    if len(variants) != 4:
        raise ValueError("Missing native terrain shader variants")
    # The surface recipe also imports the pavement texture used by gravel.
    kit = runpy.run_path(str(tools / "preview_canyon_region.py"),
                         init_globals={"art_source": source, "kit_writer": writer})
    for kind, count in (("gold", 3), ("olive", 3), ("sage", 3), ("rust", 3), ("rosette", 3),
                        ("wood", 3), ("lichen", 3), ("gravel", 13), ("grass", 1), ("chips", 9)):
        for variant in range(count):
            kit["meshes"](kind, variant)


if __name__ == "__main__":
    _, _, params = u.SystemLibrary.parse_command_line(u.SystemLibrary.get_command_line())
    author(Path(params["CanyonSource"]))
