import ast
import hashlib
import json
import os
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import Mock

from tools.effects import remastered_portal_space_catalog as portal_catalog
from tools.rendition import catalog_v1 as catalog


ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / "ue" / "SourceArt" / "Mattekar" / "Rendition" /
          "Effects" / "R2" / "PortalSpace")
AUTHORED = (ROOT / "ue" / "Content" / "Mattekar" / "Rendition" /
            "Authored" / "portalspace_assets.json")
ASSET_ROOT = (ROOT / "ue" / "Content" / "Mattekar" / "RuntimeContent" /
              "Effects" / "PortalSpace")
TOOLS = ROOT / "ue" / "Tools"


def importer_namespace() -> dict:
    """The importer's pure portal pieces -- its constants, the source validator and the runtime
    row -- run without importing Unreal or the importer entrypoint."""
    wanted = {"RUNTIME_CONTENT_ROOT", "PORTAL_PROTOTYPE_ROOT", "PORTAL_PROTOTYPE_MESH_NAME",
              "PORTAL_PROTOTYPE_MESH", "PORTAL_PROTOTYPE_LAYERS",
              "_validate_portal_prototype_source", "portal_remastered_asset_row"}
    body = []
    for module in ("import_assets_materials.py", "import_assets_portal.py"):
        for node in ast.parse((TOOLS / module).read_text(encoding="ascii")).body:
            if isinstance(node, ast.FunctionDef):
                names = {node.name}
            elif isinstance(node, ast.Assign):
                names = {target.id for target in node.targets if isinstance(target, ast.Name)}
            else:
                names = set()
            if names & wanted:
                body.append(node)
    namespace = dict(json=json, hashlib=hashlib, Path=Path, os=os)
    exec(compile(ast.Module(body=body, type_ignores=[]), "import_assets_portal.py", "exec"),
         namespace)
    return namespace


def glb_document(path: Path) -> dict:
    payload = path.read_bytes()
    magic, version, total_length = struct.unpack_from("<4sII", payload, 0)
    if magic != b"glTF" or version != 2 or total_length != len(payload):
        raise ValueError("invalid GLB header")
    chunk_length, chunk_type = struct.unpack_from("<II", payload, 12)
    if chunk_type != 0x4E4F534A:
        raise ValueError("GLB has no leading JSON chunk")
    return json.loads(payload[20:20 + chunk_length].decode("utf-8").rstrip(" \0"))


class RemasteredPortalSpacePrototypeTests(unittest.TestCase):
    def test_accepted_provider_is_one_complete_effects_bundle(self):
        records, bundles = portal_catalog.build_specs(AUTHORED.parent)
        self.assertEqual(len(records), len(portal_catalog.SLOTS))
        self.assertEqual(len(bundles), 1)
        self.assertEqual({member.record_core_id for member in bundles[0].members},
                         {record.core_id() for record in records})
        self.assertTrue(all(record.family == catalog.PresentationFamily.EFFECTS
                            and record.rendition == catalog.Rendition.REMASTERED
                            for record in records))

    def test_payload_revision_keeps_runtime_lineage_identity(self):
        before, _ = portal_catalog.build_specs(AUTHORED.parent)
        provenance = json.loads(
            (SOURCE / "remastered-portal-space.provenance.json").read_bytes())
        revised_payload = (
            SOURCE / "remastered-portal-space.glb").read_bytes() + b"visual-revision"
        revised_hash = hashlib.sha256(revised_payload).hexdigest()
        provenance["export"]["sha256"] = revised_hash
        provenance["promotion"]["sha256"] = revised_hash
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "remastered-portal-space.glb").write_bytes(revised_payload)
            (root / "remastered-portal-space.provenance.json").write_text(
                json.dumps(provenance), encoding="ascii")
            after, _ = portal_catalog.build_specs(AUTHORED.parent, root)
        self.assertEqual(
            [record.core_id() for record in before],
            [record.core_id() for record in after],
        )

    def test_proxy_source_cannot_advertise_a_provider(self):
        provenance = json.loads((SOURCE / "remastered-portal-space.provenance.json").read_bytes())
        provenance["status"] = "proxy"
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "remastered-portal-space.provenance.json").write_text(json.dumps(provenance))
            with self.assertRaisesRegex(ValueError, "accepted authored"):
                portal_catalog.build_specs(AUTHORED.parent, root)

    def test_incomplete_sidecar_cannot_advertise_a_provider(self):
        sidecar = json.loads(AUTHORED.read_bytes())
        del sidecar["renditions"]["remastered"]["warp_master"]
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "portalspace_assets.json").write_text(json.dumps(sidecar))
            with self.assertRaisesRegex(ValueError, "warp_master"):
                portal_catalog.build_specs(root)

    def test_sidecar_carries_the_importer_runtime_row(self):
        # The provenance, mesh identity and GLB are checked by the importer's own validator
        # (test_importer_accepts_the_promoted_revision); the sidecar must carry the row the
        # importer writes, and its top-level masters must be that row's.
        row = importer_namespace()["portal_remastered_asset_row"]()
        sidecar = json.loads(AUTHORED.read_text(encoding="ascii"))
        self.assertEqual(sidecar["renditions"]["remastered"], row)
        for field in ("backdrop_master", "composite_master", "warp_master", "dissolve_master"):
            self.assertEqual(sidecar[field], row[field])


    def test_tunnel_import_keeps_authored_geometry_instead_of_nanite_fallback(self):
        importer = (ROOT / "ue" / "Tools" / "import_assets_portal.py").read_text(encoding="ascii")
        configure = next(node for node in ast.parse(importer).body
                         if isinstance(node, ast.FunctionDef)
                         and node.name == "_configure_portal_tunnel_mesh")
        unreal = Mock()
        mesh = Mock()
        namespace = {"unreal": unreal}
        exec(compile(ast.Module(body=[configure], type_ignores=[]),
                     "import_assets_portal.py", "exec"), namespace)
        namespace[configure.name](mesh)
        mesh.get_editor_property.assert_called_once_with("nanite_settings")
        settings = mesh.get_editor_property.return_value
        settings.set_editor_property.assert_called_once_with("enabled", False)
        unreal.get_editor_subsystem.return_value.set_nanite_settings.assert_called_once_with(
            mesh, settings, True)


    def test_depth_walls_keep_masked_cover_and_reuse_bound_instances(self):
        # The outer shell is Masked so it still writes depth over the far leg of the loop while
        # its rents open onto the sky; only the inner membrane blends.
        importer = (ROOT / "ue" / "Tools" / "import_assets_portal.py").read_text(encoding="ascii")
        parsed = ast.parse(importer)
        builder = next(node for node in parsed.body if isinstance(node, ast.FunctionDef)
                       and node.name == "_build_portal_flow_instance")
        saver = next(node for node in parsed.body if isinstance(node, ast.FunctionDef)
                     and node.name == "_save_generated_portal_asset")
        assignment = next(node for node in parsed.body if isinstance(node, ast.Assign)
                          and any(isinstance(target, ast.Name)
                                  and target.id == "PORTAL_PROTOTYPE_LAYERS"
                                  for target in node.targets))
        rows = ast.literal_eval(assignment.value)
        for row, mode, layer in (
                (rows[0], "BLEND_MASKED", 2.0),
                (rows[1], "BLEND_TRANSLUCENT", 1.0)):
            with self.subTest(wall=row[0]):
                unreal = Mock()
                unreal.MaterialInstanceConstant = Mock
                tools, parent = Mock(), Mock()
                namespace = {"unreal": unreal, "PORTAL_PROTOTYPE_ROOT": "/Game/Test",
                     "PORTAL_OUTER_RENT_THRESHOLD": 0.43}
                exec(compile(ast.Module(body=[saver, builder], type_ignores=[]),
                             "import_assets_portal.py", "exec"), namespace)
                instance = namespace[builder.name](tools, parent, row)
                self.assertIs(instance, unreal.load_asset.return_value)
                tools.create_asset.assert_not_called()
                unreal.EditorAssetLibrary.delete_asset.assert_not_called()
                overrides = unreal.MaterialInstanceBasePropertyOverrides.return_value
                overrides.set_editor_property.assert_any_call("override_blend_mode", True)
                overrides.set_editor_property.assert_any_call(
                    "blend_mode", getattr(unreal.BlendMode, mode))
                parameters = unreal.MaterialEditingLibrary.set_material_instance_scalar_parameter_value
                parameters.assert_any_call(instance, "WallLayer", layer)
                if layer == 2.0:
                    expansion = next(call.args[2] for call in parameters.call_args_list
                                     if call.args[1] == "ShellExpansionCm")
                    self.assertGreater(expansion, 0.0)
                else:
                    parameters.assert_any_call(instance, "ShellExpansionCm", 0.0)
                unreal.EditorAssetLibrary.save_loaded_asset.assert_called_once_with(
                    instance, only_if_is_dirty=False)

    def test_material_iteration_rejects_wrong_asset_type_without_deleting_it(self):
        parsed = ast.parse((ROOT / "ue" / "Tools" / "import_assets_portal.py").read_text(encoding="ascii"))
        builder = next(node for node in parsed.body if isinstance(node, ast.FunctionDef)
                       and node.name == "_build_portal_flow_instance")
        saver = next(node for node in parsed.body if isinstance(node, ast.FunctionDef)
                     and node.name == "_save_generated_portal_asset")
        unreal = Mock()
        unreal.MaterialInstanceConstant = Mock
        unreal.load_asset.return_value = object()
        namespace = {"unreal": unreal, "PORTAL_PROTOTYPE_ROOT": "/Game/Test",
                     "PORTAL_OUTER_RENT_THRESHOLD": 0.43}
        exec(compile(ast.Module(body=[saver, builder], type_ignores=[]),
                     "import_assets_portal.py", "exec"), namespace)
        row = ("MiddleFlow", (0, 0, 0), (1, 1, 1), 0.84, 1, 1, 1, 0, 0)
        with self.assertRaisesRegex(RuntimeError, "expected MaterialInstanceConstant"):
            namespace[builder.name](Mock(), Mock(), row)
        unreal.EditorAssetLibrary.delete_asset.assert_not_called()
        unreal.EditorAssetLibrary.save_loaded_asset.assert_not_called()

    def test_importer_accepts_the_promoted_revision(self):
        record = importer_namespace()["_validate_portal_prototype_source"](
            SOURCE / "remastered-portal-space.glb",
            SOURCE / "remastered-portal-space.provenance.json")
        self.assertEqual("remastered-portal-space", record["asset_id"])

    def test_axial_uv_convention_and_layer_direction(self):
        glb = SOURCE / "remastered-portal-space.glb"
        payload = glb.read_bytes()
        document = glb_document(glb)
        json_length = struct.unpack_from("<I", payload, 12)[0]
        binary_start = 28 + json_length
        primitive = document["meshes"][0]["primitives"][0]

        def vectors(attribute, width):
            accessor = document["accessors"][primitive["attributes"][attribute]]
            self.assertEqual(5126, accessor["componentType"])
            view = document["bufferViews"][accessor["bufferView"]]
            offset = binary_start + view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
            stride = view.get("byteStride", width * 4)
            return [struct.unpack_from("<" + "f" * width, payload, offset + i * stride)
                    for i in range(accessor["count"])]

        points = list(zip(vectors("POSITION", 3), vectors("TEXCOORD_0", 2)))
        # Follow one meridian from the seam behind the eye into the forward bend.
        # Global min/max depth no longer identifies an endpoint in a looping passage.
        meridian = sorted((point for point in points if abs(point[1][0]) < 1e-5),
                          key=lambda point: 1.0 - point[1][1])
        mouth = meridian[0]
        following = next(point for point in meridian if 1.0 - point[1][1] > 1e-4)
        # glTF positions initially advance down -Z and V is flipped.
        self.assertAlmostEqual(1.0, mouth[1][1])
        self.assertLess(following[0][2], mouth[0][2])
        self.assertGreater(1.0 - following[1][1], 1.0 - mouth[1][1])
        # The far end joins the start geometrically; there is no open terminal rim.
        for start, end in zip(mouth[0], meridian[-1][0]):
            self.assertAlmostEqual(start, end, places=4)

        # Derivatives use the current triangle's interpolants (including helper pixels),
        # not the adjacent triangle's UVs. Keep the angular wrap outside every triangle.
        for primitive in document["meshes"][0]["primitives"][:2]:
            uvs = vectors("TEXCOORD_0", 2)
            # Axial UVs tile around the loop, not 0..1. Both the inner opacity
            # threshold (4) and outer strike fade endpoint (6) must be reachable.
            self.assertGreater(max(1.0 - uv[1] for uv in uvs), 6.0)
            angular_uvs = [uv[0] for uv in uvs]
            accessor = document["accessors"][primitive["indices"]]
            view = document["bufferViews"][accessor["bufferView"]]
            offset = binary_start + view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
            index_format = {5121: "B", 5123: "H", 5125: "I"}[accessor["componentType"]]
            indices = struct.unpack_from("<" + index_format * accessor["count"], payload, offset)
            for i in range(0, len(indices), 3):
                triangle_u = [angular_uvs[index] for index in indices[i:i + 3]]
                self.assertLess(max(triangle_u) - min(triangle_u), 0.5)

        speeds = {row[0]: row[6] for row in importer_namespace()["PORTAL_PROTOTYPE_LAYERS"]}
        self.assertGreater(speeds["DistantMembrane"], 0.0)
        self.assertGreater(speeds["MiddleFlow"], speeds["DistantMembrane"])
        self.assertGreater(speeds["NearRibbons"], speeds["MiddleFlow"])
        self.assertEqual(0.0, speeds["FocalThroat"])

    def test_generated_assets_are_banked_for_clean_clones(self):
        expected = [
            "SM_RemasteredPortalSpace_Prototype.uasset",
            "M_AcPortalRemasteredFlow.uasset",
            "M_AcPortalNebulaCloud.uasset",
            "MI_AcPortalDistantMembrane.uasset",
            "MI_AcPortalMiddleFlow.uasset",
            "MI_AcPortalNearRibbons.uasset",
            "MI_AcPortalFocalThroat.uasset",
        ]
        self.assertEqual([], [name for name in expected if not (ASSET_ROOT / name).is_file()])


if __name__ == "__main__":
    unittest.main()
