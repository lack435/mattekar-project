"""Exercise the promotion boundary with tiny malformed payloads."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

PATH=Path(__file__).resolve().parents[2]/'ue/Tools/holtburg_town_remaster_source.py'
SPEC=importlib.util.spec_from_file_location('town_source',PATH)
SOURCE=importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(SOURCE)


class TownPayloadTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        (self.root/'Props').mkdir()
        self.prop=dict(schema='mattekar.town-prop.v1',spdx_license='MIT',name='test',model='020000A7',
                       mesh=dict(vertices=[[0,0,0],[1,0,0],[0,1,0]],triangles=[0,1,2],
                                 colors=[[1,1,1,0]]*3,uvs=[[0,0],[1,0],[0,1]]))

    def write(self):
        content=json.dumps(self.prop).encode('ascii')
        (self.root/'Props/test.json').write_bytes(content)
        data=dict(schema='mattekar.town-remaster.v1',spdx_license='MIT',
                  files={'Props/test.json':hashlib.sha256(content).hexdigest()})
        (self.root/'payload.json').write_text(json.dumps(data),encoding='ascii')
        return data

    def test_valid_geometry_then_changed_bytes(self):
        self.write()
        self.assertEqual(SOURCE.validate(self.root),self.root.resolve())
        (self.root/'Props/test.json').write_text('{}',encoding='ascii')
        with self.assertRaisesRegex(ValueError,'hash mismatch'):SOURCE.validate(self.root)

    def test_invalid_index_and_nonfinite_vertex(self):
        self.prop['mesh']['triangles'][2]=3
        self.write()
        with self.assertRaisesRegex(ValueError,'indices'):SOURCE.validate(self.root)
        self.prop['mesh']['triangles'][2]=2
        self.prop['mesh']['vertices'][0][0]=float('nan')
        self.write()
        with self.assertRaisesRegex(ValueError,'vertex data'):SOURCE.validate(self.root)

    def test_path_escape_and_unlisted_file(self):
        data=self.write();data['files']['../outside.json']='ignored'
        (self.root/'payload.json').write_text(json.dumps(data),encoding='ascii')
        with self.assertRaisesRegex(ValueError,'escapes root'):SOURCE.validate(self.root)
        self.write();(self.root/'Props/extra.json').write_text('{}',encoding='ascii')
        with self.assertRaisesRegex(ValueError,'Unlisted'):SOURCE.validate(self.root)


if __name__=='__main__':unittest.main()
