"""Exercise the crystal routes and origin variants, approved material and public input integrity."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from tools.rendition import catalog_v1 as catalog
from tools.world_art import cobalt_crystal_catalog as crystals


class CobaltCrystalCatalogTests(unittest.TestCase):
    def fixture(self,root):
        names=[name+('-lod'+str(level) if level else '')+'.glb'
               for name in crystals.CORES.values() for level in range(4)]
        files={name:hashlib.sha256(name.encode('ascii')).hexdigest()
               for name in (*names,'mineral-interior-source.png','mineral-refinement.hlsl')}
        assets={}
        for identity,name in crystals.CORES.items():
            lods=[]
            for level,count in enumerate((16,8,4,2)):
                filename=name+('-lod'+str(level) if level else '')+'.glb'
                lods.append(dict(file=filename,sha256=files[filename],triangles=count))
            assets[name]=dict(core_setup=identity,bounds_m=[[-1,-1,-1],[1,1,1]],lods=lods)
        record=dict(schema='mattekar.cobalt-crystals.v1',asset_id='cobalt-crystal-family',
            provenance='ProjectAuthored',spdx_license='MIT',generated_collision='None',
            collision_policy='RetainRetailPlacementAndCollision',units='meters',
            coordinate_system='BlenderZUpRightHanded',rotation_correction_degrees=0,
            routes=dict(crystals.ROUTES),attributes=dict(crystals.ATTRIBUTES),
            screen_sizes=[1,.40,.16,.06],assets=assets,files=files,
            material=dict(shader='mineral-refinement.hlsl',interior_map='mineral-interior-source.png',
                glow_strength=1500,tip_refinement=.35,fracture_accent=.65))
        for name,digest in record['files'].items():
            (root/name).write_text('version https://git-lfs.github.com/spec/v1\noid sha256:'+digest+'\nsize 1\n',encoding='ascii')
        self.write(root,record)
        return record

    def write(self,root,record):
        (root/'payload.json').write_text(json.dumps(record),encoding='ascii')

    def test_routes_share_only_the_audited_geometry(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);self.fixture(root)
            records,bundles=crystals.build_specs(root)
        self.assertEqual((len(records),len(bundles)),(19,19))
        self.assertEqual(len({record.core_id() for record in records}),19)
        def native(identity,kind=catalog.AssetKind.SETUP):
            return catalog.AssetKey(catalog.Namespace.AC_PORTAL,kind,catalog.AssetIdentity.did32(int(identity,16)))
        targets={record.target_key:record for record in records}
        variants={native('020009E2'),*(native(value,catalog.AssetKind.GFX_OBJ) for value in
            ('0100414C','0100414D','0100414E','0100414F','01004150','01004151'))}
        self.assertEqual(set(targets),{native(value) for value in crystals.ROUTES}|variants)
        for record in records:
            self.assertEqual(record.provides_contract,'WorldArtSetupMeshV1')
            self.assertEqual(record.family,catalog.PresentationFamily.WORLD_ART)
        for alias,parent in crystals.ALIASES.items():
            self.assertEqual(targets[native(alias)].paths,targets[native(parent)].paths)
        # A shifted origin never shares the core mesh, or the crystal would float or sink.
        core_paths={path for value in crystals.ROUTES for path in targets[native(value)].paths}
        variant_paths=[targets[key].paths for key in variants]
        self.assertEqual(len(set(variant_paths)),len(variants))
        self.assertFalse(core_paths&{path for paths in variant_paths for path in paths})

    def test_moving_an_origin_variant_leaves_the_approved_routes(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);self.fixture(root)
            before={record.target_key:record for record in crystals.build_specs(root)[0]}
            name,offset=crystals.ORIGIN_VARIANTS['0100414E']
            with mock.patch.dict(crystals.ORIGIN_VARIANTS,{'0100414E':(name,(offset[0],offset[1],offset[2]+.01))}):
                after={record.target_key:record for record in crystals.build_specs(root)[0]}
        changed={key.identity.value for key in before if before[key]!=after[key]}
        self.assertEqual(changed,{0x0100414E})

    def test_unreal_offset_flips_only_the_handedness_axis(self):
        self.assertEqual(crystals.unreal_offset_cm((.5,-.25,2)),(50,25,200))

    @unittest.skipUnless((crystals.SOURCE/'payload.json').is_file(),
                         'Authored crystal inputs are absent from public exports')
    def test_shipped_source_payload(self):
        record=crystals.validate_source()
        self.assertEqual(set(record['assets']),set(crystals.CORES.values()))

    def test_lfs_inputs_reexport_and_hash_corruption(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);record=self.fixture(root)
            before=[value.core_id() for value in crystals.build_specs(root)[0]]
            name='mineral-interior-source.png';data=b'updated authored mineral plate'
            (root/name).write_bytes(data);record['files'][name]=hashlib.sha256(data).hexdigest()
            self.write(root,record)
            self.assertEqual([value.core_id() for value in crystals.build_specs(root)[0]],before)
            (root/name).write_bytes(b'corrupt')
            with self.assertRaisesRegex(ValueError,'hash mismatch'):crystals.validate_source(root)

    def test_rejects_new_collision_facing_routes_and_material(self):
        for key,value in [('generated_collision','Convex'),('rotation_correction_degrees',90),
                          ('routes',{}),('attributes',{})]:
            with self.subTest(key=key),tempfile.TemporaryDirectory() as folder:
                root=Path(folder);record=self.fixture(root);record[key]=value;self.write(root,record)
                with self.assertRaisesRegex(ValueError,'native frame or collision'):crystals.validate_source(root)
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);record=self.fixture(root);record['material']['glow_strength']=9000;self.write(root,record)
            with self.assertRaisesRegex(ValueError,'approved refinement'):crystals.validate_source(root)

    def test_rejects_nonreducing_lods_and_switch_order(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);record=self.fixture(root);record['screen_sizes'][2]=record['screen_sizes'][1];self.write(root,record)
            with self.assertRaisesRegex(ValueError,'screen sizes'):crystals.validate_source(root)
            record['screen_sizes'][2]=.16
            next(iter(record['assets'].values()))['lods'][1]['triangles']=4101;self.write(root,record)
            with self.assertRaisesRegex(ValueError,'LOD budget'):crystals.validate_source(root)


if __name__=='__main__':unittest.main()
