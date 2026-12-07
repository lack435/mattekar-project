"""MF_AcWindWake: the spell wakes' push at a point, for every material the wind moves (#4951).

UAcSpellWakeDomain writes the wakes passing spell projectiles leave into MPC_AcWeather (AcWindWake.h); this
function reads them there and returns their push (AcWindField.ush AcWindWakeSlot), XY in world space: through a
plant spring of Hz (above 0) or, with Hz 0, the air's own force. MF_AcBiomeMotion and the fire and contained water
materials call it, each adding the push to the wind it already answers.

Rebuilt by import_assets.py and regenerate_biome_motion.py when stale (its fingerprint names this file's graph).
"""
import hashlib
import inspect

import unreal

from material_graph_edit import FunctionInterface

MF_PATH = "/Game/Mattekar/RuntimeContent"
MF_NAME = "MF_AcWindWake"
MF_OBJ = f"{MF_PATH}/{MF_NAME}.{MF_NAME}"
FINGERPRINT_TAG = "MattekarGeneratorFingerprint"
# AcWindWake::MaxSlots (Util/AcWindWake.h).
WAKE_SLOTS = 8


def wake_parameters():
    """MPC_AcWeather's vector parameters the wakes take: one circle around them, then each slot's start, end and
    shape."""
    return (["WindWakeBounds"] + [f"WindWake{i}" for i in range(WAKE_SLOTS)] +
            [f"WindWakeEnd{i}" for i in range(WAKE_SLOTS)] + [f"WindWakeShape{i}" for i in range(WAKE_SLOTS)])


def ensure_wake_parameters(mpc):
    """Add the wake parameters MPC_AcWeather lacks (all zero: no wake); True when it changed."""
    vectors = list(mpc.get_editor_property("vector_parameters"))
    have = {str(p.get_editor_property("parameter_name")) for p in vectors}
    added = []
    for name in wake_parameters():
        if name not in have:
            parameter = unreal.CollectionVectorParameter()
            parameter.set_editor_property("parameter_name", name)
            parameter.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
            added.append(parameter)
    if added:
        mpc.set_editor_property("vector_parameters", vectors + added)
        unreal.EditorAssetLibrary.save_loaded_asset(mpc)
    return bool(added)


def _code():
    slots = "\n".join(f"    Push += AcWindWakeSlot(Position, Wake{i}, WakeEnd{i}, WakeShape{i}, Hz);"
                      for i in range(WAKE_SLOTS))
    return ("float2 Push = float2(0.0, 0.0);\n"
            "// Bounds circles every spot a wake reaches (centre XY, radius, live): elsewhere one check.\n"
            "float2 FromBounds = Position.xy - Bounds.xy;\n"
            "[branch] if (Bounds.w > 0.0 && dot(FromBounds, FromBounds) < Bounds.z * Bounds.z) {\n"
            f"{slots}\n"
            "}\n"
            "return Push;\n")


def graph_fingerprint(biome_mpc_obj):
    source = "\n".join((inspect.getsource(_rebuild_graph), _code(), biome_mpc_obj))
    return hashlib.sha256(source.encode("utf-8")).hexdigest()


def wind_wake_mf_state(biome_mpc_obj):
    """'missing', 'stale' or 'current'."""
    library = unreal.EditorAssetLibrary
    mf = unreal.load_asset(MF_OBJ) if library.does_asset_exist(MF_OBJ) else None
    if mf is None:
        return "missing"
    return "current" if library.get_metadata_tag(mf, FINGERPRINT_TAG) == graph_fingerprint(biome_mpc_obj) else "stale"


def build_wind_wake_mf(tools, biome_mpc_obj, force=False):
    """Make MPC_AcWeather carry the wakes and MF_AcWindWake read them; the function's path, or None."""
    mpc = unreal.load_asset(biome_mpc_obj)
    if mpc is None:
        raise RuntimeError("spell wakes require MPC_AcWeather")
    ensure_wake_parameters(mpc)
    if not force and wind_wake_mf_state(biome_mpc_obj) == "current":
        return MF_OBJ
    mf = unreal.load_asset(MF_OBJ) if unreal.EditorAssetLibrary.does_asset_exist(MF_OBJ) else None
    if mf is None:
        mf = tools.create_asset(MF_NAME, MF_PATH, unreal.MaterialFunction, unreal.MaterialFunctionFactoryNew())
    if mf is None:
        unreal.log_warning("[import_assets] MF_AcWindWake creation failed")
        return None
    _rebuild_graph(mf, biome_mpc_obj)
    unreal.EditorAssetLibrary.set_metadata_tag(mf, FINGERPRINT_TAG, graph_fingerprint(biome_mpc_obj))
    unreal.MaterialEditingLibrary.update_material_function(mf, None)
    unreal.EditorAssetLibrary.save_asset(MF_OBJ)
    unreal.log(f"[import_assets] built wind-wake MF -> {MF_OBJ}")
    return MF_OBJ


def _rebuild_graph(mf, biome_mpc_obj):
    mel = unreal.MaterialEditingLibrary
    interface = FunctionInterface(mf)
    mpc = unreal.load_asset(biome_mpc_obj)

    def fx(cls, x, y):
        return mel.create_material_expression_in_function(mf, cls, x, y)

    # Where the wakes are sampled (world cm); unwired, the vertex's or pixel's own world position.
    position = interface.input("Position", unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -900, -200)
    position.set_editor_property("use_preview_value_as_default", True)
    world = fx(unreal.MaterialExpressionWorldPosition, -1100, -200)
    mel.connect_material_expressions(world, "", position, "Preview")
    # A plant spring's natural frequency; 0 (unwired) is the air's force.
    hz = interface.input("Hz", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -120)
    hz.set_editor_property("use_preview_value_as_default", True)
    hz.set_editor_property("preview_value", unreal.Vector4f())

    def collection(name, x, y):
        node = fx(unreal.MaterialExpressionCollectionParameter, x, y)
        node.set_editor_property("collection", mpc)
        node.set_editor_property("parameter_name", name)
        return node

    bounds = collection("WindWakeBounds", -900, -40)
    starts = [collection(f"WindWake{i}", -900, 40 + i * 80) for i in range(WAKE_SLOTS)]
    ends = [collection(f"WindWakeEnd{i}", -620, 40 + i * 80) for i in range(WAKE_SLOTS)]
    shapes = [collection(f"WindWakeShape{i}", -350, 40 + i * 80) for i in range(WAKE_SLOTS)]
    push = fx(unreal.MaterialExpressionCustom, -100, 0)
    push.set_editor_property("description", "Spell wakes' push")
    push.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    push.set_editor_property("include_file_paths", ["/Plugin/AcBridge/Private/AcWindField.ush"])
    names = (["Position", "Hz", "Bounds"] + [f"Wake{i}" for i in range(WAKE_SLOTS)] +
             [f"WakeEnd{i}" for i in range(WAKE_SLOTS)] + [f"WakeShape{i}" for i in range(WAKE_SLOTS)])
    inputs = []
    for name in names:
        item = unreal.CustomInput()
        item.set_editor_property("input_name", name)
        inputs.append(item)
    push.set_editor_property("inputs", inputs)
    push.set_editor_property("code", _code())
    for node, name in zip([position, hz, bounds] + starts + ends + shapes, names):
        mel.connect_material_expressions(node, "", push, name)
    output = interface.output("Push", 120, 0)
    mel.connect_material_expressions(push, "", output, "")
    interface.finish()
