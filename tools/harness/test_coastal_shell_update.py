"""The bounded coastal promotion must preserve every other accepted part."""
import copy
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.world_art.update_coastal_shell import promote


class CoastalShellUpdateTests(unittest.TestCase):
    def test_shell_update_retains_other_parts_and_finishes(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory)
            incoming=root/'incoming';incoming.mkdir()
            saved=root/'saved';saved.mkdir()
            part=dict(identity='01003369',owner='exterior',role=0,material='saved-stone',
                      geometry={'triangles':[0,1,2]},lods=[{'triangles':[0,1,2]}]*3)
            original=dict(parts=dict(sanctuary=part,crown={'geometry':'accepted crown'},stairs={'geometry':'accepted stairs'}))
            old=json.dumps(original).encode('ascii')
            (saved/'geometry.mesh.json').write_bytes(old)
            base=dict(source_revision='base',source_pull_request=285,
                      files={'geometry.mesh.json':hashlib.sha256(old).hexdigest(),'stone.hlsl':'accepted finish hash'})
            (saved/'provenance.json').write_text(json.dumps(base),encoding='ascii')
            corrected=copy.deepcopy(part);corrected['geometry']['triangles']=[0,1,2,0,2,3]
            encoded=json.dumps(dict(parts=dict(sanctuary=corrected))).encode('ascii')
            (incoming/'geometry.mesh.json').write_bytes(encoded)
            provenance=dict(schema='mattekar.cragstone-structures.v1',family='Coastal',spdx_license='MIT',
                            source_repository='art-source',source_revision='corrected',source_pull_request=123,
                            files={'geometry.mesh.json':hashlib.sha256(encoded).hexdigest()})
            (incoming/'provenance.json').write_text(json.dumps(provenance),encoding='ascii')
            promote(incoming,saved)
            result=json.loads((saved/'geometry.mesh.json').read_text(encoding='ascii'))
            self.assertEqual(result['parts']['sanctuary'],corrected)
            for name in ('crown','stairs'):
                self.assertEqual(result['parts'][name],original['parts'][name])
            manifest=json.loads((saved/'provenance.json').read_text(encoding='ascii'))
            self.assertEqual(manifest['source_revision'],'base')
            self.assertEqual(manifest['files']['stone.hlsl'],base['files']['stone.hlsl'])
            self.assertEqual(manifest['sanctuary_shell_update']['source_revision'],'corrected')
            self.assertEqual(manifest['files']['geometry.mesh.json'],hashlib.sha256((saved/'geometry.mesh.json').read_bytes()).hexdigest())
            # A broader export must fail before touching the accepted payload.
            before=(saved/'geometry.mesh.json').read_bytes()
            invalid=json.dumps(dict(parts=dict(sanctuary=corrected,crown={}))).encode('ascii')
            (incoming/'geometry.mesh.json').write_bytes(invalid)
            provenance['files']['geometry.mesh.json']=hashlib.sha256(invalid).hexdigest()
            (incoming/'provenance.json').write_text(json.dumps(provenance),encoding='ascii')
            with self.assertRaisesRegex(ValueError,'Only the sanctuary shell'):
                promote(incoming,saved)
            self.assertEqual((saved/'geometry.mesh.json').read_bytes(),before)


if __name__=='__main__':
    unittest.main()
