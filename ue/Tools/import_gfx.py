"""Import datpipe export-gfx-all glTFs as UE Static Meshes and write the runtime
manifest mapping gfx DID -> StaticMesh (+ per-gfx tex_slots passthrough).

Per-GfxObj static meshes are the setup-independent armor piece form (ADR 0005's
adopted static-attach optimization): geometry is PART-LOCAL, so the runtime attaches
the mesh to the leader skeleton's slot bone directly and applies the slot's
DefaultScale from the parts manifest. Because every 0x01 in the dat is covered, the
piece roster can never be incomplete (no live feedback loop needed).

Inputs:  <SRC>/gfxobj_0x*.gltf  +  <SRC>/gfx_meshes.json (datpipe manifest)
Outputs: /Game/AcAssets/gfx/...  +  Content/AcAssets/manifests/gfx_meshes.json

Run headless via the editor's Python commandlet (editor closed):
  UnrealEditor-Cmd.exe <Mattekar.uproject> -run=pythonscript \
      -script="<repo>/ue/Tools/import_gfx.py" -unattended -nullrhi -stdout

Env: AC_IMPORT_SRC, AC_IMPORT_FORCE, AC_IMPORT_BATCH (128),
AC_IMPORT_GC_EVERY (4). Batched, checkpointed, incremental (content-hash skip).
"""
import os
import glob
import json
import re
import sys
import time
import hashlib

import unreal

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)
import manifest_io
from manifest_io import read_json_manifest, write_json_atomic
from material_graph_edit import batch, quiet
import import_detail
from runtime_material_defaults import pin_runtime_texture_defaults

CONTENT_ROOT = "/Game/AcAssets"
RUNTIME_CONTENT_ROOT = "/Game/Mattekar/RuntimeContent"
MANIFEST = "gfx_meshes.json"
GFX_RE = re.compile(r"^gfxobj_(0x[0-9A-Fa-f]{8})$")

SHARED_ROOT = f"{CONTENT_ROOT}/Shared"
GLTF_ASSETS_PIPE = "/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline"
GLTF_PIPE = "/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline"
_shared_keepalive = []


def env(name, default=""):
    v = os.environ.get(name)
    return v if v is not None else default


def env_flag(name, default="0"):
    return env(name, default) not in ("0", "", "false", "False")


def make_shared_pipeline_reload():
    _shared_keepalive.clear()
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    for a in ar.get_assets_by_path(f"{SHARED_ROOT}/Materials", recursive=True):
        obj = unreal.load_object(None, f"{a.package_name}.{a.asset_name}")
        if obj:
            _shared_keepalive.append(obj)
    unreal.log(f"[import_gfx] preloaded {len(_shared_keepalive)} shared materials")


def make_shared_pipeline():
    if not env_flag("AC_IMPORT_SHARED", "1"):
        return None
    if not unreal.EditorAssetLibrary.does_directory_exist(f"{SHARED_ROOT}/Materials"):
        unreal.log_warning("[import_gfx] no /Game/AcAssets/Shared/Materials -- run "
                           "import_assets.py first for material dedup (falling back to stock)")
        return None
    make_shared_pipeline_reload()
    p = unreal.new_object(unreal.AcSharedMaterialsPipeline)
    p.set_editor_property("harvest_mode", False)
    p.set_editor_property("shared_materials_path", f"{SHARED_ROOT}/Materials")
    return p


def configure_gltf_assets_pipe():
    """Disable the stock texture pipeline's normal-map detection (blue diffuse art gets
    misread as normal maps -> BC5 drops the blue channel); see import_assets.py."""
    p = unreal.load_object(None, GLTF_ASSETS_PIPE)
    p.get_editor_property("material_pipeline").get_editor_property(
        "texture_pipeline").set_editor_property("detect_normal_map_texture", False)
    return p


def scripted_import(files_dests, shared_pipeline):
    _shared_keepalive.append(configure_gltf_assets_pipe())
    mgr = unreal.InterchangeManager.get_interchange_manager_scripted()
    params = unreal.ImportAssetParameters()
    params.set_editor_property("is_automated", True)
    stack = [unreal.SoftObjectPath(GLTF_ASSETS_PIPE), unreal.SoftObjectPath(GLTF_PIPE),
             unreal.SoftObjectPath(shared_pipeline.get_path_name())]
    params.set_editor_property("override_pipelines", stack)
    import_fn = (getattr(mgr, "scripted_import_asset_async", None)
                 or getattr(mgr, "import_asset", None))
    for gltf_path, dest in files_dests:
        sd = unreal.InterchangeManager.create_source_data(gltf_path)
        import_fn(dest, sd, params)
    mgr.wait_until_all_tasks_done(False)


def gltf_fingerprint(gltf_path):
    h = hashlib.sha1()
    for p in (gltf_path, os.path.splitext(gltf_path)[0] + ".bin"):
        try:
            with open(p, "rb") as f:
                for block in iter(lambda: f.read(1 << 20), b""):
                    h.update(block)
        except FileNotFoundError:
            pass
    return h.hexdigest()


def load_json(path, default, source=False):
    """Absent -> default (an ordinary first run); EXISTING but unreadable -> raise.

    Fail-loud is right for both kinds of file this reads, for different reasons:
    the skip decision below is gated on the manifest already holding this gfx id,
    so degrading a corrupt manifest to `default` silently re-imported the whole
    family; and defaulting a corrupt datpipe export to {} silently produced an
    empty palette/parts map, the same shape of failure as an export that never ran.

    The REMEDY differs, though, which is why `source` exists: deleting a manifest
    this importer regenerates is fine, while deleting a datpipe export would make
    the next run treat it as absent and continue with missing data.

    Every call site indexes the result, so demand a JSON object here rather than
    letting a malformed file surface later as an AttributeError.
    """
    return read_json_manifest(
        path, default=default, description=os.path.basename(path), expect=dict,
        remedy=(manifest_io.SOURCE_EXPORT_REMEDY if source
                else manifest_io.GENERATED_REMEDY))


def _section(document, key, path, source=False):
    """Nested-section guard: `expect=dict` on load_json only validates the ROOT.

    `{"gfx": []}` parses, passes the root check, and then `.get("gfx", {})` hands
    back a list that degrades to nothing useful downstream -- a silent full
    re-import, or an import that proceeds with missing palette/parts metadata.
    """
    return manifest_io.read_json_section(
        document, key, path, description=os.path.basename(path),
        remedy=(manifest_io.SOURCE_EXPORT_REMEDY if source
                else manifest_io.GENERATED_REMEDY))


def _scan_for_mesh(dest):
    """Fallback: scan dest for the first StaticMesh (the pre-2026-08 behaviour).
    O(registry) -- list_assets(recursive)+find_asset_data grows with the whole asset
    registry, which is exactly what the fast path in resolve_mesh avoids."""
    for p in unreal.EditorAssetLibrary.list_assets(dest, recursive=True) or []:
        p = p.split(".")[0]
        data = unreal.EditorAssetLibrary.find_asset_data(p)
        if data and str(data.asset_class_path.asset_name) == "StaticMesh":
            return f"{p}.{p.rsplit('/', 1)[-1]}"
    return None


# gfxobjs that fell back to the scan (the deterministic path missed). Surfaced in the
# report so a pipeline/Interchange change that alters the mesh sub-path shows up as
# fallbacks rather than as a silent, unmeasured return to the slow O(registry) scan.
_resolve_fallbacks = 0


def resolve_mesh(dest, name):
    """Return the imported StaticMesh's object path, or None.

    Fast path: both importer paths write the mesh at a DETERMINISTIC location under the
    per-item dest -- the shared/Interchange (dedup) path nests it as
    <dest>/<name>/StaticMeshes/<name>.<name> (verified across all 15,318 gfxobjs,
    2026-08-06); the stock per-asset path (shared disabled/unavailable) writes it flat as
    <dest>/<name>.<name> (import_assets.py:~203). Both are O(1)-checkable, replacing the
    old list_assets(recursive)+find_asset_data-per-entry scan, whose cost grew with the
    whole asset registry and dominated the gfx resolve phase (537s / 34% of gfx import in
    Run A -- rising ~1.2s -> ~8.4s per chunk as the registry filled). The scan is kept as
    a fallback so any non-standard output still resolves correctly."""
    global _resolve_fallbacks
    # does_asset_exist first (an O(1) registry lookup that does NOT log on a miss), and only
    # then find_asset_data to keep the scan's StaticMesh class check. Gating this way matters:
    # find_asset_data on a missing path logs a LogEditorAssetSubsystem Error, which would spam
    # the log and trip error-gated checks on every miss. Both calls are O(1) key lookups, not
    # the enumerating list_assets scan the fallback uses.
    for guess in (f"{dest}/{name}/StaticMeshes/{name}.{name}", f"{dest}/{name}.{name}"):
        if unreal.EditorAssetLibrary.does_asset_exist(guess):
            data = unreal.EditorAssetLibrary.find_asset_data(guess)
            if data and str(data.asset_class_path.asset_name) == "StaticMesh":
                return guess
    _resolve_fallbacks += 1
    return _scan_for_mesh(dest)


def _mapped_mesh_present(object_path):
    """True iff the manifest-mapped `object_path` still resolves to an existing StaticMesh --
    the skip predicate's authoritative 'the mesh is still there' check, mirroring resolve_mesh's
    class gate and import_assets.py::_mapped_mesh_present (#533). does_asset_exist FIRST (an O(1)
    registry lookup that does NOT log on a miss); only then find_asset_data to confirm the CLASS --
    a mesh renamed out from under the manifest leaves a UObjectRedirector at the old path, which
    does_asset_exist alone (or the bare does_directory_exist(dest) this replaced) would accept but
    a typed runtime load would not, so it would skip re-import and strand a stale/absent mesh.
    (find_asset_data on a missing path logs a LogEditorAssetSubsystem Error, hence the gate.)"""
    if not object_path or not unreal.EditorAssetLibrary.does_asset_exist(object_path):
        return False
    data = unreal.EditorAssetLibrary.find_asset_data(object_path)
    return bool(data) and str(data.asset_class_path.asset_name) == "StaticMesh"


# --- palette-tinting assets (index maps + LUT master material) -----------------------

def _expr(mat, cls, x, y):
    return unreal.MaterialEditingLibrary.create_material_expression(mat, cls, x, y)


def _matte(mat):
    """AC world geometry is diffuse-only (see import_assets._matte): Roughness=1, Specular=0."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    rough = _expr(mat, unreal.MaterialExpressionConstant, 200, 200)
    rough.set_editor_property("r", 1.0)
    MEL.connect_material_property(rough, "", MP.MP_ROUGHNESS)
    spec = _expr(mat, unreal.MaterialExpressionConstant, 200, 260)
    spec.set_editor_property("r", 0.0)
    MEL.connect_material_property(spec, "", MP.MP_SPECULAR)


def import_index_texture(tools, png_path, dest_path):
    """Import one palette index-map PNG (R = idx low byte, G = idx high byte). The stored
    bytes must survive EXACTLY: uncompressed, sRGB off, no mips, nearest filtering --
    block compression or filtering would corrupt the palette indices."""
    name = os.path.splitext(os.path.basename(png_path))[0]
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", png_path)
    task.set_editor_property("destination_path", dest_path)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", False)   # bulk-saved per chunk by the caller
    task.set_editor_property("replace_existing", True)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    obj = f"{dest_path}/{name}.{name}"
    tex = unreal.load_asset(obj)
    if not tex:
        unreal.log_warning(f"[import_gfx] index texture import failed: {png_path}")
        return None
    tex.set_editor_property("srgb", False)
    tex.set_editor_property("compression_settings",
                            unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
    tex.set_editor_property("filter", unreal.TextureFilter.TF_NEAREST)
    tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    return obj


def build_palette_lut_material(tools, default_idx_tex=None, mat_path=RUNTIME_CONTENT_ROOT,
                               mat_name="M_AcPaletteLUT", translucent=False,
                               mf_obj=None, world_mpc_obj=None, coverage_default_obj=None):
    """Master material for palette-tinted (LUT) rendering: an "IndexTex" param carries the
    palette indices (R = low byte, G = high byte of idx 0..2047); a "LUT" param carries the
    composed 2048x1 ARGB palette. BaseColor = LUT[(idx + 0.5) / 2048]. The runtime creates
    a MID per (piece slot, composed palette) and swaps the slot to it on a palette shift.
    UVs are V-flipped like M_AcOverride's static path (hand-built samplers on datpipe's
    raw AC UVs render V-flipped vs the glTF importer's own materials).

    translucent=True builds M_AcPaletteLutDissolve: the SAME graph (same IndexTex/LUT param
    names, so the recall dissolve can CopyParameterOverrides straight from a live palette MID) but
    masked + lit with an "AcDissolve" scalar whose coverage (1 - AcDissolve) is temporal-dithered to
    an opacity mask. Masked (not translucent) so the pass writes depth and the mesh self-occludes --
    a true-alpha twin let AC's single-quad shells bleed the face through the back of the head. It
    retains the same wet and snow response while fading; the opaque master is untouched."""
    if translucent and mat_name == "M_AcPaletteLUT":
        mat_name = "M_AcPaletteLutDissolve"
    obj = f"{mat_path}/{mat_name}.{mat_name}"
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        unreal.EditorAssetLibrary.delete_asset(obj)
    mat = tools.create_asset(mat_name, mat_path, unreal.Material, unreal.MaterialFactoryNew())
    # One batch: the graph compiles once, complete, when it ends (#2547).
    with batch(mat):
        MEL = unreal.MaterialEditingLibrary
        MP = unreal.MaterialProperty

        # UVs pass through UNflipped: the Interchange static import of the per-gfx pieces
        # bakes glTF's V convention into the mesh UVs already (verified live -- adding the
        # M_AcOverride-style 1-V here double-flipped every tinted texture horizontally).
        idx_tex = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -820, 0)
        idx_tex.set_editor_property("parameter_name", "IndexTex")
        idx_tex.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        # A texture PARAMETER sampler with no default texture fails material compilation
        # (renders the checkerboard default). Shared RuntimeContent is pinned to a
        # project-authored default below; per-object MIDs supply the actual index map.
        if default_idx_tex:
            idx_tex.set_editor_property("texture", default_idx_tex)

        # idx = R*255 + G*65280; u = (idx + 0.5) / 2048
        r255 = _expr(mat, unreal.MaterialExpressionMultiply, -600, -40)
        r255.set_editor_property("const_b", 255.0)
        g65280 = _expr(mat, unreal.MaterialExpressionMultiply, -600, 80)
        g65280.set_editor_property("const_b", 65280.0)
        MEL.connect_material_expressions(idx_tex, "R", r255, "A")
        MEL.connect_material_expressions(idx_tex, "G", g65280, "A")
        idx_sum = _expr(mat, unreal.MaterialExpressionAdd, -460, 0)
        MEL.connect_material_expressions(r255, "", idx_sum, "A")
        MEL.connect_material_expressions(g65280, "", idx_sum, "B")
        half = _expr(mat, unreal.MaterialExpressionAdd, -340, 0)
        half.set_editor_property("const_b", 0.5)
        MEL.connect_material_expressions(idx_sum, "", half, "A")
        norm = _expr(mat, unreal.MaterialExpressionDivide, -220, 0)
        norm.set_editor_property("const_b", 2048.0)
        MEL.connect_material_expressions(half, "", norm, "A")

        lut_uv = _expr(mat, unreal.MaterialExpressionAppendVector, -100, 0)
        vhalf = _expr(mat, unreal.MaterialExpressionConstant, -220, 120)
        vhalf.set_editor_property("r", 0.5)
        MEL.connect_material_expressions(norm, "", lut_uv, "A")
        MEL.connect_material_expressions(vhalf, "", lut_uv, "B")

        lut = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, 40, 0)
        lut.set_editor_property("parameter_name", "LUT")
        white = unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture")
        if white:
            lut.set_editor_property("texture", white)  # same missing-default compile hazard
        MEL.connect_material_expressions(lut_uv, "", lut, "UVs")
        if mf_obj and world_mpc_obj and coverage_default_obj:
            import sys
            sys.path.append(os.path.dirname(os.path.abspath(__file__)))
            import surface_weather_graph as swg
            swg.compose_wet_only(mat, lut, "RGB", mf_obj, world_mpc_obj, coverage_default_obj,
                                 x=260, y=0, allow_snow=True)
        else:
            MEL.connect_material_property(lut, "RGB", MP.MP_BASE_COLOR)

        quiet(mat, "used_with_skeletal_mesh", True)
        if translucent:
            # Player dissolve variant. Coverage = 1 - AcDissolve (the LUT path is opaque -- no cutout
            # alpha) drives a NaN-safe golden-ratio temporal dither (surface_weather_graph.
            # build_dissolve_dither) on a MASKED material, so the fade pass WRITES DEPTH and the mesh
            # self-occludes. A translucent twin could not, so AC's single-quad shells bled the face
            # through the back of the head mid-fade; the dither the temporal upscaler resolves is the
            # trade for a solid, correctly occluded body. AcDissolve=0 is fully opaque.
            diss = _expr(mat, unreal.MaterialExpressionScalarParameter, -220, 260)
            diss.set_editor_property("parameter_name", "AcDissolve")
            diss.set_editor_property("default_value", 0.0)
            dinv = _expr(mat, unreal.MaterialExpressionOneMinus, -60, 260)
            MEL.connect_material_expressions(diss, "", dinv, "")
            import surface_weather_graph as swg
            dither = swg.build_dissolve_dither(mat, dinv)
            MEL.connect_material_property(dither, "", MP.MP_OPACITY_MASK)
            quiet(mat, "blend_mode", unreal.BlendMode.BLEND_MASKED)
            quiet(mat, "opacity_mask_clip_value", 0.333)
            quiet(mat, "shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
            # Two-sided to match the opaque palette master (built two-sided below), so back-facing shell
            # triangles of paletted armor / hair are not culled mid-fade; masked writes depth so the mesh
            # still self-occludes. Emit the composed shading normal in world space, flipped toward the
            # camera whichever way the triangle is wound (see the helper; it starts from the vertex normal
            # if the surface-weather compose was unavailable and no normal was driven).
            swg.apply_two_sided_normal(mat)
            quiet(mat, "two_sided", True)
            # The dissolve override applies this to STATIC part-swap followers (paletted armor) too, not
            # just the skeletal body -- set the static-mesh usage so it survives a cook.
            quiet(mat, "used_with_static_mesh", True)
        else:
            quiet(mat, "two_sided", True)
            if not mf_obj:
                _matte(mat)
        pin_runtime_texture_defaults(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_gfx] built palette LUT material -> {obj}")
    if translucent:
        # Its front-surface translucent twin, for steady translucency and the close-camera fade (#4750).
        import front_surface_twin
        front_surface_twin.build(obj)
    return obj


def import_palette_assets(tools, src):
    """Import the palette index maps (datpipe palidx.json) + build M_AcPaletteLUT, then
    write palette_assets.json {master, textures: 0x06 tex -> {index: asset, pal: 0x04}}.
    Incremental: an index texture already imported (asset exists) is skipped."""
    dp = _section(load_json(os.path.join(src, "palidx.json"), {}, source=True),
                  "textures", os.path.join(src, "palidx.json"), source=True)
    if not dp:
        unreal.log("[import_gfx] no palidx.json; palette tinting assets skipped")
        return
    dest = f"{CONTENT_ROOT}/palidx"
    out = {}
    imported = 0
    for i, (tid, entry) in enumerate(sorted(dp.items())):
        png = os.path.join(src, entry["file"])
        name = os.path.splitext(os.path.basename(png))[0]
        obj = f"{dest}/{name}.{name}"
        if not unreal.EditorAssetLibrary.does_asset_exist(obj):
            obj = import_index_texture(tools, png, dest)
            imported += 1
            if imported % 256 == 0:
                unreal.EditorLoadingAndSavingUtils.save_dirty_packages(
                    save_map_packages=False, save_content_packages=True)
                unreal.SystemLibrary.collect_garbage()
                unreal.log(f"[import_gfx] palidx {imported} imported...")
        if obj:
            out[tid] = {"index": obj, "pal": entry.get("pal", "0x00000000")}
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(save_map_packages=False, save_content_packages=True)
    first_idx = next((unreal.load_asset(v["index"]) for v in out.values() if v.get("index")), None)
    mf_obj = f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather"
    world_mpc_obj = f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld"
    coverage_default_obj = f"{RUNTIME_CONTENT_ROOT}/T_AcCoverageDefault.T_AcCoverageDefault"
    surface_ready = all(unreal.EditorAssetLibrary.does_asset_exist(path)
                        for path in (mf_obj, world_mpc_obj, coverage_default_obj))
    surface_args = dict(mf_obj=mf_obj if surface_ready else None,
                        world_mpc_obj=world_mpc_obj if surface_ready else None,
                        coverage_default_obj=coverage_default_obj if surface_ready else None)
    master = build_palette_lut_material(tools, default_idx_tex=first_idx, **surface_args)
    # Masked, temporally dithered twin (same IndexTex/LUT params) for the recall/portal player mesh
    # crossfade: the runtime CopyParameterOverrides()es a live palette MID onto a MID of this so the
    # fading body keeps its exact palette-tinted look (fixing the "tan during fade" -- the plain
    # BaseColorTexture override could not reproduce the LUT palette).
    dissolve_master = build_palette_lut_material(tools, default_idx_tex=first_idx,
                                                  translucent=True, **surface_args)
    manifest = {"generator": "import_gfx",
                "kind": "master LUT material + paletted 0x06 tex -> {index-map texture, default pal}"
                        " + surftex (0x05 -> 0x06 for override translation)",
                "master": master, "dissolve_master": dissolve_master, "textures": out,
                "surftex": _section(load_json(os.path.join(src, "palidx.json"), {}, source=True),
                                    "surftex", os.path.join(src, "palidx.json"), source=True)}
    out_path = os.path.join(unreal.Paths.project_content_dir(), "AcAssets", "manifests",
                            "palette_assets.json")
    write_json_atomic(out_path, manifest, indent=1)
    unreal.log(f"[import_gfx] palette assets: {len(out)} index map(s) ({imported} new) -> {out_path}")


def run():
    src = env("AC_IMPORT_SRC") or os.path.join(os.path.dirname(__file__), "..", "..", "out", "gfx")
    src = os.path.abspath(src)
    force = env_flag("AC_IMPORT_FORCE", "0")
    try:
        batch = max(1, int(env("AC_IMPORT_BATCH", "128")))
    except ValueError:
        batch = 128
    try:
        gc_every = max(1, int(env("AC_IMPORT_GC_EVERY", "4")))
    except ValueError:
        gc_every = 4

    gltfs = sorted(glob.glob(os.path.join(src, "gfxobj_0x*.gltf")))
    unreal.log(f"[import_gfx] {len(gltfs)} glTF(s) from {src} (batch={batch}, force={force})")

    # Detail report (plan 3.4): per-chunk timing/memory + the palette/part-defaults
    # singletons, matching the static importer. No-op when AC_IMPORT_DIAGNOSTICS_FILE
    # is unset, so the import is unchanged without it.
    report = import_detail.DetailReport(
        env("AC_IMPORT_DIAGNOSTICS_FILE") or None, "gfx", src,
        extra={"gltf_count": len(gltfs), "force": force, "batch": batch})

    out_dir = os.path.join(unreal.Paths.project_content_dir(), "AcAssets", "manifests")
    os.makedirs(out_dir, exist_ok=True)
    out_path = os.path.join(out_dir, MANIFEST)
    hash_path = os.path.join(out_dir, os.path.splitext(MANIFEST)[0] + ".hashes.json")

    # gfx: "0x01......" -> {"mesh": objpath, "tex_slots": {...}}
    gfx = _section(load_json(out_path, {}), "gfx", out_path)
    if not isinstance(gfx, dict):
        gfx = {}
    hashes = load_json(hash_path, {})
    if not isinstance(hashes, dict):
        hashes = {}

    # tex_slots / pal_slots passthrough from the datpipe manifest (per gfx: OrigTextureId ->
    # slot, and paletted slot -> {tex, pal} for LUT tinting).
    dp = _section(load_json(os.path.join(src, "gfx_meshes.json"), {}, source=True),
                  "gfx", os.path.join(src, "gfx_meshes.json"), source=True)
    if not isinstance(dp, dict):
        dp = {}
    tex_by_id = {k: v.get("tex_slots", {}) for k, v in dp.items()}
    pal_by_id = {k: v.get("pal_slots", {}) for k, v in dp.items()}
    response_by_id = {k: v.get("response_slots", {}) for k, v in dp.items()}

    todo = []
    skipped = 0
    _t_hash = time.time()
    for g in gltfs:
        name = os.path.splitext(os.path.basename(g))[0]
        m = GFX_RE.match(name)
        if not m:
            continue
        gid = "0x" + m.group(1)[2:].upper()   # manifest/runtime key: uppercase DID (datpipe :X8)
        fp = gltf_fingerprint(g)
        dest = f"{CONTENT_ROOT}/gfx/{name}"
        # Key the hash by the filename tail VERBATIM (m.group(1)), NOT the force-uppercased gid --
        # identical to how import_assets.py keys its hashes (name.split("_",1)[1]) and
        # to what setup_and_refresh.py's preclear_decision extracts. Deriving the hash key the same
        # way from the same filename makes the nightly's changed-count accurate regardless of the
        # exporter's hex casing (a gid-keyed hash silently miscompared -> full cold preclear nightly
        # if datpipe ever emitted lowercase). Today :X8 is uppercase, so gfx[gid] and this agree.
        key_hex = m.group(1)
        # Skip only when the hash matches AND the mapped mesh object still resolves as a typed
        # StaticMesh -- NOT merely that its dest dir exists. The old does_directory_exist(dest)
        # let a stale dir or a UObjectRedirector left by a rename satisfy the skip while the
        # runtime mesh was gone, the same false-skip class #533 closed for the static importer.
        unchanged = (not force and hashes.get(key_hex) == fp
                     and _mapped_mesh_present(gfx.get(gid, {}).get("mesh")))
        if unchanged:
            skipped += 1
        else:
            # Defer the hash write to AFTER this asset imports + resolves (below). Writing it
            # here for every to-do file let a crash mid-run leave new hashes for UN-imported
            # assets, so the next run skipped them with stale meshes (crash-survivability,
            # ground rule 2). Skipped assets already hold a matching hash on disk -> no rewrite.
            todo.append((g, name, gid, dest, key_hex, fp))
    report.note("hash_scan_seconds", round(time.time() - _t_hash, 3))
    if skipped:
        unreal.log(f"[import_gfx] {skipped}/{len(gltfs)} unchanged (skipped); {len(todo)} to import")

    shared_pipeline = make_shared_pipeline()
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    ok = 0
    # Per-phase totals for the family summary (the chunks carry the per-chunk detail).
    tt = {"delete": 0.0, "import": 0.0, "save": 0.0, "resolve": 0.0, "gc": 0.0}
    t0_all = time.time()
    for chunk_i, start in enumerate(range(0, len(todo), batch)):
        chunk = todo[start:start + batch]
        rec = report.begin_chunk(chunk_i + 1, extra={
            "family": "gfx", "count": len(chunk),
            "source_bytes": sum(os.path.getsize(c[0]) for c in chunk)})
        _t = time.time()
        for _g, _name, _gid, dest, _kh, _fp in chunk:
            if unreal.EditorAssetLibrary.does_directory_exist(dest):
                unreal.EditorAssetLibrary.delete_directory(dest)
        _e = time.time(); tt["delete"] += _e - _t; rec.record_phase("delete", _t, _e)
        _t = time.time()
        if shared_pipeline is not None:
            scripted_import([(c[0], c[3]) for c in chunk], shared_pipeline)
        else:
            tasks = []
            for g, _name, _gid, dest, _kh, _fp in chunk:
                task = unreal.AssetImportTask()
                task.set_editor_property("filename", g)
                task.set_editor_property("destination_path", dest)
                task.set_editor_property("automated", True)
                task.set_editor_property("save", False)
                task.set_editor_property("replace_existing", True)
                tasks.append(task)
            tools.import_asset_tasks(tasks)
        _e = time.time(); tt["import"] += _e - _t; rec.record_phase("import", _t, _e)
        _t = time.time()
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(save_map_packages=False, save_content_packages=True)
        _e = time.time(); tt["save"] += _e - _t; rec.record_phase("save", _t, _e)
        _t = time.time()
        for _g, name, gid, dest, key_hex, fp in chunk:
            mesh = resolve_mesh(dest, name)
            if mesh:
                gfx[gid] = {"mesh": mesh, "tex_slots": tex_by_id.get(gid, {}),
                            "pal_slots": pal_by_id.get(gid, {}),
                            "response_slots": response_by_id.get(gid, {})}
                hashes[key_hex] = fp   # record the hash only now that the mesh imported + resolved
                ok += 1
            else:
                unreal.log_warning(f"[import_gfx] {name}: no StaticMesh produced")
        _e = time.time(); tt["resolve"] += _e - _t; rec.record_phase("resolve", _t, _e)
        _write_manifest(out_path, gfx)
        write_json_atomic(hash_path, hashes, indent=1)
        if (chunk_i + 1) % gc_every == 0:
            _t = time.time()
            unreal.SystemLibrary.collect_garbage()
            if shared_pipeline is not None:
                make_shared_pipeline_reload()
            tt["gc"] += time.time() - _t
        done = min(start + batch, len(todo))
        rate = done / max(time.time() - t0_all, 1e-6) * 60
        unreal.log(f"[import_gfx] {done}/{len(todo)} imported ({ok} ok, {rate:.0f}/min)")
    # Refresh slot metadata for EVERY mapped gfx (not just this run's imports): hash-skipped
    # meshes still pick up manifest-only additions like pal_slots from a datpipe re-export.
    for gid, entry in gfx.items():
        if gid in tex_by_id:
            entry["tex_slots"] = tex_by_id[gid]
        if gid in pal_by_id:
            entry["pal_slots"] = pal_by_id[gid]
        if gid in response_by_id:
            entry["response_slots"] = response_by_id[gid]

    _t = time.time()
    unreal.SystemLibrary.collect_garbage()
    tt["gc"] += time.time() - _t
    _write_manifest(out_path, gfx)
    write_json_atomic(hash_path, hashes, indent=1)
    unreal.log(f"[import_gfx] wrote {out_path}: {len(gfx)} gfx mesh(es) ({ok} imported, {skipped} skipped)")
    # After the final GC, so the summary's gc total includes both periodic and final.
    report.note("gfx_pass", {
        "imported": ok, "skipped": skipped, "to_import": len(todo),
        "chunk_count": len(range(0, len(todo), batch)),
        "resolve_fallbacks": _resolve_fallbacks,
        "seconds": {k: round(v, 3) for k, v in tt.items()}})

    # Palette-tinting assets: index-map textures + the LUT master material.
    with report.pass_timer("palette_assets"):
        import_palette_assets(tools, src)

    # Merge setup_part_defaults.json (datpipe export-part-defaults: per-slot defaults +
    # DefaultScale for EVERY setup) into setup_parts.json -- with per-gfx static pieces
    # this is the only per-setup data the runtime composition needs.
    with report.pass_timer("part_defaults"):
        dp_defaults = _section(
                load_json(os.path.join(src, "setup_part_defaults.json"), {}, source=True),
                "setups", os.path.join(src, "setup_part_defaults.json"), source=True)
        if dp_defaults:
            parts_path = os.path.join(out_dir, "setup_parts.json")
            # Generated manifest, so the generated remedy applies; and its "setups"
            # section goes through the validator like every other nested read rather
            # than an inline isinstance that degrades to {}.
            setups = _section(load_json(parts_path, {}), "setups", parts_path)
            for sid, dv in dp_defaults.items():
                entry = setups.setdefault(sid, {})
                entry["defaults"] = dv.get("defaults", [])
                entry["default_scale"] = dv.get("default_scale", [])
            write_json_atomic(parts_path, {"generator": "import_gfx",
                                           "kind": "setup_id -> {defaults, default_scale}",
                                           "count": len(setups), "setups": setups}, indent=2)
            unreal.log(f"[import_gfx] merged part defaults for {len(dp_defaults)} setup(s) into setup_parts.json")

    report.finish("ok")


def _write_manifest(out_path, gfx):
    manifest = {
        "generator": "import_gfx",
        "kind": "gfx_did -> {mesh, tex_slots, pal_slots, response_slots}",
        "count": len(gfx),
        "gfx": gfx,
    }
    write_json_atomic(out_path, manifest, indent=2)


if not env_flag("AC_IMPORT_GFX_LIBRARY", "0"):
    run()
