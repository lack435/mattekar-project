"""An item payload's registrations.json row (tools/items/pipeline.py registration_row): the batch and the authored
finishes (#3207) a refit, a candidate or a first payload carries over, and --finish-surface's grammar."""
import unittest

from tools.items import pipeline

STAFF = '0x02001163'


class ItemRegistrationRowTest(unittest.TestCase):
    def test_a_finish_is_authored_and_kept_by_a_refit(self):
        row = pipeline.registration_row(STAFF, 'repugnant-staff', 'batch-11',
                                        pipeline.parse_finishes(['0x08000a6a=fullbright']), ({}, {}, {}))
        self.assertEqual(row, {'setup_id': STAFF, 'directory': 'repugnant-staff', 'batch': 'batch-11',
                               'finishes': {'0x08000A6A': 'fullbright'}})
        refit = pipeline.registration_row(STAFF, 'repugnant-staff', '', {}, (row, row, {}))
        self.assertEqual(refit, row)

    def test_retail_drops_an_authored_finish(self):
        row = {'setup_id': STAFF, 'directory': 'repugnant-staff', 'finishes': {'0x08000A6A': 'fullbright'}}
        refit = pipeline.registration_row(STAFF, 'repugnant-staff', '',
                                          pipeline.parse_finishes(['0x08000A6A=retail']), (row, row, {}))
        self.assertNotIn('finishes', refit)

    def test_a_candidate_takes_its_accepted_payloads_finishes(self):
        accepted = {'setup_id': STAFF, 'directory': 'repugnant-staff', 'batch': 'batch-11',
                    'finishes': {'0x08000A6A': 'fullbright'}}
        candidate = pipeline.registration_row(STAFF, 'repugnant-staff', '', {}, ({}, accepted, {}))
        self.assertEqual(candidate['finishes'], {'0x08000A6A': 'fullbright'})
        self.assertEqual(candidate['batch'], 'batch-11')

    def test_only_known_finishes_on_retail_surfaces_parse(self):
        for value in ('0x08000A6A=glow', '0x02001163=fullbright', '0x08000A6A', 'wood=fullbright'):
            with self.assertRaises(SystemExit):
                pipeline.parse_finishes([value])


if __name__ == '__main__':
    unittest.main()
