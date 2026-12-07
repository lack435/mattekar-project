"""The ACE world dump and the weenie index built from it (tools/ace_world.py). The lookup_weenie MCP tool over the
index is tested in test_lookup_weenie.py, which stays private with mcp/."""
import contextlib
import io
import json
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

from tools import ace_world

# 100 the Weeping Crossbow and 101 a recoloured variant on the same Setup, 102 a Weeping Dagger, 103 a drudge
# whose classname alone says weeping, 104 a dagger with an escaped apostrophe. Rows for 999 have no weenie row.
DUMP = '\n'.join([
    "INSERT INTO `weenie` VALUES (100,'crossbowweeping',3,'2021-01-01 00:00:00'),"
    "(101,'crossbowweepingred',3,'2021-01-01 00:00:00'),(102,'daggerweeping',6,'2021-01-01 00:00:00'),"
    "(103,'drudgeweepingsentry',10,'2021-01-01 00:00:00'),(104,'daggertusker',6,'2021-01-01 00:00:00'),"
    "(105,'quarrelsharp',5,'2021-01-01 00:00:00'),(106,'arrowcrystal',5,'2021-01-01 00:00:00');",
    "INSERT INTO `weenie_properties_d_i_d` VALUES (1,100,1,33558299),(2,100,8,100676650),(3,101,1,33558299),"
    "(4,101,6,67111919),(5,102,1,33558300),(6,103,1,33554433),(7,999,1,33558299),(8,100,2,150994945),(9,100,22,872415275);",
    "INSERT INTO `weenie_properties_int` VALUES (1,100,1,256),(2,101,1,256),(3,101,3,14),(4,102,1,1),"
    "(5,103,1,16),(6,100,19,500),(7,100,50,2),(8,105,50,2),(9,105,158,2),(10,105,159,47),(11,105,160,250),"
    "(12,106,50,8);",
    "INSERT INTO `weenie_properties_string` VALUES (1,100,1,'Weeping Crossbow'),(2,101,1,'Weeping Crossbow'),"
    "(3,102,1,'Weeping Dagger'),(4,103,1,'Drudge Sentry'),(5,104,1,'Tusker\\'s Dagger'),"
    "(6,100,16,'a long weeping description');",
    "INSERT INTO `weenie_properties_float` VALUES (1,101,12,0.5),(2,101,1,1e-05),(3,100,12,1);",
]) + '\n'


def write_dump(folder, version='v0.9.296', text=DUMP):
    path = folder / f'ACE-World-Database-{version}.sql'
    path.write_text(text, encoding='utf-8')
    return path


class AceWorldTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def wcids(self, **filters):
        weenies, _, _ = ace_world.load_index(self.folder)
        return [weenie['wcid'] for weenie in ace_world.search(weenies, **filters)]

    def test_weenies_carry_their_setup_icon_and_palette_defaults(self):
        weenies = {weenie['wcid']: weenie for weenie in ace_world.parse_weenies(write_dump(self.folder))}
        self.assertEqual(sorted(weenies), [100, 101, 102, 103, 104, 105, 106])  # 999 has no weenie row
        self.assertEqual(weenies[100], {'wcid': 100, 'classname': 'crossbowweeping', 'weenie_type': 3,
                                        'setup': 0x02000F1B, 'icon': 0x0600342A, 'item_type': 256,
                                        'name': 'Weeping Crossbow', 'shade': 1.0, 'ammo_type': 2,
                                        'script_table': 0x3400002B})
        self.assertEqual(weenies[101]['palette_base'], 0x04000BEF)
        self.assertEqual(weenies[101]['palette_template'], 14)
        self.assertEqual(weenies[101]['shade'], 0.5)
        self.assertEqual(weenies[104]['name'], "Tusker's Dagger")
        self.assertEqual(ace_world.describe(weenies[100])['setup'], '0x02000F1B')
        self.assertEqual(ace_world.describe(weenies[100])['script_table'], '0x3400002B')
        self.assertEqual(ace_world.describe(weenies[100])['ammo'], ['bolt'])
        self.assertEqual((weenies[105]['wield_requirements'], weenies[105]['wield_skill_type'],
                          weenies[105]['wield_difficulty']), (2, 47, 250))

    def test_spells_that_launch_a_projectile_name_it_and_its_spread(self):
        dump = self.folder / 'ACE-World-Database-v0.9.296.sql'
        dump.write_text('\n'.join([
            "CREATE TABLE `spell` (",
            "  `id` int(10) unsigned NOT NULL,",
            "  `name` text NOT NULL,",
            "  `e_Type` int(10) DEFAULT NULL,",
            "  `wcid` int(10) unsigned DEFAULT NULL,",
            "  `num_Projectiles` int(10) DEFAULT NULL,",
            "  `spread_Angle` float DEFAULT NULL,",
            "  `dims_Origin_X` float DEFAULT NULL,",
            "  `dims_Origin_Y` float DEFAULT NULL,",
            "  `dims_Origin_Z` float DEFAULT NULL,",
            "  PRIMARY KEY (`id`)",
            ") ENGINE=InnoDB;",
            "INSERT INTO `spell` VALUES (5,'Heal Other I',NULL,NULL,NULL,NULL,NULL,NULL,NULL),"
            "(27,'Flame Bolt I',16,1499,1,0,1,1,1),(1785,'Cassius\\' Ring of Fire, Again',16,7270,9,360,9,1,1.5);",
        ]) + '\n', encoding='utf-8')
        spells = ace_world.parse_spell_projectiles(dump)
        self.assertEqual(sorted(spells), [27, 1785])  # Heal Other launches nothing
        self.assertEqual(spells[1785], {'name': "Cassius' Ring of Fire, Again", 'wcid': 7270, 'num_projectiles': 9,
                                        'spread_angle': 360, 'dims': [9, 1, 1.5], 'damage_type': 16})

    def test_a_launcher_fires_the_ammo_sharing_its_type(self):
        weenies = ace_world.parse_weenies(write_dump(self.folder))
        by_wcid = {weenie['wcid']: weenie for weenie in weenies}
        self.assertEqual([weenie['wcid'] for weenie in ace_world.launchers_for(weenies, by_wcid[105])], [100])
        # A crystal arrow: no crystal bow in this dump.
        self.assertEqual(ace_world.launchers_for(weenies, by_wcid[106]), [])

    def test_a_setup_name_or_wcid_finds_weenies_and_filters_combine(self):
        write_dump(self.folder)
        self.assertEqual(self.wcids(setup=0x02000F1B), [100, 101])
        self.assertEqual(self.wcids(name='WEEPING'), [100, 101, 102, 103])  # 103 by its classname
        self.assertEqual(self.wcids(name='weeping', setup=0x02000F1C), [102])
        self.assertEqual(self.wcids(wcid=104), [104])
        self.assertEqual(self.wcids(name='nothing like it'), [])

    def test_the_index_is_built_once_and_rebuilt_for_a_newer_dump(self):
        write_dump(self.folder)
        self.assertTrue(ace_world.load_index(self.folder)[2])
        self.assertFalse(ace_world.load_index(self.folder)[2])
        index = json.loads((self.folder / ace_world.INDEX_NAME).read_text(encoding='utf-8'))
        self.assertEqual(index['source'], 'ACE-World-Database-v0.9.296.sql')
        with zipfile.ZipFile(self.folder / 'ACE-World-Database-v0.9.300.sql.zip', 'w') as archive:
            archive.writestr('ACE-World-Database-v0.9.300.sql', DUMP.replace("'Weeping Crossbow'", "'Sad Crossbow'"))
        weenies, source, rebuilt = ace_world.load_index(self.folder)
        self.assertEqual((source, rebuilt), ('ACE-World-Database-v0.9.300.sql', True))
        self.assertEqual(ace_world.search(weenies, wcid=100)[0]['name'], 'Sad Crossbow')

    def test_a_missing_dump_names_what_to_download_and_downloads_nothing(self):
        with self.assertRaises(ace_world.DumpMissing) as caught:
            ace_world.load_index(self.folder)
        self.assertIn('py -m tools.ace_world fetch', str(caught.exception))
        self.assertEqual(list(self.folder.iterdir()), [])

    def test_the_dump_is_extracted_from_its_downloaded_zip_once(self):
        with zipfile.ZipFile(self.folder / 'ACE-World-Database-v1.sql.zip', 'w') as archive:
            archive.writestr('ACE-World-Database-v1.sql', 'dump')
        self.assertEqual(ace_world.find_dump(self.folder).read_text(encoding='utf-8'), 'dump')
        self.assertEqual(sorted(path.name for path in self.folder.iterdir()),
                         ['ACE-World-Database-v1.sql', 'ACE-World-Database-v1.sql.zip'])
        # Once extracted, the extracted dump is used rather than extracting again.
        self.assertEqual(ace_world.find_dump(self.folder).suffix, '.sql')

    def test_a_newer_download_replaces_an_older_extracted_dump(self):
        write_dump(self.folder, text='old')
        with zipfile.ZipFile(self.folder / 'ACE-World-Database-v0.9.300.sql.zip', 'w') as archive:
            archive.writestr('ACE-World-Database-v0.9.300.sql', 'new')
        self.assertEqual(ace_world.find_dump(self.folder).read_text(encoding='utf-8'), 'new')

    def test_a_broken_download_is_a_value_error(self):
        (self.folder / 'ACE-World-Database-v1.sql.zip').write_bytes(b'not a zip')
        with self.assertRaisesRegex(ValueError, 'download it again'):
            ace_world.find_dump(self.folder)



def zipped(version, text=DUMP, member=None):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, 'w') as archive:
        archive.writestr(member or f'ACE-World-Database-{version}.sql', text)
    return buffer.getvalue()


class FetchTest(unittest.TestCase):
    """The fetch over a fake GitHub: the latest-release listing and the asset downloads, no network."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.downloads = []
        self.release('v0.9.296', zipped('v0.9.296'))

    def release(self, version, payload, listed_size=None):
        self.asset = {'name': f'ACE-World-Database-{version}.sql.zip', 'size': listed_size or len(payload),
                      'browser_download_url': f'https://example.invalid/{version}.zip'}
        self.payload = payload

    def open(self, url):
        if url == ace_world.LATEST_RELEASE:
            return io.BytesIO(json.dumps({'tag_name': 'v', 'assets': [
                {'name': 'notes.txt', 'size': 1, 'browser_download_url': 'x'}, self.asset]}).encode())
        self.downloads.append(url)
        return io.BytesIO(self.payload)

    def fetch(self):
        with mock.patch.object(ace_world, '_open', self.open):
            return ace_world.fetch(self.folder, log=lambda line: None)

    def test_the_latest_dump_is_downloaded_once_and_indexed(self):
        self.assertEqual(self.fetch(), 'ACE-World-Database-v0.9.296.sql')
        self.assertTrue((self.folder / ace_world.INDEX_NAME).is_file())
        self.fetch()
        self.assertEqual(self.downloads, ['https://example.invalid/v0.9.296.zip'])

    def test_a_newer_release_replaces_the_older_dump(self):
        self.fetch()
        self.release('v0.9.300', zipped('v0.9.300', DUMP.replace("'Weeping Crossbow'", "'Sad Crossbow'")))
        self.assertEqual(self.fetch(), 'ACE-World-Database-v0.9.300.sql')
        self.assertEqual(sorted(path.name for path in self.folder.iterdir()),
                         ['ACE-World-Database-v0.9.300.sql', 'ACE-World-Database-v0.9.300.sql.zip',
                          ace_world.INDEX_NAME])
        weenies, _, _ = ace_world.load_index(self.folder)
        self.assertEqual(ace_world.search(weenies, wcid=100)[0]['name'], 'Sad Crossbow')

    def test_a_short_or_broken_download_leaves_nothing_behind(self):
        self.release('v0.9.296', zipped('v0.9.296'), listed_size=10 ** 6)
        with self.assertRaisesRegex(ValueError, 'the release lists'):
            self.fetch()
        self.release('v0.9.296', b'not a zip')
        with self.assertRaises(ValueError):
            self.fetch()
        # A zip whose only dump sits behind a Windows separator would install, fail to extract, and then look
        # current to every later fetch. Windows' zipfile reads a backslash as '/', so this bites (and this
        # case tests anything) only off Windows, as on the Linux CI.
        self.release('v0.9.296', zipped('v0.9.296', member='sub\\ACE-World-Database-v0.9.296.sql'))
        with self.assertRaisesRegex(ValueError, 'top level'):
            self.fetch()
        self.assertEqual(list(self.folder.iterdir()), [])

    def test_the_command_reports_a_failed_fetch_and_exits_nonzero(self):
        def offline(url):
            raise OSError('network unreachable')
        with mock.patch.object(ace_world, '_open', offline),                 contextlib.redirect_stderr(io.StringIO()) as error:
            self.assertEqual(ace_world.main(['fetch']), 1)
        self.assertIn('network unreachable', error.getvalue())


if __name__ == '__main__':
    unittest.main()
