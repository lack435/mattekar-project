"""Import Group 3 Sanctuary trial assets:
- Fitted Sho timber flights for C8 and CA. C9 uses the saved 02F7 tower stair.
- 01000F67 has cut stone facing over fractured limestone, a flat paved deck
  and separate moss geometry on the stair treads.
"""
import json
import sys
from pathlib import Path
import unreal as u

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap  # noqa: E402
import authored_roof_weather as weather  # noqa: E402
from sanctuary_grade import check_render_grade  # noqa: E402

mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)

ROOT = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/"
HILL = ROOT + "Site/Hilltop/"
FORT = ROOT + "Site/Fort/"
STAIRS = ROOT + "Site/Stairs/"
TEX_DIR = base / "out/sanctuary/replay/group3"


def import_textures():
    if not assets.does_directory_exist(STAIRS):
        assets.make_directory(STAIRS)
    out = {}
    previous = ap.ROOT
    ap.ROOT = STAIRS
    try:
        # Joint-free weathered quarry limestone for Fort/SM_platform_stone (which already has 3D block joints!)
        pc = ap.import_texture(
            TEX_DIR / "T_PlatformLimestone.png",
            "T_PlatformLimestone",
            False,
            u.TextureCompressionSettings.TC_BC7,
        )
        pc.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(pc, only_if_is_dirty=False)
        pn = ap.import_texture(
            TEX_DIR / "T_PlatformLimestoneN.png",
            "T_PlatformLimestoneN",
            True,
            u.TextureCompressionSettings.TC_NORMALMAP,
        )
        pn.set_editor_property("flip_green_channel", True)
        pn.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(pn, only_if_is_dirty=False)
        out["T_PlatformLimestone"] = pc
        out["T_PlatformLimestoneN"] = pn
        # Small weathered brick-like paving stones for the top deck of 0x01000F67!
        ptc = ap.import_texture(
            TEX_DIR / "T_PlatformTopPaving.png",
            "T_PlatformTopPaving",
            False,
            u.TextureCompressionSettings.TC_BC7,
        )
        ptc.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(ptc, only_if_is_dirty=False)
        ptn = ap.import_texture(
            TEX_DIR / "T_PlatformTopPavingN.png",
            "T_PlatformTopPavingN",
            True,
            u.TextureCompressionSettings.TC_NORMALMAP,
        )
        ptn.set_editor_property("flip_green_channel", True)
        ptn.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(ptn, only_if_is_dirty=False)
        out["T_PlatformTopPaving"] = ptc
        out["T_PlatformTopPavingN"] = ptn
    finally:
        ap.ROOT = previous
    out["T_FortWall"] = u.load_asset(FORT + "T_FortWall")
    out["T_FortWallN"] = u.load_asset(FORT + "T_FortWallN")
    out["T_BunkerCeil"] = u.load_asset(HILL + "T_BunkerCeil")
    out["T_BunkerCeilN"] = u.load_asset(HILL + "T_BunkerCeilN")
    out["T_FDetail"] = u.load_asset(ROOT + "T_FDetail")
    out["T_SanctuaryMoss"] = u.load_asset(ROOT + "Site/Shared/T_SanctuaryMoss")
    out["T_SanctuaryMossN"] = u.load_asset(ROOT + "Site/Shared/T_SanctuaryMossN")
    out["T_GuardianMoss"] = out["T_SanctuaryMoss"] or u.load_asset("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Guardian/T_GuardianMoss")
    out["T_GuardianMossNormal"] = out["T_SanctuaryMossN"] or u.load_asset("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Guardian/T_GuardianMossNormal")
    assert all(out.values()), [k for k, v in out.items() if not v]
    return out


def save_material_direct(name, weather_response, build_fn, tangent_space=False):
    """Build transient material, compose exterior weather stage (SurfaceResponse 15/15 safe!),
    promote to saved package asset via promote_holtburg_material, and verify shader maps."""
    path = STAIRS + name
    mat = u.new_object(u.Material)
    mat.set_editor_property("used_with_instanced_static_meshes", True)
    mat.set_editor_property("tangent_space_normal", tangent_space)

    def node(kind):
        return mel.create_material_expression(mat, getattr(u, "MaterialExpression" + kind))

    def connect(src, out_pin, dst, in_pin):
        assert mel.connect_material_expressions(src, out_pin, dst, in_pin), (out_pin, in_pin)

    def tex(asset, kind):
        t = node("TextureSample")
        t.set_editor_property("texture", asset)
        t.set_editor_property("sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind))
        return t

    def custom(code, inputs, out_type=u.CustomMaterialOutputType.CMOT_FLOAT3):
        c = node("Custom")
        params = []
        for key in inputs:
            item = u.CustomInput()
            item.set_editor_property("input_name", key)
            params.append(item)
        c.set_editor_property("inputs", params)
        c.set_editor_property("output_type", out_type)
        c.set_editor_property("code", code)
        for key, (n, pin) in inputs.items():
            connect(n, pin, c, key)
        return c

    res = build_fn(node, connect, tex, custom)
    color_node, normal_node, rough_node = res[:3]
    spec_node = res[3] if len(res) > 3 else None
    assert mel.connect_material_property(color_node, "", u.MaterialProperty.MP_BASE_COLOR)
    assert mel.connect_material_property(normal_node, "", u.MaterialProperty.MP_NORMAL)
    assert mel.connect_material_property(rough_node, "", u.MaterialProperty.MP_ROUGHNESS)
    if spec_node is not None:
        assert mel.connect_material_property(spec_node, "", u.MaterialProperty.MP_SPECULAR)
    # Compose gated exterior weather stage (all placed Setups/models must compose exterior weather!)
    weather.compose_exterior(mat, dict(response=weather_response, allow_snow=True))
    mel.recompile_material(mat)
    out = lib.promote_holtburg_material(mat, path)
    assert out, path
    assert assets.save_loaded_asset(out, only_if_is_dirty=False)
    errors = lib.verify_material_shader_maps(out)
    assert not errors, f"{path}: {errors}"
    return out


def make_local_pos(node, connect, custom):
    wp_node = node("WorldPosition")
    actp = (node("ObjectPositionWS"), "")
    lp = node("TransformPosition")
    lp.set_editor_property(
        "transform_source_type",
        u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
    )
    lp.set_editor_property(
        "transform_type",
        u.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
    )
    connect(wp_node, "", lp, "")
    return (lp, ""), (wp_node, ""), actp


def import_sho_flights(source=None):
    """Use the Sho tower's importer, material and authored LOD chain."""
    from import_sho_smith import mesh

    if source is None:
        source = TEX_DIR
    material = u.load_asset("/Game/Mattekar/Rendition/WorldArt/Sho/SmithInterior/M_floor_timber")
    if not material:
        raise RuntimeError("Sho floor timber is missing")
    flag = "Interchange.FeatureFlags.Import.FBX"
    previous = u.SystemLibrary.get_console_variable_int_value(flag)
    u.SystemLibrary.execute_console_command(None, flag+" 0")
    result = []
    try:
        policies = json.loads((source / "sho_flights.json").read_text(encoding="ascii"))
        for owner, policy in policies.items():
            flight = mesh(owner, {"floor_timber": material}, policy, source=source, root=STAIRS)
            result.append(flight.get_path_name())
    finally:
        u.SystemLibrary.execute_console_command(None, flag+" "+str(previous))
    return result


def build_platform_stone_mat(ts):
    """Laid facing, worn limestone sockets and the existing deck and steps."""
    def build(node, connect, tex, custom):
        lp, wp, actp = make_local_pos(node, connect, custom)
        vn = (node("VertexNormalWS"), "")
        depth = (node("PixelDepth"), "")

        # The socket does not change projection at its irregular edges.
        vertex = node("VertexColor")
        wear = (vertex, "R")
        core = (vertex, "B")
        side = (vertex, "G")
        wall = (vertex, "A")
        def core_uv(axis):
            return custom(
                "return float2(LP." + axis + " / 229.0, 0.82 - LP.z * 0.0039);",
                dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        uv_x = core_uv("y")
        uv_y = core_uv("x")
        uv_z = custom("return LP.xy / 220.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        top_uv = custom("return LP.xy / 245.0;", dict(LP=lp), u.CustomMaterialOutputType.CMOT_FLOAT2)
        # Snapped returns use the metric UVs in the mesh. Intact faces
        # retain their shared projection all the way to the step cheeks.
        surface_uv = (node("TextureCoordinate"), "")
        def stone_uv(plane):
            return custom(
                "return Wear > .9 ? SurfaceUV : LP." + plane + " / 165.0;",
                dict(LP=lp, Wear=wear, SurfaceUV=surface_uv),
                u.CustomMaterialOutputType.CMOT_FLOAT2)
        step_uv_x, step_uv_y, step_uv_z = map(stone_uv, ("yz", "xz", "xy"))
        fine_uv = custom(
            """
            float3 gn_w = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
            float sgn = (dot(gn_w, VN) < 0.0 ? -1.0 : 1.0);
            float3 gn_l = normalize(cross(ddx(LP), ddy(LP)) + float3(1e-6, 0.0, 0.0)) * sgn;
            float3 an = abs(gn_l);
            float2 p = an.z > 0.65 ? LP.xy : (an.x > an.y ? float2(LP.y, -LP.z) : float2(LP.x, -LP.z));
            return (Wear > .9 ? SurfaceUV * 165.0 : p) / 58.0;
            """,
            dict(LP=lp, WP=wp, VN=vn, Wear=wear, SurfaceUV=surface_uv),
            u.CustomMaterialOutputType.CMOT_FLOAT2,
        )
        moss_uv = custom(
            """
            float3 gn_w = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
            float sgn = (dot(gn_w, VN) < 0.0 ? -1.0 : 1.0);
            float3 gn_l = normalize(cross(ddx(LP), ddy(LP)) + float3(1e-6, 0.0, 0.0)) * sgn;
            float3 an = abs(gn_l);
            float2 p = an.z > 0.65 ? LP.xy : (an.x > an.y ? float2(LP.y, -LP.z) : float2(LP.x, -LP.z));
            return (Wear > .9 ? SurfaceUV * 165.0 : p) / 40.0;
            """,
            dict(LP=lp, WP=wp, VN=vn, Wear=wear, SurfaceUV=surface_uv),
            u.CustomMaterialOutputType.CMOT_FLOAT2,
        )

        t_wx = tex(ts["T_PlatformLimestone"], "COLOR")
        t_wy = tex(ts["T_PlatformLimestone"], "COLOR")
        t_wz = tex(ts["T_PlatformLimestone"], "COLOR")
        t_wnx = tex(ts["T_PlatformLimestoneN"], "NORMAL")
        t_wny = tex(ts["T_PlatformLimestoneN"], "NORMAL")
        t_wnz = tex(ts["T_PlatformLimestoneN"], "NORMAL")
        t_t = tex(ts["T_PlatformTopPaving"], "COLOR")
        t_tn = tex(ts["T_PlatformTopPavingN"], "NORMAL")
        t_sx = tex(ts["T_BunkerCeil"], "COLOR")
        t_sy = tex(ts["T_BunkerCeil"], "COLOR")
        t_sz = tex(ts["T_BunkerCeil"], "COLOR")
        t_snx = tex(ts["T_BunkerCeilN"], "NORMAL")
        t_sny = tex(ts["T_BunkerCeilN"], "NORMAL")
        t_snz = tex(ts["T_BunkerCeilN"], "NORMAL")
        t_f = tex(ts["T_FDetail"], "LINEAR_COLOR")
        t_m = tex(ts["T_GuardianMoss"], "COLOR")
        t_mn = tex(ts["T_GuardianMossNormal"], "NORMAL")

        for t in (t_wx, t_wnx):
            connect(uv_x, "", t, "UVs")
        for t in (t_wy, t_wny):
            connect(uv_y, "", t, "UVs")
        for t in (t_wz, t_wnz):
            connect(uv_z, "", t, "UVs")
        for t in (t_t, t_tn):
            connect(top_uv, "", t, "UVs")
        for t in (t_sx, t_snx):
            connect(step_uv_x, "", t, "UVs")
        for t in (t_sy, t_sny):
            connect(step_uv_y, "", t, "UVs")
        for t in (t_sz, t_snz):
            connect(step_uv_z, "", t, "UVs")
        connect(fine_uv, "", t_f, "UVs")
        for t in (t_m, t_mn):
            connect(moss_uv, "", t, "UVs")

        mask_hdr = """
            struct PlatN {
                float hash(float3 p) { p = frac(p * 0.1031); p += dot(p, p.yzx + 33.33); return frac((p.x + p.y) * p.z); }
                float noise(float3 p) {
                    float3 i = floor(p), f = frac(p); f = f * f * (3.0 - 2.0 * f);
                    return lerp(lerp(lerp(hash(i), hash(i + float3(1, 0, 0)), f.x),
                                     lerp(hash(i + float3(0, 1, 0)), hash(i + float3(1, 1, 0)), f.x), f.y),
                                lerp(lerp(hash(i + float3(0, 0, 1)), hash(i + float3(1, 0, 1)), f.x),
                                     lerp(hash(i + float3(0, 1, 1)), hash(i + 1.0), f.x), f.y), f.z);
                }
            };
            PlatN PN;
            float3 gn = normalize(cross(ddx(WP), ddy(WP)) + float3(1e-6, 0.0, 0.0));
            gn *= (dot(gn, VN) < 0.0 ? -1.0 : 1.0);
            float is_top = smoothstep(0.60, 0.80, gn.z);
            float is_deck = is_top * smoothstep(190.0, 196.0, LP.z);
            float n_big = PN.noise(LP * 0.015 + 2.3);
            float n_med = PN.noise(LP * 0.045 + 7.1);
            float n_rag = PN.noise(LP * 0.140 + 4.9);
            // Bit values on the body are separate from the stair moss slot.
            float socket = saturate(Core);
            float worn = smoothstep(0.003, 0.028, Wear);
            float facing = Wall * (1.0 - smoothstep(469.0, 518.0, LP.y));
            float rear = (1.0-smoothstep(-715.0,-550.0,LP.y)) * smoothstep(236.0,380.0,abs(LP.x));
            float reach = 25.0 + 77.0*(n_big-.5) + 35.0*(n_med-.5) + 24.0*(n_rag-.5)
                         + 17.0*(Tips-.5) + 21.0*socket + 10.0*worn - 19.0*rear;
            float moss_cov = facing * smoothstep(-12.0,13.0,reach-LP.z);
        """

        color = custom(
            mask_hdr
            + """
            // A single set of joints runs from the steps around the walls.
            float3 gn_l = normalize(cross(ddx(LP), ddy(LP)) + float3(1e-6, 0.0, 0.0));
            float3 tw = pow(abs(gn_l), 4.0) + 1e-5;
            tw /= (tw.x + tw.y + tw.z);
            float3 crust = lerp(WallY, WallX, Side);
            float rock = dot(crust, float3(.299,.587,.114));
            float3 skirt_col = lerp(crust,rock.xxx,.69) * float3(.51,.408,.298);
            // Smooth worn warm brown-grey quarry stone for step risers & tread edges (matches passed P189 steps!)
            float3 step_raw = StepX * tw.x + StepY * tw.y + StepZ * tw.z;
            float3 step_col = step_raw * float3(0.88, 0.80, 0.68);
            // Expose the interior grain on snapped returns. Do not repeat
            // surface mortar stripes into the depth of the stone.
            float3 split = float3(.115,.092,.068) * (0.78 + .39*n_med + .1*(n_rag-.5));
            float3 end_grain = Wear > .9 ? step_col : lerp(step_col,split,worn);
            float3 wall_col = lerp(end_grain,skirt_col,socket);
            // Top deck uses passed muted brown-grey fort 0233 paving + position-based world tint!
            float deck_warm = PN.noise(float3(LP.xy * 0.0053 + 1.7, 3.1)) - 0.5;
            float deck_cool = PN.noise(float3(LP.xy * 0.0091 + 8.4, 5.7)) - 0.5;
            float deck_val  = 0.92 + 0.16 * PN.noise(float3(LP.xy * 0.0067 + 4.2, 2.3));
            float3 deck_tint = float3(
                1.0 + 0.10 * deck_warm - 0.05 * deck_cool,
                1.0 + 0.04 * deck_warm + 0.04 * deck_cool,
                1.0 - 0.06 * deck_warm - 0.02 * deck_cool
            ) * deck_val;
            float3 stone = lerp(wall_col, TopCol * deck_tint, is_deck);
            stone *= clamp(1.0 + 0.24 * (Fine.b - 0.57), 0.91, 1.09);
            float broad_s = 0.89 + 0.22 * PN.noise(LP * 0.0052 + 1.3);
            stone *= lerp(broad_s, 0.96 + 0.08 * PN.noise(LP * 0.008 + 1.3), is_deck);
            // User-approved muted olive Sanctuary moss (texture + tint only, same coverage, no shells!)
            float micro_m = clamp(0.84 + 0.30 * (n_med - 0.5) + 0.25 * (Fine.b - 0.57), 0.65, 1.15);
            float3 moss_c = max(MossCol * micro_m * (0.94 + 0.14 * (1.0 - is_top)), 0.012);
            return max(lerp(stone, moss_c, moss_cov), 0.012);
            """,
            dict(WP=wp, LP=lp, VN=vn, Core=core, Wear=wear, Side=side, Wall=wall,
                 WallX=(t_wx, "RGB"), WallY=(t_wy, "RGB"), WallZ=(t_wz, "RGB"),
                 StepX=(t_sx, "RGB"), StepY=(t_sy, "RGB"), StepZ=(t_sz, "RGB"),
                 TopCol=(t_t, "RGB"), Fine=(t_f, "RGB"), MossCol=(t_m, "RGB"), Tips=(t_m, "A")),
        )

        # True 3-way triplanar normal reconstruction in instance space -> world space (ZERO axis-flip seams on bevels/cheeks!)
        local_n = custom(
            mask_hdr
            + """
            float3 gn_l = normalize(cross(ddx(LP), ddy(LP)) + float3(1e-6, 0.0, 0.0));
            float3 gn_w_raw = cross(ddx(WP), ddy(WP));
            gn_l *= (dot(gn_w_raw, VN) < 0.0 ? -1.0 : 1.0);
            float3 tw = pow(abs(gn_l), 4.0) + 1e-5;
            tw /= (tw.x + tw.y + tw.z);
            float gain = 1.48;
            // Local crust normals follow the projection of the recessed surface.
            float3 dn_x = float3(0.0, WallNX.x * gain, -WallNX.y * gain);
            float3 dn_y = float3(WallNY.x * gain, 0.0, -WallNY.y * gain);
            // Smooth worn stone normals on step risers & tread edges (gentle 0.58 gain, ZERO braided vertical lines!)
            float sgain = 0.58;
            float3 sn_x = float3(0.0, StepNX.x * sgain, StepNX.y * sgain);
            float3 sn_y = float3(StepNY.x * sgain, 0.0, StepNY.y * sgain);
            float3 sn_z = float3(StepNZ.x * sgain, StepNZ.y * sgain, 0.0);
            float3 dn_step = sn_x * tw.x + sn_y * tw.y + sn_z * tw.z;
            float3 dn_tri = lerp(dn_step*(Wear > .9 ? 1.0 : 1.0-.84*worn), lerp(dn_y,dn_x,Side), socket);
            float3 dn_top = float3(TopN.x * 1.42, TopN.y * 1.42, 0.0);
            float3 dn_st = lerp(dn_tri, dn_top, is_deck);
            // Add isotropic fine grain perturbation orthogonal to gn_l
            float2 fg = (Fine.rg - 0.5) * 0.42;
            dn_st += float3(fg.x * (tw.y + tw.z), fg.x * tw.x + fg.y * tw.z, -fg.y * (tw.x + tw.y));
            float3 n_st_l = normalize(gn_l + dn_st);
            float3 dn_ms = float3(MossN.x * 1.35 * (tw.y + tw.z), MossN.x * 1.35 * tw.x + MossN.y * 1.35 * tw.z, -MossN.y * 1.35 * (tw.x + tw.y));
            float3 n_ms_l = normalize(gn_l + dn_ms);
            float3 n_l = normalize(lerp(n_st_l, n_ms_l, moss_cov));
            return normalize(lerp(n_l, gn_l, smoothstep(1000.0, 3400.0, D) * 0.45));
            """,
            dict(WP=wp, LP=lp, VN=vn, Core=core, Wear=wear, Side=side, Wall=wall,
                 D=depth,
                 WallNX=(t_wnx, "RGB"), WallNY=(t_wny, "RGB"), WallNZ=(t_wnz, "RGB"),
                 StepNX=(t_snx, "RGB"), StepNY=(t_sny, "RGB"), StepNZ=(t_snz, "RGB"),
                 TopN=(t_tn, "RGB"), Fine=(t_f, "RGB"), MossN=(t_mn, "RGB"), Tips=(t_m, "A")),
        )
        normal = node("Transform")
        normal.set_editor_property(
            "transform_source_type",
            u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
        )
        normal.set_editor_property(
            "transform_type",
            u.MaterialVectorCoordTransform.TRANSFORM_WORLD,
        )
        connect(local_n, "", normal, "")

        rough = custom(
            mask_hdr
            + """
            float3 gn_l = normalize(cross(ddx(LP), ddy(LP)) + float3(1e-6, 0.0, 0.0));
            float3 tw = pow(abs(gn_l), 4.0) + 1e-5;
            tw /= (tw.x + tw.y + tw.z);
            float wall_r = WallRX * tw.x + WallRY * tw.y + WallRZ * tw.z;
            float r_st = clamp(lerp(wall_r, TopR, is_deck), 0.84, 0.96);
            float r_ms = clamp(0.92 + 0.03 * (Tips - 0.5), 0.88, 0.97);
            return clamp(lerp(r_st, r_ms, moss_cov), 0.82, 0.97);
            """,
            dict(WP=wp, LP=lp, VN=vn, Core=core, Wear=wear, Side=side, Wall=wall,
                 WallRX=(t_wx, "A"), WallRY=(t_wy, "A"), WallRZ=(t_wz, "A"),
                 TopR=(t_t, "A"), Tips=(t_m, "A")),
            u.CustomMaterialOutputType.CMOT_FLOAT1,
        )
        return color, normal, rough

    return save_material_direct("M_PlatformStone", weather.STONE, build)


def _import_fbx_mesh(fbx_path: Path, dest_dir: str, dest_name: str):
    opts = u.FbxImportUI()
    opts.import_mesh = True
    opts.import_textures = False
    opts.import_materials = False
    opts.import_as_skeletal = False
    s_data = opts.static_mesh_import_data
    s_data.combine_meshes = True
    s_data.auto_generate_collision = False
    s_data.vertex_color_import_option = u.VertexColorImportOption.REPLACE
    s_data.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    s_data.import_uniform_scale = 1.0

    task = u.AssetImportTask()
    task.filename = str(fbx_path)
    task.destination_path = dest_dir.rstrip("/")
    task.destination_name = dest_name
    task.automated = True
    task.replace_existing = True
    task.save = False
    task.options = opts
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = u.load_asset(dest_dir + dest_name)
    assert mesh, f"Failed to import {fbx_path} -> {dest_dir + dest_name}"
    return mesh


def import_platform_mesh(m_stone, m_moss=None):
    """Import clean-room watertight SM_Platform_0F67 (4 LODs) with Slot 0 = M_PlatformStone and
    Slot 1 = User-Approved shared 3D M_SanctuaryMoss cushions + anti-banding feathery stem shells!"""
    if m_moss is None:
        m_moss = assets.load_asset(ROOT + "Site/Shared/M_SanctuaryMoss")
    assert m_moss, "Missing shared M_SanctuaryMoss!"
    levels = [1.0, 0.25, 0.12, 0.05]
    name = "SM_Platform_0F67"
    tmp_dir = ROOT + "Site/Temp/"
    if not assets.does_directory_exist(tmp_dir):
        assets.make_directory(tmp_dir)
    if assets.does_asset_exist(STAIRS + name):
        assets.delete_asset(STAIRS + name)

    mesh = _import_fbx_mesh(TEX_DIR / f"{name}_LOD0.fbx", STAIRS, name)
    def assign_materials(target):
        slots = target.get_editor_property("static_materials")
        assert len(slots) == 2, (target.get_name(), len(slots))
        target.set_material(0, m_stone)
        target.set_material(1, m_moss)

    assign_materials(mesh)
    for lod_i in (1, 2, 3):
        lod_m = _import_fbx_mesh(TEX_DIR / f"{name}_LOD{lod_i}.fbx", tmp_dir, f"{name}_tmp_{lod_i}")
        assign_materials(lod_m)
        got = editor.set_lod_from_static_mesh(mesh, lod_i, lod_m, 0, True)
        assert got == lod_i, (lod_i, got)
        assets.delete_asset(tmp_dir + f"{name}_tmp_{lod_i}")

    assign_materials(mesh)
    assert editor.set_lod_screen_sizes(mesh, levels)
    for lv in range(mesh.get_num_lods()):
        bs = editor.get_lod_build_settings(mesh, lv)
        bs.use_full_precision_u_vs = True
        bs.generate_distance_field_as_if_two_sided = False
        bs.distance_field_resolution_scale = 2.0
        editor.set_lod_build_settings(mesh, lv, bs)
        for sec in range(mesh.get_num_sections(lv)):
            editor.set_lod_material_slot(mesh, sec, lv, sec)

    mesh.set_editor_property("allow_cpu_access", True)
    mesh.set_editor_property("lod_for_collision", 3)
    mesh.set_editor_property("generate_mesh_distance_field", True)
    check_render_grade(mesh)
    assert assets.save_loaded_asset(mesh, only_if_is_dirty=False)
    tris = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    bb = mesh.get_bounding_box()
    print("PLATFORM_0F67_IMPORTED:", mesh.get_path_name(), "lods_tris=", tris, "bbox=", (bb.min, bb.max))
    return mesh.get_path_name()


def import_skirt_only(png_name: str = "T_PlatformLimestone.png"):
    """Fast 2-second texture-only reimport for testing T_PlatformLimestone_A/B/C in real shade!"""
    previous = ap.ROOT
    ap.ROOT = STAIRS
    try:
        pc = ap.import_texture(
            TEX_DIR / png_name,
            "T_PlatformLimestone",
            False,
            u.TextureCompressionSettings.TC_BC7,
        )
        pc.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(pc, only_if_is_dirty=False)
        pn = ap.import_texture(
            TEX_DIR / "T_PlatformLimestoneN.png",
            "T_PlatformLimestoneN",
            True,
            u.TextureCompressionSettings.TC_NORMALMAP,
        )
        pn.set_editor_property("flip_green_channel", True)
        pn.set_editor_property("max_texture_size", 2048)
        assert assets.save_loaded_asset(pn, only_if_is_dirty=False)
    finally:
        ap.ROOT = previous
    print("SKIRT_ONLY_OK", png_name)


def update_platform_moss_only():
    """Rebuild the platform using the existing textures without touching Sho flights."""
    ts = {
        "T_PlatformLimestone": u.load_asset(STAIRS + "T_PlatformLimestone"),
        "T_PlatformLimestoneN": u.load_asset(STAIRS + "T_PlatformLimestoneN"),
        "T_PlatformTopPaving": u.load_asset(STAIRS + "T_PlatformTopPaving"),
        "T_PlatformTopPavingN": u.load_asset(STAIRS + "T_PlatformTopPavingN"),
        "T_BunkerCeil": u.load_asset(HILL + "T_BunkerCeil"),
        "T_BunkerCeilN": u.load_asset(HILL + "T_BunkerCeilN"),
        "T_FDetail": u.load_asset(ROOT + "T_FDetail"),
        "T_GuardianMoss": u.load_asset(ROOT + "Site/Shared/T_SanctuaryMoss"),
        "T_GuardianMossNormal": u.load_asset(ROOT + "Site/Shared/T_SanctuaryMossN"),
    }
    assert all(ts.values()), [k for k, v in ts.items() if not v]
    m2 = build_platform_stone_mat(ts)
    m_moss = assets.load_asset(ROOT + "Site/Shared/M_SanctuaryMoss")
    p_mesh = import_platform_mesh(m2, m_moss)
    print("PLATFORM_MOSS_ONLY_OK", m2.get_path_name(), p_mesh)


def main():
    ts = import_textures()
    meshes = import_sho_flights()
    m2 = build_platform_stone_mat(ts)
    p_mesh = import_platform_mesh(m2)
    print("IMPORT_GROUP3_OK", m2.get_path_name(), meshes, p_mesh)


if __name__ == "__main__":
    main()
