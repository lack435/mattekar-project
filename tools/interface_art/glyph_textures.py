"""Project-authored white UI glyphs: payload integrity against provenance.json and their editor import.

Shared by the menu-bar glyphs (menu_bar_icons), the portal restriction glyphs (portal_glyphs) and the
Map's vellum layers and ornaments (map_vellum, map_ornaments). The kit tints each one by a theme colour, so every one is white on
transparent. A texture whose manifest entry says "address": "wrap" tiles (the vellum's fibre); the rest clamp.
"""
import hashlib
import json
from pathlib import Path


def validate_source(source: Path, asset_id: str, label: str):
    manifest = json.loads((source / 'provenance.json').read_bytes())
    if (manifest['asset_id'] != asset_id
            or manifest['provenance'] != 'ProjectAuthored'
            or manifest['spdx_license'] != 'MIT' or not manifest['authors']):
        raise ValueError(f'Invalid {label} provenance')
    for glyph in manifest['textures']:
        path = source / glyph['file']
        if hashlib.sha256(path.read_bytes()).hexdigest() != glyph['sha256']:
            raise ValueError(f'{label} payload hash mismatch: ' + path.name)
    return manifest


def import_textures(manifest, source: Path, asset_root: str, texture_name, label: str):
    """Import every glyph into asset_root with the drag marks' UI settings. Editor Python only."""
    import unreal  # noqa: PLC0415 -- only inside the editor

    def texture_path(name):
        return f'{asset_root}/{texture_name(name)}.{texture_name(name)}'

    tasks = []
    for glyph in manifest['textures']:
        task = unreal.AssetImportTask()
        task.filename = str(source / glyph['file'])
        task.destination_path = asset_root
        task.destination_name = texture_name(glyph['name'])
        task.replace_existing = True
        task.automated = True
        task.save = False
        tasks.append(task)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    saved = []
    for glyph in manifest['textures']:
        texture = unreal.load_asset(texture_path(glyph['name']))
        if texture is None:
            raise RuntimeError(f'{label} did not import: ' + glyph['name'])
        texture.set_editor_property('lod_group', unreal.TextureGroup.TEXTUREGROUP_UI)
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_EDITOR_ICON)
        texture.set_editor_property('srgb', True)
        texture.set_editor_property('filter', unreal.TextureFilter.TF_TRILINEAR)
        address = unreal.TextureAddress.TA_WRAP if glyph.get('address') == 'wrap' else unreal.TextureAddress.TA_CLAMP
        texture.set_editor_property('address_x', address)
        texture.set_editor_property('address_y', address)
        # A piece drawn as a box can shrink a lot along one axis (a short button's middle); its smaller mips would
        # blend its edge into its face, so a manifest entry may ask for none.
        mips = unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE if glyph.get('mips', True) \
            else unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS
        texture.set_editor_property('mip_gen_settings', mips)
        texture.set_editor_property('never_stream', True)
        unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False)
        saved.append(texture_path(glyph['name']))
    return saved


def scrub_textures(manifest, asset_root: str, texture_name, label: str):
    """Strip the dev box's paths from the imported glyphs (docs/asset-pipeline.md). Editor Python only."""
    import unreal  # noqa: PLC0415 -- only inside the editor

    packages = [f"{asset_root}/{texture_name(glyph['name'])}" for glyph in manifest['textures']]
    failed, report = unreal.AcImportPathScrub.scrub_import_paths(packages, False)
    if failed:
        raise RuntimeError(f'{label} import paths not scrubbed: ' + '; '.join(report))
    return list(report)
