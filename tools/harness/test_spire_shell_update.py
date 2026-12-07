"""Collar seating changes positions only and retains the rest of the spire."""
import copy
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.world_art.update_spire_shell import promote


class SpireShellUpdateTests(unittest.TestCase):
    def test_seating_retains_topology_backing_interiors_and_count_bytes(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);saved=root/'saved';incoming=root/'incoming'
            saved.mkdir();incoming.mkdir()
            geometry=dict(vertices=[[0,0,0],[1,0,0],[0,1,0]],triangles=[0,1,2])
            part=dict(identity='01000F49',material='saved-stone',geometry=geometry,lods=[copy.deepcopy(geometry) for _ in range(3)])
            original=dict(parts=dict(sanctuary=part,backing={'geometry':'accepted backing'},gallery={'geometry':'accepted room'}))
            encoded=json.dumps(original).encode('ascii')
            (saved/'geometry.mesh.json').write_bytes(encoded)
            count_bytes=b'{"sanctuary":{"triangles":[1,1,1,1],"sections":1}}\n'
            (saved/'counts.json').write_bytes(count_bytes)
            base=dict(source_revision='base',local_offset_cm=[0,0,-1260],
                      files={'geometry.mesh.json':hashlib.sha256(encoded).hexdigest(),
                             'counts.json':hashlib.sha256(count_bytes).hexdigest()})
            (saved/'provenance.json').write_text(json.dumps(base),encoding='ascii')
            corrected=copy.deepcopy(part);corrected['geometry']['vertices'][0][2]=-3
            provenance=dict(schema='mattekar.cragstone-structures.v1',family='Spire',spdx_license='MIT',
                            source_repository='art-source',source_revision='seated',source_pull_request=123,
                            local_offset_cm=[0,0,-1260])

            def export(parts):
                data=json.dumps(dict(parts=parts)).encode('ascii')
                (incoming/'geometry.mesh.json').write_bytes(data)
                provenance['files']={'geometry.mesh.json':hashlib.sha256(data).hexdigest()}
                (incoming/'provenance.json').write_text(json.dumps(provenance),encoding='ascii')

            export(dict(sanctuary=corrected));promote(incoming,saved)
            result=json.loads((saved/'geometry.mesh.json').read_bytes())
            self.assertEqual(result['parts']['sanctuary'],corrected)
            for name in ('backing','gallery'):
                self.assertEqual(result['parts'][name],original['parts'][name])
            self.assertEqual((saved/'counts.json').read_bytes(),count_bytes)
            manifest=json.loads((saved/'provenance.json').read_bytes())
            self.assertEqual(manifest['source_revision'],'base')
            self.assertEqual(manifest['files']['counts.json'],base['files']['counts.json'])
            self.assertEqual(manifest['sanctuary_shell_update']['source_revision'],'seated')
            self.assertEqual(manifest['files']['geometry.mesh.json'],hashlib.sha256((saved/'geometry.mesh.json').read_bytes()).hexdigest())
            before=(saved/'geometry.mesh.json').read_bytes()
            invalid=copy.deepcopy(corrected);invalid['geometry']['triangles']*=2
            reordered=copy.deepcopy(corrected);reordered['geometry']['triangles']=[0,2,1]
            moved=copy.deepcopy(corrected);moved['geometry']['vertices'][0][2]=-7
            for parts,message in ((dict(sanctuary=invalid),'topology'),
                                  (dict(sanctuary=reordered),'non-position'),
                                  (dict(sanctuary=moved),'3 cm'),
                                  (dict(sanctuary=corrected,backing={}),'Only the sanctuary')):
                export(parts)
                with self.assertRaisesRegex(ValueError,message):
                    promote(incoming,saved)
                self.assertEqual((saved/'geometry.mesh.json').read_bytes(),before)


if __name__=='__main__':
    unittest.main()
