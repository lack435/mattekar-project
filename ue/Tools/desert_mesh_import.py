"""Install the authored normals, weather-ready materials and measured relief levels."""

import json
import unreal as u
import lod_budget

assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
lib = u.AcHoltburgPreviewLibrary


def save(item):
    if not assets.save_loaded_asset(item, only_if_is_dirty=False):
        raise RuntimeError("Cannot save " + item.get_path_name())


def install_mesh(root, source_folder, name, mat, distances, *, wind_cm=0):
    levels = []
    counts = []
    for level in range(len(distances) + 1):
        row = json.loads((source_folder / f"{name}_LOD{level}.json").read_bytes())
        counts.append(len(row["f"]) // 3)
        path = root + "/" + name if level == 0 else ""
        part = lib.create_prop_mesh(
            [u.Vector(*p) for p in row["p"]],
            row["f"],
            [u.LinearColor(*c, 1) if len(c) == 3 else u.LinearColor(*c) for c in row["c"]],
            [u.Vector2D(*t) for t in row["uv"]],
            [u.Vector(*p) for p in row["n"]],
            mat,
            path,
            u.AcPreviewVertexColorEncoding.AUTHORED,
        )
        if not part:
            raise RuntimeError(f"Bad {name} level {level}")
        levels.append(part)
    mesh = levels[0]
    for k, source in enumerate(levels[1:], 1):
        if editor.set_lod_from_static_mesh(mesh, k, source, 0, True) != k:
            raise RuntimeError(name)
    if wind_cm:
        for bound in ("positive_bounds_extension", "negative_bounds_extension"):
            mesh.set_editor_property(bound, u.Vector(wind_cm, wind_cm, wind_cm))
    # GPU-scene instances use 0.857 of the reference camera's plain distance.
    sizes = lod_budget.screen_sizes(
        mesh.get_bounds().sphere_radius, [distance / 0.857143 for distance in distances]
    )
    if not editor.set_lod_screen_sizes(mesh, sizes):
        raise RuntimeError(name)
    if mesh.get_material(0) != mat or [mesh.get_num_triangles(i) for i in range(len(levels))] != counts:
        raise RuntimeError("Lost surface or topology on " + name)
    save(mesh)
    print(name, counts, sizes, flush=True)
