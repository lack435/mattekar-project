"""Surface-response tail of the terrain splat (moved from
import_assets_terrain.build_splat_array_material): composes MF_AcSurfaceWeather over the finished
ground (wetness, puddles, snow, the classic-water shoreline foam, bedrock and volcanic dry response)
and wires BaseColor / Roughness / Specular / Normal, or plain matte when there is no function."""
import unreal
import precision_field
from import_assets_materials import (
    RUNTIME_CONTENT_ROOT,
    WATER_FOAM_BUBBLE_HLSL,
    WATER_FOAM_COLOR,
    WATER_FOAM_NOISE_HLSL,
    _expr,
    _matte,
    _static_switch,
)
from terrain_splat_water import TerrainBaker_WaterTypeLast, type_range_mask


WATER_FOAM_TERRAIN_GAIN = 3.0

# Classic-water foam: the fresh-water types (0x10 running, 0x11 standing) keep this fraction of
# the sea types' strength (0x12..0x14), matching the recipe ordering on the dedicated side.
WATER_CLASSIC_FOAM_FRESH_STRENGTH = 0.6


def build_surface_response(mat, mf_obj, *, wmask, base_idx, over_idx, over_w, final, final_weather,
                           water_mask, dedicated_fraction, puddle_affinity, skyopen, snow_depth,
                           town_ground, bedrock_mask, bedrock_normal, bedrock_surface,
                           volcanic_dry_specular, volcanic_snow_retention):
    """Connect mat's BaseColor / Roughness / Specular / Normal through MF_AcSurfaceWeather (mf_obj),
    or BaseColor = final plus matte when mf_obj is None."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    import holtburg_ground_material

    # ADR 0016: compose the shared surface-response function -- it owns BaseColor/Roughness/Specular
    # so wetness darkens/glosses the ground. At Wetness=0 (or SkyOpen=0) it is a no-op (BaseColor=final,
    # Roughness=1, Specular=0), i.e. identical to the previous _matte output. Absent -> plain matte.
    if mf_obj:
        call = _expr(mat, unreal.MaterialExpressionMaterialFunctionCall, 1040, 0)
        weather_function = unreal.load_asset(mf_obj)
        if weather_function is None or not call.set_material_function(weather_function):
            raise RuntimeError("failed to bind MF_AcSurfaceWeather to terrain material")

        def connect_weather_input(source, output_name, input_name):
            if not MEL.connect_material_expressions(source, output_name, call, input_name):
                raise RuntimeError(
                    f"failed to connect terrain weather input {input_name}")

        def connect_weather_output(output_name, destination, input_name):
            if not MEL.connect_material_expressions(call, output_name, destination, input_name):
                raise RuntimeError(
                    f"failed to connect terrain weather output {output_name}")

        r_dry = _expr(mat, unreal.MaterialExpressionConstant, 940, 180); r_dry.set_editor_property("r", 1.0)
        connect_weather_input(final_weather, "", "BaseColor")
        dry_roughness = r_dry
        if bedrock_mask is not None:
            bedrock_roughness = _expr(mat, unreal.MaterialExpressionComponentMask, 920, 610)
            bedrock_roughness.set_editor_property("r", True)
            bedrock_roughness.set_editor_property("g", False)
            bedrock_roughness.set_editor_property("b", False)
            bedrock_roughness.set_editor_property("a", False)
            MEL.connect_material_expressions(bedrock_surface, "", bedrock_roughness, "")
            dry_roughness = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1040, 610)
            MEL.connect_material_expressions(r_dry, "", dry_roughness, "A")
            MEL.connect_material_expressions(bedrock_roughness, "", dry_roughness, "B")
            MEL.connect_material_expressions(bedrock_mask, "", dry_roughness, "Alpha")
        dry_roughness = holtburg_ground_material.roughness(mat, _expr, dry_roughness, town_ground)
        connect_weather_input(dry_roughness, "", "Roughness")
        connect_weather_input(skyopen, "", "SkyOpen")
        connect_weather_input(water_mask, "", "WaterMask")
        connect_weather_input(puddle_affinity, "", "PuddleAffinity")
        puddles_on = _expr(mat, unreal.MaterialExpressionConstant, 940, 240); puddles_on.set_editor_property("r", 1.0)
        puddles_off = _expr(mat, unreal.MaterialExpressionConstant, 940, 280); puddles_off.set_editor_property("r", 0.0)
        tier_puddles = _static_switch(mat, "SurfaceTierHigh", puddles_on, puddles_off,
                                      1080, 240)
        connect_weather_input(tier_puddles, "", "PuddleStrength")
        connect_weather_input(puddles_on, "", "ResponseStrength")
        flat_snow = _expr(mat, unreal.MaterialExpressionCollectionParameter, 760, 500)
        flat_snow.set_editor_property("collection", unreal.load_asset(
            f"{RUNTIME_CONTENT_ROOT}/MPC_AcWeather.MPC_AcWeather"))
        flat_snow.set_editor_property("parameter_name", "SnowCover")
        tier_snow = _static_switch(mat, "SurfaceTierHigh", snow_depth, flat_snow,
                                   940, 500)
        weather_snow = tier_snow
        snow_suppress_mask = (volcanic_snow_retention
                              if volcanic_snow_retention is not None else bedrock_mask)
        if snow_suppress_mask is not None:
            snow_retention = _expr(mat, unreal.MaterialExpressionOneMinus, 1040, 540)
            MEL.connect_material_expressions(snow_suppress_mask, "", snow_retention, "")
            weather_snow = _expr(mat, unreal.MaterialExpressionMultiply, 1160, 500)
            MEL.connect_material_expressions(tier_snow, "", weather_snow, "A")
            MEL.connect_material_expressions(snow_retention, "", weather_snow, "B")
        connect_weather_input(weather_snow, "", "SnowDepth")
        vertex_color = _expr(mat, unreal.MaterialExpressionVertexColor, 760, 300)
        vertex_red = _expr(mat, unreal.MaterialExpressionComponentMask, 860, 300)
        vertex_red.set_editor_property("r", True); vertex_red.set_editor_property("g", False)
        vertex_red.set_editor_property("b", False); vertex_red.set_editor_property("a", False)
        MEL.connect_material_expressions(vertex_color, "", vertex_red, "")
        vertex_green = _expr(mat, unreal.MaterialExpressionComponentMask, 860, 390)
        vertex_green.set_editor_property("r", False); vertex_green.set_editor_property("g", True)
        vertex_green.set_editor_property("b", False); vertex_green.set_editor_property("a", False)
        MEL.connect_material_expressions(vertex_color, "", vertex_green, "")
        use_collection = _expr(mat, unreal.MaterialExpressionScalarParameter, 760, 360)
        use_collection.set_editor_property("parameter_name", "UsePuddleCollectionMask")
        use_collection.set_editor_property("default_value", 0.0)
        collection_mask = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 940, 330)
        MEL.connect_material_expressions(puddles_on, "", collection_mask, "A")
        MEL.connect_material_expressions(vertex_red, "", collection_mask, "B")
        MEL.connect_material_expressions(use_collection, "", collection_mask, "Alpha")
        connect_weather_input(collection_mask, "", "CollectionMask")
        slope_feather = _expr(mat, unreal.MaterialExpressionMultiply, 940, 410)
        MEL.connect_material_expressions(vertex_green, "", slope_feather, "A")
        MEL.connect_material_expressions(use_collection, "", slope_feather, "B")
        connect_weather_input(slope_feather, "", "SlopeFeather")
        connect_weather_input(use_collection, "", "UseSlopeFeather")
        connect_weather_input(vertex_color, "B", "RunoffX")
        connect_weather_input(vertex_color, "A", "RunoffY")
        dry_specular = _expr(mat, unreal.MaterialExpressionConstant, 1220, 560)
        dry_specular.set_editor_property("r", 0.0)
        dry_normal = _expr(mat, unreal.MaterialExpressionConstant3Vector, 1220, 620)
        dry_normal.set_editor_property("constant", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
        # Material-function calls have no unnamed output. Seed each switch with a valid dry
        # expression, then replace its enabled pin with the required named function output.
        # This avoids creating an invalid graph even briefly and makes pin-refresh regressions
        # fail here instead of silently saving Unreal's default material.
        out_color = _static_switch(mat, "SurfaceTierEnabled", final, final, 1400, 0)
        out_roughness = _static_switch(
            mat, "SurfaceTierEnabled", dry_roughness, dry_roughness, 1400, 120)
        out_specular = _static_switch(
            mat, "SurfaceTierEnabled", dry_specular, dry_specular, 1400, 240)
        out_normal = _static_switch(mat, "SurfaceTierEnabled", dry_normal, dry_normal, 1400, 360)
        # Issue #1119: shore foam on CLASSIC terrain water. The dedicated surface's foam can only
        # reach the edge of the reconstructed mesh, and since #1157/#1158 the visible waterline is
        # usually classic water (every sea/standing-water band, the #1102 fringe, a tile that ends
        # inside a body) -- so the real shore was bare. This term whitens the weather function's
        # BaseColor over the same world-anchored shoreline mask the function uses for its shallow
        # edge (4 * W * (1 - W) of the water blend weight), broken up by the shared foam noise.
        # ONE foam owner per shoreline: it is suppressed within reach of a dedicated tile (the
        # blurred ownership coverage C > ~0, which is 0 on a classic-only landblock), so it never
        # doubles the dedicated band and never sits under the dithered fringe (bright foam under
        # thinning dark water is the static-lattice case the #1102 notes record). Per-type
        # strength stands in for the dedicated side's per-class recipe: the sea types 0x12..0x14
        # get the full band, the fresh types 0x10/0x11 WATER_CLASSIC_FOAM_FRESH_STRENGTH of it.
        # WaterClassicFoamStrength 0 removes it for A/B.
        base_sea = type_range_mask(mat, base_idx, 0x12, TerrainBaker_WaterTypeLast, 1140)
        over_sea = type_range_mask(mat, over_idx, 0x12, TerrainBaker_WaterTypeLast, 1240)
        ground_sea = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 920, 1180)
        MEL.connect_material_expressions(base_sea, "", ground_sea, "A")
        MEL.connect_material_expressions(over_sea, "", ground_sea, "B")
        MEL.connect_material_expressions(over_w, "", ground_sea, "Alpha")
        classic_foam_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 1200, 1420)
        classic_foam_strength.set_editor_property("parameter_name", "WaterClassicFoamStrength")
        classic_foam_strength.set_editor_property("default_value", 1.0)
        terrain_foam = _expr(mat, unreal.MaterialExpressionCustom, 1300, 1420)
        terrain_foam.set_editor_property("description", "Issue #1119 classic-water shore foam")
        terrain_foam.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        terrain_foam_inputs = []
        for input_name in ("WaterMask", "SeaMask", "Coverage", "AbsXY", "Strength", "Time"):
            ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
            terrain_foam_inputs.append(ci)
        terrain_foam.set_editor_property("inputs", terrain_foam_inputs)
        terrain_foam.set_editor_property("include_file_paths", [precision_field.INCLUDE])
        # Issue #1119 round 6/7: the terrain owner carries the last strip TO the waterline, taking
        # over from the dedicated fronts. The band is biased to the WATER side of the contour
        # (Edge on Wt in ~[0.55, 0.9]) so it reaches up to the waterline but does not climb onto
        # the grass. Round 7 (user, live 2026-09-04: a wash "that moves along the surface as it
        # moves into the grass" reads wrong -- foam at the bank "would need to fade/dissolve in
        # and out"): the band is a STATIONARY froth that BREATHES. Nothing is advected along the
        # water->land gradient and the bubble lace does not drift (T = 0 for the shared snippet);
        # instead each noise patch fades in and out on its own phase (`pulse` from the shared
        # Noise), so froth appears and dissolves in place. NoDedicated suppresses only DEEP in the
        # dedicated core (Coverage > ~0.7), not at the fringe, so the band is allowed at the
        # waterline where the dedicated surface has faded.
        terrain_foam.set_editor_property("code", """
float Wt = saturate(WaterMask);
float Edge = smoothstep(0.55, 0.70, Wt) * (1.0 - smoothstep(0.90, 1.0, Wt));
float NoDedicated = 1.0 - smoothstep(0.55, 0.85, Coverage);
float T = 0.0;
""" + f"""
float TypeStrength = lerp({WATER_CLASSIC_FOAM_FRESH_STRENGTH}, 1.0, saturate(SeaMask));
""" + WATER_FOAM_NOISE_HLSL + WATER_FOAM_BUBBLE_HLSL + f"""
float patch = lerp(0.2, 1.0, smoothstep(0.34, 0.70, Noise));
float pulse = 0.5 + 0.5 * sin(Time * 0.9 + Noise * 12.566);
pulse = smoothstep(0.15, 0.85, pulse);
float Foam = Edge * NoDedicated * TypeStrength * saturate(Strength) * patch * pulse * Lace;
return saturate({WATER_FOAM_TERRAIN_GAIN} * Foam);
""")
        terrain_foam_time = _expr(mat, unreal.MaterialExpressionTime, 1200, 1500)
        if not (MEL.connect_material_expressions(water_mask, "", terrain_foam, "WaterMask") and
                MEL.connect_material_expressions(ground_sea, "", terrain_foam, "SeaMask") and
                MEL.connect_material_expressions(dedicated_fraction, "", terrain_foam, "Coverage") and
                MEL.connect_material_expressions(wmask, "", terrain_foam, "AbsXY") and
                MEL.connect_material_expressions(classic_foam_strength, "", terrain_foam, "Strength") and
                MEL.connect_material_expressions(terrain_foam_time, "", terrain_foam, "Time")):
            raise RuntimeError("failed to connect classic-water shore foam")
        terrain_foam_white = _expr(mat, unreal.MaterialExpressionConstant3Vector, 1300, 1520)
        terrain_foam_white.set_editor_property("constant", unreal.LinearColor(*WATER_FOAM_COLOR, 1.0))
        foamed_color = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1420, 1460)
        connect_weather_output("BaseColor", foamed_color, "A")
        MEL.connect_material_expressions(terrain_foam_white, "", foamed_color, "B")
        MEL.connect_material_expressions(terrain_foam, "", foamed_color, "Alpha")
        if not MEL.connect_material_expressions(foamed_color, "", out_color, "True"):
            raise RuntimeError("failed to connect classic-water shore foam colour")
        connect_weather_output("Roughness", out_roughness, "True")
        if volcanic_dry_specular is not None:
            # Obsidian keeps its dry glass specular; damp and pooled response still win where wetter.
            specular_with_obsidian = _expr(mat, unreal.MaterialExpressionMax, 1300, 260)
            connect_weather_output("Specular", specular_with_obsidian, "A")
            MEL.connect_material_expressions(volcanic_dry_specular, "", specular_with_obsidian, "B")
            if not MEL.connect_material_expressions(specular_with_obsidian, "", out_specular, "True"):
                raise RuntimeError("failed to connect obsidian dry specular")
        else:
            connect_weather_output("Specular", out_specular, "True")
        normal_enabled = call
        normal_enabled_pin = "Normal"
        if bedrock_mask is not None:
            flat_normal = _expr(mat, unreal.MaterialExpressionConstant3Vector, 1220, 700)
            flat_normal.set_editor_property("constant", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
            dry_bedrock_normal = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1460, 650)
            MEL.connect_material_expressions(flat_normal, "", dry_bedrock_normal, "A")
            MEL.connect_material_expressions(bedrock_normal, "", dry_bedrock_normal, "B")
            MEL.connect_material_expressions(bedrock_mask, "", dry_bedrock_normal, "Alpha")
            dry_bedrock_normalized = _expr(mat, unreal.MaterialExpressionNormalize, 1580, 650)
            MEL.connect_material_expressions(dry_bedrock_normal, "", dry_bedrock_normalized, "")
            MEL.connect_material_expressions(dry_bedrock_normalized, "", out_normal, "False")
            bedrock_delta = _expr(mat, unreal.MaterialExpressionSubtract, 1340, 700)
            MEL.connect_material_expressions(bedrock_normal, "", bedrock_delta, "A")
            MEL.connect_material_expressions(flat_normal, "", bedrock_delta, "B")
            combined_normal = _expr(mat, unreal.MaterialExpressionAdd, 1460, 700)
            MEL.connect_material_expressions(call, "Normal", combined_normal, "A")
            MEL.connect_material_expressions(bedrock_delta, "", combined_normal, "B")
            combined_normalized = _expr(mat, unreal.MaterialExpressionNormalize, 1580, 700)
            MEL.connect_material_expressions(combined_normal, "", combined_normalized, "")
            snow_gain = _expr(mat, unreal.MaterialExpressionMultiply, 1220, 780)
            snow_gain_value = _expr(mat, unreal.MaterialExpressionConstant, 1120, 820)
            snow_gain_value.set_editor_property("r", 4.55)
            MEL.connect_material_expressions(weather_snow, "", snow_gain, "A")
            MEL.connect_material_expressions(snow_gain_value, "", snow_gain, "B")
            snow_gate = _expr(mat, unreal.MaterialExpressionClamp, 1340, 800)
            MEL.connect_material_expressions(snow_gain, "", snow_gate, "")
            no_snow = _expr(mat, unreal.MaterialExpressionOneMinus, 1460, 800)
            MEL.connect_material_expressions(snow_gate, "", no_snow, "")
            dry_normal_mask = _expr(mat, unreal.MaterialExpressionMultiply, 1580, 800)
            MEL.connect_material_expressions(bedrock_mask, "", dry_normal_mask, "A")
            MEL.connect_material_expressions(no_snow, "", dry_normal_mask, "B")
            bedrock_composed = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1700, 720)
            MEL.connect_material_expressions(call, "Normal", bedrock_composed, "A")
            MEL.connect_material_expressions(combined_normalized, "", bedrock_composed, "B")
            MEL.connect_material_expressions(dry_normal_mask, "", bedrock_composed, "Alpha")
            normal_enabled = bedrock_composed
            normal_enabled_pin = ""
        if normal_enabled is call:
            connect_weather_output(normal_enabled_pin, out_normal, "True")
        elif not MEL.connect_material_expressions(
                normal_enabled, normal_enabled_pin, out_normal, "True"):
            raise RuntimeError("failed to connect composed terrain weather normal")
        MEL.connect_material_property(out_color, "", MP.MP_BASE_COLOR)
        MEL.connect_material_property(out_roughness, "", MP.MP_ROUGHNESS)
        MEL.connect_material_property(out_specular, "", MP.MP_SPECULAR)
        town_normal = holtburg_ground_material.normal(mat, _expr, out_normal, town_ground, weather_snow)
        MEL.connect_material_property(town_normal, "", MP.MP_NORMAL)
    else:
        MEL.connect_material_property(final, "", MP.MP_BASE_COLOR)
        _matte(mat)
