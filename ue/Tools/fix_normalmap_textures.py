# fix_normalmap_textures.py -- undo Interchange's normal-map misclassification on
# already-imported AC textures.
#
# AC has no normal maps: every 0x06 texture datpipe exports is diffuse color art.
# But the stock Interchange texture pipeline ships with bDetectNormalMapTexture on,
# and its pixel heuristic reads lavender-blue diffuse art (lifestone/portal crystal
# glows) as tangent-space normal maps, stamping TC_Normalmap + WorldNormalMap +
# sRGB off. TC_Normalmap is BC5, which stores ONLY the R and G channels -- the blue
# channel samples as 0 and a blue crystal renders green. The import scripts now
# disable the heuristic at import time (scripted_import in import_assets.py /
# import_gfx.py); this script retrofits textures imported
# before that fix without a full re-import.
#
# Idempotent: only touches Texture2Ds under /Game/AcAssets that are still
# TC_Normalmap (or still in the WorldNormalMap LOD group).
#
# Run standalone:
#   UnrealEditor-Cmd.exe <proj> -run=pythonscript -script=ue/Tools/fix_normalmap_textures.py
# or from another import script: fix_normalmap_textures.fix_all()

import unreal

ROOTS = ["/Game/AcAssets"]
GC_EVERY = 500  # periodic GC: tens of thousands of loaded textures otherwise balloon the editor


def fix_all(roots=None):
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    fixed = loaded = 0
    for root in roots or ROOTS:
        for a in ar.get_assets_by_path(root, recursive=True):
            if str(a.asset_class_path.asset_name) != "Texture2D":
                continue
            path = f"{a.package_name}.{a.asset_name}"
            tex = unreal.load_object(None, path)
            if not tex:
                continue
            loaded += 1
            if loaded % GC_EVERY == 0:
                # dirty textures were already saved below, so nothing is lost to the GC
                unreal.SystemLibrary.collect_garbage()
            is_nm = (tex.get_editor_property("compression_settings")
                     == unreal.TextureCompressionSettings.TC_NORMALMAP)
            is_nm_group = (tex.get_editor_property("lod_group")
                           == unreal.TextureGroup.TEXTUREGROUP_WORLD_NORMAL_MAP)
            if not (is_nm or is_nm_group):
                continue
            tex.set_editor_property("compression_settings",
                                    unreal.TextureCompressionSettings.TC_DEFAULT)
            tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_WORLD)
            tex.set_editor_property("srgb", True)
            unreal.EditorAssetLibrary.save_asset(path, only_if_is_dirty=True)
            fixed += 1
    unreal.log(f"[fix_normalmap_textures] reset {fixed} misclassified texture(s) to TC_Default")
    return fixed


if __name__ == "__main__":
    fix_all()
