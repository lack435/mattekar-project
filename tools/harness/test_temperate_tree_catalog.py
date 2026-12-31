"""The temperate tree catalog pins each GLB to its provenance, from bytes or an LFS pointer."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.harness.optional_inputs import requires_authored_art
from tools.world_art import temperate_tree_catalog as trees

GLB = b'glTF' + b'\0' * 60


def pointer(oid):
    return (f'version https://git-lfs.github.com/spec/v1\noid sha256:{oid}\n'
            f'size {len(GLB)}\n').encode('ascii')


class TreeProvenanceTests(unittest.TestCase):
    def specs(self, glb_content, pinned=hashlib.sha256(GLB).hexdigest()):
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary)
            (source / 'tree.glb').write_bytes(glb_content)
            (source / 'tree.provenance.json').write_text(json.dumps({
                'provenance': 'ProjectAuthored', 'spdx_license': 'MIT',
                'export': {'sha256': pinned}}))
            return trees._tree_specs(source, 'tree', '/Game/Trees/tree.tree', 0x02000246,
                                     'mattekar-tree-v1', 1)

    def test_real_bytes_match_their_pin(self):
        records, bundles = self.specs(GLB)
        self.assertEqual((len(records), len(bundles)), (1, 1))

    def test_pointer_matches_by_its_oid_without_the_bytes(self):
        records, _bundles = self.specs(pointer(hashlib.sha256(GLB).hexdigest()))
        self.assertEqual(records, self.specs(GLB)[0])

    def test_changed_bytes_and_a_foreign_pointer_are_rejected(self):
        for content in (GLB + b'!', pointer('0' * 64)):
            with self.assertRaisesRegex(ValueError, 'does not match provenance'):
                self.specs(content)

    def test_pointer_without_an_oid_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'without a sha256 oid'):
            self.specs(b'version https://git-lfs.github.com/spec/v1\nsize 64\n')

    def test_cliff_rejects_a_stale_bedding_tile(self):
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary)
            asset = 'cliff-shelf'

            def save(name, data):
                (source/name).write_bytes(data)
                return hashlib.sha256(data).hexdigest()

            record = dict(provenance='ProjectAuthored', spdx_license='MIT',
                          export=dict(sha256=save(asset+'.glb', GLB)),
                          promotion=dict(sha256=save(asset+'.mesh.json', b'{}')),
                          surface=dict(shader='cliff.hlsl', shader_sha256=save('cliff.hlsl', b'surface'),
                                       paint='stone-detail.png', paint_sha256=save('stone-detail.png', b'grain'),
                                       beds='stone-beds.png', beds_sha256=save('stone-beds.png', b'beds')))
            (source/(asset+'.provenance.json')).write_text(json.dumps(record))
            args = (source, asset, '/Game/Cliffs/cliff-shelf.cliff-shelf', 0x01003622, 'cliff', 2)
            trees._tree_specs(*args)
            save('stone-beds.png', b'other beds')
            with self.assertRaisesRegex(ValueError, 'cliff detail does not match'):
                trees._tree_specs(*args)

    def test_brass_rail_requires_its_rod_record(self):
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary)
            asset = 'rail-ice'

            def save(name, data):
                (source/name).write_bytes(data)
                return hashlib.sha256(data).hexdigest()

            surface = dict(paint='rail-ice.png', paint_sha256=save('rail-ice.png', b'cloth'),
                           rod='brass.hlsl', rod_sha256=save('brass.hlsl', b'brass'))
            record = dict(provenance='ProjectAuthored', spdx_license='MIT',
                          export=dict(sha256=save(asset+'.glb', GLB)),
                          promotion=dict(sha256=save(asset+'.mesh.json', b'{}')), surface=surface)

            def specs():
                save(asset+'.provenance.json', json.dumps(record).encode('ascii'))
                return trees._tree_specs(source, asset, '/Game/Rails/rail-ice.rail-ice', 0x02001280, 'rails', 1)

            specs()
            save('brass.hlsl', b'other brass')
            with self.assertRaisesRegex(ValueError, 'rod finish'):
                specs()
            del surface['rod'], surface['rod_sha256']
            with self.assertRaisesRegex(ValueError, 'rod finish'):
                specs()

    def surface(self, changed_shader=False, frame='WorldMinusObjectPositionBeforeFloat'):
        shader = b'authored stone field\n'
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary)
            (source/'shrub-stone.hlsl').write_bytes(shader+b'!' if changed_shader else shader)
            (source/'temperate-shrub-stones.provenance.json').write_text(json.dumps({
                'provenance':'ProjectAuthored','spdx_license':'MIT','surface':{
                    'shared_materials':['/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_temperate_world_fern',
                                        trees.SHRUB_STONE_MATERIAL],
                    'shader':'shrub-stone.hlsl','shader_sha256':hashlib.sha256(shader).hexdigest(),
                    'coordinate_frame':frame}}))
            return trees.validate_shrub_stone_surface(source)

    def test_shrub_stone_surface_accepts_its_bounded_field_payload(self):
        self.assertEqual(self.surface()['shared_materials'][1],trees.SHRUB_STONE_MATERIAL)

    def test_shrub_stone_surface_rejects_corrupt_shader_and_wrong_frame(self):
        with self.assertRaisesRegex(ValueError,'does not match provenance'):
            self.surface(changed_shader=True)
        with self.assertRaisesRegex(ValueError,'identity/frame'):
            self.surface(frame='AbsoluteWorldFloat')

    @requires_authored_art
    def test_every_committed_tree_resolves(self):
        records, bundles = trees.build_specs()
        self.assertGreater(len(records), 40)
        self.assertEqual(len(records), len(bundles))

    @requires_authored_art
    def test_fern_variants_have_distinct_remastered_bindings(self):
        records, bundles = trees.build_specs()
        selected = []
        for setup, folder, asset in ((0x02000254, 'AcademyFern', 'academy-low-open-fern'),
                                     (0x02000253, 'UprightFern', 'temperate-upright-fern-v1'),
                                     (0x02001064, 'TemperateCorner', 'temperate-world-fern'),
                                     (0x02001067, 'TemperateCorner', 'temperate-giant-fern')):
            with self.subTest(setup=hex(setup)):
                target = trees.catalog.AssetKey(trees.catalog.Namespace.AC_PORTAL,
                    trees.catalog.AssetKind.SETUP, trees.catalog.AssetIdentity.did32(setup))
                matches = [record for record in records if record.target_key == target]
                self.assertEqual(len(matches), 1)
                record = matches[0]
                self.assertEqual(record.rendition, trees.catalog.Rendition.REMASTERED)
                self.assertEqual(record.provides_contract, 'WorldArtSetupMeshV1')
                self.assertEqual(record.paths, (
                    f'/Game/Mattekar/Rendition/WorldArt/{folder}/{asset}/StaticMeshes/{asset}.{asset}',))
                bundle = next(bundle for bundle in bundles if bundle.key == record.bundle_key)
                self.assertEqual(bundle.members, (trees.catalog.BundleMemberSpec(record.core_id()),))
                selected.append(record)
        self.assertEqual(len({record.payload_key for record in selected}), len(selected))
        self.assertEqual(len({record.bundle_key for record in selected}), len(selected))

    @requires_authored_art
    def test_shared_broadleaf_keeps_distinct_native_target_and_bundle(self):
        records, bundles = trees.build_specs()

        def native(did):
            return trees.catalog.AssetKey(trees.catalog.Namespace.AC_PORTAL,
                trees.catalog.AssetKind.SETUP, trees.catalog.AssetIdentity.did32(did))

        original = next(record for record in records if record.target_key == native(0x020002D7))
        sibling = next(record for record in records if record.target_key == native(0x020002DC))
        self.assertEqual(sibling.paths, original.paths)
        self.assertEqual(sibling.payload_key, original.payload_key)
        self.assertEqual(sibling.source_hash, original.source_hash)
        self.assertNotEqual(sibling.bundle_key, original.bundle_key)
        self.assertNotEqual(sibling.core_id(), original.core_id())
        bundle = next(bundle for bundle in bundles if bundle.key == sibling.bundle_key)
        self.assertEqual(bundle.members, (trees.catalog.BundleMemberSpec(sibling.core_id()),))

    @requires_authored_art
    def test_academy_tree_preserves_its_own_native_identity(self):
        records, bundles = trees.build_specs()
        target = trees.catalog.AssetKey(trees.catalog.Namespace.AC_PORTAL,
            trees.catalog.AssetKind.SETUP, trees.catalog.AssetIdentity.did32(0x020002F1))
        matches = [record for record in records if record.target_key == target]
        self.assertEqual(len(matches), 1)
        tree = matches[0]
        self.assertEqual(tree.recipe_revision, 2)
        self.assertEqual(tree.paths, (
            '/Game/Mattekar/Rendition/WorldArt/TemperateCorner/academy-upright-broadleaf-tree/'
            'StaticMeshes/academy-upright-broadleaf-tree.academy-upright-broadleaf-tree',))
        bundle = next(bundle for bundle in bundles if bundle.key == tree.bundle_key)
        self.assertEqual(bundle.members, (trees.catalog.BundleMemberSpec(tree.core_id()),))
        for sibling in (0x020002F2, 0x020002F3):
            key = trees.catalog.AssetKey(trees.catalog.Namespace.AC_PORTAL,
                trees.catalog.AssetKind.SETUP, trees.catalog.AssetIdentity.did32(sibling))
            other = next(record for record in records if record.target_key == key)
            self.assertNotEqual(other.payload_key, tree.payload_key)

    @requires_authored_art
    def test_yellow_wildflower_part_shares_mesh_with_its_setup(self):
        records, bundles = trees.build_specs()
        target = trees.catalog.AssetKey(trees.catalog.Namespace.AC_PORTAL,
            trees.catalog.AssetKind.SETUP, trees.catalog.AssetIdentity.did32(0x020003F8))
        matches = [r for r in records if r.target_key == target]
        self.assertEqual(len(matches), 1)
        flower = matches[0]
        self.assertEqual(flower.rendition, trees.catalog.Rendition.REMASTERED)
        self.assertEqual(flower.paths, (
            '/Game/Mattekar/Rendition/WorldArt/TemperateCorner/academy-yellow-wildflower/'
            'StaticMeshes/academy-yellow-wildflower.academy-yellow-wildflower',))
        bundle = next(b for b in bundles if b.key == flower.bundle_key)
        self.assertEqual(bundle.members, (trees.catalog.BundleMemberSpec(flower.core_id()),))
        part = trees.catalog.AssetKey(trees.catalog.Namespace.AC_PORTAL,
            trees.catalog.AssetKind.GFX_OBJ, trees.catalog.AssetIdentity.did32(0x0100113A))
        shared = [r for r in records if r.payload_key == flower.payload_key]
        self.assertCountEqual([r.target_key for r in shared], [target, part])
        alias = next(r for r in shared if r.target_key == part)
        self.assertEqual(alias.paths, flower.paths)
        self.assertNotEqual(alias.bundle_key, flower.bundle_key)
        part_bundle = next(b for b in bundles if b.key == alias.bundle_key)
        self.assertEqual(part_bundle.members, (trees.catalog.BundleMemberSpec(alias.core_id()),))

    @requires_authored_art
    def test_tree_placement_variants_bind_distinct_qualified_records(self):
        records, bundles = trees.build_specs()
        for setup, base_asset, variant_asset in (
                (0x02000257, 'temperate-perky-sapling', 'temperate-perky-sapling-v1'),
                (0x02000256, 'temperate-perky-large-sapling', 'temperate-perky-large-sapling-v1'),
                (0x020003EE, 'temperate-swamp-large-green-tree', 'temperate-swamp-large-green-tree-v1'),
                (0x020012FC, 'temperate-compact-yellow-wetland', 'temperate-compact-yellow-wetland-v1')):
            base_key = trees.catalog.AssetKey(trees.catalog.Namespace.AC_PORTAL,
                trees.catalog.AssetKind.SETUP, trees.catalog.AssetIdentity.did32(setup))
            var_key = trees.catalog.AssetKey(trees.catalog.Namespace.AC_PORTAL,
                trees.catalog.AssetKind.SETUP, trees.catalog.AssetIdentity.did32(setup),
                qualifiers=(trees.catalog.AssetQualifier(trees.catalog.QualifierTag.PLACEMENT_VARIANT, 1),))
            base_rec = next(r for r in records if r.target_key == base_key)
            var_rec = next(r for r in records if r.target_key == var_key)
            self.assertIn(base_asset, base_rec.paths[0])
            self.assertIn(variant_asset, var_rec.paths[0])
            self.assertNotEqual(base_rec.bundle_key, var_rec.bundle_key)
            var_bundle = next(b for b in bundles if b.key == var_rec.bundle_key)
            self.assertEqual(var_bundle.members, (trees.catalog.BundleMemberSpec(var_rec.core_id()),))


if __name__ == '__main__':
    unittest.main()
