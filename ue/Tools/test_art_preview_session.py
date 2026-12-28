"""Behavioral fixtures in a running PIE world; cleans only its transient actors."""
import importlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import art_preview_session as preview


def settle(session):
    for _ in range(4):
        session.tick(0)
    assert session.status()["ready_for_capture"], session.status()


def weather(current, mesh, replacement_mesh):
    """A replacement inherits the source's native roof coverage; a sheltered source stays dry (#2443)."""
    master = unreal.load_asset("/Game/Mattekar/RuntimeContent/M_AcSurfaceOpaque")
    assert master and preview.weather_capable(master), "weather-capable shared surface master missing"
    native = unreal.MaterialLibrary.create_dynamic_material_instance(current, master)
    coverage = {"CoverageRoofBaseM": 54.5, "CoverageRoofRangeM": 31.25, "CoverageHasHeight": 1.0}
    for name, value in coverage.items():
        native.set_scalar_parameter_value(name, value)
    native.set_vector_parameter_value("CoverageScale", unreal.LinearColor(.5, -.5, 0, 0))
    source = unreal.AcHoltburgPreviewLibrary.create_grass_preview(current, mesh,
        [unreal.Transform(location=unreal.Vector(0, 0, -101000))], False)
    source.get_owner().tags = ["ArtPreviewFixture"]
    source.set_material(0, native)
    session = preview.Session({"component": source.get_path_name(), "mesh": replacement_mesh, "materials": {"0": master}})
    try:
        session.resume()
        settle(session)
        bound = session.pairs[0]["clones"][0][0].get_material(0)
        assert bound not in (master, native) and isinstance(bound, unreal.MaterialInstanceDynamic)
        for name, value in coverage.items():
            assert abs(bound.get_scalar_parameter_value(name) - value) < 1e-4, name
        assert bound.get_vector_parameter_value("CoverageScale").r == .5
        assert bound.get_scalar_parameter_value("SurfaceRunoffStrength") == master_value(master, "SurfaceRunoffStrength")
        # The streamer's surface debug override flips HasHeight on the native wrapper in place.
        native.set_scalar_parameter_value("CoverageHasHeight", 0.0)
        session.tick(0)
        assert bound.get_scalar_parameter_value("CoverageHasHeight") == 0.0
        # Env-cell rooms carry zero response; the replacement must stay sheltered too.
        session.restore()
        native.set_scalar_parameter_value("SurfaceResponseStrength", 0.0)
        session.resume()
        settle(session)
        dry = session.pairs[0]["clones"][0][0].get_material(0)
        for name in preview.SHELTER_SCALARS:
            assert dry.get_scalar_parameter_value(name) == 0.0, name
        session.restore()
        assert not session.weather_wrappers
    finally:
        session.restore()
        if preview.valid(source):
            source.get_owner().destroy_actor()


def primitive_data(current, mesh, replacement_mesh):
    """Every copy follows its source's live custom primitive data; an unlit source stays unlit (#2765)."""
    library = unreal.AcHoltburgPreviewLibrary
    origin = unreal.GameplayStatics.get_world_origin_location(current)
    room = library.create_grass_preview(current, mesh, [unreal.Transform(location=unreal.Vector(0, 0, -102000)),
        unreal.Transform(location=unreal.Vector(200, 0, -102000))], False)
    outside = library.create_grass_preview(current, mesh, [unreal.Transform(location=unreal.Vector(0, 0, -103000))], False)
    room.get_owner().tags = outside.get_owner().tags = ["ArtPreviewFixture"]
    # Runtime-only, after registration, as the streamer writes interior cell ambient.
    room.set_custom_primitive_data_float(1, 2.5)
    session = None
    try:
        for source, depth, lit in ((room, -102000, True), (outside, -103000, False)):
            session = preview.Session({"component": source.get_path_name(), "mesh": replacement_mesh,
                                       "at": [origin.x, origin.y, origin.z+depth]})
            session.resume()
            settle(session)
            copies = [clone for clone, _ in session.pairs[0]["clones"]]
            assert len(copies) == (2 if lit else 1)
            expected = [0.0, 2.5] if lit else []
            assert all(list(library.get_custom_primitive_data(clone)) == expected for clone in copies)
            assert session.status()["bindings"][0]["primitive_data"] == expected
            if lit:
                # A cvar or exposure change reaches the copies on the next tick.
                room.set_custom_primitive_data_float(1, 7.0)
                session.tick(0)
                assert all(list(library.get_custom_primitive_data(clone)) == [0.0, 7.0] for clone in copies)
                session.baseline = True
                session.tick(0)
                session.baseline = False
                settle(session)
                assert all(list(library.get_custom_primitive_data(clone)) == [0.0, 7.0] for clone in copies)
            session.restore()
            session = None
        # A source with less data returns the copy's trailing floats to their material defaults.
        assert library.copy_custom_primitive_data(outside, room)
        assert list(library.get_custom_primitive_data(room)) == []
        assert not library.copy_custom_primitive_data(outside, room)
    finally:
        if session:
            session.restore()
        for source in (room, outside):
            if preview.valid(source):
                source.get_owner().destroy_actor()


def reentry(current, mesh, replacement_mesh):
    """Shader preparation pumping Slate runs the tick again mid-bind; the source binds once (#3402)."""
    source = unreal.AcHoltburgPreviewLibrary.create_grass_preview(current, mesh,
        [unreal.Transform(location=unreal.Vector(0, 0, -104000))], False)
    source.get_owner().tags = ["ArtPreviewFixture"]
    session = preview.Session({"component": source.get_path_name(), "mesh": replacement_mesh})
    prepare = session.prepare
    nested = []

    def pumping_prepare(targets):
        if not nested:
            nested.append(True)
            session.last_scan = 0
            session.tick(0)
        prepare(targets)

    session.prepare = pumping_prepare
    try:
        session.resume()
        assert nested and len(session.pairs) == 1, "%d bindings for one source" % len(session.pairs)
        settle(session)
        assert len(session.pairs) == 1 and len(session.pairs[0]["clones"]) == 1, session.status()
        clone = session.pairs[0]["clones"][0][0]
        session.restore()
        assert not preview.valid(clone) and not source.get_editor_property("hidden_in_game")
    finally:
        session.restore()
        if preview.valid(source):
            source.get_owner().destroy_actor()


def tags(component):
    return [str(tag) for tag in component.component_tags]


def camera_body(current, mesh, replacement_mesh):
    """A hidden source stays the camera body, since copies carry no collision (#4009). The session owns
    its own tag: an owner's CameraProxyTag on the same source is neither cleared nor relied upon."""
    proxy = "MattekarCameraProxy"
    source = unreal.AcHoltburgPreviewLibrary.create_grass_preview(current, mesh,
        [unreal.Transform(location=unreal.Vector(0, 0, -105000))], False)
    source.get_owner().tags = ["ArtPreviewFixture"]
    preview.set_component_tag(source, proxy, True)
    session = preview.Session({"component": source.get_path_name(), "materials": {"0": mesh.get_material(0)}})
    try:
        session.resume()
        settle(session)
        assert source.get_editor_property("hidden_in_game") and preview.CAMERA_BODY in tags(source)
        # An authored-prop owner reconciling its own proxy each tick (AcAuthoredPropComponent::Restore).
        preview.set_component_tag(source, proxy, False)
        session.tick(0)
        assert session.state == "ready" and preview.CAMERA_BODY in tags(source)
        preview.set_component_tag(source, proxy, True)
        session.restore()
        assert preview.CAMERA_BODY not in tags(source) and proxy in tags(source)
    finally:
        session.restore()
        if preview.valid(source):
            source.get_owner().destroy_actor()


def frame(current, mesh, replacement_mesh):
    """A copy shares its source's frame, so a material reading Local space shades both alike (#4535)."""
    rotation = unreal.Rotator(roll=0, pitch=0, yaw=37)
    source_frame = unreal.Transform(location=unreal.Vector(500, 0, -106000), rotation=rotation)
    placements = [unreal.Transform(location=unreal.Vector(500, 0, -106000), rotation=rotation),
                  unreal.Transform(location=unreal.Vector(800, 300, -106000), rotation=unreal.Rotator(roll=0, pitch=0, yaw=-90))]
    source = unreal.AcHoltburgPreviewLibrary.create_preview_copy(current, mesh, source_frame, placements, -1)
    source.get_owner().tags = ["ArtPreviewFixture"]
    session = preview.Session({"component": source.get_path_name(), "mesh": replacement_mesh})
    try:
        assert source.get_world_transform().is_near_equal(source_frame)
        session.resume()
        settle(session)

        def matches():
            expected = preview.transforms(source)
            for clone, indices in session.pairs[0]["clones"]:
                assert clone.get_world_transform().is_near_equal(source.get_world_transform()), "copy frame differs"
                for output, original in enumerate(indices):
                    assert clone.get_instance_transform(output, True).is_near_equal(expected[original])
                    assert clone.get_instance_transform(output, False).is_near_equal(source.get_instance_transform(original, False))

        matches()
        # A source that moves during the preview takes its copies' frame with it.
        source.set_world_transform(unreal.Transform(location=unreal.Vector(900, 400, -106000),
                                                    rotation=unreal.Rotator(roll=0, pitch=0, yaw=110)), False, True)
        session.tick(0)
        matches()
    finally:
        session.restore()
        if preview.valid(source):
            source.get_owner().destroy_actor()


def master_value(material, name):
    return unreal.MaterialEditingLibrary.get_material_default_scalar_parameter_value(material, name)


def run():
    existing = getattr(unreal, preview.STATE, None)
    if existing:
        raise RuntimeError("End the active art preview before running fixtures")
    importlib.reload(preview)
    current = preview.world()
    assert current, "Start PIE first"
    mesh = unreal.load_asset("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_pavilion_flask_body")
    replacement_mesh = unreal.load_asset("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_pavilion_lantern_body")
    material = mesh.get_material(0)
    source = unreal.AcHoltburgPreviewLibrary.create_grass_preview(current, mesh,
        [unreal.Transform(location=unreal.Vector(0,0,-100000)), unreal.Transform(location=unreal.Vector(200,0,-100000))], False)
    source.get_owner().tags = ["ArtPreviewFixture"]
    source.set_collision_enabled(unreal.CollisionEnabled.QUERY_ONLY)
    source.set_cull_distances(1000, 2000)
    source.set_lighting_channels(False, True, False)
    source.set_num_custom_data_floats(1)
    source.set_custom_data_value(0, 0, .25, True)
    source.set_custom_data_value(1, 0, .75, True)
    collision = source.get_collision_enabled()
    original = source.get_instance_transform(0, True)
    origin = unreal.GameplayStatics.get_world_origin_location(current)
    config = {"component": source.get_path_name(), "mesh": replacement_mesh, "materials": {"0": material}, "lod": 2,
              "at": [origin.x, origin.y, origin.z-100000]}
    try:
        preview.apply(config)
        session = preview.current()
        settle(session)
        assert len(session.pairs) == 1 and session.pairs[0]["selected"] == [0]
        assert len(session.pairs[0]["clones"]) == 2
        selected, retained = [clone for clone, _ in session.pairs[0]["clones"]]
        assert selected.static_mesh == replacement_mesh and retained.static_mesh == mesh
        assert selected.get_material(0) == material
        assert selected.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
        for clone in (selected, retained):
            assert clone.get_editor_property("instance_start_cull_distance") == 1000
            assert clone.get_editor_property("instance_end_cull_distance") == 2000
            channels = clone.get_editor_property("lighting_channels")
            assert not channels.channel0 and channels.channel1 and not channels.channel2
        assert source.get_editor_property("visible") and source.get_editor_property("hidden_in_game")
        assert preview.CAMERA_BODY in tags(source)
        assert list(selected.get_editor_property("per_instance_sm_custom_data")) == [.25]
        assert list(retained.get_editor_property("per_instance_sm_custom_data")) == [.75]
        # A forced level draws as a plain instanced copy, which reads the forced model as level+1;
        # the hierarchical proxy would read 3 as LOD3 and cannot force LOD0 at all (#4114).
        assert not isinstance(selected, unreal.HierarchicalInstancedStaticMeshComponent)
        assert selected.get_editor_property("forced_lod_model") == 3
        # The mesh's own MinLOD must not clamp an inspection of a finer level.
        assert selected.get_editor_property("override_min_lod") and selected.get_editor_property("min_lod") == 2
        gpu_instancing = unreal.SystemLibrary.get_console_variable_int_value("ac.Foliage.GpuInstancing") != 0
        if gpu_instancing:
            assert isinstance(retained, unreal.InstancedStaticMeshComponent)
            assert not isinstance(retained, unreal.HierarchicalInstancedStaticMeshComponent)
        else:
            assert isinstance(retained, unreal.HierarchicalInstancedStaticMeshComponent)
        assert retained.get_editor_property("forced_lod_model") == 0
        assert source.static_mesh == mesh and source.get_material(0) == material
        assert source.get_collision_enabled() == collision
        assert source.get_instance_transform(0, True).translation == original.translation
        session.baseline = True
        session.tick(0)
        assert source.is_visible() and not source.get_editor_property("hidden_in_game") and not selected.is_visible()
        session.baseline = False
        settle(session)
        # The rendered view moves on a later frame (verified live); here the hold is issued and released.
        session.save_camera()
        session.lock_camera()
        bookmark = dict(session.bookmark)
        held = json.loads(session.camera_file.read_text(encoding="utf-8"))["keyframes"]
        assert held == [{"t": 0, "camera_absolute_cm": bookmark["position_cm"],
                         "rotation_pitch_yaw_roll": bookmark["rotation"], "fov_degrees": bookmark["fov"]}]
        assert session.status()["camera"] == "pending" and not session.status()["ready_for_capture"]
        camera_file = session.camera_file
        session.restore()
        assert session.tick_handle is None and session.camera == "none" and not camera_file.exists()
        assert source.is_visible() and not preview.valid(selected)
        assert not source.get_editor_property("hidden_in_game") and preview.CAMERA_BODY not in tags(source)
        session.resume()
        settle(session)
        assert session.bookmark == bookmark
        broken = unreal.new_object(unreal.Material)
        node = unreal.MaterialEditingLibrary.create_material_expression(broken, unreal.MaterialExpressionCustom)
        node.set_editor_property("code", "return DeliberatelyUndefinedPreviewFixtureSymbol;")
        unreal.MaterialEditingLibrary.connect_material_property(node, "", unreal.MaterialProperty.MP_BASE_COLOR)
        unreal.MaterialEditingLibrary.recompile_material(broken)
        try:
            preview.apply(dict(config, materials={"0": broken}))
            raise AssertionError("Broken material was accepted")
        except ValueError as error:
            assert "compilation failed" in str(error)
        assert preview.current() is session and session.state == "ready"
        assert source.static_mesh == mesh and source.get_material(0) == material
        # An owner reasserting visibility must not expose the original over the copy.
        source.set_visibility(True)
        session.tick(0)
        assert session.state == "ready" and source.get_editor_property("hidden_in_game")
        source.set_visibility(False)
        session.tick(0)
        assert session.state == "suspended_target_changed" and not source.is_visible()
        assert not source.get_editor_property("hidden_in_game") and not session.pairs
        source.set_visibility(True)
        session.resume()
        settle(session)
        # A direct restore also retains an owner's intervening visibility decision.
        session.baseline = True
        session.tick(0)
        source.set_visibility(False)
        session.restore()
        assert not source.is_visible() and not source.get_editor_property("hidden_in_game")
        source.set_visibility(True)
        session.baseline = False
        session.resume()
        settle(session)
        moved = unreal.Transform(location=original.translation+unreal.Vector(20,0,0))
        source.update_instance_transform(0, moved, True, True, True)
        session.tick(0)
        assert session.state == "suspended_target_changed" and not session.pairs
        source.update_instance_transform(0, original, True, True, True)
        session.resume()
        settle(session)
        source.get_owner().set_actor_hidden_in_game(True)
        session.tick(0)
        assert session.state == "suspended_target_changed" and not session.pairs
        source.get_owner().set_actor_hidden_in_game(False)
        session.resume()
        settle(session)
        source.get_owner().destroy_actor()
        session.tick(0)
        assert session.state == "suspended_target_changed" and not session.pairs and session.tick_handle is None
        weather(current, mesh, replacement_mesh)
        primitive_data(current, mesh, replacement_mesh)
        reentry(current, mesh, replacement_mesh)
        camera_body(current, mesh, replacement_mesh)
        frame(current, mesh, replacement_mesh)
        missing = preview.Session({"source_mesh": "/Game/Mattekar/AbsentPreviewFixture", "mesh": mesh})
        missing.resume()
        missing.deadline = 0
        missing.tick(0)
        assert missing.state == "failed" and not missing.pairs and missing.tick_handle is None
        print("ART_PREVIEW_FIXTURES_PASS instance-scope/custom-data/LOD/baseline/restore/camera/resume/failed-material/weather/primitive-data/reentry/camera-body/frame/missing-target")
    finally:
        session = getattr(unreal, preview.STATE, None)
        if session:
            session.restore()
        setattr(unreal, preview.STATE, None)
        if preview.valid(source):
            source.get_owner().destroy_actor()


if __name__ == "__main__":
    run()
