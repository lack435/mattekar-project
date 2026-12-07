"""Build and stage the Classic and Remastered portal-space assets."""

import os
import sys

import unreal

from import_assets_inputs import code_salt, files_fingerprint
from import_assets_manifests import manifest_path, pass_record, pass_should_skip
from import_assets_materials import RUNTIME_CONTENT_ROOT, _expr
from import_assets_portal import (
    PORTAL_PROTOTYPE_LAYERS,
    PORTAL_PROTOTYPE_MESH,
    PORTAL_PROTOTYPE_ROOT,
    _build_portal_flow_instance,
    _configure_portal_tunnel_mesh,
    _portal_radial_warp_graph,
    _validate_portal_prototype_source,
    build_body_dissolve_material,
    build_portal_backdrop_material,
    build_portal_composite_material,
    build_portal_dissolve_material,
    build_portal_flow_material,
    build_portal_nebula_cloud_material,
    build_portal_warp_material,
    portal_remastered_asset_row,
)
from manifest_io import write_json_atomic

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PORTAL_PROTOTYPE_SOURCE = os.path.join(
    REPO_ROOT, "ue", "SourceArt", "Mattekar", "Rendition", "Effects", "R2", "PortalSpace")


def import_remastered_portal_space(tools, source_dir=PORTAL_PROTOTYPE_SOURCE):
    glb_path = os.path.join(source_dir, "remastered-portal-space.glb")
    provenance_path = os.path.join(
        source_dir, "remastered-portal-space.provenance.json")
    identity_path = os.path.join(source_dir, "remastered-portal-space.mesh.json")
    if (not os.path.isfile(glb_path) or not os.path.isfile(provenance_path)
            or not os.path.isfile(identity_path)):
        raise RuntimeError(f"Remastered portal-space source is missing under {source_dir}")
    _validate_portal_prototype_source(glb_path, provenance_path)

    master_path = f"{PORTAL_PROTOTYPE_ROOT}/M_AcPortalRemasteredFlow.M_AcPortalRemasteredFlow"
    instance_paths = [
        f"{PORTAL_PROTOTYPE_ROOT}/MI_AcPortal{row[0]}.MI_AcPortal{row[0]}"
        for row in PORTAL_PROTOTYPE_LAYERS]
    cloud_path = f"{PORTAL_PROTOTYPE_ROOT}/M_AcPortalNebulaCloud.M_AcPortalNebulaCloud"
    outputs = [PORTAL_PROTOTYPE_MESH, master_path, cloud_path] + instance_paths
    fingerprint = files_fingerprint(
        [glb_path, provenance_path, identity_path],
        salt=code_salt(import_remastered_portal_space, _configure_portal_tunnel_mesh,
                         build_portal_flow_material,
                         _build_portal_flow_instance,
                         build_portal_nebula_cloud_material) + repr(PORTAL_PROTOTYPE_LAYERS))
    if pass_should_skip("remastered_portal_space", fingerprint, outputs):
        unreal.log("[import_assets] Remastered portal-space prototype unchanged (skipped)")
        return PORTAL_PROTOTYPE_MESH

    if unreal.EditorAssetLibrary.does_directory_exist(PORTAL_PROTOTYPE_ROOT):
        unreal.EditorAssetLibrary.delete_directory(PORTAL_PROTOTYPE_ROOT)
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", glb_path)
    task.set_editor_property("destination_path", PORTAL_PROTOTYPE_ROOT)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", False)
    task.set_editor_property("replace_existing", True)
    tools.import_asset_tasks([task])
    imported_paths = [str(path) for path in task.get_editor_property("imported_object_paths")]
    imported = [unreal.load_asset(path) for path in imported_paths]
    meshes = [asset for asset in imported if isinstance(asset, unreal.StaticMesh)]
    if len(meshes) != 1:
        raise RuntimeError(
            f"Remastered portal-space import produced {len(meshes)} StaticMeshes: {imported_paths}")
    mesh = meshes[0]
    if mesh.get_path_name() != PORTAL_PROTOTYPE_MESH:
        imported_mesh_path = mesh.get_path_name()
        if not unreal.EditorAssetLibrary.rename_asset(
                imported_mesh_path, PORTAL_PROTOTYPE_MESH):
            raise RuntimeError(
                f"cannot normalize Remastered portal-space mesh name: {imported_mesh_path}")
        mesh = unreal.load_asset(PORTAL_PROTOTYPE_MESH)
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError("renamed Remastered portal-space mesh is unavailable")
    if len(mesh.get_editor_property("static_materials")) != len(PORTAL_PROTOTYPE_LAYERS):
        raise RuntimeError("Remastered portal-space material-slot count changed")

    _configure_portal_tunnel_mesh(mesh)
    parent = unreal.load_asset(build_portal_flow_material(tools))
    build_portal_nebula_cloud_material(tools)
    instances = [_build_portal_flow_instance(tools, parent, row)
                 for row in PORTAL_PROTOTYPE_LAYERS]
    for index, instance in enumerate(instances):
        mesh.set_material(index, instance)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError("failed to save Remastered portal-space StaticMesh")
    # The glTF's temporary PBR materials are not part of the authored runtime contract.
    # Once the four stable slots are rebound, discard them before the enclosing build saves dirties.
    for path, asset in zip(imported_paths, imported):
        if asset is not None and not isinstance(asset, unreal.StaticMesh):
            unreal.EditorAssetLibrary.delete_asset(path)
    pass_record("remastered_portal_space", fingerprint)
    unreal.log("[import_assets] Remastered portal-space prototype imported with four flow layers")
    return PORTAL_PROTOTYPE_MESH


def import_portalspace(tools):
    """ADR 0012 P2: build only Mattekar's portal compositor/material masters.

    Retail portal geometry and pixels are ordinary DAT records: Setup 0x02000306 plus
    its native surface/texture closure (ultimately images 0x06004D8C and 0x06003F2A).
    The cookless Local exporter carries that closure in runtime-bound-mesh-corpus.accontent; no DAT-derived UAsset or
    captured RE artifact belongs in authored Base content.
    """
    ps_json = manifest_path("portalspace_assets.json")
    sys.path.append(os.path.dirname(os.path.abspath(__file__)))
    import surface_weather_graph as swg
    fp = files_fingerprint([], salt="portal-dat-02000306-native-surfaces:" +
                             code_salt(import_portalspace,
                                       build_portal_backdrop_material, build_portal_composite_material,
                                     build_portal_warp_material, build_portal_dissolve_material,
                                     build_body_dissolve_material,
                                     swg.compose_wet_only, swg.build_sky_open,
                                     _portal_radial_warp_graph, _expr))
    if pass_should_skip("portalspace", fp,
                           [f"{RUNTIME_CONTENT_ROOT}/M_AcPortalBackdrop.M_AcPortalBackdrop",
                          f"{RUNTIME_CONTENT_ROOT}/M_AcPortalComposite.M_AcPortalComposite",
                          f"{RUNTIME_CONTENT_ROOT}/M_AcPortalWarp.M_AcPortalWarp",
                          f"{RUNTIME_CONTENT_ROOT}/M_AcPortalDissolve.M_AcPortalDissolve",
                          f"{RUNTIME_CONTENT_ROOT}/M_AcBodyDissolve.M_AcBodyDissolve",
                          ps_json]):
        unreal.log("[import_assets] portalspace: unchanged (skipped)")
        return

    default_tex = unreal.load_asset("/Engine/EngineResources/DefaultTexture.DefaultTexture")
    backdrop = build_portal_backdrop_material(tools)
    composite = build_portal_composite_material(tools, default_tex)
    warp = build_portal_warp_material(tools)
    dissolve = build_portal_dissolve_material(tools)
    body_dissolve = build_body_dissolve_material(tools)  # player mesh crossfade (runtime override)

    # Re-save the complete authored material set after every graph rebuild has finished.
    final_assets = (backdrop, composite, warp, dissolve, body_dissolve)
    for asset_path in final_assets:
        if asset_path and unreal.EditorAssetLibrary.does_asset_exist(asset_path):
            if not unreal.EditorAssetLibrary.save_asset(asset_path, only_if_is_dirty=False):
                unreal.log_warning(f"[import_assets] portalspace: final save failed for {asset_path}")

    write_json_atomic(ps_json,
                          {"schema": "mattekar.effects.portal-space-assets.v2",
                           "setup_did": 0x02000306,
                           "backdrop_master": backdrop,
                         "composite_master": composite, "warp_master": warp,
                         "dissolve_master": dissolve,
                         "renditions": {
                             "remastered": portal_remastered_asset_row(),
                         }}, indent=1)
    pass_record("portalspace", fp)
    unreal.log(f"[import_assets] portalspace: DAT setup=0x02000306 "
               f"dissolve={dissolve} -> {ps_json}")
