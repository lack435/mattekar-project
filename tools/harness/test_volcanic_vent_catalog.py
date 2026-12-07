"""Exercise the permanent vent's input boundary and stable native route."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.world_art import volcanic_vent_catalog as vent
from tools.rendition import authority_v1 as authority


class VolcanicVentCatalogTests(unittest.TestCase):
    def fixture(self, root):
        # Exercise the hash/catalog boundary without private art inputs. These
        # small pointer stubs are not geometry-import fixtures.
        names=['volcanic-vent'+('-lod'+str(i) if i else '')+'.glb' for i in range(4)]
        files={name:hashlib.sha256(name.encode('ascii')).hexdigest()
               for name in (*names,'rock.hlsl','lava.hlsl','vent-crust-surface.png')}
        record=dict(schema='mattekar.volcanic-vent.v1',asset_id='volcanic-vent',
            target_setup='02000840',provenance='ProjectAuthored',spdx_license='MIT',
            generated_collision='None',coordinate_system='BlenderZUpRightHanded',
            units='meters',files=files,screen_sizes=[1,.45,.18,.07],lods=[
                dict(file=name,sha256=files[name],triangles=count,material_triangles=[count-1,1])
                for name,count in zip(names,(16,8,4,2))])
        for name,digest in record['files'].items():
            (root/name).write_text('version https://git-lfs.github.com/spec/v1\n'
                                  'oid sha256:'+digest+'\nsize 1\n',encoding='ascii',newline='\r\n')
        (root/'payload.json').write_text(json.dumps(record),encoding='ascii')
        return record

    @unittest.skipUnless((vent.SOURCE/'payload.json').is_file(),
                         'Authored vent inputs are absent from public exports')
    def test_checked_in_source_and_route(self):
        record=vent.validate_source()
        self.assertEqual([x['triangles'] for x in record['lods']],[16772,7044,2092,862])
        records,bundles=vent.build_specs()
        self.assertEqual((len(records),len(bundles)),(1,1))
        self.assertEqual(records[0].paths,(vent.MESH_PATH,))
        self.assertEqual(records[0].provides_contract,'WorldArtSetupMeshV1')
        policy=authority.parse((vent.SOURCE.parents[4]/'Content/Mattekar/Rendition/Base/rendition_authority.json').read_bytes())
        self.assertEqual(policy.resolve(records[0].target_key,records[0].family,records[0].rendition),
                         authority.AuthorityMode.BASE_ONLY)

    def test_pointer_checkout_and_stable_reexport(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);record=self.fixture(root)
            before=vent.build_specs(root)[0][0].core_id()
            content=b'updated original surface'
            (root/'rock.hlsl').write_bytes(content)
            record['files']['rock.hlsl']=hashlib.sha256(content).hexdigest()
            (root/'payload.json').write_text(json.dumps(record),encoding='ascii')
            self.assertEqual(vent.build_specs(root)[0][0].core_id(),before)
            (root/'rock.hlsl').write_bytes(b'corrupted source')
            with self.assertRaisesRegex(ValueError,'hash mismatch'):
                vent.validate_source(root)

    def test_rejects_collision_and_invalid_lod_sections(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);record=self.fixture(root)
            record['generated_collision']='Convex'
            (root/'payload.json').write_text(json.dumps(record),encoding='ascii')
            with self.assertRaisesRegex(ValueError,'collision contract'):
                vent.validate_source(root)
            record['generated_collision']='None';record['lods'][3]['material_triangles']=[2,0]
            (root/'payload.json').write_text(json.dumps(record),encoding='ascii')
            with self.assertRaisesRegex(ValueError,'section budget'):
                vent.validate_source(root)


if __name__=='__main__':unittest.main()
