"""Audition a tundra_slate_bake atlas as terrain streams in PIE. Pass restore to undo."""
import json
from pathlib import Path
import runpy
import sys

import unreal as u


EDIT = u.MaterialEditingLibrary
TOOLS = Path(__file__).parent
STATE = "_mattekar_slate_paint_preview"


def paint_variant(parent):
    # Keep the contact graph where the outcrop streamer has already bound it.
    # The Common permutation strips tundra, so select its matching quality tier.
    if "_Common_" in parent.get_name():
        parent = u.load_asset(parent.get_path_name().replace("_Common_", "_NoVolcanic_"))
    ground = runpy.run_path(str(TOOLS / "preview_tundra_contact_ground.py"))
    copy, link = ground["audition_copy"], ground["connect"]
    base = parent.get_base_material()
    master = copy(base, base.get_name() + "_SlatePaint")
    nodes = EDIT.get_material_expressions(master)
    gate = next(n for n in nodes if isinstance(n, u.MaterialExpressionCustom)
                and n.get_editor_property("description") == "Rebase-stable tundra eligibility ellipse")
    volcanic = next(n for n in nodes if isinstance(n, u.MaterialExpressionStaticSwitchParameter)
                    and str(n.get_editor_property("parameter_name")) == "VolcanicLayerEnabled")
    if volcanic.get_editor_property("default_value"):
        # This audition uses the NoVolcanic tier. Compiling the unused full master
        # with both regional layers and the preview mask exceeds the SM6 SRV budget.
        volcanic.set_editor_property("default_value", False)
    if not any(str(pin.get_editor_property("input_name")) == "Paint"
               for pin in gate.get_editor_property("inputs")):
        batch = runpy.run_path(str(TOOLS / "material_graph_edit.py"))["batch"]
        with batch(master) as build:
            xy = EDIT.get_inputs_for_material_expression(master, gate)[0]
            rect = EDIT.create_material_expression(master, u.MaterialExpressionVectorParameter)
            rect.set_editor_property("parameter_name", "SlatePaintRect")
            uv = EDIT.create_material_expression(master, u.MaterialExpressionCustom)
            uv.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT2)
            pins = []
            for name in ("XY", "Rect", "ScaleY", "Paint"):
                pin = u.CustomInput()
                pin.set_editor_property("input_name", name)
                pins.append(pin)
            uv.set_editor_property("inputs", pins[:3])
            uv.set_editor_property("code", "return (XY - Rect.xy) * float2(Rect.z, ScaleY);")
            link(xy, "", uv, "XY")
            link(rect, "RGB", uv, "Rect")
            link(rect, "A", uv, "ScaleY")
            sample = EDIT.create_material_expression(master, u.MaterialExpressionTextureSampleParameter2D)
            sample.set_editor_property("parameter_name", "SlatePaintMask")
            sample.set_editor_property("texture", u.load_asset("/Engine/EngineResources/Black"))
            sample.set_editor_property("sampler_source", u.SamplerSourceMode.SSM_CLAMP_WORLD_GROUP_SETTINGS)
            link(uv, "", sample, "UVs")
            gate.set_editor_property("inputs", list(gate.get_editor_property("inputs")) + pins[3:])
            gate.set_editor_property("code", "return Paint;")
            link(sample, "R", gate, "Paint")
        if build.errors:
            raise RuntimeError(str(build.errors))
    # The source terrain master admits SemiBarrenRock already. Give pure
    # grassland the same bedrock response inside the baked mask in this audition.
    identities = [n for n in nodes if isinstance(n, u.MaterialExpressionCustom)
                  and n.get_editor_property("description") == "Bounded tundra rock and ice-shelf identity"]
    turf = next(n for n in nodes if isinstance(n, u.MaterialExpressionCustom)
                and n.get_editor_property("description") == "Holtburg town turf, wear and paving bed")
    turf_pins = [str(pin.get_editor_property("input_name")) for pin in turf.get_editor_property("inputs")]
    strength = EDIT.get_inputs_for_material_expression(master, turf)[turf_pins.index("TurfStrength")]
    add_turf_fade = isinstance(strength, u.MaterialExpressionScalarParameter)
    grade = next(n for n in nodes if isinstance(n, u.MaterialExpressionCustom)
                 and n.get_editor_property("description") == "Cool detailed tundra bedrock grade")
    grade_code = runpy.run_path(str(TOOLS / "import_assets_terrain.py"))["TUNDRA_BEDROCK_GRADE"]
    update_grade = grade.get_editor_property("code") != grade_code
    if identities or add_turf_fade or update_grade:
        batch = runpy.run_path(str(TOOLS / "material_graph_edit.py"))["batch"]
        with batch(master) as build:
            if update_grade:
                grade.set_editor_property("code", grade_code)
            for identity in identities:
                native = identity.get_editor_property("code")
                identity.set_editor_property("code",
                    "float G = round(TerrainIndex);\n"
                    "if (G == 1.0 || G == 3.0 || G == 9.0) return 1.0;\n" + native)
                identity.set_editor_property("description", "Slate paint rock, grass and ice-shelf identity")
            if add_turf_fade:
                # The downstream turf replaces the terrain color and normal on
                # grassy hills. Reveal the painted terrain under that layer.
                remaining = EDIT.create_material_expression(master, u.MaterialExpressionOneMinus)
                link(gate, "", remaining, "")
                fade = EDIT.create_material_expression(master, u.MaterialExpressionMultiply)
                link(strength, "", fade, "A")
                link(remaining, "", fade, "B")
                link(fade, "", turf, "TurfStrength")
        if build.errors:
            raise RuntimeError(str(build.errors))
    variant = copy(parent, parent.get_name() + "_SlatePaint")
    if variant.get_editor_property("parent") != master:
        EDIT.set_material_instance_parent(variant, master)
        EDIT.update_material_instance(variant)
    errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(variant)
    if errors:
        raise RuntimeError(str(errors))
    return variant


def restore():
    tick = getattr(u, STATE + "_tick", None)
    if tick is not None:
        u.unregister_slate_post_tick_callback(tick)
        delattr(u, STATE + "_tick")
    for path, original, preview in getattr(u, STATE, []):
        component = u.find_object(None, path)
        if component and component.get_material(0) == preview:
            component.set_material(0, original)
    setattr(u, STATE, [])


def preview(source):
    restore()
    if source == "restore":
        return
    path = Path(source)
    data = json.loads(path.read_text(encoding="ascii"))
    wanted = set(data["blocks"])
    if not wanted:
        print("No terrain paint in this area")
        return
    world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError("Start PIE before auditioning the terrain paint")
    mask = u.RenderingLibrary.import_buffer_as_texture2d(world, (path.parent / data["mask"]).read_bytes())
    if not mask or not mask.get_editor_property("srgb"):
        raise RuntimeError("Expected sRGB terrain mask")
    x0, y0 = divmod(data["bounds"][0], 256)
    x1, y1 = divmod(data["bounds"][1], 256)
    rect = u.LinearColor(x0*19200, -y0*19200, 1/((x1-x0+1)*19200), -1/((y1-y0+1)*19200))
    variants = {}
    last_origin = None
    elapsed = 0.0

    def refresh():
        nonlocal last_origin
        origin = u.GameplayStatics.get_world_origin_location(world)
        origin_key = (origin.x, origin.y, origin.z)
        previous = {row[0]: row for row in getattr(u, STATE, [])}
        bindings = []
        for actor in u.GameplayStatics.get_all_actors_with_tag(world, "AcTerrainSurface"):
            bind_actor(actor, origin, origin_key != last_origin, previous, bindings)
        for path, original, mid in previous.values():
            component = u.find_object(None, path)
            if component and component.get_material(0) == mid:
                component.set_material(0, original)
        setattr(u, STATE, bindings)
        last_origin = origin_key

    def bind_actor(actor, origin, rebased, previous, bindings):
        p = actor.get_actor_location()
        x, y = (p.x+origin.x)/19200, -(p.y+origin.y)/19200
        word = round(x)*256 + round(y)
        if word not in wanted or abs(x-round(x)) > .00005 or abs(y-round(y)) > .00005:
            return
        for comp in actor.get_components_by_class(u.StaticMeshComponent):
            path = comp.get_path_name()
            original = comp.get_material(0)
            old = previous.pop(path, None)
            if old and original == old[2]:
                if not rebased:
                    bindings.append(old)
                    continue
                original = old[1]
            if not original or original.get_base_material().get_name() not in ("M_AcTerrainSplat", "M_TundraTerrain"):
                continue
            parent = original.get_editor_property("parent")
            if not any(key in parent.get_name() for key in ("_Common_", "_NoVolcanic_")):
                continue
            if parent not in variants:
                variants[parent] = paint_variant(parent)
            mid = u.MaterialLibrary.create_dynamic_material_instance(world, variants[parent])
            mid.copy_parameter_overrides(original)
            mid.set_vector_parameter_value("SlatePaintRect", rect)
            mid.set_texture_parameter_value("SlatePaintMask", mask)
            mid.set_scalar_parameter_value("TundraBedrockStrength", 0.88)
            if mid.get_texture_parameter_value("SlatePaintMask") != mask:
                raise RuntimeError("Mask parameter did not bind")
            comp.set_material(0, mid)
            bindings.append((path, original, mid))

    def tick(delta):
        nonlocal elapsed
        elapsed += delta
        if elapsed < 1.0:
            return
        elapsed = 0.0
        if u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world() != world:
            restore()
            return
        refresh()

    refresh()
    setattr(u, STATE + "_tick", u.register_slate_post_tick_callback(tick))
    print(f"Bound slate paint on {len(getattr(u, STATE))} resident components; watching {len(wanted)} blocks")


if __name__ == "__main__":
    preview(sys.argv[1])
