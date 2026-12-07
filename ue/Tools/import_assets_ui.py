"""Texture art imports and runtime sidecars for Mattekar UI."""

import json
import os
import sys

import unreal

from import_assets_inputs import code_salt, files_fingerprint
from import_assets_manifests import manifest_path, pass_record, pass_should_skip
from import_assets_materials import CONTENT_ROOT, import_texture
from manifest_io import write_json_atomic

def import_spell_icons(tools, src):
    """Import the real 0x06 textures enumerated by datpipe's retail SpellTable pass.
    Writes spell_icon_assets.json as the stable DID -> Texture2D soft-object seam used
    by the native action bar. Missing/mismatched images fail the pass; no placeholder
    texture is manufactured."""
    tools_dir = os.path.dirname(os.path.abspath(__file__))
    if tools_dir not in sys.path:
        sys.path.append(tools_dir)
    from spell_icon_manifest import load_spell_icon_manifest

    source_manifest = os.path.join(src, "spell_icons.json")
    if not os.path.exists(source_manifest):
        raise RuntimeError(f"required spell_icons.json is missing under {src}")
    entries = load_spell_icon_manifest(source_manifest)
    out_dir = f"{CONTENT_ROOT}/UI/SpellIcons"
    assets = {did: f"{out_dir}/{did[2:]}.{did[2:]}" for did, _ in entries}
    output_manifest = manifest_path("spell_icon_assets.json")
    inputs = [source_manifest] + [image for _, image in entries]
    fp = files_fingerprint(inputs, salt=code_salt(import_spell_icons, import_texture))
    if pass_should_skip("spell_icons", fp, list(assets.values()) + [output_manifest]):
        # The images/assets are content-hash gated, but the runtime JSON is tiny and may
        # have been truncated or hand-edited since the last pass. Rewrite its exact
        # deterministic contents on every skip rather than trusting mere existence.
        write_json_atomic(output_manifest, {
            "schema": "mattekar.ue.spell-icon-assets.v1",
            "source": "client_portal.dat SpellTable 0x0E00000E",
            "icons": assets,
        }, indent=1)
        unreal.log(f"[import_assets] spell icons: {len(entries)} unchanged (skipped)")
        return

    imported = {}
    for did, image in entries:
        obj = import_texture(
            tools, image, out_dir, srgb=True,
            compression=unreal.TextureCompressionSettings.TC_DEFAULT,
            no_mip=True,
        )
        if not obj:
            raise RuntimeError(f"spell icon {did} failed to import from {image}")
        texture = unreal.load_asset(obj)
        texture.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
        unreal.EditorAssetLibrary.save_asset(obj)
        imported[did] = obj
    if len(imported) != len(entries):
        raise RuntimeError(f"spell icon import incomplete: {len(imported)}/{len(entries)}")

    manifest = {
        "schema": "mattekar.ue.spell-icon-assets.v1",
        "source": "client_portal.dat SpellTable 0x0E00000E",
        "icons": imported,
    }
    os.makedirs(os.path.dirname(output_manifest), exist_ok=True)
    write_json_atomic(output_manifest, manifest, indent=1)
    pass_record("spell_icons", fp)
    unreal.log(f"[import_assets] spell icons: {len(imported)} real DAT textures -> "
               f"{output_manifest}")


def import_preworld_art(tools, src):
    """Import the retail character-creation presentation set (ADR 0020).

    Writes preworld_art.json as the single runtime seam the pre-world screen reads:
    the client's page taxonomy, the Dereth start-town map with marker geometry in
    map-image pixels, per-heritage/per-profession illustrations, and the
    client-authored lore prose -- with every texture DID rewritten to its imported
    Texture2D object path. The hidden client stays authoritative for which options
    exist; this is presentation the UE side joins onto that catalog by heritage key,
    template index, and start-area name.
    """
    tools_dir = os.path.dirname(os.path.abspath(__file__))
    if tools_dir not in sys.path:
        sys.path.append(tools_dir)
    from preworld_art_manifest import load_preworld_art_manifest, build_runtime_manifest

    source_manifest = os.path.join(src, "preworld_art.json")
    if not os.path.exists(source_manifest):
        raise RuntimeError(f"required preworld_art.json is missing under {src}")
    model, textures = load_preworld_art_manifest(source_manifest)
    out_dir = f"{CONTENT_ROOT}/UI/PreWorld"
    assets = {did: f"{out_dir}/{did[2:]}.{did[2:]}" for did, _ in textures}
    output_manifest = manifest_path("preworld_art.json")
    inputs = [source_manifest] + [image for _, image in textures]
    fp = files_fingerprint(inputs, salt=code_salt(import_preworld_art, import_texture))

    def write_runtime_manifest():
        """Rewrite every texture DID in the validated model as an asset path (shared with the
        cookless producer via preworld_art_manifest.build_runtime_manifest so they cannot drift)."""
        runtime = build_runtime_manifest(model, textures, asset_paths=assets)
        os.makedirs(os.path.dirname(output_manifest), exist_ok=True)
        write_json_atomic(output_manifest, runtime, indent=1, encoding="utf-8")
        return runtime

    if pass_should_skip("preworld_art", fp, list(assets.values()) + [output_manifest]):
        # Images/assets are content-hash gated, but the runtime JSON is small enough to
        # have been hand-edited; rewrite its exact contents rather than trusting existence.
        write_runtime_manifest()
        unreal.log(f"[import_assets] pre-world art: {len(textures)} unchanged (skipped)")
        return

    imported = {}
    for did, image in textures:
        obj = import_texture(
            tools, image, out_dir, srgb=True,
            compression=unreal.TextureCompressionSettings.TC_DEFAULT,
            no_mip=True,
        )
        if not obj:
            raise RuntimeError(f"pre-world art {did} failed to import from {image}")
        texture = unreal.load_asset(obj)
        texture.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
        unreal.EditorAssetLibrary.save_asset(obj)
        imported[did] = obj
    if len(imported) != len(textures):
        raise RuntimeError(
            f"pre-world art import incomplete: {len(imported)}/{len(textures)}")
    # import_texture may sanitise a name; keep the manifest on the real object paths.
    assets = imported

    runtime = write_runtime_manifest()
    pass_record("preworld_art", fp)
    unreal.log(
        f"[import_assets] pre-world art: {len(imported)} textures, "
        f"{len(runtime['heritages'])} heritages, {len(runtime['professions'])} professions, "
        f"{len(runtime['map']['towns'])} towns -> {output_manifest}")


def import_item_icons(tools, src):
    """Incrementally import deterministic item base/underlay/overlay textures."""
    tools_dir = os.path.dirname(os.path.abspath(__file__))
    if tools_dir not in sys.path:
        sys.path.append(tools_dir)
    from item_icon_manifest import load_item_icon_manifest

    source_manifest = os.path.join(src, "item_icons.json")
    if not os.path.exists(source_manifest):
        raise RuntimeError(f"required item_icons.json is missing under {src}")
    fixture_path = os.path.abspath(os.path.join(
        tools_dir, "..", "..", "tools", "product_data", "item-icon-required-dids.json"))
    with open(fixture_path, encoding="ascii") as handle:
        fixture = json.load(handle)
    required = sorted({did for case in fixture.get("cases", [])
                       for did in (case.get("underlay"), case.get("base"), case.get("overlay"))
                       if did})
    entries, failures = load_item_icon_manifest(source_manifest, required)
    out_dir = f"{CONTENT_ROOT}/UI/ItemIcons"
    assets = {did: f"{out_dir}/{did[2:]}.{did[2:]}" for did, _ in entries}
    output_manifest = manifest_path("item_icon_assets.json")
    inputs = [source_manifest] + [image for _, image in entries]
    fp = files_fingerprint(inputs, salt=code_salt(import_item_icons, import_texture))
    manifest = {
        "schema": "mattekar.ue.item-icon-assets.v1",
        "source": "retail portal/highres 0x06 texture namespace",
        "decode_failures": list(failures),
        "icons": assets,
    }
    if pass_should_skip("item_icons", fp, list(assets.values()) + [output_manifest]):
        write_json_atomic(output_manifest, manifest, indent=1)
        unreal.log(f"[import_assets] item icons: {len(entries)} unchanged (skipped)")
        return

    # Deferred, bounded-batch save. The old path saved every one of the ~22,978 icons up to
    # three times (import_texture's task save + its save_asset, then a save_asset here). Import
    # each with save=False, set the UI lod_group, and bulk-save every ICON_SAVE_BATCH via
    # save_dirty_packages -- mirroring run_pass's per-chunk save. The save is bounded (not one
    # save at pass end) so the resident set stays capped; GC runs every ICON_GC_EVERY_BATCHES
    # saved batches to free the saved packages. GC every batch is avoided deliberately -- its
    # cost grows with the loaded-object graph (see run_pass's gc_every, same file).
    #
    # The manifest is written ONCE, after the whole set imports (as before this change). The
    # canonical item_icon_assets.json is read by the cook and runtime at any size, so a mid-loop
    # checkpoint of the canonical file would expose a partial (e.g. 512-icon) manifest as
    # complete. The per-batch saved packages are the durable state; a kill mid-pass publishes no
    # new manifest and writes no pass_record (any previously-published complete manifest stays on
    # disk). On a changed fingerprint the next run reimports the whole set (replace_existing
    # overwrites the partial packages) -- correct, if not resumable.
    ICON_SAVE_BATCH = 512
    ICON_GC_EVERY_BATCHES = 4

    def _flush_icons():
        # Fail closed: if the bulk save does not report explicit success, raise before GC (which
        # could collect the unsaved packages) and before any manifest/pass_record write, so a
        # failed save can never be recorded as a complete pass. `is not True` treats an unexpected
        # non-bool (e.g. None) as failure rather than silently accepting it.
        if unreal.EditorLoadingAndSavingUtils.save_dirty_packages(
                save_map_packages=False, save_content_packages=True) is not True:
            raise RuntimeError("item icons: save_dirty_packages did not report success; aborting "
                               "before the manifest is written so the pass is not recorded done")

    imported = {}
    pending = 0
    saved_since_gc = 0
    for did, image in entries:
        obj = import_texture(
            tools, image, out_dir, srgb=True,
            compression=unreal.TextureCompressionSettings.TC_DEFAULT,
            nearest=True,
            no_mip=True,
            save=False,  # deferred: bulk-saved per batch below
        )
        if not obj:
            raise RuntimeError(f"item icon {did} failed to import from {image}")
        texture = unreal.load_asset(obj)
        texture.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
        imported[did] = obj
        pending += 1
        if pending >= ICON_SAVE_BATCH:
            _flush_icons()                              # persist this batch (with lod_group set)
            saved_since_gc += 1
            if saved_since_gc >= ICON_GC_EVERY_BATCHES:
                unreal.SystemLibrary.collect_garbage()  # free the now-saved packages
                saved_since_gc = 0
            pending = 0
    if pending:
        _flush_icons()
        saved_since_gc += 1
    if saved_since_gc:
        unreal.SystemLibrary.collect_garbage()          # free any batches saved since the last GC
    if len(imported) != len(entries):
        raise RuntimeError(f"item icon import incomplete: {len(imported)}/{len(entries)}")
    manifest["icons"] = imported
    os.makedirs(os.path.dirname(output_manifest), exist_ok=True)
    write_json_atomic(output_manifest, manifest, indent=1)
    pass_record("item_icons", fp)
    unreal.log(f"[import_assets] item icons: {len(imported)} textures -> {output_manifest}")


def import_cursors(tools, src):
    """Import ADR 0023's deterministic cursor variants and write the runtime seam."""
    source_manifest = os.path.join(src, "cursor_catalog.json")
    if not os.path.exists(source_manifest):
        raise RuntimeError(f"required cursor_catalog.json is missing under {src}")
    with open(source_manifest, encoding="ascii") as handle:
        source = json.load(handle)
    if source.get("schema") != "mattekar.datpipe.cursor-catalog.v1":
        raise RuntimeError("cursor catalog has an unsupported schema")
    variants = source.get("variants", [])
    mappings = {entry["key"]: entry for entry in source.get("mappings", [])}
    if len(variants) != 272 or len(mappings) != 17:
        raise RuntimeError(
            f"cursor catalog is incomplete: {len(mappings)} mappings, {len(variants)} variants")
    inputs = [source_manifest] + [os.path.join(src, entry["path"]) for entry in variants]
    output_manifest = manifest_path("cursor_assets.json")
    expected_assets = []
    for entry in variants:
        asset_name = entry["mapping"]
        expected_assets.append(
            f"{CONTENT_ROOT}/UI/Cursors/Dpi{entry['platform_dpi']}/"
            f"Scale{entry['accessibility_scale_percent']}/{asset_name}.{asset_name}")
    fp = files_fingerprint(inputs, salt=code_salt(import_cursors, import_texture))

    def runtime_manifest(asset_paths):
        runtime_variants = []
        for entry, asset_path in zip(variants, asset_paths):
            mapping = mappings[entry["mapping"]]
            runtime_variants.append({
                "mapping": entry["mapping"],
                "source_did": mapping.get("source_did"),
                "role": mapping["role"],
                "mode": mapping.get("mode"),
                "classification": mapping["classification"],
                "platform_dpi": entry["platform_dpi"],
                "accessibility_scale_percent": entry["accessibility_scale_percent"],
                "texture": asset_path,
                "width": entry["width"],
                "height": entry["height"],
                "hotspot": entry["hotspot"],
                "sha256": entry["sha256"],
            })
        return {
            "schema": "mattekar.ue.cursor-assets.v1",
            "fallback_mapping": source["fallback_mapping"],
            "variant_count": len(runtime_variants),
            "variants": runtime_variants,
        }

    if pass_should_skip("cursors", fp, expected_assets + [output_manifest]):
        write_json_atomic(output_manifest, runtime_manifest(expected_assets), indent=1)
        unreal.log(f"[import_assets] cursors: {len(variants)} unchanged (skipped)")
        return

    imported = []
    for entry in variants:
        image = os.path.join(src, entry["path"])
        dest = (f"{CONTENT_ROOT}/UI/Cursors/Dpi{entry['platform_dpi']}/"
                f"Scale{entry['accessibility_scale_percent']}")
        obj = import_texture(
            tools, image, dest, srgb=True,
            compression=unreal.TextureCompressionSettings.TC_EDITOR_ICON,
            nearest=True, no_mip=True)
        if not obj:
            raise RuntimeError(f"cursor variant failed to import from {image}")
        texture = unreal.load_asset(obj)
        texture.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
        texture.set_editor_property("never_stream", True)
        unreal.EditorAssetLibrary.save_asset(obj)
        imported.append(obj)
    if len(imported) != len(variants):
        raise RuntimeError(f"cursor import incomplete: {len(imported)}/{len(variants)}")
    write_json_atomic(output_manifest, runtime_manifest(imported), indent=1)
    pass_record("cursors", fp)
    unreal.log(f"[import_assets] cursors: {len(imported)} variants -> {output_manifest}")
