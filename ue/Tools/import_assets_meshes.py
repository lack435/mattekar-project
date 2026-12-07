"""Batch static-mesh imports and manage their shared Interchange materials."""

import glob
import json
import os
import time

import unreal

import import_detail
from import_assets_inputs import code_salt, files_fingerprint, gltf_fingerprint, gltf_has_importable_geometry
from import_assets_manifests import env, env_flag, load_map, pass_record, pass_should_skip, write_map
from import_assets_materials import CONTENT_ROOT
from shard_manifest import merge_write_map, merge_write_tombstones


def _shard_config():
    """AC_IMPORT_SHARD='i/n' (0 <= i < n): this commandlet is worker i of n. Each worker
    imports every n-th file of each sorted model list (stride partition -- balanced without
    coordination), writes its model maps/hashes to .shard<i>-suffixed files (merged back to
    the canonical files by tools/import_shard_static.py), and leaves every singleton pass
    (terrain, manifests, overrides, particles) to worker 0. Requires the shared-material
    harvest to ALREADY exist (run AC_IMPORT_HARVEST_ONLY=1 solo first) -- concurrent workers
    harvesting the same Shared assets would race."""
    raw = env("AC_IMPORT_SHARD", "")
    if not raw:
        return 0, 1
    try:
        i, n = (int(x) for x in raw.split("/", 1))
        if n < 1 or not 0 <= i < n:
            raise ValueError
        return i, n
    except ValueError:
        print(f"[import_assets] bad AC_IMPORT_SHARD '{raw}' (want i/n); running unsharded")
        return 0, 1


SHARD_I, SHARD_N = _shard_config()


def find_static_mesh(name, dest_path):
    """Resolve the imported StaticMesh under dest_path. datpipe bakes each Setup/landblock into
    ONE merged mesh, so a healthy import yields exactly one StaticMesh. If more than one is present
    (e.g. a stale multi-node glTF that Interchange split into node_0..node_N), warn and prefer the
    mesh named exactly like the file rather than silently grabbing the first node (which would
    render only one body part).

    Fast path first: the import layouts are deterministic (scripted Interchange nests
    <dest>/<name>/StaticMeshes/<name>; the stock task path lands <dest>/<name>), so a direct
    existence check on the canonical object path avoids the recursive registry enumeration --
    measured at ~100 ms/asset on a fresh machine (~17 min of resolve time across the bundle
    e2e's full import) while sub-ms warm. The enumeration stays as the fallback, so a layout
    with NO mesh at the canonical path still resolves (with the multi-node warning). Known
    trade-off: a multi-node import that ALSO has a correctly-named mesh at the canonical path
    returns it silently -- the old per-asset enumeration would have warned about the stray
    nodes. The returned mesh is still the right one, and re-adding a per-hit directory scan
    would reintroduce the cost this removes; if datpipe ever regresses to multi-node output,
    the no-canonical-mesh case still surfaces it."""
    for canonical in (f"{dest_path}/{name}/StaticMeshes/{name}.{name}",
                      f"{dest_path}/{name}.{name}"):
        if unreal.EditorAssetLibrary.does_asset_exist(canonical):
            return canonical
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    meshes = [a for a in ar.get_assets_by_path(dest_path, recursive=True)
              if str(a.asset_class_path.asset_name) == "StaticMesh"]
    if not meshes:
        return None
    if len(meshes) > 1:
        unreal.log_warning(f"[import_assets] {dest_path}: {len(meshes)} StaticMeshes found "
                           f"(multi-node import?) -- datpipe should bake one merged mesh; preferring '{name}'")
    for a in meshes:
        if str(a.asset_name) == name:
            return f"{a.package_name}.{a.asset_name}"
    return f"{meshes[0].package_name}.{meshes[0].asset_name}"


def enable_instanced_usage(mesh_path, flagged):
    """Set 'Used with Instanced Static Meshes' on a mesh's materials. Scenery is rendered via HISM, and
    an instanced component silently falls back to the DEFAULT material if the material lacks this usage
    flag. In the editor UE auto-fixes + recompiles it on first use, but -game can't modify materials at
    runtime, so the flag must be baked at import or instanced meshes render blank. `flagged` dedups the
    base materials we've already done (the glTF importer shares a base across instances)."""
    mesh = unreal.load_object(None, mesh_path)
    if not mesh:
        return
    for sm in mesh.get_editor_property("static_materials"):
        mi = sm.get_editor_property("material_interface")
        if not mi:
            continue
        base = mi.get_base_material() if hasattr(mi, "get_base_material") else mi
        if not base:
            continue
        path = base.get_path_name()
        if path in flagged:
            continue
        flagged.add(path)
        try:
            if not base.get_editor_property("used_with_instanced_static_meshes"):
                base.set_editor_property("used_with_instanced_static_meshes", True)
                unreal.EditorAssetLibrary.save_asset(path)  # shader permutation compiles lazily on first render
        except Exception as e:
            unreal.log_warning(f"[import_assets] couldn't flag {path} for instancing: {e}")


def prepare_dest(gltf_path):
    """Compute (name, dest, key_hex) for one .gltf and clear any prior assets at the dest:
    a re-import over a stale multi-node import leaves orphan node_0..node_N StaticMeshes that
    find_static_mesh could grab (rendering a single body part). A clean dest guarantees
    datpipe's one merged mesh is the only one."""
    name = os.path.splitext(os.path.basename(gltf_path))[0]   # setup_0xXXXX or land_0xXXXX
    key_hex = name.split("_", 1)[1] if "_" in name else name  # 0xXXXX
    dest = f"{CONTENT_ROOT}/{name}"
    if unreal.EditorAssetLibrary.does_directory_exist(dest):
        unreal.EditorAssetLibrary.delete_directory(dest)
    return name, dest, key_hex


# --- shared material/texture dedup (see AcSharedMaterialsPipeline.h + docs/asset-pipeline.md) ---
# datpipe names materials by globally-unique surface id and textures by globally-unique texture id
# (zero conflicting definitions world-wide), so materials+textures are harvested ONCE from synthesized
# shared_materials_*.gltf into /Game/AcAssets/Shared and every model import just references them.
# Without this, a full import wrote ~85k MICs + ~67k textures for ~5k/~4.6k distinct -- duplicated
# packages were ~half of a measured fresh-machine import. AC_IMPORT_SHARED=0 falls back to the stock
# per-asset material import (debug escape hatch).

SHARED_ROOT = f"{CONTENT_ROOT}/Shared"
GLTF_ASSETS_PIPE = "/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline"
GLTF_PIPE = "/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline"

# Python-held refs to the harvested MICs: the mesh factories resolve our shared-material content
# paths with ResolveObject (no load), so the assets must stay in memory across the whole run,
# including the periodic collect_garbage calls (these wrappers root them).
_shared_keepalive = []


def shared_enabled():
    return env("AC_IMPORT_SHARED", "1") not in ("0", "false", "False")


def make_shared_pipeline(harvest):
    """Transient AcSharedMaterialsPipeline instance (AcBridgeEditor plugin). Passed to Interchange
    by object path -- GeneratePipelineInstance duplicates any loaded UInterchangePipelineBase, so no
    pipeline asset needs to exist on disk. Caller must keep the returned object referenced."""
    p = unreal.new_object(unreal.AcSharedMaterialsPipeline)
    p.set_editor_property("harvest_mode", harvest)
    p.set_editor_property("shared_materials_path", f"{SHARED_ROOT}/Materials")
    return p


def configure_gltf_assets_pipe():
    """Load the stock glTF assets pipeline and switch OFF its normal-map detection heuristic:
    AC ships no normal maps, but lavender-blue diffuse art (lifestone/portal crystals) reads
    as a tangent-space normal map to the pixel heuristic, which stamps TC_Normalmap (BC5 --
    drops the blue channel: green lifestone). Interchange duplicates the LOADED pipeline
    object per import, so this in-memory tweak rides every submission; the returned ref must
    stay alive across collect_garbage (see _shared_keepalive rationale).
    NOTE: only the scripted_import (dedup) path is covered -- with AC_IMPORT_SHARED=0 the
    stock import_asset_tasks path keeps the heuristic ON and relies on the
    fix_normalmap_textures migration pass to clean up afterwards."""
    p = unreal.load_object(None, GLTF_ASSETS_PIPE)
    # TexturePipeline is nested under MaterialPipeline on UInterchangeGenericAssetsPipeline
    # (InterchangeGenericAssetsPipeline.h / InterchangeGenericMaterialPipeline.h).
    p.get_editor_property("material_pipeline").get_editor_property(
        "texture_pipeline").set_editor_property("detect_normal_map_texture", False)
    return p


def scripted_import(files_dests, shared_pipeline):
    """Import (gltf_path, dest) pairs through Interchange with the stock glTF stack plus our
    dedup pipeline appended. Submissions are async; one wait drains the whole chunk (same
    concurrency shape as import_asset_tasks)."""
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


def warn_if_default_materials(mesh_path, label):
    """Canary for the dedup path: if a shared MIC was NOT in memory when the mesh factory resolved
    a slot's content path, the engine silently binds the default material (WorldGridMaterial) with
    no error. Sample-check a mesh per chunk so that failure mode is loud instead of a blank world."""
    mesh = unreal.load_object(None, mesh_path)
    if not mesh:
        return
    for sm in mesh.get_editor_property("static_materials"):
        mi = sm.get_editor_property("material_interface")
        path = mi.get_path_name() if mi else ""
        if not mi or "WorldGridMaterial" in path or "DefaultMaterial" in path:
            unreal.log_warning(f"[import_assets] {label}: {mesh_path} has an unresolved material "
                               "slot (shared MIC not loaded at import time?) -- dedup preload broken")
            return


def preload_shared_materials():
    """Load every harvested MIC and keep a python ref (see _shared_keepalive)."""
    _shared_keepalive.clear()
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    for a in ar.get_assets_by_path(f"{SHARED_ROOT}/Materials", recursive=True):
        obj = unreal.load_object(None, f"{a.package_name}.{a.asset_name}")
        if obj:
            _shared_keepalive.append(obj)
    unreal.log(f"[import_assets] preloaded {len(_shared_keepalive)} shared materials")
    return len(_shared_keepalive)


def chunk_missing_shared_assets(chunk):
    """Would a harvest chunk create anything, or does every asset it references already exist?
    Mirrors AcSharedMaterialsPipeline Harvest mode's per-asset disk checks: materials are named
    by the glTF material name and textures by the image uri stem (Interchange uses both verbatim
    -- verified against /Game/AcAssets/Shared on disk; keep in sync with the pipeline's
    SharedAssetExists). Returns the list of missing asset names (empty == chunk complete)."""
    g = json.load(open(chunk))
    shared_dir = os.path.join(unreal.Paths.project_content_dir(), "AcAssets", "Shared")
    missing = []
    for m in g.get("materials", []):
        name = m.get("name")
        if name and not os.path.exists(os.path.join(shared_dir, "Materials", f"{name}.uasset")):
            missing.append(name)
    for im in g.get("images", []):
        if "uri" in im:
            name = os.path.splitext(os.path.basename(im["uri"]))[0]
            if not os.path.exists(os.path.join(shared_dir, "Textures", f"{name}.uasset")):
                missing.append(name)
    return missing


def import_shared_materials(tools, src):
    """Harvest pass: import the generated shared_materials_*.gltf (see gen_shared_materials.py)
    with the pipeline in Harvest mode, creating each surface MIC / texture exactly once under
    /Game/AcAssets/Shared. Chunks import SEQUENTIALLY with a save between -- the pipeline's
    already-exists check reads from disk, which is also what dedups a texture shared by surfaces
    that landed in different chunks. Hash-gated like the other singleton passes."""
    chunks = sorted(glob.glob(os.path.join(src, "shared_materials_*.gltf")))
    if not chunks:
        unreal.log_warning(f"[import_assets] no shared_materials_*.gltf under {src}; "
                           "run: py ue/Tools/gen_shared_materials.py (falling back to stock materials)")
        return False
    # NOTE: code_salt can't see AcSharedMaterialsPipeline.cpp (C++), so a harvest-logic change
    # there needs deleting /Game/AcAssets/Shared to re-harvest. AC_IMPORT_FORCE deliberately does
    # NOT re-run the harvest (force_exempt below): the harvest is content-addressed, and re-running
    # it over a fully-populated Shared tree makes the Harvest pipeline's disk-check disable every
    # asset in every chunk, so Interchange logs "There was nothing to import" as an ERROR per chunk
    # and the pythonscript commandlet exits 1. Force means "reimport the models".
    fp = files_fingerprint(chunks, salt=code_salt(import_shared_materials, scripted_import,
                                                  make_shared_pipeline,
                                                  chunk_missing_shared_assets))
    harvested = (unreal.EditorAssetLibrary.does_directory_exist(f"{SHARED_ROOT}/Materials")
                 and unreal.EditorAssetLibrary.does_directory_exist(f"{SHARED_ROOT}/Textures"))
    if harvested and pass_should_skip("shared_materials", fp, [], force_exempt=True):
        unreal.log("[import_assets] shared materials: unchanged (skipped)")
        return True
    # Genuine re-harvest (changed chunks/salt, or a prior run died before pass_record) over a
    # populated Shared tree. Submitting a chunk whose assets ALL already exist would hit the
    # all-factories-disabled Interchange error above, so pre-check each chunk against disk and
    # skip the complete ones; a chunk with a mix of existing and new surfaces is still submitted
    # (the pipeline disables the existing ones and imports only the new). The check mirrors the
    # pipeline's FPackageName::DoesPackageExist by looking for the .uasset file itself -- the
    # asset registry may not be fully scanned in a commandlet, and a false "missing" here would
    # resurrect the all-disabled error.
    t0 = time.time()
    pipe = make_shared_pipeline(harvest=True)
    n_skip = 0
    for chunk in chunks:
        if not chunk_missing_shared_assets(chunk):
            n_skip += 1
            continue
        scripted_import([(chunk, SHARED_ROOT)], pipe)
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(save_map_packages=False,
                                                               save_content_packages=True)
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    n_mat = len(ar.get_assets_by_path(f"{SHARED_ROOT}/Materials", recursive=True))
    n_tex = len(ar.get_assets_by_path(f"{SHARED_ROOT}/Textures", recursive=True))
    pass_record("shared_materials", fp)
    unreal.log(f"[import_assets] shared materials: {len(chunks)} harvest files "
               f"({n_skip} already complete, skipped) -> "
               f"{n_mat} materials, {n_tex} textures in {time.time() - t0:.1f}s")
    return True


def _mapped_mesh_present(object_path):
    """True iff `object_path` resolves to an existing StaticMesh. does_asset_exist FIRST (an O(1)
    registry lookup that does NOT log on a miss); only then find_asset_data to confirm the CLASS --
    a mesh renamed out from under the map leaves a UObjectRedirector at the old path, which
    does_asset_exist alone would accept but a typed runtime load would not. Mirrors the resolve
    check in import_gfx.py so the skip predicate and the resolver agree on what 'the mesh exists'
    means. (find_asset_data on a missing path logs a LogEditorAssetSubsystem Error, hence the gate.)"""
    if not unreal.EditorAssetLibrary.does_asset_exist(object_path):
        return False
    data = unreal.EditorAssetLibrary.find_asset_data(object_path)
    return bool(data) and str(data.asset_class_path.asset_name) == "StaticMesh"


def run_pass(tools, files, map_name, label, shared_pipeline=None, report=None):
    """Import a set of glTF files and merge results into map_name (additive).

    Batched: import_asset_tasks is called with a whole chunk of tasks at once and the imported
    packages are saved once per chunk (not save=True per asset). Per-asset save serialized the
    import on disk I/O -- the editor sat at ~1 core (~7% CPU) waiting between every mesh. Batching
    keeps Interchange CPU-busy and cuts the per-asset overhead; the map is checkpointed per chunk so
    a kill mid-run keeps progress.

    Memory: with save=False the chunk's packages (meshes + high-res textures) stay resident, and the
    editor never unloads imported assets on its own, so the resident set grows across all 5,935. We bound
    it by periodically forcing a GC of the now-saved (clean, unreferenced -- we keep only path strings)
    packages. GC every batch is too costly: it scans the whole growing asset graph, so its cost climbs
    with project size and crippled the full run to ~12/min. So GC every AC_IMPORT_GC_EVERY chunks
    (default 8) -- amortized to a handful of GCs while still keeping the resident set bounded.

    Incremental: each glTF's content hash is recorded in <map>.hashes.json, but ONLY AFTER its mesh
    resolves (see below) -- never up front -- so a changed file that has not yet imported keeps its
    OLD hash and re-imports even across a crash. A re-run skips any file whose hash is unchanged AND
    whose mapped StaticMesh still exists (the mapped object itself, not merely its dest dir), so the
    common "re-run after re-export with the same DATs" case touches only what changed (set
    AC_IMPORT_FORCE=1 to re-import everything). Phase timings are logged per pass to show where wall
    time goes (import vs save vs resolve/flag vs gc), and -- when a detail report is
    passed -- recorded per chunk with a memory snapshot after each phase (plan 3.3)."""
    # A disabled report when the caller passed none, so the body never branches on it.
    report = report or import_detail.DetailReport(None, label, "")
    try:
        batch = int(env("AC_IMPORT_BATCH", "128"))
    except ValueError:
        batch = 128
    batch = max(1, batch)
    try:
        gc_every = max(1, int(env("AC_IMPORT_GC_EVERY", "8")))
    except ValueError:
        gc_every = 8
    force = env_flag("AC_IMPORT_FORCE", "0")
    map_path, mapping = load_map(map_name)
    hash_path, hashes = load_map(os.path.splitext(map_name)[0] + ".hashes.json")
    existing_mapping = mapping
    existing_hashes = hashes
    removed_path = None
    removed_keys = set()
    if SHARD_N > 1:
        # Sharded worker: skip-decisions read the canonical maps (loaded above), but all
        # writes go to this worker's own .shard<i> files -- concurrent workers must never
        # write one json. The orchestrator merges them back after every worker exits.
        map_base = os.path.splitext(map_path)[0]
        map_path = f"{map_base}.shard{SHARD_I}.json"
        # Sparse shard updates do not delete keys from the canonical base. Record explicit
        # tombstones so the orchestrator applies removals after unioning every worker.
        removed_path = f"{map_base}.removed.shard{SHARD_I}.json"
        hash_path = f"{os.path.splitext(hash_path)[0]}.shard{SHARD_I}.json"
        # Workers read the canonical snapshots above for incremental decisions, but
        # publish only their stride's disjoint updates. Full snapshots let merge order
        # overwrite another worker's newer value with an unchanged old one.
        mapping = {}
        hashes = {}

    # Incremental skip: drop files whose content hash matches a prior import that is still on disk.
    t_hash = time.time()
    fresh_hashes = {}
    todo = []
    skipped = 0
    empty = 0
    for gltf_path in files:
        name = os.path.splitext(os.path.basename(gltf_path))[0]
        key_hex = name.split("_", 1)[1] if "_" in name else name
        fp = gltf_fingerprint(gltf_path)
        fresh_hashes[key_hex] = fp
        if not gltf_has_importable_geometry(gltf_path):
            # A previous engine/importer may have produced a degenerate asset for this
            # now-confirmed-empty source. Keep the runtime map and content tree honest.
            if SHARD_N == 1:
                mapping.pop(key_hex, None)
            removed_keys.add(key_hex)
            dest = f"{CONTENT_ROOT}/{name}"
            if unreal.EditorAssetLibrary.does_directory_exist(dest):
                unreal.EditorAssetLibrary.delete_directory(dest)
            empty += 1
            continue
        # Skip only when the PRIOR IMPORT'S MAPPED MESH STILL EXISTS -- not merely its dest dir.
        # does_directory_exist(dest) passed for a dir that still held stale siblings while the mapped
        # StaticMesh had been deleted/renamed, leaving a live map entry pointing at a missing asset
        # (a dead path the runtime silently falls back on). Checking the mapped object itself heals
        # that: a missing (or redirector-only) mesh re-imports.
        unchanged = (not force and existing_hashes.get(key_hex) == fp
                     and key_hex in existing_mapping
                     and _mapped_mesh_present(existing_mapping[key_hex]))
        if unchanged:
            skipped += 1
        else:
            todo.append(gltf_path)
    hash_secs = time.time() - t_hash
    if skipped:
        unreal.log(f"[import_assets] {label}: {skipped}/{len(files)} unchanged (skipped); "
                   f"{len(todo)} to import (hash scan {hash_secs:.1f}s)")
    if empty:
        unreal.log(f"[import_assets] {label}: {empty}/{len(files)} contain no mesh primitives "
                   "(valid non-visual records; skipped)")
    if removed_path is not None:
        # Persist immediately after deleting content. setup and gfxobj passes share the
        # same canonical map, so union with this worker's earlier-pass tombstones.
        merge_write_tombstones(removed_path, removed_keys)
    # NOTE: fresh hashes are NOT merged into `hashes` here. A file's hash is persisted only AFTER its
    # mesh resolves (in the chunk loop below), so a changed file that has not yet imported keeps its
    # OLD hash in every per-chunk checkpoint. Otherwise a crash after chunk 1 would leave a later
    # chunk's changed file with its NEW hash persisted while its OLD mapping still existed -- and the
    # next run would false-skip a changed source. Ids outside this run stay untouched in the loaded
    # `hashes` (a subset run via AC_IMPORT_IDS/AC_IMPORT_LIMIT does not disturb them).
    ok = 0
    flagged = set()  # base materials already flagged for instanced use (shared across instances)
    t = {"import": 0.0, "save": 0.0, "resolve": 0.0, "gc": 0.0,
         "find": 0.0, "flag": 0.0}   # find/flag are the resolve sub-phases (see timings log)
    # Report-only: the per-chunk "prepare" phase (prepare_dest) is not in `t` (which
    # drives the existing log line), so accumulate it separately for the report's
    # family aggregate -- otherwise a consumer summing the pass totals loses it.
    prepare_secs = 0.0
    for chunk_i, start in enumerate(range(0, len(todo), batch)):
        chunk = todo[start:start + batch]
        # Open the chunk record BEFORE prepare_dest: it does the per-dest delete/
        # reference-gather (the delete tax import_assets_cold preclears away), so a
        # kill during it must still leave a chunk record, and memory_before must be
        # sampled ahead of that work. Timed as its own "prepare" phase.
        rec = report.begin_chunk(chunk_i + 1, extra={
            "family": label, "count": len(chunk),
            "source_bytes": sum(os.path.getsize(f) for f in chunk)})
        _p0 = time.time()
        prepared = [prepare_dest(f) for f in chunk]
        _pend = time.time()
        prepare_secs += _pend - _p0
        rec.record_phase("prepare", _p0, _pend)
        t0 = time.time()
        if shared_pipeline is not None:
            # Dedup path: scripted Interchange import with AcSharedMaterialsPipeline (Reference
            # mode) appended -- the mesh is created, its slots point at the harvested shared MICs,
            # and no per-asset materials or textures are written at all.
            scripted_import([(f, p[1]) for f, p in zip(chunk, prepared)], shared_pipeline)
        else:
            tasks = []
            for f, (name, dest, key_hex) in zip(chunk, prepared):
                task = unreal.AssetImportTask()
                task.set_editor_property("filename", f)
                task.set_editor_property("destination_path", dest)
                task.set_editor_property("automated", True)
                task.set_editor_property("save", False)  # deferred: saved per-batch below
                task.set_editor_property("replace_existing", True)
                tasks.append(task)
            tools.import_asset_tasks(tasks)
        _end = time.time()
        t["import"] += _end - t0
        rec.record_phase("import", t0, _end)
        # One bulk save of all packages the chunk dirtied -- not save_directory per asset, which rescans
        # the (growing) /Game/AcAssets tree once per mesh and dominated wall time (import itself is ~141/min).
        t0 = time.time()
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(save_map_packages=False, save_content_packages=True)
        _end = time.time()
        t["save"] += _end - t0
        rec.record_phase("save", t0, _end)
        t0 = time.time()
        checked_chunk = False
        for name, dest, key_hex in prepared:
            f0 = time.time()
            mesh_path = find_static_mesh(name, dest)
            t["find"] += time.time() - f0
            if mesh_path:
                mapping[key_hex] = mesh_path
                hashes[key_hex] = fresh_hashes[key_hex]  # persist the hash ONLY now that it resolved
                f0 = time.time()
                enable_instanced_usage(mesh_path, flagged)  # so HISM-rendered scenery isn't blank
                t["flag"] += time.time() - f0
                if shared_pipeline is not None and not checked_chunk:
                    warn_if_default_materials(mesh_path, label)  # dedup canary (one per chunk)
                    checked_chunk = True
                ok += 1
            else:
                unreal.log_warning(f"[import_assets] no StaticMesh found under {dest}")
        _end = time.time()
        t["resolve"] += _end - t0
        rec.record_phase("resolve", t0, _end)
        if SHARD_N > 1:
            merge_write_map(map_path, mapping)
            merge_write_map(hash_path, hashes)
        else:
            write_map(map_path, mapping)   # checkpoint after each chunk
            write_map(hash_path, hashes)   # ... and hashes, so a kill mid-run skips done work
        # Periodically free the now-saved packages so the resident set doesn't grow across the full run
        # (the editor doesn't unload imported assets on its own). Not every chunk -- GC cost grows with
        # project size and dominated wall time when run that often.
        if (chunk_i + 1) % gc_every == 0:
            t0 = time.time()
            unreal.SystemLibrary.collect_garbage()
            if shared_pipeline is not None:
                # Re-anchor the shared MICs in case GC dropped any (mesh factories ResolveObject
                # them -- an unloaded MIC would silently bind the default material). A no-op reload
                # when they are still alive.
                preload_shared_materials()
            t["gc"] += time.time() - t0
        unreal.log(f"[import_assets] {label}: {min(start + batch, len(todo))}/{len(todo)} imported ({ok} ok)")
    t0 = time.time()
    unreal.SystemLibrary.collect_garbage()
    t["gc"] += time.time() - t0
    if SHARD_N > 1:
        # setup and gfxobj passes share setup_meshes.json; retain the earlier pass in
        # this worker's sparse shard instead of truncating it.
        merge_write_map(map_path, mapping)
        merge_write_map(hash_path, hashes)
    else:
        write_map(map_path, mapping)    # persists stale-map removals for empty source records
        write_map(hash_path, hashes)    # final persist; checkpoints kept it current
    total = sum(t.values()) - t["find"] - t["flag"] + hash_secs   # find/flag are inside resolve
    unreal.log(f"[import_assets] {label}: imported {ok}/{len(todo)} ({skipped} skipped); "
               f"map has {len(mapping)} entries -> {map_path}")
    unreal.log(f"[import_assets] {label} timings (s): import={t['import']:.1f} save={t['save']:.1f} "
               f"resolve+flag={t['resolve']:.1f} (find={t['find']:.1f} flag={t['flag']:.1f}) "
               f"gc={t['gc']:.1f} hashscan={hash_secs:.1f} "
               f"sum={total:.1f} ({(ok / t['import'] * 60) if t['import'] else 0:.0f} imported/min in import phase)")
    # Per-family aggregate (the chunks carry the per-chunk detail): the pass totals,
    # plus the family-wide hash scan / find / flag / gc that live outside the chunk
    # phase timers, and the imported/skipped/empty counts.
    report.note(f"{label}_pass", {
        "chunk_count": len(range(0, len(todo), batch)),
        "imported": ok, "skipped": skipped, "empty": empty, "to_import": len(todo),
        "hash_scan_seconds": round(hash_secs, 3),
        "seconds": {**{k: round(v, 3) for k, v in t.items()},
                    "prepare": round(prepare_secs, 3)},
    })
    # Coverage accounting for the sharded launcher: imported+skipped+empty must equal the source
    # file count. A shortfall means a StaticMesh failed to import (logged, non-fatal above) and is a
    # silent partial -- the launcher fails that worker on it.
    report.record_coverage(label, len(files), ok, skipped, empty)
