"""Check the shared saved Sanctuary FE assets and the current entry in fresh PIE."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

ROOT = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/"
PAYLOAD = Path(__file__).resolve().parents[1] / "SourceArt/Mattekar/Rendition/WorldArt/CragstoneStructures/SanctuaryFE"
AT = (570000, -366000, 200)
ROOM_BOUNDS = {
    "upper": ((-367.551, -355.819, 0), (366.369, 378.127, 395.775)),
    "entry": ((-140, 313.15, 0), (120, 400, 300)),
    "throat": ((-110, -340, -80), (90, 166, 0)),
    "descent": ((-110, -510, -520), (90, 166, -20)),
}


def xyz(value):
    return [value.x, value.y, value.z]


def saved():
    manifest = json.loads((PAYLOAD / "provenance.json").read_text(encoding="ascii"))
    assert manifest["spdx_license"] == "MIT" and manifest["family"] == "SanctuaryFE"
    for name, digest in manifest["files"].items():
        path = (PAYLOAD / name).resolve()
        assert path.is_relative_to(PAYLOAD) and hashlib.sha256(path.read_bytes()).hexdigest() == digest
    fit = json.loads((PAYLOAD / "reuse.fit.json").read_text(encoding="ascii"))
    report = dict(meshes={}, materials={})
    for identity, part in fit["mesh_reuse"].items():
        mesh = unreal.load_asset(part["mesh"])
        assert mesh and mesh.get_num_lods() == 4
        counts = [mesh.get_num_triangles(i) for i in range(4)]
        assert counts == part["triangles"] and all(mesh.get_num_sections(i) == 1 for i in range(4))
        report["meshes"][identity] = dict(asset=part["mesh"], triangles=counts,
            query_lod=mesh.get_editor_property("lod_for_collision"))
    for name in ("M_0", "M_1", "M_2"):
        material = unreal.load_asset(ROOT + name)
        assert material and not unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        report["materials"][name] = str(unreal.MaterialEditingLibrary.get_statistics(material))
    destination = Path(unreal.Paths.project_saved_dir()) / "SanctuaryFEValidation.json"
    from manifest_io import write_json_atomic
    write_json_atomic(destination, report, indent=2, encoding="ascii", trailing_newline=True)
    print("SANCTUARY_FE_SAVED_PASS", json.dumps(report))
    return report


def live(classic=False):
    from art_preview_session import TAG
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    assert world, "Start fresh PIE with the FE entrance streamed"
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    sources = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        assert not any(str(t) in (TAG, "SanctuaryFEEntranceTorchAudition") for t in actor.tags), "Retire auditions first"
        for source in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not source.static_mesh:
                continue
            absolute = source.get_world_location() + unreal.Vector(origin.x, origin.y, origin.z)
            if any(abs(a-b) > 1 for a, b in zip(xyz(absolute), AT)):
                continue
            if source.component_has_tag("AcSource_0x010010FE"):
                sources["exterior"] = source
                continue
            lo, hi = source.get_local_bounds()
            for name, bounds in ROOM_BOUNDS.items():
                if all(abs(a-b) < .1 for a, b in zip(xyz(lo) + xyz(hi), list(bounds[0]) + list(bounds[1]))):
                    assert name not in sources, "Ambiguous native room"
                    sources[name] = source
    assert set(sources) == {"exterior", *ROOM_BOUNDS}, "Stream all five promoted entry components"
    for name, source in sources.items():
        assert source.component_has_tag("CragstoneAuthoredBound"), name
        assert source.get_collision_enabled() == unreal.CollisionEnabled.QUERY_ONLY, name
        if name in ("exterior", "upper"):
            pieces = [c for c in source.get_children_components(False) if isinstance(c, unreal.StaticMeshComponent)
                      and c.component_has_tag("CragstoneAuthored")]
            assert len(pieces) == 1 and pieces[0].static_mesh.get_path_name().split(".")[0] == ROOT + "SM_" + name
            piece = pieces[0]
            assert all(abs(a-b) < .01 for a, b in zip(xyz(piece.get_editor_property("relative_location")), (0, 10, 0)))
            assert source.is_visible() == classic and piece.is_visible() != classic
            assert piece.get_editor_property("forced_lod_model") == 0
            assert piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) == unreal.CollisionResponseType.ECR_IGNORE
        else:
            assert source.is_visible()
            material = source.get_material(0)
            paths = []
            while material:
                paths.append(material.get_path_name())
                material = material.get_editor_property("parent") if isinstance(material, unreal.MaterialInstance) else None
            assert any(path.startswith(ROOT + "M_2") for path in paths) != classic
    upper = sources["upper"]
    parts = [c for c in upper.get_children_components(False) if isinstance(c, unreal.StaticMeshComponent)
             and c.static_mesh and c.static_mesh.get_name().startswith("SM_torch_")]
    assert len(parts) == 4 and any(p.static_mesh.get_name() == "SM_torch_rock_iron" for p in parts)
    assert all(p.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION for p in parts)
    lights = [c for c in upper.get_owner().get_components_by_class(unreal.PointLightComponent)
              if c.component_has_tag("MattekarTavernTorch")]
    assert len(lights) == 1 and lights[0].is_visible() != classic
    print("SANCTUARY_FE_LIVE_PASS", "Classic" if classic else "Remastered", "five owners; shared saved meshes; local fit; one torch; native collision")


if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    saved()
    if "saved" not in sys.argv[1:]:
        live("classic" in sys.argv[1:])
