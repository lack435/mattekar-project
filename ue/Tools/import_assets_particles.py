"""Import emitter textures and stage the setup and script particle manifests."""

import os

import unreal

import manifest_io
from import_assets_inputs import code_salt, files_fingerprint
from import_assets_manifests import load_map, manifest_path, pass_record, pass_should_skip
from import_assets_materials import CONTENT_ROOT, RUNTIME_CONTENT_ROOT, _expr, import_texture
from import_assets_portal import build_particle_material
from manifest_io import read_json_manifest, write_json_atomic


def import_particles(tools, src):
    """DAT particle emitters (datpipe export-particles): import the particle textures, build
    the M_AcParticle master, and write particle_assets.json (master + per-particle-GfxObj mesh
    and texture object paths) + pass setup_particles.json through. The particle GfxObj MESHES
    are imported by the regular gfxobj pass (same gfxobj_0x*.gltf naming, same model map), so
    this pass only resolves their paths out of setup_meshes.json."""
    sp_src = os.path.join(src, "setup_particles.json")
    if manifest_io.file_is_absent(sp_src):
        unreal.log(f"[import_assets] no setup_particles.json in {src}; skipping particles")
        return
    spec = read_json_manifest(sp_src, default={}, description="setup_particles.json",
                              expect=dict, remedy=manifest_io.SOURCE_EXPORT_REMEDY)
    # datpipe always writes "meshes" (Particles.cs), so its absence in an existing
    # export means the export is broken, not that there are no emitters.
    meshes = dict(manifest_io.read_json_section(
        spec, "meshes", sp_src, description="setup_particles.json",
        remedy=manifest_io.SOURCE_EXPORT_REMEDY))
    # Event-playable scripts (datpipe export-scripts-all, protocol v20 play_script channel):
    # same record shape, keyed by 0x33 script id. Optional -- absence just means no spell
    # VFX. Its meshes union into the shared roster so one particle_assets.json covers both.
    sc_src = os.path.join(src, "script_particles.json")
    sc_spec = None
    if not manifest_io.file_is_absent(sc_src):
        sc_spec = read_json_manifest(
            sc_src, default={}, description="script_particles.json", expect=dict,
            remedy=manifest_io.SOURCE_EXPORT_REMEDY)
        # The FILE is optional (absence means no spell VFX), but a file that exists
        # must carry its meshes -- datpipe always writes the section, so its absence
        # here would silently drop every script-particle effect.
        script_meshes = manifest_io.read_json_section(
            sc_spec, "meshes", sc_src, description="script_particles.json",
            remedy=manifest_io.SOURCE_EXPORT_REMEDY)
        for gfx, rec in script_meshes.items():
            meshes.setdefault(gfx, rec)

    # Inputs: the manifest + every referenced texture PNG.
    tex_dir = os.path.join(src, "textures")
    tex_files = {}
    for gfx, rec in meshes.items():
        tid = rec.get("tex")
        if not tid:
            continue
        stem = tid[2:] if tid.lower().startswith("0x") else tid
        # ClipMap surfaces export their texture with a "_clip" suffix (palette-keyed cutout
        # alpha baked in); plain surfaces export bare. Take whichever exists.
        for name in (f"{stem.upper()}.png", f"{stem.upper()}_clip.png", f"{stem.upper()}.jpg"):
            p = os.path.join(tex_dir, name)
            if os.path.exists(p):
                tex_files[tid] = p
                break
    pa_json = manifest_path("particle_assets.json")
    fp = files_fingerprint([sp_src] + ([sc_src] if sc_spec is not None else [])
                           + sorted(tex_files.values()),
                           salt=code_salt(import_particles, build_particle_material, import_texture, _expr))
    if pass_should_skip("particles", fp, [f"{RUNTIME_CONTENT_ROOT}/M_AcParticle.M_AcParticle",
                                          f"{RUNTIME_CONTENT_ROOT}/M_AcParticleTranslucent.M_AcParticleTranslucent",
                                          pa_json]):
        unreal.log("[import_assets] particles: unchanged (skipped)")
        return

    out_dir = f"{CONTENT_ROOT}/Particles"
    tex_objs = {}
    for tid, path in sorted(tex_files.items()):
        obj = import_texture(tools, path, out_dir, srgb=True,
                             compression=unreal.TextureCompressionSettings.TC_DEFAULT)
        if obj:
            tex_objs[tid] = obj

    # Base (chunk0) masters with no DAT texture reference (default BaseColor unset). Retire any
    # legacy /Game/AcAssets copies from before the chunk0 relocation so they stop cooking into
    # pakchunk1 as stale unreferenced assets.
    for legacy in (f"{CONTENT_ROOT}/M_AcParticle.M_AcParticle",
                   f"{CONTENT_ROOT}/M_AcParticleTranslucent.M_AcParticleTranslucent"):
        if unreal.EditorAssetLibrary.does_asset_exist(legacy):
            unreal.EditorAssetLibrary.delete_asset(legacy)
    master = build_particle_material(tools)
    master_translucent = build_particle_material(tools,
                                                 mat_name="M_AcParticleTranslucent", translucent=True)

    # Resolve each particle GfxObj's imported mesh out of the shared model map.
    _, model_map = load_map("setup_meshes.json")
    out_meshes = {}
    missing = 0
    for gfx, rec in meshes.items():
        # model map keys and manifest keys are both datpipe's "0x{id:X8}" -- identical form.
        mesh_path = model_map.get(gfx)
        if mesh_path is None:
            missing += 1
            continue
        # Blend facts (datpipe Particles.MeshRecord): the surface's ADDITIVE flag picks the
        # additive master; everything else alpha-blends with the constant translucency.
        # (Older datpipe manifests lack "additive"; fall back to luminous, the previous
        # -- imperfect -- discriminator.)
        entry = {"mesh": mesh_path,
                 "additive": bool(rec.get("additive", rec.get("luminous", True))),
                 "translucency": rec.get("translucency", 0)}
        tid = rec.get("tex")
        if tid and tid in tex_objs:
            entry["tex"] = tex_objs[tid]
        out_meshes[gfx] = entry
    if missing:
        unreal.log_warning(f"[import_assets] particles: {missing}/{len(meshes)} particle meshes not in "
                           f"setup_meshes.json (run the gfxobj pass over the export-particles output)")

    # Pass the emitter spec manifests through for the runtime.
    dst = manifest_path("setup_particles.json")
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    write_json_atomic(dst, spec, indent=1)
    if sc_spec is not None:
        write_json_atomic(manifest_path("script_particles.json"), sc_spec, indent=1)

    write_json_atomic(pa_json, {"master": master,
                                "master_translucent": master_translucent,
                                "meshes": out_meshes}, indent=1)
    pass_record("particles", fp)
    unreal.log(f"[import_assets] particles: {len(out_meshes)} meshes, {len(tex_objs)} textures, "
               f"master={master} -> {pa_json}")
