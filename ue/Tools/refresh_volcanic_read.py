"""Apply the combined volcanic read (volcanic_combined_read) to every saved terrain master, outside PIE.

A fresh terrain build applies the same pass. Every master and its instances are checked before any
master is saved, so a failure leaves the saved set as it was. Running it again changes nothing.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, require_no_play_session
from refresh_settled_snow import terrain_masters
from refresh_terrain_enhancement import variant_instances
import volcanic_combined_read


def refresh(names=()):
    """Refresh every terrain master, or only those whose asset name is in `names`."""
    require_no_play_session("Refreshing the volcanic ground read")
    library = unreal.AcHoltburgPreviewLibrary
    ready = []
    for path in terrain_masters():
        if names and path.rsplit("/", 1)[1] not in names:
            continue
        master = unreal.load_asset(path)
        with batch(master) as build:
            volcanic_combined_read.apply(master)
        if build.errors:
            raise RuntimeError(f"{path}: {build.errors}")
        materials = [master, *variant_instances(path)]
        library.submit_material_shader_maps(materials)
        ready.append((master, materials))
    for master, materials in ready:
        for material in materials:
            errors = list(library.verify_material_shader_maps(material) or [])
            if errors:
                raise RuntimeError(f"{material.get_path_name()}: {errors}")
    for master, materials in ready:
        if not unreal.EditorAssetLibrary.save_loaded_asset(master, only_if_is_dirty=False):
            raise RuntimeError("Cannot save " + master.get_path_name())
        print("VOLCANIC_READ_SAVED", master.get_name(), "materials", len(materials))


if __name__ == "__main__":
    refresh(sys.argv[1:])
