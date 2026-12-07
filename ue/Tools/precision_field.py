"""The sanctioned way for Python material generators to reach absolute world position (#3975).

The UE origin rebases near the player, so WorldPosition is small, but a pattern built on it would
jump at every rebase. Adding MPC_AcWorld.WorldOriginCm back recovers AC's absolute coordinates
(to ~49 km). The sum below stays in the large-world type, so graph math on it is exact; a custom
node receives it twice: as a float <Name>, good only to about half a centimetre (fine for coverage
and data-map UVs and metre-scale waves), and as LWC<Name>, exact, which centimetre detail and hashes
must use through AcPrecisionField.ush (INCLUDE). The C++ generators use AcPrecisionFieldGraph.h.
The source-hygiene guard (Rule 9) keeps the parameter name out of every other generator.
"""
import unreal

INCLUDE = "/Plugin/AcBridge/Private/AcPrecisionField.ush"


def add_world_origin_cm(create, world_mpc_obj, x, y):
    """The uniform integer-cm rebase offset, exactly representable across AC's world."""
    mel = unreal.MaterialEditingLibrary
    origin = create(unreal.MaterialExpressionCollectionParameter, x - 140, y)
    origin.set_editor_property("collection", unreal.load_asset(world_mpc_obj))
    origin.set_editor_property("parameter_name", "WorldOriginCm")
    origin_xyz = create(unreal.MaterialExpressionComponentMask, x, y)
    for channel, enabled in (("r", True), ("g", True), ("b", True), ("a", False)):
        origin_xyz.set_editor_property(channel, enabled)
    mel.connect_material_expressions(origin, "", origin_xyz, "")
    return origin_xyz


def add_world_position_cm(create, world_mpc_obj, x, y):
    """Absolute AC world position in cm (float3, large-world): WorldPosition + WorldOriginCm.

    create(cls, x, y) makes an expression in the target material or material function. Returns
    the sum. Mask it in the graph as needed; never pass its float form to fine detail."""
    mel = unreal.MaterialEditingLibrary
    position = create(unreal.MaterialExpressionWorldPosition, x - 300, y)
    origin_xyz = add_world_origin_cm(create, world_mpc_obj, x - 160, y - 120)
    absolute = create(unreal.MaterialExpressionAdd, x, y)
    mel.connect_material_expressions(position, "", absolute, "A")
    mel.connect_material_expressions(origin_xyz, "", absolute, "B")
    return absolute


def add_tile_anchored_position_cm(create, world_mpc_obj, period_cm, x, y):
    """WorldPosition + (WorldOriginCm mod period_cm): float3, small and precise near the camera.

    For texture coordinates that repeat every period_cm (a whole number of every tile used): they
    map exactly as the absolute position would, without its large magnitude, and stay continuous
    in view (the wrap moves only with a rebase, by whole periods). Not for noise or hashes, which
    do not repeat; give those add_world_position_cm's exact form."""
    mel = unreal.MaterialEditingLibrary
    position = create(unreal.MaterialExpressionWorldPosition, x - 300, y)
    origin_xyz = add_world_origin_cm(create, world_mpc_obj, x - 160, y - 120)
    period = create(unreal.MaterialExpressionConstant, x - 160, y - 200)
    period.set_editor_property("r", period_cm)
    wrapped = create(unreal.MaterialExpressionFmod, x - 60, y - 120)
    mel.connect_material_expressions(origin_xyz, "", wrapped, "A")
    mel.connect_material_expressions(period, "", wrapped, "B")
    anchored = create(unreal.MaterialExpressionAdd, x, y)
    mel.connect_material_expressions(position, "", anchored, "A")
    mel.connect_material_expressions(wrapped, "", anchored, "B")
    return anchored
