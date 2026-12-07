"""Audition a tundra_outcrop_trial manifest in PIE, or pass restore to remove it."""
from collections import defaultdict
import json
from pathlib import Path
import runpy
import sys

import unreal


TAG = "MattekarTundraOutcropTrial"


def piece_transform(piece, offset):
    rotation = unreal.MathLibrary.make_rot_from_xz(
        unreal.Vector(*piece["forward"]), unreal.Vector(*piece["up"]))
    return unreal.Transform(location=unreal.Vector(*piece["absolute_cm"]) - offset,
                            rotation=rotation, scale=unreal.Vector(*([piece["scale"]] * 3)))


def preview(source, meshes=None):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError("Start PIE before auditioning a tundra outcrop")
    previous = unreal.GameplayStatics.get_all_actors_with_tag(world, TAG)
    ground = runpy.run_path(str(Path(__file__).with_name("preview_tundra_contact_ground.py")))
    if source == "restore":
        ground["restore"]()
        for actor in previous:
            actor.destroy_actor()
        return
    manifest = json.loads(Path(source).read_text(encoding="ascii"))
    pieces = manifest["pieces"]
    if not pieces:
        raise ValueError("Empty tundra trial")
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    offset = unreal.Vector(origin.x, origin.y, origin.z)
    batches = defaultdict(list)
    for piece in pieces:
        batches[piece["mesh"]].append(piece_transform(piece, offset))
    created = []
    try:
        for name, transforms in batches.items():
            mesh = (meshes or {}).get(name) or unreal.load_asset("/Game/Mattekar/Rendition/Biome/P2/" + name)
            if not mesh:
                raise RuntimeError("Missing tundra mesh " + name)
            batch = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, transforms, False, -1)
            if not batch:
                raise RuntimeError("Could not place " + name)
            actor = batch.get_owner()
            created.append(actor)
            actor.tags = [TAG]
            batch.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
            if batch.get_instance_count() != len(transforms):
                raise RuntimeError("Incomplete tundra preview batch")
        ground["apply"](world, manifest)
    except Exception:
        for actor in created:
            actor.destroy_actor()
        raise
    for actor in previous:
        actor.destroy_actor()
    print(f"Tundra trial placed {len(pieces)} instances in {len(created)} batches")


if __name__ == "__main__":
    preview(sys.argv[1])
