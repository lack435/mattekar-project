"""Surface-response tail of the terrain splat (moved from
import_assets_terrain.build_splat_array_material): composes MF_AcSurfaceWeather over the finished
ground (wetness, puddles, snow, the classic-water shoreline foam, bedrock and volcanic dry response)
and wires BaseColor / Roughness / Specular / Normal, or plain matte when there is no function."""
import unreal
import precision_field
from import_assets_materials import (
    COASTAL_SURF_INCLUDE,
    RUNTIME_CONTENT_ROOT,
    WATER_FOAM_COLOR,
    WATER_FRESH_BREEZE_HLSL,
    WATER_OCEAN_CHOP_HLSL,
    WATER_RAIN_SPLASH_HLSL,
    WATER_SWAMP_FROTH_COLOR,
    _expr,
    _matte,
    _static_switch,
)


def _split_pin(source):
    return source if isinstance(source, tuple) else (source, "")


def build_surface_response(mat, mf_obj, *, wmask, base_idx, over_idx, over_w, final, final_weather,
                           water_mask, dedicated_fraction, sea_mask, marsh_tint, water_flow,
                           wet_bank_rim, film_rough_add, swamp_mat, swamp_mat_cover, wading_wake,
                           water_boundary, water_flow_valid, water_shore, road_coverage,
                           water_clock, water_wind, water_rain, water_reduced,
                           puddle_affinity, skyopen, snow_depth,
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
        fw_node, fw_pin = _split_pin(final_weather)
        wm_node, wm_pin = _split_pin(water_mask)
        mt_node, mt_pin = _split_pin(marsh_tint)
        fl_node, fl_pin = _split_pin(water_flow)
        wr_node, wr_pin = _split_pin(wet_bank_rim)
        fr_node, fr_pin = _split_pin(film_rough_add)
        sm_node, sm_pin = _split_pin(swamp_mat)
        sc_node, sc_pin = _split_pin(swamp_mat_cover)
        connect_weather_input(fw_node, fw_pin, "BaseColor")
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
        # Issue #7686: capillary wet-bank rim lowers bank roughness even in dry weather.
        wet_rim_rough_val = _expr(mat, unreal.MaterialExpressionConstant, 960, 660)
        wet_rim_rough_val.set_editor_property("r", 0.20)
        wet_rim_rough = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 1080, 660)
        MEL.connect_material_expressions(dry_roughness, "", wet_rim_rough, "A")
        MEL.connect_material_expressions(wet_rim_rough_val, "", wet_rim_rough, "B")
        MEL.connect_material_expressions(wr_node, wr_pin, wet_rim_rough, "Alpha")
        dry_roughness = wet_rim_rough
        connect_weather_input(dry_roughness, "", "Roughness")
        connect_weather_input(skyopen, "", "SkyOpen")
        connect_weather_input(wm_node, wm_pin, "WaterMask")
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
        # Issue #1119 / #7686 / #7739: classic-water shoreline foam (coastal sea only; stagnant
        # marshes use organic duckweed mats and wispy bank froth from terrain_splat_water) +
        # matched fringe roughness/specular so terrain shallows hand off seamlessly to
        # M_AcWaterSurface.
        classic_foam_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, 1200, 1420)
        classic_foam_strength.set_editor_property("parameter_name", "WaterClassicFoamStrength")
        classic_foam_strength.set_editor_property("default_value", 1.0)
        terrain_foam = _expr(mat, unreal.MaterialExpressionCustom, 1300, 1420)
        terrain_foam.set_editor_property("description", "Issue #7686 / #7768 animated coastal beach swash foam")
        terrain_foam.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        terrain_foam_inputs = []
        for input_name in ("WaterMask", "SeaMask", "Coverage", "AbsXY", "Strength", "Clock",
                           "Reduced", "WetBankRim", "ShoreType", "RoadCov"):
            ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
            terrain_foam_inputs.append(ci)
        terrain_foam.set_editor_property("inputs", terrain_foam_inputs)
        terrain_foam.set_editor_property("include_file_paths", [COASTAL_SURF_INCLUDE])
        terrain_foam.set_editor_property("code", """
return AcBeachWash(LWCAbsXY, saturate(SeaMask), Coverage, max(WaterMask, WetBankRim),
    Strength, Clock * lerp(1.0, 0.35, saturate(Reduced)), ShoreType, RoadCov);
""")
        if not (MEL.connect_material_expressions(wm_node, wm_pin, terrain_foam, "WaterMask") and
                MEL.connect_material_expressions(sea_mask, "", terrain_foam, "SeaMask") and
                MEL.connect_material_expressions(dedicated_fraction, "Coast", terrain_foam, "Coverage") and
                MEL.connect_material_expressions(wmask, "", terrain_foam, "AbsXY") and
                MEL.connect_material_expressions(classic_foam_strength, "", terrain_foam, "Strength") and
                MEL.connect_material_expressions(water_clock, "", terrain_foam, "Clock") and
                MEL.connect_material_expressions(water_reduced, "", terrain_foam, "Reduced") and
                MEL.connect_material_expressions(wr_node, wr_pin, terrain_foam, "WetBankRim") and
                MEL.connect_material_expressions(water_shore, "B", terrain_foam, "ShoreType") and
                MEL.connect_material_expressions(road_coverage, "", terrain_foam, "RoadCov")):
            raise RuntimeError("failed to connect classic-water shore foam")
        foamed_color = _expr(mat, unreal.MaterialExpressionCustom, 1460, 1460)
        foamed_color.set_editor_property("description", "Issue #7686 / #7739 shore foam and biome-tinted shallow wading wake")
        foamed_color.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        tfc_inputs = []
        for input_name in ("BaseCol", "ShoreFoam", "WakeFoam", "WaterMask", "Marsh"):
            ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
            tfc_inputs.append(ci)
        foamed_color.set_editor_property("inputs", tfc_inputs)
        foamed_color.set_editor_property("code", f"""
float3 whiteFoam = float3({WATER_FOAM_COLOR[0]}, {WATER_FOAM_COLOR[1]}, {WATER_FOAM_COLOR[2]});
float3 swampFroth = float3({WATER_SWAMP_FROTH_COLOR[0]}, {WATER_SWAMP_FROTH_COLOR[1]}, {WATER_SWAMP_FROTH_COLOR[2]});
float3 wakeCol = lerp(whiteFoam, swampFroth, saturate(Marsh) * 0.78);
// Keep the sand visible beneath the moving film. The residual mark is
// strongest after the film drains, then dries before the next bore.
float f = saturate(ShoreFoam.x);
float2 bank = saturate(ShoreFoam.yz) * (1.0 - saturate(WaterMask));
float3 damp = BaseCol * (1.0 - 0.26 * bank.y);
float3 sheet = BaseCol * float3(0.63, 0.73, 0.76) + float3(0.126, 0.140, 0.108);
float3 bed = lerp(damp, sheet, bank.x);
float3 aquaFroth = lerp(bed, float3(0.24, 0.46, 0.48), 0.72);
float3 aeratedCol = lerp(aquaFroth, whiteFoam, smoothstep(0.22, 0.86, f));
float fCurve = f * f * (0.42 + 0.58 * f);
float3 col = lerp(bed, aeratedCol, saturate(f * 0.42 + fCurve * 0.58));
return lerp(col, wakeCol, saturate(WakeFoam) * saturate(WaterMask));
""")
        connect_weather_output("BaseColor", foamed_color, "BaseCol")
        if not (MEL.connect_material_expressions(terrain_foam, "", foamed_color, "ShoreFoam") and
                MEL.connect_material_expressions(wading_wake, "Foam", foamed_color, "WakeFoam") and
                MEL.connect_material_expressions(wm_node, wm_pin, foamed_color, "WaterMask") and
                MEL.connect_material_expressions(mt_node, mt_pin, foamed_color, "Marsh")):
            raise RuntimeError("failed to connect terrain shore and wading wake foam inputs")
        if not MEL.connect_material_expressions(foamed_color, "", out_color, "True"):
            raise RuntimeError("failed to connect classic-water shore foam colour")
        # Align terrain water-fringe roughness & specular with M_AcWaterSurface (0.075 / 0.25) so
        # the uncut fringe meets the dedicated water sheet invisibly, while boosting specular on
        # the wet capillary bank rim and applying matte-vs-wet duckweed contrast (issue #7739).
        fringe_optics = _expr(mat, unreal.MaterialExpressionCustom, 1340, 220)
        fringe_optics.set_editor_property("description", "Issue #7686 / #7739 matched water-fringe, wet-rim and swamp mat optics")
        fringe_optics.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        fo_spec_out = unreal.CustomOutput()
        fo_spec_out.set_editor_property("output_name", "Specular")
        fo_spec_out.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        fringe_optics.set_editor_property("additional_outputs", [fo_spec_out])
        fo_inputs = []
        for input_name in ("RoughIn", "SpecIn", "WaterMask", "FilmRoughAdd", "WetBankRim", "MarshTint", "SwampMat", "SeaMask", "ShoreFoam"):
            ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
            fo_inputs.append(ci)
        fringe_optics.set_editor_property("inputs", fo_inputs)
        fringe_optics.set_editor_property("code", """
float w = saturate(WaterMask);
float rim = saturate(WetBankRim);
float marsh = saturate(MarshTint);
float swampMat = saturate(SwampMat);
float sea = saturate(SeaMask);
float foamR = saturate(ShoreFoam.x);
float2 wash = saturate(ShoreFoam.yz) * (1.0 - w);
float targetRough = clamp(0.075 + saturate(FilmRoughAdd), 0.02, 0.95);
// Glossy wet-sand swash sheen on ocean beaches (mirrors sky/palms as wave recedes).
float r = lerp(RoughIn, 0.13, rim * sea * 0.82);
r = lerp(r, targetRough, w);
r = lerp(r, 0.16, wash.y);
r = lerp(r, 0.055, wash.x);
r = lerp(r, 0.72, foamR);
r = lerp(r, 0.86, swampMat);
float s = max(SpecIn, rim * lerp(0.34, 0.56, sea));
s = lerp(s, lerp(0.25, 0.16, marsh), w);
s = lerp(s, 0.48, wash.x);
s = lerp(s, 0.10, foamR);
s = lerp(s, 0.06, swampMat);
Specular = s;
return r;
""")
        connect_weather_output("Roughness", fringe_optics, "RoughIn")
        connect_weather_output("Specular", fringe_optics, "SpecIn")
        if not (MEL.connect_material_expressions(wm_node, wm_pin, fringe_optics, "WaterMask") and
                MEL.connect_material_expressions(fr_node, fr_pin, fringe_optics, "FilmRoughAdd") and
                MEL.connect_material_expressions(wr_node, wr_pin, fringe_optics, "WetBankRim") and
                MEL.connect_material_expressions(mt_node, mt_pin, fringe_optics, "MarshTint") and
                MEL.connect_material_expressions(sm_node, sm_pin, fringe_optics, "SwampMat") and
                MEL.connect_material_expressions(sea_mask, "", fringe_optics, "SeaMask") and
                MEL.connect_material_expressions(terrain_foam, "", fringe_optics, "ShoreFoam")):
            raise RuntimeError("failed to connect terrain water-fringe optics")
        if not MEL.connect_material_expressions(fringe_optics, "", out_roughness, "True"):
            raise RuntimeError("failed to connect terrain water-fringe roughness")
        if volcanic_dry_specular is not None:
            # Obsidian keeps its dry glass specular; damp and pooled response still win where wetter.
            specular_with_obsidian = _expr(mat, unreal.MaterialExpressionMax, 1380, 260)
            MEL.connect_material_expressions(fringe_optics, "Specular", specular_with_obsidian, "A")
            MEL.connect_material_expressions(volcanic_dry_specular, "", specular_with_obsidian, "B")
            if not MEL.connect_material_expressions(specular_with_obsidian, "", out_specular, "True"):
                raise RuntimeError("failed to connect obsidian dry specular")
        else:
            if not MEL.connect_material_expressions(fringe_optics, "Specular", out_specular, "True"):
                raise RuntimeError("failed to connect terrain water-fringe specular")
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
        # Issue #7686: apply the exact shared calm freshwater breeze ripple normal to terrain water
        # pixels and level gentle-to-moderate pond/river terrain slopes toward world-up (keeping
        # steep waterfalls following the mesh normal) so terrain water reflects the sky and hands
        # off to M_AcWaterSurface with zero normal seam.
        water_normal = _expr(mat, unreal.MaterialExpressionCustom, 1780, 520)
        water_normal.set_editor_property("description", "Issue #7686 / #7727 / #7739 world-leveled freshwater breeze, river flow, wading wake and swamp mat normal")
        water_normal.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        wn_inputs = []
        for input_name in ("NormalIn", "WaterMask", "SeaMask", "MarshTint", "Flow", "FlowField", "FlowOwner", "AbsXY", "Clock", "Wind", "Rain", "Reduced", "SwampMatCover", "WakeGrad"):
            ci = unreal.CustomInput(); ci.set_editor_property("input_name", input_name)
            wn_inputs.append(ci)
        water_normal.set_editor_property("inputs", wn_inputs)
        water_normal.set_editor_property("include_file_paths", [precision_field.INCLUDE])
        water_normal.set_editor_property("code", """
float w = saturate(WaterMask);
[branch] if (w <= 1e-4) { return NormalIn; }
float motion = lerp(1.0, 0.35, saturate(Reduced));
float velScale = lerp(1.0, 0.4, saturate(Reduced));
float T = Clock * velScale;
float seaGate = saturate(SeaMask);
float seaAbyss = 0.0;
float marsh = saturate(MarshTint) * (1.0 - seaGate);
float flow = saturate(Flow) * (1.0 - seaGate);
float3 flowField = FlowField.gba;
float flowOwner = saturate(FlowOwner);
""" + WATER_FRESH_BREEZE_HLSL + WATER_OCEAN_CHOP_HLSL + """
float rainLevel = saturate(Rain);
""" + WATER_RAIN_SPLASH_HLSL + """
float matCover = saturate(SwampMatCover);
float2 baseWaterSlope = lerp(freshSlope, freshSlope * 0.72 + seaChopSlope, seaGate);
float2 totalSlope = (baseWaterSlope + rainSlope * lerp(1.0, 0.65, seaGate)) * motion * (1.0 - matCover * 0.78) + WakeGrad;
float3 r0 = Parameters.TangentToWorld[0];
float3 r1 = Parameters.TangentToWorld[1];
float3 r2 = Parameters.TangentToWorld[2];
float3 meshN = normalize(r2);
float levelGate = smoothstep(0.88, 0.96, saturate(meshN.z));
float3 worldWaterN = normalize(float3(-totalSlope.x, -totalSlope.y, 1.0));
// Exact 3x3 adjugate inverse of mul(T, TangentToWorld) = W so interpolated tangent bases
// always reconstruct the exact world-up ripple normal with zero seam across cell edges.
float3 c0 = cross(r1, r2);
float3 c1 = cross(r2, r0);
float3 c2 = cross(r0, r1);
float det = dot(r0, c0);
float3 tanUpN = (abs(det) > 1e-5)
    ? normalize(float3(dot(worldWaterN, c0), dot(worldWaterN, c1), dot(worldWaterN, c2)) * (det < 0.0 ? -1.0 : 1.0))
    : normalize(float3(dot(worldWaterN, r0), dot(worldWaterN, r1), dot(worldWaterN, meshN)));
float3 tanSlopeN = normalize(float3(-totalSlope.x, -totalSlope.y, 1.0));
float3 waterN = normalize(lerp(tanSlopeN, tanUpN, levelGate));
return normalize(lerp(NormalIn, waterN, w));
""")
        if normal_enabled is call:
            connect_weather_output(normal_enabled_pin, water_normal, "NormalIn")
        elif not MEL.connect_material_expressions(
                normal_enabled, normal_enabled_pin, water_normal, "NormalIn"):
            raise RuntimeError("failed to connect terrain normal to water breeze normal")
        if not (MEL.connect_material_expressions(wm_node, wm_pin, water_normal, "WaterMask") and
                MEL.connect_material_expressions(sea_mask, "", water_normal, "SeaMask") and
                MEL.connect_material_expressions(mt_node, mt_pin, water_normal, "MarshTint") and
                MEL.connect_material_expressions(fl_node, fl_pin, water_normal, "Flow") and
                MEL.connect_material_expressions(water_boundary, "RGBA", water_normal, "FlowField") and
                MEL.connect_material_expressions(water_flow_valid, "", water_normal, "FlowOwner") and
                MEL.connect_material_expressions(wmask, "", water_normal, "AbsXY") and
                MEL.connect_material_expressions(water_clock, "", water_normal, "Clock") and
                MEL.connect_material_expressions(water_wind, "", water_normal, "Wind") and
                MEL.connect_material_expressions(water_rain, "", water_normal, "Rain") and
                MEL.connect_material_expressions(water_reduced, "", water_normal, "Reduced") and
                MEL.connect_material_expressions(sc_node, sc_pin, water_normal, "SwampMatCover") and
                MEL.connect_material_expressions(wading_wake, "", water_normal, "WakeGrad")):
            raise RuntimeError("failed to connect terrain water breeze normal inputs")
        if not MEL.connect_material_expressions(water_normal, "", out_normal, "True"):
            raise RuntimeError("failed to connect composed terrain water normal")
        MEL.connect_material_property(out_color, "", MP.MP_BASE_COLOR)
        MEL.connect_material_property(out_roughness, "", MP.MP_ROUGHNESS)
        MEL.connect_material_property(out_specular, "", MP.MP_SPECULAR)
        town_normal = holtburg_ground_material.normal(mat, _expr, out_normal, town_ground, weather_snow)
        MEL.connect_material_property(town_normal, "", MP.MP_NORMAL)
    else:
        MEL.connect_material_property(final, "", MP.MP_BASE_COLOR)
        _matte(mat)
