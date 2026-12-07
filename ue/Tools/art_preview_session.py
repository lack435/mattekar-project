"""One reversible editor PIE mesh/material audition. See docs/art-preview-session.md."""
import argparse
import json
import math
from pathlib import Path
import re
import sys
import time

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_holtburg_pedestal import valid
from authored_roof_weather import EXTERIOR_GATE
from manifest_io import write_json_atomic

STATE = "_mattekar_art_preview_session"
TAG = "MattekarArtPreviewSession"
# AcUtil::ArtPreviewCameraBodyTag: a hidden source still blocks the follow camera, audio occlusion
# and picking. Copies carry no collision, so a hidden source keeps the room's walls (#4009).
CAMERA_BODY = "MattekarArtPreviewCameraBody"


def world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()


def xyz(value):
    return [value.x, value.y, value.z]


def asset(value, kind):
    result = unreal.load_asset(value) if isinstance(value, str) else value
    if not valid(result) or not isinstance(result, kind):
        raise ValueError("Missing or wrong asset type: " + str(value))
    return result


def transforms(component):
    if isinstance(component, unreal.InstancedStaticMeshComponent):
        return [component.get_instance_transform(index, True) for index in range(component.get_instance_count())]
    return [component.get_world_transform()]


def source_tag(identity):
    """The world streamer's tag naming a native placement's retail model (TagSourceModel)."""
    return "AcSource_0x%08X" % identity


def part_socket(index):
    """The runtime rig bone carrying retail part `index` (AcRuntimeSkeletalAssembly)."""
    return "Part%02d" % index


def is_rig(component):
    return isinstance(component, unreal.SkeletalMeshComponent)


def drawn_mesh(component):
    """A static source's mesh, or a default-animated placement's runtime rig."""
    return component.get_skeletal_mesh_asset() if is_rig(component) else component.static_mesh


def matches_mesh(component, name):
    path = component.static_mesh.get_path_name()
    return path == name or path.split(".")[0] == name


def set_component_tag(component, tag, present):
    tags = [str(name) for name in component.component_tags]
    if (tag in tags) != present:
        component.set_editor_property("component_tags", [name for name in tags if name != tag] + ([tag] if present else []))


def sync_primitive_data(source, clone):
    """Follow the source's live custom primitive data (fixture glow, interior cell ambient).

    The streamer writes it at runtime, after its serialized defaults, and only to the
    components it owns, so a copy re-reads it each tick: an exterior source stays unlit.
    """
    unreal.AcHoltburgPreviewLibrary.copy_custom_primitive_data(source, clone)


# The world streamer binds each placement's landblock roof coverage onto a per-landblock weather
# wrapper (ResolveSurfaceWeatherMID). An authored material bound directly keeps the graph defaults,
# and CoverageHasHeight=0 means open sky everywhere, so roofed surfaces would read soaked.
COVERAGE_SCALARS = ("CoverageRoofBaseM", "CoverageRoofRangeM", "CoverageHasHeight")
COVERAGE_VECTORS = ("CoverageScale", "CoverageOffset")
# Env-cell rooms and an invalid coverage world get zero response; the streamer then also zeroes
# wall response and runoff. A replacement keeps its own tuning unless the source is sheltered.
SHELTER_SCALARS = ("SurfaceResponseStrength", "SurfaceExteriorWallResponse", "SurfaceRunoffStrength")


def weather_capable(material):
    names = unreal.MaterialEditingLibrary.get_scalar_parameter_names(material)
    return "CoverageHasHeight" in [str(name) for name in names]


def native_weather(source):
    """The source's streamer weather wrapper, or None when it carries no coverage binding."""
    for slot in range(source.get_num_materials()):
        material = source.get_material(slot)
        if isinstance(material, unreal.MaterialInstanceDynamic) and weather_capable(material):
            return material
    return None


def weather_status(native):
    if not native:
        return None
    return {name: native.get_scalar_parameter_value(name) for name in COVERAGE_SCALARS + SHELTER_SCALARS[:1]}


def camera_bookmark(current):
    """The rendered view in absolute centimetres (stable across origin rebasing and PIE restarts)."""
    controller = unreal.GameplayStatics.get_player_controller(current, 0) if current else None
    manager = controller.player_camera_manager if controller else None
    if not manager:
        raise ValueError("No gameplay camera available")
    origin = unreal.GameplayStatics.get_world_origin_location(current)
    rotation = manager.get_camera_rotation()
    return {"position_cm": [a+b for a, b in zip(xyz(manager.get_camera_location()), xyz(origin))],
            "rotation": [rotation.pitch, rotation.yaw, rotation.roll], "fov": manager.get_fov_angle()}


def check_bookmark(bookmark):
    values = [*bookmark["position_cm"], *bookmark["rotation"], bookmark["fov"]]
    # The camera domain clamps a cinematic field of view to 5-170 degrees.
    if len(bookmark["position_cm"]) != 3 or len(bookmark["rotation"]) != 3 or not all(math.isfinite(value) for value in values) or not 5 <= bookmark["fov"] <= 170:
        raise ValueError("Invalid absolute camera bookmark")


def hold_camera(current, bookmark, name):
    """Hold the rendered view at the bookmark as a cinematic still; returns the path file to delete.

    One world-anchored keyframe: the camera domain holds it until ac.Cine.Stop and keeps it in
    absolute centimetres across origin rebasing. A PlayerController view target is not the
    rendered camera; the camera domain reasserts its own every frame. A world not yet in game
    refuses the play (AC_CINE refused in the log); check camera_at and issue it again.
    """
    path = Path(unreal.Paths.project_saved_dir()).resolve() / "ArtPreview" / name
    path.parent.mkdir(parents=True, exist_ok=True)
    write_json_atomic(path, {"version": 1, "move": "keyframes", "anchor": {"kind": "world"}, "keyframes": [{
        "t": 0, "camera_absolute_cm": bookmark["position_cm"],
        "rotation_pitch_yaw_roll": bookmark["rotation"], "fov_degrees": bookmark["fov"]}]})
    unreal.SystemLibrary.execute_console_command(current, 'ac.Cine.Play "%s"' % path)
    return path


def camera_at(current, bookmark):
    """Whether the rendered view is at the bookmark."""
    controller = unreal.GameplayStatics.get_player_controller(current, 0) if valid(current) else None
    manager = controller.player_camera_manager if controller else None
    if not manager or not bookmark:
        return False
    origin = xyz(unreal.GameplayStatics.get_world_origin_location(current))
    position = [a+b for a, b in zip(xyz(manager.get_camera_location()), origin)]
    # Orientation by its axes: near +-90 degrees of pitch one view has many Euler spellings.
    pitch, yaw, roll = bookmark["rotation"]
    wanted = unreal.Rotator(roll=roll, pitch=pitch, yaw=yaw)
    rendered = manager.get_camera_rotation()
    aligned = math.cos(math.radians(.05))
    return (all(abs(a-b) <= 1 for a, b in zip(position, bookmark["position_cm"]))
            and rendered.get_forward_vector().dot(wanted.get_forward_vector()) >= aligned
            and rendered.get_up_vector().dot(wanted.get_up_vector()) >= aligned
            and abs(manager.get_fov_angle() - bookmark["fov"]) <= .05)


class Session:
    def __init__(self, config):
        self.config = dict(config)
        if not (config.get("source_mesh") or config.get("source_id") is not None or config.get("component")):
            raise ValueError("Choose source_mesh, source_id or an explicit component path")
        if config.get("at") is not None and (len(config["at"]) != 3 or not all(math.isfinite(v) for v in config["at"])):
            raise ValueError("at must be three finite absolute centimetre coordinates")
        self.mesh = asset(config["mesh"], unreal.StaticMesh) if config.get("mesh") else None
        self.materials = {int(slot): asset(value, unreal.MaterialInterface) for slot, value in config.get("materials", {}).items()}
        # A default-animated placement draws through its runtime rig; replace it part by part.
        self.parts = {int(index): asset(value, unreal.StaticMesh) for index, value in config.get("parts", {}).items()}
        if self.parts and (self.mesh or self.materials or config.get("source_mesh")):
            raise ValueError("parts replaces an animated rig; it does not combine with mesh, materials or source_mesh")
        if any(index < 0 for index in self.parts):
            raise ValueError("Part indices are zero-based retail part numbers")
        if not self.mesh and not self.materials and not self.parts:
            raise ValueError("Supply a replacement mesh, material slots or rig parts")
        self.lod = int(config.get("lod", -1))
        if self.lod < -1:
            raise ValueError("LOD is -1 (automatic) or a zero-based authored LOD")
        self.source_tag = None
        if config.get("source_id") is not None:
            identity = config["source_id"]
            identity = int(identity, 0) if isinstance(identity, str) else int(identity)
            if not 0 < identity <= 0xFFFFFFFF:
                raise ValueError("source_id must be a 32-bit retail model identity")
            self.source_tag = source_tag(identity)
        self.pairs = []
        self.weather_wrappers = {}
        self.active_world = None
        self.tick_handle = None
        # The comparison camera is a held cinematic still on the camera domain (ac.Cine), which owns
        # the rendered view: "none", "pending" until the view reaches the bookmark, "held", or "lost"
        # once another camera owner takes the view.
        self.camera = "none"
        self.camera_file = None
        self.camera_deadline = 0
        self.camera_misses = 0
        self.bookmark = None
        self.state = "restored"
        self.error = None
        self.baseline = False
        self.settle_frames = 0
        self.last_scan = 0
        self.deadline = 0
        self.ticking = False

    def find(self):
        origin = unreal.GameplayStatics.get_world_origin_location(self.active_world)
        targets = []
        previous = getattr(unreal, STATE, None)
        owned_sources = [pair["source"] for pair in previous.pairs] if previous else []
        kind = unreal.SkeletalMeshComponent if self.parts else unreal.StaticMeshComponent
        for actor in unreal.GameplayStatics.get_all_actors_of_class(self.active_world, unreal.Actor):
            if actor.hidden or TAG in [str(tag) for tag in actor.tags]:
                continue
            if not self.parts and self.source_tag and any(
                    component.is_visible() and self.source_tag in [str(tag) for tag in component.component_tags]
                    for component in actor.get_components_by_class(unreal.SkeletalMeshComponent)):
                # The streamer hides the static mesh under a default-animated placement.
                raise ValueError("The source plays its default animation; preview it with parts")
            for component in actor.get_components_by_class(kind):
                if not drawn_mesh(component):
                    continue
                if (not component.is_visible() or component.get_editor_property("hidden_in_game")) and component not in owned_sources:
                    continue
                if self.config.get("component") and component.get_path_name() != self.config["component"]:
                    continue
                if self.config.get("source_mesh") and not matches_mesh(component, self.config["source_mesh"]):
                    continue
                if self.source_tag and self.source_tag not in [str(tag) for tag in component.component_tags]:
                    continue
                placements = transforms(component)
                selected = []
                for index, transform in enumerate(placements):
                    absolute = [a+b for a, b in zip(xyz(transform.translation), xyz(origin))]
                    if self.config.get("at") is not None and any(abs(a-b) > 1 for a, b in zip(absolute, self.config["at"])):
                        continue
                    selected.append(index)
                if selected:
                    if len(placements) > 512 or len(targets) >= 64:
                        raise ValueError("Preview exceeds 64 components or 512 instances per component; narrow the selector")
                    targets.append((component, placements, selected))
        if self.config.get("at") is not None and sum(len(item[2]) for item in targets) > 1:
            raise ValueError("Instance selector is ambiguous; add source_mesh or component")
        return targets

    def prepare(self, targets):
        checked = set()

        def verify(material):
            if not material:
                raise ValueError("Missing material binding")
            if material not in checked:
                problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
                if problems:
                    raise ValueError("Material compilation failed: " + "; ".join(problems))
                checked.add(material)

        for source, _, _ in targets:
            if is_rig(source):
                for index, mesh in self.parts.items():
                    if not source.does_socket_exist(part_socket(index)):
                        raise ValueError("The rig has no retail part %d" % index)
                    if self.lod >= mesh.get_num_lods():
                        raise ValueError("Authored LOD does not exist")
                    for slot in range(len(mesh.get_editor_property("static_materials"))):
                        verify(mesh.get_material(slot))
                continue
            mesh = self.mesh or source.static_mesh
            count = len(mesh.get_editor_property("static_materials"))
            if self.lod >= mesh.get_num_lods() or any(slot < 0 or slot >= count for slot in self.materials):
                raise ValueError("Authored LOD or material slot does not exist")
            for slot in range(count):
                verify(self.materials.get(slot) or (mesh.get_material(slot) if self.mesh else source.get_material(slot)))

    def weather_material(self, material, native):
        """Carry the source's native coverage binding and shelter onto a replacement material."""
        if not native or not weather_capable(material):
            return material
        key = (material, native)
        wrapper = self.weather_wrappers.get(key)
        if valid(wrapper):
            return wrapper
        # UE cannot parent a dynamic instance on another one; rebuild an instance's overrides.
        dynamic = isinstance(material, unreal.MaterialInstanceDynamic)
        parent = material.get_editor_property("parent") if dynamic else material
        wrapper = unreal.MaterialLibrary.create_dynamic_material_instance(self.active_world, parent)
        if not wrapper:
            raise RuntimeError("Weather binding creation failed")
        if dynamic:
            wrapper.copy_parameter_overrides(material)
        wrapper.set_texture_parameter_value("Coverage", native.get_texture_parameter_value("Coverage"))
        for name in COVERAGE_VECTORS:
            wrapper.set_vector_parameter_value(name, native.get_vector_parameter_value(name))
        for name in COVERAGE_SCALARS:
            wrapper.set_scalar_parameter_value(name, native.get_scalar_parameter_value(name))
        if EXTERIOR_GATE in [str(name) for name in unreal.MaterialEditingLibrary.get_scalar_parameter_names(material)]:
            wrapper.set_scalar_parameter_value(EXTERIOR_GATE, 1.0)
        if native.get_scalar_parameter_value("SurfaceResponseStrength") <= 0:
            for name in SHELTER_SCALARS:
                wrapper.set_scalar_parameter_value(name, 0.0)
        self.weather_wrappers[key] = wrapper
        return wrapper

    def clone(self, source, mesh, placements, indices, replacement):
        # A forced level draws as a plain instanced copy; the hierarchical one cannot force LOD0 (#4114).
        # The copy takes the source's frame: an instanced component's Local space is its own frame, so a
        # material reading Local space (the Tomb kit's normals) shades a copy at the origin differently (#4535).
        clone = unreal.AcHoltburgPreviewLibrary.create_preview_copy(
            self.active_world, mesh, source.get_world_transform(), [placements[index] for index in indices],
            self.lod if replacement else -1)
        if not clone:
            raise RuntimeError("Preview actor creation failed")
        clone.get_owner().tags = [TAG]
        try:
            clone.set_visibility(False)
            sync_primitive_data(source, clone)
            clone.set_cast_shadow(source.get_editor_property("cast_shadow"))
            # The setter refreshes the render proxy, as a property write does not; the channel set picks the
            # dungeon's flat ambient (AcDungeonAmbientChannels), so a copy on the wrong set reads darker.
            channels = source.get_editor_property("lighting_channels")
            clone.set_lighting_channels(channels.channel0, channels.channel1, channels.channel2)
            # A source that stays out of ray tracing (untraced dressing over a native shell) must not
            # shadow or occlude its own lighting through a traced copy (#4528).
            clone.set_visible_in_ray_tracing(source.get_editor_property("visible_in_ray_tracing"))
            native = native_weather(source) if replacement else None
            for slot in range(len(mesh.get_editor_property("static_materials"))):
                material = self.materials.get(slot) if replacement else None
                material = material or (mesh.get_material(slot) if replacement and self.mesh else None)
                # A slot left on the source's own material already wears its native binding.
                clone.set_material(slot, self.weather_material(material, native) if material else source.get_material(slot))
            if isinstance(source, unreal.InstancedStaticMeshComponent):
                clone.set_cull_distances(source.get_editor_property("instance_start_cull_distance"),
                                         source.get_editor_property("instance_end_cull_distance"))
                width = source.get_editor_property("num_custom_data_floats")
                values = source.get_editor_property("per_instance_sm_custom_data")
                clone.set_num_custom_data_floats(width)
                for output, original in enumerate(indices):
                    for column in range(width):
                        clone.set_custom_data_value(output, column, values[original * width + column], True)
            if clone.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError("Preview unexpectedly has collision")
            return clone
        except Exception:
            clone.get_owner().destroy_actor()
            raise

    def attach_part(self, source, index, mesh):
        """One authored part riding its rig bone, so it follows the default animation."""
        clone = unreal.AcHoltburgPreviewLibrary.create_grass_preview(
            self.active_world, mesh, [unreal.Transform()], False, self.lod)
        if not clone:
            raise RuntimeError("Preview actor creation failed")
        clone.get_owner().tags = [TAG]
        try:
            clone.set_visibility(False)
            sync_primitive_data(source, clone)
            clone.set_cast_shadow(source.get_editor_property("cast_shadow"))
            # The setter refreshes the render proxy, as a property write does not; the channel set picks the
            # dungeon's flat ambient (AcDungeonAmbientChannels), so a copy on the wrong set reads darker.
            channels = source.get_editor_property("lighting_channels")
            clone.set_lighting_channels(channels.channel0, channels.channel1, channels.channel2)
            # A source that stays out of ray tracing (untraced dressing over a native shell) must not
            # shadow or occlude its own lighting through a traced copy (#4528).
            clone.set_visible_in_ray_tracing(source.get_editor_property("visible_in_ray_tracing"))
            native = native_weather(source)
            for slot in range(len(mesh.get_editor_property("static_materials"))):
                clone.set_material(slot, self.weather_material(mesh.get_material(slot), native))
            # A hidden rig keeps posing while an attached child draws (UAcDefaultAnimatedSceneryComponent).
            snap = unreal.AttachmentRule.SNAP_TO_TARGET
            clone.attach_to_component(source, part_socket(index), snap, snap, snap, False)
            if clone.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError("Preview unexpectedly has collision")
            return clone
        except Exception:
            clone.get_owner().destroy_actor()
            raise

    def bind(self, targets):
        self.prepare(targets)
        try:
            for source, placements, selected in targets:
                pair = {"source": source, "mesh": drawn_mesh(source), "rig": is_rig(source),
                        "materials": [source.get_material(i) for i in range(source.get_num_materials())],
                        "visible": source.get_editor_property("visible"), "hidden": source.get_editor_property("hidden_in_game"),
                        "last_hidden": source.get_editor_property("hidden_in_game"),
                        "collision": source.get_collision_enabled(),
                        "count": len(placements), "placements": placements, "selected": selected, "clones": [],
                        "frame": source.get_world_transform()}
                self.pairs.append(pair)
                # A rig's hidden static mesh is already its camera body.
                if not pair["rig"]:
                    set_component_tag(source, CAMERA_BODY, True)
                if pair["rig"]:
                    # Unlisted parts hide with the rig: list every part the replacement keeps.
                    for index, mesh in sorted(self.parts.items()):
                        pair["clones"].append((self.attach_part(source, index, mesh), [index]))
                    continue
                replacement = self.clone(source, self.mesh or source.static_mesh, placements, selected, True)
                pair["clones"].append((replacement, selected))
                remaining = [index for index in range(len(placements)) if index not in selected]
                if remaining:
                    pair["clones"].append((self.clone(source, source.static_mesh, placements, remaining, False), remaining))
            self.state = "settling"
            self.settle_frames = 0
        except Exception:
            self.clear_bindings()
            raise

    def clear_bindings(self):
        for pair in self.pairs:
            if valid(pair["source"]) and pair["source"].get_editor_property("hidden_in_game") == pair["last_hidden"]:
                pair["source"].set_hidden_in_game(pair["hidden"], False)
            if valid(pair["source"]) and not pair["rig"]:
                set_component_tag(pair["source"], CAMERA_BODY, False)
            for clone, _ in pair["clones"]:
                if valid(clone):
                    clone.get_owner().destroy_actor()
        self.pairs.clear()
        self.weather_wrappers.clear()

    def release_camera(self):
        """Return the view to gameplay; a view another camera owner took is left with it.

        ac.Cine.Stop ends whatever the cinematic domain plays, so it runs only for a hold just issued
        or one the rendered view still shows now, not on the last tick's reading.
        """
        if valid(self.active_world) and (self.camera == "pending" or (self.camera == "held" and self.camera_holds())):
            unreal.SystemLibrary.execute_console_command(self.active_world, "ac.Cine.Stop")
        if self.camera_file:
            self.camera_file.unlink(missing_ok=True)
        self.camera, self.camera_misses = "none", 0
        self.camera_file = None

    def restore(self, state="restored"):
        if self.tick_handle is not None:
            unreal.unregister_slate_post_tick_callback(self.tick_handle)
            self.tick_handle = None
        self.clear_bindings()
        self.release_camera()
        self.active_world = None
        self.state = state

    def resume(self):
        self.restore()
        self.error = None
        self.active_world = world()
        if not self.active_world:
            raise ValueError("Start PIE, restore the player location, then resume")
        self.state = "waiting_for_target"
        self.deadline = time.monotonic() + 30
        self.last_scan = 0
        self.tick_handle = unreal.register_slate_post_tick_callback(self.tick)
        self.tick(0)
        return self.status()

    def tick(self, _delta):
        # Shader-map verification in bind can pump Slate, running this post-tick callback again
        # while the state still waits for its target; a nested pass would bind the source twice.
        if self.ticking:
            return
        self.ticking = True
        try:
            self.advance()
        finally:
            self.ticking = False

    def advance(self):
        try:
            if world() != self.active_world or not valid(self.active_world):
                self.restore("suspended_world_changed")
                return
            if self.state == "waiting_for_target":
                if time.monotonic() >= self.deadline:
                    raise ValueError("Target not present after 30 seconds; stream it in and resume")
                if time.monotonic() - self.last_scan < .25:
                    return
                self.last_scan = time.monotonic()
                targets = self.find()
                if targets:
                    self.bind(targets)
                return
            for pair in self.pairs:
                source = pair["source"]
                if not valid(source) or source.get_owner().hidden or drawn_mesh(source) != pair["mesh"]:
                    self.restore("suspended_target_changed")
                    return
                if source.get_editor_property("visible") != pair["visible"] or source.get_editor_property("hidden_in_game") != pair["last_hidden"]:
                    self.restore("suspended_target_changed")
                    return
                placements = transforms(source)
                if len(placements) != pair["count"]:
                    self.restore("suspended_target_changed")
                    return
                if self.config.get("at") is not None:
                    origin = unreal.GameplayStatics.get_world_origin_location(self.active_world)
                    for index in pair["selected"]:
                        absolute = [a+b for a, b in zip(xyz(placements[index].translation), xyz(origin))]
                        if any(abs(a-b) > 1 for a, b in zip(absolute, self.config["at"])):
                            self.restore("suspended_target_changed")
                            return
                if [source.get_material(i) for i in range(source.get_num_materials())] != pair["materials"]:
                    self.restore("suspended_target_changed")
                    return
                if source.get_collision_enabled() != pair["collision"]:
                    raise RuntimeError("Source collision changed outside the preview; resume after inspection")
                # Presentation owners retain their visibility flag. The audition owns
                # only this temporary hidden-in-game override, without propagation.
                pair["last_hidden"] = pair["hidden"] if self.baseline else True
                source.set_hidden_in_game(pair["last_hidden"], False)
                # A copy keeps its source's frame (Local space, #4535): a moved source moves the copy's
                # frame first, then every placement is rewritten in world space.
                frame = source.get_world_transform()
                reframe = not pair["rig"] and not frame.is_near_equal(pair["frame"])
                if reframe:
                    pair["frame"] = frame
                for clone, indices in pair["clones"]:
                    if not valid(clone):
                        raise RuntimeError("Preview actor disappeared; resume")
                    if reframe:
                        clone.set_world_transform(frame, False, True)
                    # A rig part rides its bone; copies of a static source track its placements.
                    for output, original in ([] if pair["rig"] else enumerate(indices)):
                        # Even identical HISM updates invalidate an in-flight tree build.
                        # Compare source poses, avoiding the instance buffer's float rounding.
                        if reframe or not placements[original].is_near_equal(pair["placements"][original]):
                            clone.update_instance_transform(output, placements[original], True, True, True)
                            pair["placements"][original] = placements[original]
                    clone.set_visibility(not self.baseline and pair["visible"] and not source.get_owner().hidden)
                    sync_primitive_data(source, clone)
            # The surface debug "open objects" override flips this on native wrappers in place.
            for (_, native), wrapper in self.weather_wrappers.items():
                wrapper.set_scalar_parameter_value("CoverageHasHeight", native.get_scalar_parameter_value("CoverageHasHeight"))
            self.track_camera()
            if self.pairs:
                # A comparison camera that does not hold the rendered view keeps the capture waiting.
                steady = self.camera == "none" or (self.camera == "held" and not self.camera_misses)
                self.settle_frames = self.settle_frames + 1 if steady else 0
                self.state = "ready" if self.settle_frames >= 3 else "settling"
        except Exception as error:
            self.error = str(error)
            self.restore("failed")
            print("ART_PREVIEW " + json.dumps(self.status()))

    def save_camera(self):
        self.bookmark = camera_bookmark(world())
        return self.bookmark

    def lock_camera(self, bookmark=None):
        if self.state != "ready":
            raise ValueError("Wait for ready targets before restoring a comparison camera")
        if bookmark is not None:
            check_bookmark(bookmark)
            self.bookmark = dict(bookmark)
        if not self.bookmark:
            self.save_camera()
        self.camera_file = hold_camera(self.active_world, self.bookmark, "camera_%x.json" % id(self))
        self.camera, self.camera_misses = "pending", 0
        self.camera_deadline = time.monotonic() + 5
        self.settle_frames = 0
        self.state = "settling"

    def camera_holds(self):
        """Whether the rendered view is at the bookmark."""
        return camera_at(self.active_world, self.bookmark)

    def track_camera(self):
        if self.camera == "none":
            return
        if self.camera_holds():
            self.camera, self.camera_misses = "held", 0
        elif self.camera == "pending":
            if time.monotonic() >= self.camera_deadline:
                # Refused, or replaced by another take before it showed: nothing of ours to stop.
                self.camera = "lost"
                raise RuntimeError("The camera domain did not take the comparison camera; read AC_CINE in the editor log")
        else:
            # A portal arrival nudges even a cinematic view for a frame; a lasting move is another owner.
            self.camera_misses += 1
            if self.camera_misses >= 10:
                self.camera = "lost"

    def status(self):
        return {"state": self.state, "error": self.error, "ready_for_capture": self.state == "ready",
                "baseline": self.baseline, "lod": self.lod, "camera": self.camera, "camera_active": self.camera == "held" and not self.camera_misses,
                "bookmark": self.bookmark, "scope": {key: self.config[key] for key in ("source_mesh", "source_id", "component", "at") if key in self.config},
                "bindings": [{"source": pair["source"].get_path_name(), "original_mesh": pair["mesh"].get_path_name(),
                              "instances": pair["selected"], "source_collision": str(pair["collision"]),
                              "preview_mesh": pair["clones"][0][0].static_mesh.get_path_name(),
                              "preview_parts": {part_socket(indices[0]): clone.static_mesh.get_path_name()
                                                for clone, indices in pair["clones"]} if pair["rig"] else None,
                              "native_weather": weather_status(native_weather(pair["source"])),
                              "primitive_data": list(unreal.AcHoltburgPreviewLibrary.get_custom_primitive_data(pair["source"])),
                              "materials": [str(pair["clones"][0][0].get_material(i).get_path_name()) for i in range(pair["clones"][0][0].get_num_materials())]}
                             for pair in self.pairs if valid(pair["source"])]}

    def capture(self, stem):
        if self.tick_handle is not None:
            self.tick(0)
        if self.state == "failed":
            raise RuntimeError(self.error)
        if self.camera == "lost":
            raise ValueError("Another camera owner took the view; lock or release the comparison camera")
        if self.state != "ready" or world() != self.active_world:
            raise ValueError("Wait for ready targets before capture")
        if not re.fullmatch(r"[A-Za-z0-9_-]{1,80}", stem):
            raise ValueError("Capture name must be 1-80 letters, digits, underscores or hyphens")
        path = Path(unreal.Paths.project_saved_dir()).resolve() / "Screenshots/WindowsEditor" / (stem + ".png")
        previous = path.stat().st_mtime_ns if path.is_file() else None
        unreal.SystemLibrary.execute_console_command(self.active_world, "ac.Screenshot viewport " + stem)
        if not path.is_file() or path.stat().st_mtime_ns == previous:
            raise RuntimeError("Screenshot did not complete; inspect ac.Screenshot refusal in the editor log")
        return dict(self.status(), capture=str(path))


def current():
    session = getattr(unreal, STATE, None)
    if not session:
        raise ValueError("No preview session; apply a configuration first")
    return session


def apply(config):
    candidate = Session(config)
    # Preparation of a new configuration must not lose a working audition.
    candidate.active_world = world()
    if not candidate.active_world:
        raise ValueError("Start PIE first")
    candidate.prepare(candidate.find())
    previous = getattr(unreal, STATE, None)
    if previous:
        candidate.bookmark = previous.bookmark
        previous.restore()
    setattr(unreal, STATE, candidate)
    return candidate.resume()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("apply", "resume", "restore", "end", "status", "baseline", "replacement", "camera-save", "camera-lock", "camera-release", "capture"))
    parser.add_argument("file", nargs="?", type=Path)
    args = parser.parse_args()
    try:
        if args.action == "apply":
            result = apply(json.loads(args.file.read_text(encoding="utf-8")))
        else:
            session = current()
            if args.action == "resume":
                session.resume()
            elif args.action in ("restore", "end"):
                session.restore()
                if args.action == "end":
                    setattr(unreal, STATE, None)
            elif args.action in ("baseline", "replacement"):
                session.baseline = args.action == "baseline"
                session.settle_frames = 0
                if session.tick_handle is not None:
                    session.state = "settling"
            elif args.action == "camera-save":
                session.save_camera()
                if args.file:
                    write_json_atomic(args.file, session.bookmark, indent=2)
            elif args.action == "camera-lock":
                session.lock_camera(json.loads(args.file.read_text(encoding="utf-8")) if args.file else None)
            elif args.action == "camera-release":
                session.release_camera()
            result = session.capture(str(args.file) if args.file else "art_preview_" + str(time.time_ns())) if args.action == "capture" else session.status()
    except Exception as error:
        result = {"state": "failed", "error": str(error), "ready_for_capture": False}
    print("ART_PREVIEW " + json.dumps(result, ensure_ascii=True))


if __name__ == "__main__":
    main()
