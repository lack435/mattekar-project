"""Failures that would hide a retail tree or report a bound one as unreplaced."""
import json
import tempfile
import unittest
from pathlib import Path

from tools.rendition import catalog_v1 as catalog
from tools.world_art import audit_unreplaced_scenery as audit

FIR, SNOW_FIR, ROCK, HALL, SPARKLE, TRUNK = (
    0x02000101, 0x02000102, 0x02000103, 0x02000104, 0x02000105, 0x01000106)
NEEDLES, BARK, STONE = '0x05000001', '0x05000002', '0x05000003'


def _catalog_binding(setup, slug, family=catalog.PresentationFamily.WORLD_ART,
                     rendition=catalog.Rendition.REMASTERED):
    def project(name):
        return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.SETUP,
                                catalog.AssetIdentity.project_slug(name))
    record = catalog.RecordSpec(
        payload_key=project(slug + '-payload'),
        target_key=catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.SETUP,
                                   catalog.AssetIdentity.did32(setup)),
        family=family, rendition=rendition,
        expected_class='/Script/Engine.StaticMesh', paths=(f'/Game/Test/{slug}.{slug}',),
        bundle_key=project(slug), source_hash=bytes(32), authoring_hash=bytes(32),
        recipe_id='mattekar-test-v1', recipe_revision=1,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='WorldArtSetupMeshV1', provides_contract_revision=1)
    bundle = catalog.BundleSpec(
        key=project(slug), rendition=rendition, family_mask=1 << int(family),
        members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id=record.recipe_id, recipe_revision=record.recipe_revision)
    return record, bundle


def _catalog_bytes():
    fir = _catalog_binding(FIR, 'test-fir')
    # A Classic-rendition binding of the rock must not count as a replacement.
    classic_rock = _catalog_binding(ROCK, 'test-rock', rendition=catalog.Rendition.CLASSIC)
    return catalog.build_catalog(
        [fir[0], classic_rock[0]], [fir[1], classic_rock[1]]).data


def _row(model, *, generated=0, building=0, objects=0, blocks=1, scale=(1.0, 1.0),
         terrain=None, parts=(), surfaces=(), clipmap=0, size=(1.0, 1.0, 1.0),
         has_drawing=True, effects=False):
    counts = [0] * 32
    for terrain_type, count in (terrain or {}).items():
        counts[terrain_type] = count
    return {
        'model': f'0x{model:08X}', 'kind': 'setup' if model >> 24 == 2 else 'gfxobj',
        'generated_placements': generated, 'building_placements': building,
        'object_placements': objects, 'landblock_count': blocks,
        'scale_min': scale[0], 'scale_max': scale[1], 'terrain_counts': counts,
        'parts': list(parts), 'part_count': len(parts),
        'surface_texture_ids': list(surfaces), 'texture_ids': [],
        'clipmap_surface_count': clipmap, 'has_drawing': has_drawing,
        'carries_effects': effects,
        'bounds': {'min': [0.0, 0.0, 0.0], 'max': list(size)},
    }


def _source():
    names = [f'terrain{index}' for index in range(32)]
    names[1], names[2] = 'Grassland', 'Snow'
    return {
        'schema': audit.SOURCE_SCHEMA, 'landblock_count': 4, 'terrain_names': names,
        'models': [
            _row(FIR, generated=500, terrain={1: 500}, parts=['0x01000201'],
                 surfaces=[NEEDLES, BARK], clipmap=1, size=(8.0, 8.0, 30.0)),
            _row(SNOW_FIR, generated=80, objects=2, blocks=3, scale=(0.5, 1.0),
                 terrain={2: 82}, parts=['0x01000202'], surfaces=[NEEDLES, BARK],
                 clipmap=1, size=(8.0, 8.0, 30.0)),
            _row(ROCK, generated=900, terrain={1: 900}, parts=['0x01000203'],
                 surfaces=[STONE], size=(3.0, 2.0, 1.5)),
            _row(HALL, building=4, blocks=4, parts=['0x01000204'], surfaces=[STONE],
                 size=(20.0, 12.0, 9.0)),
            _row(SPARKLE, generated=5000, terrain={2: 5000}, parts=['0x01000205'],
                 surfaces=['0x05000009'], clipmap=1, size=(0.05, 0.05, 0.0), effects=True),
            _row(TRUNK, objects=6, blocks=2, surfaces=[BARK], size=(1.0, 1.0, 12.0)),
        ],
    }


class AuditUnreplacedSceneryTests(unittest.TestCase):
    def setUp(self):
        self.bound = audit.bound_world_art_setups(_catalog_bytes())
        self.report = audit.audit(_source(), self.bound)
        self.by_model = {entry['model']: entry for entry in self.report['unreplaced']}

    def test_only_remastered_world_art_setup_bindings_count_as_replaced(self):
        self.assertEqual(self.bound, {FIR: ['test-fir']})
        self.assertNotIn(f'0x{FIR:08X}', self.by_model)
        self.assertEqual([row['model'] for row in self.report['bound_world_art_setups']],
                         [f'0x{FIR:08X}'])
        self.assertIn(f'0x{ROCK:08X}', self.by_model)

    def test_classification_and_sibling(self):
        snow_fir = self.by_model[f'0x{SNOW_FIR:08X}']
        self.assertEqual(snow_fir['category'], 'tree-or-foliage')
        self.assertEqual(snow_fir['shape'], 'tree')
        self.assertEqual(snow_fir['placements'], 82)
        self.assertEqual(snow_fir['closest_bound_sibling']['assets'], ['test-fir'])
        self.assertEqual(snow_fir['closest_bound_sibling']['shared'], 'surface-texture')
        self.assertEqual(snow_fir['dominant_terrains'][0]['terrain'], 'Snow')
        self.assertEqual(snow_fir['scale_range'], [0.5, 1.0])
        self.assertEqual(self.by_model[f'0x{ROCK:08X}']['category'], 'rock-or-prop')
        self.assertEqual(self.by_model[f'0x{HALL:08X}']['category'], 'building')
        self.assertEqual(self.by_model[f'0x{SPARKLE:08X}']['category'], 'tiny-or-effect')
        trunk = self.by_model[f'0x{TRUNK:08X}']
        self.assertEqual((trunk['kind'], trunk['category']), ('gfxobj', 'tree-or-foliage'))

    def test_ranking_puts_foliage_first_then_placements(self):
        order = [entry['model'] for entry in self.report['unreplaced']]
        self.assertEqual(order, [f'0x{SNOW_FIR:08X}', f'0x{TRUNK:08X}', f'0x{ROCK:08X}',
                                 f'0x{HALL:08X}', f'0x{SPARKLE:08X}'])
        self.assertEqual(self.report['category_counts']['tree-or-foliage'], 2)

    def test_reports_are_written_and_ascii(self):
        with tempfile.TemporaryDirectory() as directory:
            json_path, md_path = audit.write_report(self.report, Path(directory), top=2)
            written = json.loads(json_path.read_bytes())
            self.assertEqual(written['schema'], audit.REPORT_SCHEMA)
            self.assertEqual(len(written['unreplaced']), 5)
            text = md_path.read_text(encoding='ascii')
            self.assertIn(f'`0x{SNOW_FIR:08X}`', text)
            self.assertNotIn(f'`0x{ROCK:08X}`', text.split('## Top')[1])
            self.assertIn('| tree-or-foliage | 2 |', text)

    def test_wrong_source_schema_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'source.json'
            path.write_text(json.dumps({'schema': 'other', 'models': []}), encoding='ascii')
            with self.assertRaises(ValueError):
                audit.load_source(path)


if __name__ == '__main__':
    unittest.main()
