"""Shared biome-motion graph builder, without running the asset importer."""
import hashlib
import inspect

import unreal

from material_graph_edit import FunctionInterface
from wind_wake_material import build_wind_wake_mf

MF_PATH = "/Game/Mattekar/RuntimeContent"
MF_NAME = "MF_AcBiomeMotion"
WORLD_MPC = "/Game/Mattekar/RuntimeContent/MPC_AcWorld.MPC_AcWorld"
# Asset metadata naming the generator that produced the saved graph. Rebuilding
# an unchanged graph still rewrites the package (new node names and GUIDs).
FINGERPRINT_TAG = "MattekarGeneratorFingerprint"
# Presses (#2827, #2833), written by UAcBiomeMotionResolver; matches
# FAcBiomeRestingPressV1::MaxShaderStamps (tools/harness/test_biome_motion_material.py checks).
REST_SLOTS = 24


def world_art_pins(material_name):
    """The MF_AcBiomeMotion pins a world-art tree or foliage material sets beyond the shared rig's.

    A tree's boughs are a slow, lightly damped spring that sways a little less; shrubs, ferns and
    sparse grass spring quicker at full strength. Every one rotates its own boughs from the raw
    push, so none bends about the root (RawPush 1).
    """
    name = material_name.lower()
    tree = any(part in name for part in ("fir", "sapling", "broadleaf", "windtree"))
    return {"SpringHz": 0.45 if tree else 1.0, "MotionStrength": 0.7 if tree else 1.0, "RawPush": 1.0}


def graph_fingerprint(biome_mpc_obj):
    """Identify the graph `_rebuild_graph` generates from these collections."""
    source = "\n".join((inspect.getsource(_rebuild_graph), inspect.getsource(_press_slots),
                        str(REST_SLOTS), biome_mpc_obj, WORLD_MPC))
    return hashlib.sha256(source.encode("utf-8")).hexdigest()


def biome_motion_mf_state(biome_mpc_obj, mf_path=MF_PATH, mf_name=MF_NAME):
    """Return 'missing', 'stale' or 'current' for the saved function."""
    obj = f"{mf_path}/{mf_name}.{mf_name}"
    library = unreal.EditorAssetLibrary
    mf = unreal.load_asset(obj) if library.does_asset_exist(obj) else None
    if mf is None:
        return "missing"
    if library.get_metadata_tag(mf, FINGERPRINT_TAG) != graph_fingerprint(biome_mpc_obj):
        return "stale"
    return "current"


def build_biome_motion_mf(tools, biome_mpc_obj, mf_path=MF_PATH, mf_name=MF_NAME, force=False):
    """ADR 0030 P3 shared, default-off ambient sway, four-stamp contact deformation and
    the resting-object presses (#2827).

    Leaves a current function untouched unless `force` is set.
    """
    obj = f"{mf_path}/{mf_name}.{mf_name}"
    mel = unreal.MaterialEditingLibrary
    world_collection = unreal.load_asset(WORLD_MPC)
    if world_collection is None:
        raise RuntimeError("biome wind requires MPC_AcWorld for rebase-stable gusts")
    # Narrow regeneration must add the new driver without recreating existing GUIDs.
    mpc = unreal.load_asset(biome_mpc_obj)
    if mpc is None:
        raise RuntimeError("biome wind requires MPC_AcWeather for shared wind drivers")
    scalars = list(mpc.get_editor_property("scalar_parameters"))
    if not any(str(p.get_editor_property("parameter_name")) == "SnowWindBlend" for p in scalars):
        parameter = unreal.CollectionScalarParameter()
        parameter.set_editor_property("parameter_name", "SnowWindBlend")
        parameter.set_editor_property("default_value", 0.0)
        mpc.set_editor_property("scalar_parameters", scalars + [parameter])
        unreal.EditorAssetLibrary.save_loaded_asset(mpc)
    vectors = list(mpc.get_editor_property("vector_parameters"))
    have_vectors = {str(p.get_editor_property("parameter_name")) for p in vectors}
    added = []
    for name in (["WindView", "BiomeRestBounds"] + [f"BiomeRest{i}" for i in range(REST_SLOTS)] +
                 [f"BiomeRestExtent{i}" for i in range(REST_SLOTS)] +
                 [f"BiomeRestSpring{i}" for i in range(REST_SLOTS)]):
        if name not in have_vectors:
            parameter = unreal.CollectionVectorParameter()
            parameter.set_editor_property("parameter_name", name)
            parameter.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
            added.append(parameter)
    if added:
        mpc.set_editor_property("vector_parameters", vectors + added)
        unreal.EditorAssetLibrary.save_loaded_asset(mpc)
    # The spell wakes (#4951) the motion adds to the weather's wind.
    wake_obj = build_wind_wake_mf(tools, biome_mpc_obj)
    if wake_obj is None:
        return None
    if not force and biome_motion_mf_state(biome_mpc_obj, mf_path, mf_name) == "current":
        unreal.log(f"[import_assets] biome-motion MF is current -> {obj}")
        return obj
    mf = unreal.load_asset(obj) if unreal.EditorAssetLibrary.does_asset_exist(obj) else None
    if mf is None:
        mf = tools.create_asset(mf_name, mf_path, unreal.MaterialFunction,
                                unreal.MaterialFunctionFactoryNew())
    if mf is None:
        unreal.log_warning("[import_assets] MF_AcBiomeMotion creation failed")
        return None
    _rebuild_graph(mf, biome_mpc_obj, world_collection, unreal.load_asset(wake_obj))
    unreal.EditorAssetLibrary.set_metadata_tag(mf, FINGERPRINT_TAG, graph_fingerprint(biome_mpc_obj))
    mel.update_material_function(mf, None)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built biome-motion MF -> {obj}")
    return obj


def _press_slots(code):
    """Expand the press-slot placeholder for REST_SLOTS slots."""
    rests = "\n".join(f"    APPLY_REST(Rest{i}, RestExtent{i})" for i in range(REST_SLOTS))
    springs = "\n".join(f"    APPLY_SPRING(Rest{i}, RestExtent{i}, RestSpring{i})" for i in range(REST_SLOTS))
    return code.replace("@APPLY_RESTS@", rests).replace("@APPLY_SPRINGS@", springs)


def _rebuild_graph(mf, biome_mpc_obj, world_collection, wake_function):
    """Replace the implementation nodes, keeping the serialized interface pins."""
    mel = unreal.MaterialEditingLibrary
    interface = FunctionInterface(mf)

    def fx(cls, x, y):
        return mel.create_material_expression_in_function(mf, cls, x, y)

    strength = interface.input("MotionStrength", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -260)
    archetype = interface.input("Archetype", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -180)
    calm = interface.input("CalmBreeze", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -120)
    calm.set_editor_property("use_preview_value_as_default", True)
    calm.set_editor_property("preview_value", unreal.Vector4f())
    rooted = interface.input("Rooted", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -60)
    rooted.set_editor_property("use_preview_value_as_default", True)
    rooted.set_editor_property("preview_value", unreal.Vector4f())
    root_height = interface.input("RootHeightCm", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -340)
    root_height.set_editor_property("use_preview_value_as_default", True)
    root_height.set_editor_property("preview_value", unreal.Vector4f())
    maximum_offset = interface.input("MaximumOffsetCm", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -420)
    maximum_offset.set_editor_property("use_preview_value_as_default", True)
    maximum_offset.set_editor_property("preview_value", unreal.Vector4f())
    # The plant spring's natural frequency in Hz; 0 (unwired) derives it from the archetype.
    spring_hz = interface.input("SpringHz", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -500)
    spring_hz.set_editor_property("use_preview_value_as_default", True)
    spring_hz.set_editor_property("preview_value", unreal.Vector4f())
    # 0 (unwired) turns each vertex about the plant's root; 1 returns the raw push for a caller
    # that rotates its own boughs (the world-art tree and foliage rig).
    raw_push = interface.input("RawPush", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -580)
    raw_push.set_editor_property("use_preview_value_as_default", True)
    raw_push.set_editor_property("preview_value", unreal.Vector4f())
    # Existing callers keep grass contact (0). Boughs opt into springs (1),
    # while a solid trunk can request wind only (-1).
    contact_response = interface.input("ContactResponse", unreal.FunctionInputType.FUNCTION_INPUT_SCALAR, -900, -660)
    contact_response.set_editor_property("use_preview_value_as_default", True)
    contact_response.set_editor_property("preview_value", unreal.Vector4f())
    world = fx(unreal.MaterialExpressionWorldPosition, -900, -80)
    # Issue #2830: the instance's own pivot, not ObjectPositionWS. For the landblock-wide
    # ground-cover HISMs that node resolves to the component's bounds centre, often tens of
    # metres from the plant, which faded near grass to rest. Local space is per instance.
    origin_local = fx(unreal.MaterialExpressionConstant3Vector, -1100, 0)
    pivot = fx(unreal.MaterialExpressionTransformPosition, -900, 0)
    pivot.set_editor_property("transform_source_type",
                              unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
    pivot.set_editor_property("transform_type",
                              unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    mel.connect_material_expressions(origin_local, "", pivot, "")
    sample = interface.input("WindSamplePosition", unreal.FunctionInputType.FUNCTION_INPUT_VECTOR3, -1100, -80)
    # Where a plant reads the wind and the contact stamps: one point per plant, so a tuft sways
    # as one piece instead of rippling vertex by vertex. Trees pass each bough's pivot; a caller
    # that omits it reads at the instance pivot. UE compiles the connected Preview expression
    # before the numeric PreviewValue, so keep the preview as the default.
    sample.set_editor_property("use_preview_value_as_default", True)
    mel.connect_material_expressions(pivot, "", sample, "Preview")
    local = fx(unreal.MaterialExpressionLocalPosition, -620, 0)
    local.set_editor_property("included_offsets", unreal.PositionIncludedOffsets.EXCLUDE_OFFSETS)
    time = fx(unreal.MaterialExpressionTime, -900, 80)

    def collection(name, x, y):
        node = fx(unreal.MaterialExpressionCollectionParameter, x, y)
        node.set_editor_property("collection", unreal.load_asset(biome_mpc_obj))
        node.set_editor_property("parameter_name", name)
        return node

    wind = collection("BiomeWind", -900, 160)
    phase_offset = collection("WindPhaseOffset", -900, 220)
    snow_wind = collection("SnowWindBlend", -620, 220)
    origin = fx(unreal.MaterialExpressionCollectionParameter, -900, 200)
    origin.set_editor_property("collection", world_collection)
    origin.set_editor_property("parameter_name", "WorldOriginCm")
    reduced = collection("BiomeReducedMotion", -620, 160)
    # Main-camera position, published by UAcVegetationWindDomain (w = 1 when live). Shadow
    # passes see the shadow view, so the wind fade cannot use the pass's own camera.
    view = collection("WindView", -620, 100)
    contacts = [collection(f"BiomeContact{i}", -900, 260 + i * 80) for i in range(4)]
    directions = [collection(f"BiomeContactDirection{i}", -620, 260 + i * 80)
                  for i in range(4)]
    # One circle around every live press slot (x, y, radius, live), so far grass skips them all.
    rest_bounds = collection("BiomeRestBounds", -620, 520)
    rests = [collection(f"BiomeRest{i}", -900, 600 + i * 80) for i in range(REST_SLOTS)]
    extents = [collection(f"BiomeRestExtent{i}", -620, 600 + i * 80) for i in range(REST_SLOTS)]
    springs = [collection(f"BiomeRestSpring{i}", -350, 600 + i * 80) for i in range(REST_SLOTS)]
    # Spell wakes (#4951): their push where the plant reads the wind, through its own spring.
    plant_hz = fx(unreal.MaterialExpressionCustom, -620, -760)
    plant_hz.set_editor_property("description", "The plant spring's natural frequency")
    plant_hz.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    plant_hz.set_editor_property("include_file_paths", ["/Plugin/AcBridge/Private/AcWindField.ush"])
    hz_inputs = []
    for name in ("SpringHz", "Archetype"):
        item = unreal.CustomInput()
        item.set_editor_property("input_name", name)
        hz_inputs.append(item)
    plant_hz.set_editor_property("inputs", hz_inputs)
    plant_hz.set_editor_property("code", "return AcWindSpringHz(SpringHz, saturate(Archetype));")
    mel.connect_material_expressions(spring_hz, "", plant_hz, "SpringHz")
    mel.connect_material_expressions(archetype, "", plant_hz, "Archetype")
    wake = fx(unreal.MaterialExpressionMaterialFunctionCall, -420, -760)
    if wake_function is None or not wake.set_material_function(wake_function):
        raise RuntimeError("failed to bind MF_AcWindWake to biome motion")
    mel.connect_material_expressions(sample, "", wake, "Position")
    mel.connect_material_expressions(plant_hz, "", wake, "Hz")
    deform = fx(unreal.MaterialExpressionCustom, -220, 0)
    deform.set_editor_property("description", "Bounded biome wind and contact deformation")
    deform.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    deform.set_editor_property("include_file_paths", ["/Plugin/AcBridge/Private/AcWindField.ush"])
    names = (["MotionStrength", "Archetype", "CalmBreeze", "Rooted", "RootHeightCm", "MaximumOffsetCm", "SpringHz", "RawPush", "ContactResponse", "WorldPos", "VertexPos", "Pivot", "LocalPos", "Time", "Wind", "Reduced", "WorldOrigin", "PhaseOffset", "SnowWind", "WindView", "RestBounds"] +
             [f"Contact{i}" for i in range(4)] +
             [f"Direction{i}" for i in range(4)] +
             [f"Rest{i}" for i in range(REST_SLOTS)] +
             [f"RestExtent{i}" for i in range(REST_SLOTS)] +
             [f"RestSpring{i}" for i in range(REST_SLOTS)] + ["Wake"])
    inputs = []
    for name in names:
        item = unreal.CustomInput()
        item.set_editor_property("input_name", name)
        inputs.append(item)
    deform.set_editor_property("inputs", inputs)
    deform.set_editor_property("code", _press_slots("""
// Issue #1604: fade the sway out before the primitive's WPO disable distance, where the
// engine stops evaluating the offset outright. Reaching zero first means no crown or clump
// snaps from mid-sway to rest at the cutoff. The engine measures to the instance bounds
// from the main view; the 15 percent margin covers a tall crown whose pivot sits below its bounds centre.
// Measured from the instance pivot (#2830), so a whole plant fades as one.
float Fade = 1.0;
FPrimitiveSceneData WindPrimitive = GetPrimitiveData(Parameters);
[branch] if (WindView.w > 0.0 &&
    (WindPrimitive.Flags & PRIMITIVE_SCENE_DATA_FLAG_WPO_DISABLE_DISTANCE) != 0) {
    float WindRadius = sqrt(WindPrimitive.InstanceWPODisableDistanceSquared);
    Fade = 1.0 - smoothstep(0.55 * WindRadius, 0.85 * WindRadius, length(Pivot - WindView.xyz));
}
float Motion = saturate(MotionStrength) * (1.0 - saturate(Reduced)) * Fade;
// Resting presses are static, so reduced motion keeps them; a primitive with no authored motion
// (stones, mushrooms) never presses.
// Presses are tested only inside the circle around every live slot (RestBounds: centre, radius, live),
// so the grass far from every press skips them with one distance check.
float2 FromPresses = VertexPos.xy - RestBounds.xy;
float Press = (ContactResponse == 0.0 && MotionStrength > 0.0 && RestBounds.w > 0.0 &&
               dot(FromPresses, FromPresses) < RestBounds.z * RestBounds.z) ? Fade : 0.0;
[branch] if (Motion == 0.0 && Press == 0.0) return float3(0,0,0);
float A = saturate(Archetype);
float Height = lerp(saturate((VertexPos.z - Pivot.z) / lerp(65.0, 190.0, A)),
                    saturate(LocalPos.z / (RootHeightCm > 0.0 ? RootHeightCm : 40.0)), saturate(Rooted));
float WindAmount = saturate(length(Wind.xy));
// CalmBreeze remains a serialized compatibility pin; only Weather supplies wind.
float2 WindDir = Wind.xy / max(length(Wind.xy), 0.0001);
float2 CrossWind = float2(-WindDir.y, WindDir.x);
float2 AbsoluteXY = WorldPos.xy + WorldOrigin.xy;
// Shared 36 m gust fronts travel DOWNWIND at 12 m/s. Constant propagation speed
// avoids phase jumps when weather strength changes. Fine motion varies by plant.
float Along = dot(AbsoluteXY, WindDir) + PhaseOffset.x;
float Across = dot(AbsoluteXY, CrossWind) + PhaseOffset.y;
// Authored stems resist bending low down; fern tips trail the same front.
float Stem = saturate(Rooted) * smoothstep(0.25, 0.60, A);
float Frond = saturate(Rooted) * smoothstep(0.60, 1.0, A);
float TipDelay = lerp(0.18 * Stem, 0.65, Frond) * Height;
float StrongWind = smoothstep(0.2, 0.9, WindAmount);
float Storm = smoothstep(0.9, 1.0, WindAmount) * saturate(Rooted);
// Every plant is a damped spring (AcWindField.ush): the steady wind holds a lean and each gust
// front adds a push the plant rises with, springs back from and rings down after, at its own
// natural frequency. Fronts carry their own strengths, so the wind reads as windy, a gust, windy
// again. A storm warps the fronts' arrival and strengthens them; nothing pulls a plant upwind.
float GustPhase = AcWindGustFieldPhase(Along, Across, Time, Storm);
float PlantHz = AcWindSpringHz(SpringHz, A);
float Spring = AcWindSpringGust(GustPhase, PlantHz, AcWindSpringDamping(PlantHz), TipDelay,
                                AcWindStrongFronts(StrongWind, Storm));
 // Keep the flutter clock independent of changing weather strength. Multiplying
 // total game time by a changing frequency creates age-dependent phase whips.
 float Frequency = lerp(lerp(2.0, 3.5, A), lerp(3.2, 1.6, Frond), Stem) * 2.5;
// Fine per-plant variation stays attached to the landscape during a heading turn.
// Fixed 35-degree axes preserve the original default look; never track wind heading.
float FineAlong = dot(AbsoluteXY, float2(0.819152, 0.573576));
float FineAcross = dot(AbsoluteXY, float2(-0.573576, 0.819152));
float Flutter = sin(FineAlong * 0.025 - (Time - TipDelay) * Frequency + FineAcross * 0.013);
// Steady lean plus the springs' gust response; a storm leans harder and gusts harder.
float Wave = lerp(0.30, 0.42, StrongWind) + 0.08 * Storm
           + (lerp(0.40, 0.80, StrongWind) + 0.20 * Storm) * Spring
           + lerp(0.08, 0.035, Stem) * Flutter;
float Snow = saturate(SnowWind);
[branch] if (Snow > 0.0)
    Wave = lerp(Wave, AcWindSnowDrive(Along, Across, Time) + 0.025 * Flutter, Snow);
float TipAmplitude = lerp(lerp(2.0, 13.0, A), 30.0, saturate(Rooted));
// A passing spell's wake (#4951) of strength 1 swings a plant about as far as a storm's strong front.
float WakeAmplitude = TipAmplitude * lerp(2.0, 3.0, saturate(Rooted));
TipAmplitude *= lerp(1.0, 3.0, StrongWind * saturate(Rooted));
// Use the fern's movement budget over the gust cycle instead of driving it
// continuously into the cap: a held bent pose barely reads as moving wind.
if (MaximumOffsetCm > 0.0)
    TipAmplitude = lerp(TipAmplitude, MaximumOffsetCm / max(MotionStrength, 0.01), Frond);
float BendMask = pow(Height, lerp(lerp(2.0, 3.0, Stem), 1.6, Frond));
float2 Offset = WindDir * Wave * WindAmount * TipAmplitude * BendMask;
// Fine lateral frond motion sits over the downwind bend, with a fixed base.
Offset += CrossWind * Flutter * lerp(0.04, 0.12, StrongWind) * lerp(1.0, 0.35, Storm)
        * Frond * WindAmount * TipAmplitude * Height * Height * Height;
// A storm's gusts buffet plants sideways, under the dominant downwind drive.
[branch] if (Storm > 0.0) {
    float Turbulence = sin(FineAlong * 0.0041 - Time * 4.7 + FineAcross * 0.0027);
    Offset += CrossWind * Storm * (1.0 - Snow) * (0.10 + 0.25 * saturate(Spring)) * Turbulence
            * WindAmount * TipAmplitude * BendMask;
}
[branch] if (Snow > 0.0)
    Offset += CrossWind * Snow * 0.08 * AcWindSnowCross(Along, Across, Time)
            * WindAmount * TipAmplitude * BendMask;
// Spell wakes (#4951; MF_AcWindWake): the push of a projectile flying past, through this plant's own spring, laid
// over the weather's wind and felt in calm too. It asks for a lean about the root, as a passing body's parting does,
// so short grass bends as far as a tall clump: scaled by each plant's own wind amplitude, the lawn barely moved
// while the clumps beside it swung. A wake of strength 1 leans a plant about WakeLeanRadians at its peak. A bough
// rig that turns the raw push into its own rotation (RawPush 1) takes it as a gust's push instead, and a fern
// spends its movement budget as it does on a gust.
const float WakeLeanRadians = 0.6;
float WakeRise = max(lerp(VertexPos.z - Pivot.z, LocalPos.z, saturate(Rooted)), 0.0);
if (MaximumOffsetCm > 0.0)
    WakeAmplitude = lerp(WakeAmplitude, MaximumOffsetCm / max(MotionStrength, 0.01), Frond);
Offset += Wake * lerp(WakeLeanRadians * WakeRise, WakeAmplitude * BendMask, saturate(RawPush));
float Compression = 0.0;
float ContactArchetype = lerp(A, 0.25, saturate(Rooted));
#define APPLY_CONTACT(C,D) [branch] if ((D).z > 0.0) { float R=max((C).w,1.0); float Influence=saturate(1.0-length(WorldPos.xy-(C).xy)/R)*saturate((D).z); Offset += (D).xy*Influence*lerp(4.0,18.0,ContactArchetype)*Height; Compression=max(Compression,Influence); }
[branch] if (ContactResponse == 0.0) {
    APPLY_CONTACT(Contact0, Direction0)
    APPLY_CONTACT(Contact1, Direction1)
    APPLY_CONTACT(Contact2, Direction2)
    APPLY_CONTACT(Contact3, Direction3)
}
// A reachable bough is brushed, never crushed by the grass trail. The same
// natural frequency and damping as its wind spring govern contact recoil.
// Spring slots carry actual crossing ages, so stopping or turning the player
// cannot reset an already brushed blade's clock. A standing patch is inert.
[branch] if (ContactResponse > 0.0 && RestBounds.w > 0.0 &&
             dot(FromPresses, FromPresses) < RestBounds.z * RestBounds.z) {
    const float ContactEnvelopeCm = 18.0;
    float2 ContactOffset = float2(0.0, 0.0);
    #define APPLY_SPRING(C,E,S) [branch] if ((S).w > 0.0 && (E).z > 0.0) { float2 Rel=VertexPos.xy-(C).xy; float Reach=(E).x+(E).y+20.0; [branch] if (dot(Rel,Rel)<Reach*Reach) { float Cs=cos((C).w), Sn=sin((C).w); float2 Forward=float2(Cs,Sn); float2 Box=float2(dot(Rel,Forward),dot(Rel,float2(-Sn,Cs))); float2 Half=max((E).xy,1.0); float Gap=length(Box-clamp(Box,-Half,Half)); float Along=(clamp(Box.x,-Half.x,Half.x)+Half.x)/(2.0*Half.x); float Age=lerp((S).y,(S).x,Along); float Taper=lerp(saturate((E).w-1.0),1.0,Along); float AboveFeet=VertexPos.z-(C).z; float Body=(1.0-smoothstep(145.0,185.0,AboveFeet))*smoothstep(-20.0,0.0,AboveFeet); float Influence=(1.0-smoothstep(0.0,20.0,Gap))*saturate((E).z)*Taper*Body; ContactOffset+=Forward*(ContactEnvelopeCm*Influence*AcWindSpringImpulse(Age,PlantHz,AcWindSpringDamping(PlantHz))); } }
@APPLY_SPRINGS@
    // Overlapping body segments share a small envelope rather than multiplying
    // the displacement by the number of trail samples. No vertical compression.
    float Travel = length(ContactOffset);
    if (Travel > 0.0001) ContactOffset *= ContactEnvelopeCm*tanh(Travel/ContactEnvelopeCm)/Travel;
    Offset += ContactOffset * Height;
}
float2 Push = Offset * Motion;
float3 Result = float3(Push, -Compression * lerp(1.0, 5.0, ContactArchetype) * Height * Motion);
// Height above the root, measured the way Height is: rooted plants read their own mesh space.
float Rise = max(lerp(VertexPos.z - Pivot.z, LocalPos.z, saturate(Rooted)), 0.0);
// Issue #2840: turn each vertex about the plant's root rather than sliding it sideways, so a
// strongly leaning blade dips and keeps its length instead of stretching. The push sets the arc
// its tip travels; it stops short of lying flat. A bough rig that turns the raw push into its own
// rotation (world-art trees and shrubs) passes RawPush 1.
[branch] if (RawPush < 1.0) {
    float Lateral = length(Push);
    float Angle = min(Lateral / max(Rise, 1.0), 1.4);
    float2 Toward = Lateral > 0.0001 ? Push / Lateral : float2(0.0, 0.0);
    float3 Turned = float3(Toward * Rise * sin(Angle), Result.z - Rise * (1.0 - cos(Angle)));
    Result = lerp(Turned, Result, saturate(RawPush));
}
// Resting presses (#2827): grass inside an object's footprint is crushed nearly flat under it, and
// grass within RestMarginCm of it parts away, each blade turning about its own root so it keeps its
// length. Characters moving through the grass (#2833) part it more gently, along a chain of segments
// laid on the path they walked that fade with age; each blade leans the way the body went and away
// from the path, by how far off it stands, so nothing flips across the path as it moves. Each slot
// is an oriented box (centre + yaw, half extents + strength + kind). Kind is 0 for a resting object;
// for a character segment it is 1 + its tail's strength as a fraction of its head's (the strength),
// so the fade runs along the segment. The press that swings a vertex furthest wins.
[branch] if (Press > 0.0) {
    const float RestMarginCm = 20.0;
    // The footprint test is 2D: stop above a resting prop (at most 1 m tall) so a crown or bough
    // overhanging a dropped item is not pressed.
    const float RestReachCm = 100.0;
    // Blades crush nearly flat under a resting object; a passing body only parts them.
    const float CrushAngle = 1.5;
    const float PartAngle = 0.8;
    float Lean = 0.0;
    float2 LeanDir = float2(0.0, 0.0);
    // A slot's box is tested only near it, so far grass pays one distance check per slot.
    #define APPLY_REST(C,E) [branch] if ((E).z > 0.0) { float2 Rel=VertexPos.xy-(C).xy; float Reach=(E).x+(E).y+RestMarginCm; [branch] if (dot(Rel,Rel) < Reach*Reach) { float Cs=cos((C).w); float Sn=sin((C).w); float2 Box=float2(dot(Rel,float2(Cs,Sn)),dot(Rel,float2(-Sn,Cs))); float2 Half=max((E).xy,1.0); float2 Out=Box-clamp(Box,-Half,Half); float Gap=length(Out); float Along=(clamp(Box.x,-Half.x,Half.x)+Half.x)/(2.0*Half.x); float Taper=(E).w>0.0 ? lerp(saturate((E).w-1.0),1.0,Along) : 1.0; float Influence=(1.0-smoothstep(0.0,RestMarginCm,Gap))*saturate((E).z)*(1.0-smoothstep(RestReachCm,RestReachCm+60.0,VertexPos.z-(C).z))*Taper; float Swing=Influence*((E).w>0.0 ? PartAngle : CrushAngle); [branch] if (Swing > Lean) { float2 Local=(E).w>0.0 ? normalize(float2(0.5,clamp(Box.y/Half.y,-1.5,1.5))) : (Gap>0.01 ? Out/Gap : normalize(Box/Half+float2(0.0001,0.0))); Lean=Swing; LeanDir=Local.x*float2(Cs,Sn)+Local.y*float2(-Sn,Cs); } } }
@APPLY_RESTS@
    float Angle = Lean * Press;
    Result += float3(LeanDir * Rise * sin(Angle), -Rise * (1.0 - cos(Angle)));
}
// Added herbs/ferns bound wind AND overlapping contact stamps inside the checked
// placement envelope. Zero keeps the existing grass/retail response unchanged.
// A soft knee, not a clamp: a clamp held trees and herbs flat at the envelope through every
// strong gust. Untouched below 60 percent of it, then easing toward it without reaching it.
[branch] if (MaximumOffsetCm > 0.0) {
    float Knee = 0.6 * MaximumOffsetCm;
    float Length = length(Result);
    if (Length > Knee)
        Result *= (Knee + (MaximumOffsetCm - Knee) * tanh((Length - Knee) / (MaximumOffsetCm - Knee))) / Length;
}
return Result;
"""))
    nodes = ([strength, archetype, calm, rooted, root_height, maximum_offset, spring_hz, raw_push, contact_response, sample, world, pivot, local, time, wind, reduced, origin, phase_offset, snow_wind, view] +
             [rest_bounds] + contacts + directions + rests + extents + springs + [wake])
    for node, name in zip(nodes, names):
        mel.connect_material_expressions(node, "", deform, name)
    output = interface.output("WorldPositionOffset", 80, 0)
    mel.connect_material_expressions(deform, "", output, "")
    interface.finish()
