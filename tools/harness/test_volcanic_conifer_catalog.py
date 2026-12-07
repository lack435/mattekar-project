"""Exercise the conifer source boundary, stable route and native authority contract."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.world_art import volcanic_conifer_catalog as conifer
from tools.rendition import catalog_v1 as catalog


class VolcanicConiferCatalogTests(unittest.TestCase):
    def fixture(self,root):
        names=['volcanic-lichen-conifer'+('-lod'+str(i) if i else '')+'.glb' for i in range(4)]
        files={name:hashlib.sha256(name.encode('ascii')).hexdigest()
               for name in (*names,*(f'bark-lesions-{role}.png' for role in ('basecolor','normal','mask')))}
        record=dict(schema='mattekar.volcanic-lichen-conifer.v1',asset_id='volcanic-lichen-conifer',
            target_setup='0200071F',provenance='ProjectAuthored',spdx_license='MIT',
            generated_collision='None',collision_policy='RetainRetailPlacementAndCollision',
            coordinate_system='BlenderZUpRightHanded',units='meters',files=files,
            blender_z_turn_degrees=0,screen_sizes=[1,.48,.24,.10],lods=[
                dict(file=name,sha256=files[name],triangles=count,material_triangles=[count-1,1])
                for name,count in zip(names,(16,8,4,2))],motion=dict(
                color_alpha='SecondaryBoughWeight',uv1='BranchPivotXYMeters',
                uv2='PivotZHeadingTurns',maximum_offset_cm=65))
        for name,digest in record['files'].items():
            (root/name).write_text('version https://git-lfs.github.com/spec/v1\n'
                'oid sha256:'+digest+'\nsize 1\n',encoding='ascii',newline='\r\n')
        self.write(root,record)
        return record

    def write(self,root,record):
        (root/'payload.json').write_text(json.dumps(record),encoding='ascii')

    @unittest.skipUnless((conifer.SOURCE/'payload.json').is_file(),
                         'Authored conifer inputs are absent from public exports')
    def test_shipped_source_routes_only_the_intended_setup(self):
        conifer.validate_source()
        records,bundles=conifer.build_specs()
        self.assertEqual((len(records),len(bundles)),(1,1))
        self.assertEqual(records[0].target_key,catalog.AssetKey(catalog.Namespace.AC_PORTAL,
            catalog.AssetKind.SETUP,catalog.AssetIdentity.did32(0x0200071F)))
        self.assertEqual(records[0].paths,(conifer.MESH_PATH,))
        self.assertEqual(records[0].provides_contract,'WorldArtSetupMeshV1')

    def test_lfs_checkout_reexport_and_corruption(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);record=self.fixture(root)
            before=conifer.build_specs(root)[0][0].core_id()
            name='bark-lesions-basecolor.png';content=b'updated original pigment'
            (root/name).write_bytes(content);record['files'][name]=hashlib.sha256(content).hexdigest()
            self.write(root,record)
            self.assertEqual(conifer.build_specs(root)[0][0].core_id(),before)
            (root/name).write_bytes(b'corrupted pigment')
            with self.assertRaisesRegex(ValueError,'hash mismatch'):conifer.validate_source(root)

    def test_rejects_new_collision_and_lost_foliage_section(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);record=self.fixture(root)
            record['generated_collision']='Convex';self.write(root,record)
            with self.assertRaisesRegex(ValueError,'collision contract'):conifer.validate_source(root)
            record['generated_collision']='None'
            record['lods'][3]['material_triangles']=[record['lods'][3]['triangles'],0];self.write(root,record)
            with self.assertRaisesRegex(ValueError,'section budget'):conifer.validate_source(root)

    def test_rejects_unordered_lods_and_incorrect_motion_semantics(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);record=self.fixture(root)
            record['screen_sizes'][2]=record['screen_sizes'][1];self.write(root,record)
            with self.assertRaisesRegex(ValueError,'screen sizes'):conifer.validate_source(root)
            record['screen_sizes'][2]=.24;record['motion']['uv1']='Lightmap';self.write(root,record)
            with self.assertRaisesRegex(ValueError,'semantic wind'):conifer.validate_source(root)
            # Native placement already turns 0200071F by its Scene BaseLoc; a baked turn would double it.
            record['motion']['uv1']='BranchPivotXYMeters';record['blender_z_turn_degrees']=-90;self.write(root,record)
            with self.assertRaisesRegex(ValueError,'facing'):conifer.validate_source(root)


if __name__=='__main__':unittest.main()
