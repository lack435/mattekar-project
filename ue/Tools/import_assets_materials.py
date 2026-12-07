"""Shared material helpers and constants for the AC->UE importer (foundation of
import_assets.py). Pure code motion out of import_assets.py: material-graph helpers
(_expr/_static_switch/_matte/_fresh_material/...), the texture-import helper, and the
water/terrain/weather appearance constants shared across the domain material modules
and the importer facade. Imported by import_assets_water/terrain/weather and by
import_assets.py itself; imports nothing from them (acyclic)."""

import os
import sys
_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)
import unreal
from material_graph_edit import clear_expressions

# Project-authored masters ship with the game. DAT-derived textures, meshes, and manifests remain
# under CONTENT_ROOT and are supplied by the cookless Local install instead.
CONTENT_ROOT = "/Game/AcAssets"
RUNTIME_CONTENT_ROOT = "/Game/Mattekar/RuntimeContent"

# The outputs the generators connect. Keep this a fixed list: GetMaterialPropertyInputNode
# dereferences null for enum entries outside the standard property set (MP_MAX and friends),
# which crashed the editor when the list was derived from dir(unreal.MaterialProperty).
_CLEARABLE_MATERIAL_OUTPUTS = (
    unreal.MaterialProperty.MP_BASE_COLOR,
    unreal.MaterialProperty.MP_ROUGHNESS,
    unreal.MaterialProperty.MP_SPECULAR,
    unreal.MaterialProperty.MP_NORMAL,
    unreal.MaterialProperty.MP_EMISSIVE_COLOR,
    unreal.MaterialProperty.MP_OPACITY,
    unreal.MaterialProperty.MP_OPACITY_MASK,
    unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET,
)

# MF_AcSurfaceWeather multiplies BaseColor by this on a deep-water (shoreline 0) pixel of the
# water mask (water_color_fac). The splat feeds the weather function a palette pre-divided by it so
# the wet path lands on WATER_CLASSIC_PALETTE; the paths that bypass the function (SurfaceTierEnabled
# off, no function bound) take the palette unscaled.
WATER_MF_DEEP_COLOR_FACTOR = 0.5

# Issue #1119 round 4 (user verdict: "looks more like milk moving on the river"): a soft
# smooth-alpha white blend reads as milk, not foam. Fine BUBBLE texture -- two octaves of
# world-anchored value noise with 20 cm and 7.7 cm cells, drifting slowly -- sharpened into a lacy
# mask `Lace` in [0, 1] that punches bubble-scale holes in the foam so it reads as ragged froth with
# a crisp edge instead of a solid milky wash. The host custom node feeds `AbsXY` a large-world
# position (precision_field) and includes precision_field.INCLUDE: these cells are far finer than
# a float absolute position resolves far from the origin (#3975). Expects `T`; leaves `Lace`.
WATER_FOAM_BUBBLE_HLSL = """
float FoamB = 0.0;
{
    float CellsCm[2] = { 20.0, 7.6923 };
    float Wt[2] = { 0.6, 0.4 };
    [unroll]
    for (int J = 0; J < 2; ++J)
    {
        FoamB += Wt[J] * AcWorldValueNoise2(LWCAbsXY, CellsCm[J], T * 0.015 * float2(0.7, -0.3), J + 2.0);
    }
}
float Lace = lerp(0.25, 1.0, smoothstep(0.30, 0.74, FoamB));
"""

# Issue #1119: the foam patch break-up shared by both foam owners (the dedicated surface and the
# terrain splat's classic-water path) so a shore that changes owner keeps one texture. Two octaves
# of world-anchored value noise (~2.5 m and ~0.9 m), taken exactly from the host's large-world
# `AbsXY` (see WATER_FOAM_BUBBLE_HLSL); leaves `Noise` in [0, 1]. A smooth band alone read as a
# solid painted stripe (#1102 round 2).
WATER_FOAM_NOISE_HLSL = """
float Noise = 0.0;
{
    float CellsCm[2] = { 250.0, 90.909 };
    float Weights[2] = { 0.6, 0.4 };
    [unroll]
    for (int I = 0; I < 2; ++I)
    {
        Noise += Weights[I] * AcWorldValueNoise2(LWCAbsXY, CellsCm[I], I);
    }
}
"""

# Foam whitening colour, both owners. A bright near-white (issue #1119 round 4: the old blue-grey
# 0.8 read milky); true bubble structure comes from WATER_FOAM_BUBBLE_HLSL, not the colour.
WATER_FOAM_COLOR = (0.92, 0.94, 0.96)

WATER_SHORE_COVERAGE_HLSL = """
uint W, H;
CovTex.GetDimensions(W, H);
float2 Size = float2(max(W, 1u), max(H, 1u));
float2 T = FadeTexels * 0.5 / Size;
// The ownership texture is per landblock with no neighbour gutter, so a tap past the border
// would clamp to this block's own edge texel and disagree with the neighbour tile at the same
// world position. Shrink the blur to plain bilinear within FadeTexels/2 of the border.
float2 Margin = min(UV, 1.0 - UV) * Size;
T *= saturate(min(Margin.x, Margin.y) / max(FadeTexels * 0.5, 1e-3));
float C = 0.0;
[unroll] for (int i = 0; i < 4; ++i)
{
    float2 O = float2((i & 1) ? T.x : -T.x, (i & 2) ? T.y : -T.y);
    float2 S = Texture2DSample(CovTex, CovTexSampler, saturate(UV + O)).rg;
    C += S.r * S.g;
}
return saturate(C * 0.25 * Owner);
"""

# ADR 0031 P2 / ADR 0041 s5 / issue #1102: the dedicated-water shoreline transaction.
# The ownership texture (R = coverage, G = validity, bilinear, ~1.5 m texels) used to be resolved
# per pixel to exactly ONE owner by a static world-anchored hash shared by both consumers, and the
# dedicated tiles end on texel boundaries -- so the shoreline was a hard texel staircase. Retail's
# shore is the water TEXTURE cross-fading over the bank. The transaction is now:
#   * both owners evaluate the SAME blurred, validity-gated coverage C (WATER_SHORE_COVERAGE_HLSL:
#     4 taps at +-WaterShoreFadeTexels/2 texels, so the fade spans ~2 m instead of one texel);
#   * the dedicated surface sits WaterShoreRaiseCm ABOVE the classic water plane and keeps pixels
#     through a temporal, TAA/TSR-resolved dither at Opacity = smoothstep(0.5, 0.95, C): zero on
#     the tile edge (C = 0.5 is the bilinear half-way contour, where the geometry ends), fully
#     opaque well inside -- so the water thins over the bank and the bank reads through;
#   * the terrain cut is a HARD threshold C > WATER_SHORE_CORE_CUT, strictly inside the water's
#     fully opaque region, so discarded terrain can never show through thinning water; in the
#     fringe the terrain draws its own classic-water/bank splat blend under the raised surface.
#   * (issue #1118) a wave trough never takes the surface below terrain that still exists. The
#     WPO stage floors the trough at -0.8 * WaterShoreRaiseCm unless the vertex is CONSERVATIVELY
#     interior: every ownership texel across +-1 mesh cell (the whole footprint of every triangle
#     touching the vertex) is fully covered and valid. The scan is EXACT with 2-texel bilinear
#     taps: mesh vertices sit on texel boundaries, so each tap averages one 2x2 texel block and
#     the 17x17 taps tile the footprint with no gap (a single zero texel drops a tap to 0.75).
#     The ownership textures carry a one-cell-plus-one neighbour gutter
#     (UAcWorldStreamer::WaterOwnershipGutterTexels) so a border vertex reads real neighbour
#     data and both tiles classify a shared vertex from the same texels; the runtime enables
#     the scan per binding (WaterTroughScanValid) only on the shipped 128 grid, any other grid
#     floors every vertex. WPO interpolates
#     linearly, so a floored vertex bounds its fragments; an interior vertex may take the full
#     trough because every fragment of its triangles lies over cut terrain (the cut needs
#     blurred C > WATER_SHORE_CORE_CUT, which coverage 1 across the footprint implies), except
#     a steep texel the flatness gate kept -- which is land above the plane. Mean surface height
#     is unchanged (no lift), so the waterline on a wading character is the recipe's.
#   * (issue #1119) shore foam has ONE owner per shoreline. The dedicated surface keeps its band
#     just inside the opaque contour (Cw 0.92..0.995, never in the dithered fringe), but only where
#     the runtime land-proximity plane (WaterShoreDistance.G, built from the terrain types) says
#     the edge is a real shore -- an edge that ends inside a body (classic water beyond it) gets
#     no foam, so the band no longer stops at an arbitrary line mid-body. Classic terrain water
#     (the sea and standing-water types, the only water most coasts have) gets its own foam term
#     in M_AcTerrainSplat from the same world-anchored shoreline mask the weather function uses,
#     broken up by the same noise (WATER_FOAM_NOISE_HLSL), and suppressed within reach of a
#     dedicated tile (blurred C > ~0) so it can never sit under the thinning water.
# Opacity 0 always discards and 1 always keeps (InterleavedGradientNoise is in [0, 1)), which
# preserves the NaN-safety of the #1048 fix; the engine DitherTemporalAA stays banned.
WATER_SHORE_FADE_TEXELS = 2.0

TerrainBaker_RoadType = 0x20

def import_texture(tools, png_path, dest_path, srgb, compression, nearest=False, no_mip=False,
                   save=True, strict=False):
    """Import one PNG to dest_path and return its '/Game/...Pkg.Asset' object path (or None).
    Control maps need srgb=False + an uncompressed format so the per-channel data survives; the index
    map additionally needs nearest filtering + no mips so the stored type bytes stay byte-exact.

    save=True (default) preserves the historical behaviour exactly for every existing caller: the
    import task saves, and the asset is saved again after the property edits below. Pass save=False to
    DEFER saving to the caller -- the asset is imported and its properties set, but nothing is written;
    the caller must persist it (e.g. a batched save_dirty_packages). This lets a high-volume caller
    avoid the per-asset save without changing any other caller's behaviour.

    strict=True additionally requires the import task itself to report the asset among its
    imported objects. Without it a REIMPORT whose task failed still finds the previous asset at
    the destination and returns it as if the new pixels had landed; a caller that publishes on
    the returned path (the turf refresh) must not mistake stale content for a fresh import."""
    name = os.path.splitext(os.path.basename(png_path))[0]
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", png_path)
    task.set_editor_property("destination_path", dest_path)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", save)
    task.set_editor_property("replace_existing", True)
    tools.import_asset_tasks([task])
    obj = f"{dest_path}/{name}.{name}"
    if strict:
        imported = [str(path) for path in (task.get_editor_property("imported_object_paths") or [])]
        if obj not in imported:
            unreal.log_warning(
                f"[import_assets] texture import task did not produce {obj} (got {imported}): {png_path}")
            return None
    tex = unreal.load_asset(obj)
    if not tex:
        unreal.log_warning(f"[import_assets] texture import failed: {png_path}")
        return None
    tex.set_editor_property("srgb", srgb)
    tex.set_editor_property("compression_settings", compression)
    if not srgb:
        # linear data -- don't let the default sRGB curve skew it
        tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_WORLD)
    if nearest:
        tex.set_editor_property("filter", unreal.TextureFilter.TF_NEAREST)
    if no_mip:
        tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    if save:
        unreal.EditorAssetLibrary.save_asset(obj)
    return obj

def _coverage_default_texture(tools):
    """ADR 0016 P1: the Coverage sampler's DEFAULT texture -- a 4x4 all-black (R=0) linear image, i.e.
    'fully sky-open' everywhere. Bound as the material parameter default so any terrain that never gets a
    per-landblock coverage plane (the imported-region path, and every unroofed streamed block, which leave
    CoverageScale at 0 -> UV 0 -> this texel) reads SkyOpen=1 and wets exactly as before P1. Generated as a
    tiny grayscale PNG with the stdlib only (no PIL in the editor's Python), imported non-sRGB/no-mip."""
    name = "T_AcCoverageDefault"
    obj = f"{RUNTIME_CONTENT_ROOT}/{name}.{name}"
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        return obj
    import struct as _struct, zlib as _zlib, tempfile as _tempfile
    w = h = 4
    raw = b"".join(b"\x00" + b"\x00" * w for _ in range(h))   # per row: filter byte 0 + w gray(0) samples
    def _chunk(typ, data):
        body = typ + data
        return _struct.pack(">I", len(data)) + body + _struct.pack(">I", _zlib.crc32(body) & 0xffffffff)
    ihdr = _struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)      # 8-bit grayscale, no interlace
    png = (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) +
           _chunk(b"IDAT", _zlib.compress(raw)) + _chunk(b"IEND", b""))
    path = os.path.join(_tempfile.gettempdir(), f"{name}.png")
    with open(path, "wb") as f:
        f.write(png)
    return import_texture(tools, path, RUNTIME_CONTENT_ROOT, srgb=False,
                          compression=unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
                          no_mip=True)

def _shore_default_texture(tools):
    """ADR 0031 P4B: the WaterShoreDistance sampler's DEFAULT texture -- a 4x4 all-WHITE (R=255) linear
    image, i.e. 'far from shore = no foam' everywhere. Unlike the black coverage default (0 = shoreline),
    an unbound shore sample must read 255 so it produces NO shore foam. At runtime the shore texture is a
    required resource, so this default only guards the asset's own preview/edge state."""
    name = "T_AcShoreDefault"
    obj = f"{RUNTIME_CONTENT_ROOT}/{name}.{name}"
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        return obj
    import struct as _struct, zlib as _zlib, tempfile as _tempfile
    w = h = 4
    raw = b"".join(b"\x00" + b"\xff" * w for _ in range(h))   # per row: filter byte 0 + w gray(255)
    def _chunk(typ, data):
        body = typ + data
        return _struct.pack(">I", len(data)) + body + _struct.pack(">I", _zlib.crc32(body) & 0xffffffff)
    ihdr = _struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)      # 8-bit grayscale, no interlace
    png = (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) +
           _chunk(b"IDAT", _zlib.compress(raw)) + _chunk(b"IEND", b""))
    path = os.path.join(_tempfile.gettempdir(), f"{name}.png")
    with open(path, "wb") as f:
        f.write(png)
    return import_texture(tools, path, RUNTIME_CONTENT_ROOT, srgb=False,
                          compression=unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
                          no_mip=True)

def _expr(mat, cls, x, y):
    return unreal.MaterialEditingLibrary.create_material_expression(mat, cls, x, y)

def _static_switch(mat, name, enabled, disabled, x, y, default=True):
    node = _expr(mat, unreal.MaterialExpressionStaticSwitchParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("default_value", default)
    unreal.MaterialEditingLibrary.connect_material_expressions(enabled, "", node, "True")
    unreal.MaterialEditingLibrary.connect_material_expressions(disabled, "", node, "False")
    return node

def _fresh_material(tools, mat_name, mat_path):
    """Clear an existing Material graph in place, or create the asset when it is absent.

    Preserving the UObject/package identity keeps curated MaterialInstance parents attached during
    narrow art iteration. Replacing a master at the same path leaves already-loaded MIC parents null.
    """
    obj = f"{mat_path}/{mat_name}.{mat_name}"
    mat = unreal.load_asset(obj)
    if mat is not None and not isinstance(mat, unreal.Material):
        unreal.EditorAssetLibrary.delete_asset(obj)
        mat = None
    if mat is None:
        mat = tools.create_asset(mat_name, mat_path, unreal.Material, unreal.MaterialFactoryNew())
    elif mat is not None:
        _disconnect_material_outputs(mat)
        clear_expressions(mat)
    return mat, obj

def _disconnect_material_outputs(mat):
    """Detach every connected material output before an in-place graph clear (issue #1190).

    delete_all_material_expressions removes the nodes but leaves the material's output pins pointing
    at the deleted tier switches. Each expression property edit during the rebuild then recompiles a
    graph whose switches report "Missing A/B input", so a 500-node master logged hundreds of
    "Failed to compile Material" warnings per regen (harmless to the saved asset, but it buried real
    compile errors). With the outputs detached first the empty graph compiles clean until the new
    outputs are wired at the end of the builder."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    for prop in _CLEARABLE_MATERIAL_OUTPUTS:
        if MEL.get_material_property_input_node(mat, prop) is not None:
            MEL.disconnect_material_property(mat, prop)

def _matte(mat):
    """AC's renderer was Gouraud diffuse: world geometry has no specular response. UE's
    default Specular pin is 0.5 (F0 0.04), which reads as a white sheen the original
    client never had -- pin Roughness=1/Specular=0 on every hand-built master."""
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    rough = _expr(mat, unreal.MaterialExpressionConstant, 200, 200)
    rough.set_editor_property("r", 1.0)
    MEL.connect_material_property(rough, "", MP.MP_ROUGHNESS)
    spec = _expr(mat, unreal.MaterialExpressionConstant, 200, 260)
    spec.set_editor_property("r", 0.0)
    MEL.connect_material_property(spec, "", MP.MP_SPECULAR)
