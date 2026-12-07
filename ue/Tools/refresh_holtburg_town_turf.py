"""Editor-side fast refresh of the promoted Holtburg town turf maps.

Runs INSIDE the editor (shipped by tools/holtburg_turf_refresh.py over Python remote
execution, or pasted into the editor's Python console). It reimports the four turf
textures in place and rebuilds only the T_HoltburgTownTurfArray source list; the terrain
master already references the array by path, so it is neither rebuilt nor recompiled and
the 64 SM_HoltburgRoadStone* assets are not touched. Use import_holtburg_town_turf.py
when the array itself, its binding, or the terrain master must change.

Every entry point prints one `[turf-refresh] RESULT <json>` line so a remote caller can
read the outcome without parsing the whole editor log.
"""
import hashlib
import importlib
import json
import os
import shutil
import sys

import unreal

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

ASSET_ID = "holtburg-town-turf"
SLICE_ROLES = ("base_color", "normal", "surface", "macro_surface")
ARRAY_NAME = "T_HoltburgTownTurfArray"
RESULT_PREFIX = "[turf-refresh] RESULT "


def _emit(result):
    unreal.log(RESULT_PREFIX + json.dumps(result, sort_keys=True))
    print(RESULT_PREFIX + json.dumps(result, sort_keys=True))
    return result


def pie_running():
    """True while a PIE or Simulate world exists; saving promoted assets under PIE is refused."""
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() is not None


def query_pie():
    return _emit({"ok": True, "pie_running": pie_running()})


def request_stop_pie():
    """Ask the editor to end the play session. The world goes away on a later tick, so the
    caller polls query_pie() before refreshing."""
    if not pie_running():
        return _emit({"ok": True, "pie_running": False, "requested": False})
    unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).editor_request_end_play()
    return _emit({"ok": True, "pie_running": True, "requested": True})


def _load_library():
    """Import the importer helpers as a library with fresh code; the editor keeps modules alive.

    The facade drops its sibling modules from sys.modules and re-imports them from current
    source every time it loads, so load (or reload) the facade FIRST and then take the siblings
    it just registered; a sibling imported before the facade is a detached object that a later
    reload would refuse (ImportError on a cold editor)."""
    previous = os.environ.get("AC_IMPORT_ASSETS_LIBRARY")
    os.environ["AC_IMPORT_ASSETS_LIBRARY"] = "1"
    try:
        if "import_assets" in sys.modules:
            import_assets = importlib.reload(sys.modules["import_assets"])
        else:
            import import_assets
    finally:
        if previous is None:
            os.environ.pop("AC_IMPORT_ASSETS_LIBRARY", None)
        else:
            os.environ["AC_IMPORT_ASSETS_LIBRARY"] = previous
    return sys.modules["import_assets_materials"], sys.modules["import_assets_terrain"], import_assets


def _read_bundle(src):
    bundle_path = os.path.join(src, f"{ASSET_ID}.material.json")
    with open(bundle_path, "r", encoding="ascii") as handle:
        bundle = json.load(handle)
    if (bundle.get("schema") != "mattekar.authored-terrain-material.v1"
            or bundle.get("asset_id") != ASSET_ID):
        raise RuntimeError("Holtburg town turf material bundle identity is invalid")
    by_role = {entry.get("role"): entry for entry in bundle.get("maps") or [] if isinstance(entry, dict)}
    if set(by_role) != set(SLICE_ROLES):
        raise RuntimeError(f"Holtburg town turf maps must be exactly {sorted(SLICE_ROLES)}")
    return bundle, by_role


def _package_file(obj):
    """On-disk .uasset for a '/Game/Pkg/Name.Name' object path."""
    package = obj.split(".", 1)[0]
    if not package.startswith("/Game/"):
        raise RuntimeError(f"unexpected package path {obj}")
    return os.path.abspath(os.path.join(unreal.Paths.project_content_dir(),
                                        *package[len("/Game/"):].split("/"))) + ".uasset"


def _save_set_or_restore(objs, then=None):
    """Save the assets as one set: back up every package file first and, if any save (or the
    trailing `then` step, the manifest write) fails, put the previous files back so the disk
    never holds a mixed-revision set. The in-memory assets keep the new content in that case;
    the error says to reload or rerun."""
    backups = []
    for obj in objs:
        path = _package_file(obj)
        if not os.path.isfile(path):
            raise RuntimeError(f"Holtburg town turf package is missing on disk: {path}")
        backup = f"{path}.{os.getpid()}.bak"
        shutil.copyfile(path, backup)
        backups.append((path, backup))
    try:
        for obj in objs:
            if not unreal.EditorAssetLibrary.save_asset(obj, only_if_is_dirty=False):
                raise RuntimeError(f"Holtburg town turf failed to save {obj}")
        if then is not None:
            then()
    except BaseException:
        for path, backup in backups:
            os.replace(backup, path)
        unreal.log_warning("[turf-refresh] save failed; the previous package files were restored. "
                           "Reload the four textures and the array from disk (or rerun) before "
                           "trusting the editor state")
        raise
    for _path, backup in backups:
        os.remove(backup)


def refresh(src=None):
    """Reimport the four promoted turf maps in place and rebuild the array's source list."""
    if pie_running():
        raise RuntimeError("Stop PIE before refreshing the Holtburg town turf maps")
    src = src or os.environ.get("AC_IMPORT_SRC") or os.path.join(
        TOOLS_DIR, "..", "SourceArt", "Mattekar", "Rendition", "Holtburg", "HoltburgTownTurf")
    src = os.path.abspath(src)
    materials, terrain, import_assets = _load_library()
    bundle, by_role = _read_bundle(src)

    tools = unreal.AssetToolsHelpers.get_asset_tools()
    output_dir = f"{materials.RUNTIME_CONTENT_ROOT}/HoltburgTownTurf"
    array_obj = f"{output_dir}/{ARRAY_NAME}.{ARRAY_NAME}"
    if not unreal.EditorAssetLibrary.does_asset_exist(array_obj):
        raise RuntimeError(
            f"{array_obj} does not exist; run import_holtburg_town_turf.py once to bind the set")
    # A refresh only replaces an existing set: every slice package must already be there, so
    # the rollback below never has to reason about packages this run created.
    for role in SLICE_ROLES:
        name = os.path.splitext(os.path.basename(str(by_role[role].get("relative_path") or "")))[0]
        slice_obj = f"{output_dir}/{name}.{name}"
        if not unreal.EditorAssetLibrary.does_asset_exist(slice_obj):
            raise RuntimeError(
                f"{slice_obj} does not exist; run import_holtburg_town_turf.py once to bind the set")

    imported = []
    for role in SLICE_ROLES:
        record = by_role[role]
        filename = os.path.basename(str(record.get("relative_path") or ""))
        source_path = os.path.join(src, filename)
        if not filename or not os.path.isfile(source_path):
            raise RuntimeError(f"Holtburg town turf {role} map is missing: {source_path}")
        actual = hashlib.sha256(open(source_path, "rb").read()).hexdigest()
        if actual != record.get("sha256"):
            raise RuntimeError(f"Holtburg town turf {role} hash mismatch: {actual} != {record.get('sha256')}")
        # Deferred save and strict: a reimport whose task fails would otherwise hand back the
        # previous asset as if the new pixels had landed, and a texture saved before the array
        # rebuild could leave the package set at mixed revisions on a later failure. Nothing is
        # written to disk until every step below has succeeded in memory.
        obj = materials.import_texture(tools, source_path, output_dir, srgb=False,
                                       compression=unreal.TextureCompressionSettings.TC_DEFAULT,
                                       save=False, strict=True)
        if not obj:
            raise RuntimeError(f"Holtburg town turf failed to reimport {role}: {source_path}")
        imported.append(obj)

    # Validate the manifest binding before any save so a stale binding aborts with nothing written.
    splat_json = import_assets.authored_manifest_path("terrain_splat.json")
    with open(splat_json, "r", encoding="ascii") as handle:
        manifest = json.load(handle)
    binding = manifest.get("holtburg_turf")
    if not isinstance(binding, dict) or binding.get("maps", {}).get("array") != array_obj:
        raise RuntimeError("terrain_splat.json does not bind the Holtburg turf array; run the full importer")

    # build_texture_array re-assigns the slices (clearing the list first, so the assignment is a
    # change), which re-derives the array's source pixels (the engine's SourceTextures
    # PostEditChange); with save=False nothing is written yet. The batch below saves the array
    # together with the textures once everything succeeded in memory.
    rebuilt = terrain.build_texture_array(tools, imported, output_dir, ARRAY_NAME, save=False)
    if rebuilt != array_obj:
        raise RuntimeError(f"Holtburg town turf array rebuild returned {rebuilt!r}")
    # Keep the authored manifest's revision honest without rewriting its material binding; the
    # write is part of the package-save transaction so a failed manifest write restores the
    # previous package files too.
    binding["authored_revision"] = bundle.get("authored_revision")
    _save_set_or_restore(imported + [array_obj],
                         then=lambda: import_assets.write_json_atomic(splat_json, manifest, indent=1))
    return _emit({"ok": True, "array": array_obj, "textures": imported,
                  "authored_revision": bundle.get("authored_revision")})


if __name__ == "__main__":
    refresh()
