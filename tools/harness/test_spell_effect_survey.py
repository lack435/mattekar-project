"""tools/spell_effect_survey.py (#4742 S0): families, projectile shapes, script emitters and the windup stages, on a
small export the test builds."""
import tempfile
import unittest
from pathlib import Path

from tools import spell_effect_survey as survey


def program(operations):
    return {'operations': operations}


def create(emitter, frame=None):
    operation = {'op': 'create', 'emitter_info': emitter}
    if frame is not None:
        operation['frame_index'] = frame
    return operation


PROGRAMS = {
    'scripts': {
        '0x33000001': program([create('0x32000001'), {'op': 'call_pes', 'script': '0x33000002'}]),
        # Calls itself back: the walk must stop.
        '0x33000002': program([create('0x32000002'), {'op': 'call_pes', 'script': '0x33000001'}]),
        '0x33000003': program([create('0x32000003')]),
        '0x33000004': program([create('0x32000002')]),
    },
    'script_tables': {
        survey.PLAYER_TABLE: {'entries': [
            {'script_type': 26, 'candidates': [{'mod': 0, 'script': '0x33000001'}, {'mod': 1, 'script': '0x33000003'}]},
            # LevelUp is no spell's effect, and creates a spell emitter too.
            {'script_type': 138, 'candidates': [{'mod': 1, 'script': '0x33000004'}]},
        ]},
    },
    'setups': {'0x02000001': {'default_script': '0x33000003'}},
    'animations': {'0x03000001': {'operations': [create('0x32000010', 0), create('0x32000011', 10),
                                                 create('0x32000012', 30)]}},
    'emitter_infos': {},
    'meshes': {},
}


def windup(level, high_frame):
    return {'kind': 'link', 'from': survey.MAGIC_READY, 'to': f'0x{0x1000006F + level - 1:08X}',
            'anims': [{'anim': '0x03000001', 'low_frame': 0, 'high_frame': high_frame, 'framerate': 24.0},
                      {'anim': '0x03000001', 'low_frame': 0, 'high_frame': high_frame, 'framerate': -30.0}]}


class SpellEffectSurveyTest(unittest.TestCase):
    def test_coloured_types_share_a_family_and_tint_it(self):
        self.assertEqual(survey.family_of(survey.type_id('AttribUpPurple')), ('Attrib Up', 'Purple'))
        self.assertEqual(survey.family_of(survey.type_id('healthdownvoid')), ('Health Down', 'Void'))
        self.assertEqual(survey.family_of(survey.type_id('SwapHealth_Red_To_Blue')), ('SwapHealth', 'Red->Blue'))
        self.assertEqual(survey.family_of(survey.type_id('DispelLife')), ('Dispel', 'Life'))
        self.assertEqual(survey.family_of(survey.type_id('LayingofHands')), ('LayingofHands', None))
        # The names run 0..173 in the client's order.
        self.assertEqual((survey.type_id('AttribUpRed'), survey.type_id('LevelUp'),
                          survey.type_id('DirtyFightingDamageOverTime')), (6, 138, 173))

    def test_families_count_every_effect_a_spell_plays(self):
        spells = [{'school': 4, 'caster_effect': 0, 'target_effect': 26},
                  {'school': 4, 'caster_effect': 0, 'target_effect': 24},
                  {'school': 2, 'caster_effect': 16, 'target_effect': 31}]
        found = survey.families(spells)
        self.assertEqual(found['Skill Up']['types'], {26: 'Blue', 24: 'Green'})
        self.assertEqual(found['Skill Up']['spells'], 2)
        self.assertEqual(sorted(found), ['Attrib Up', 'Health Up', 'Skill Up'])

    def test_a_projectile_spell_is_a_ring_a_wall_a_volley_or_one(self):
        self.assertEqual(survey.shape_of({'num_projectiles': 9, 'spread_angle': 360, 'dims': [9, 1, 1]}), 'ring')
        self.assertEqual(survey.shape_of({'num_projectiles': 5, 'spread_angle': 0, 'dims': [5, 1, 1]}), 'wall')
        self.assertEqual(survey.shape_of({'num_projectiles': 3, 'spread_angle': 20, 'dims': [1, 1, 1]}), 'volley')
        self.assertEqual(survey.shape_of({'num_projectiles': 1, 'spread_angle': 0, 'dims': [1, 1, 1]}), 'single')
        self.assertEqual(survey.shape_of({'num_projectiles': None, 'spread_angle': None, 'dims': None}), 'single')

    def test_a_script_creates_its_emitters_and_those_of_the_scripts_it_calls(self):
        self.assertEqual(survey.script_emitters(PROGRAMS, '0x33000001'), {'0x32000001', '0x32000002'})
        self.assertEqual(survey.script_emitters(PROGRAMS, '0x3300FFFF'), set())

    def test_emitters_other_effects_also_create_are_shared(self):
        spell, shared = survey.shared_emitters(PROGRAMS, {26})
        self.assertEqual(spell, {'0x32000001', '0x32000002', '0x32000003'})
        # 0x32000002 by LevelUp's script, 0x32000003 by a Setup's DefaultScript.
        self.assertEqual(shared, {'0x32000002', '0x32000003'})

    def test_each_windup_level_reaches_further_into_its_animation(self):
        inputs = survey.Inputs([], PROGRAMS, {survey.PLAYER_MOTIONS: [windup(1, 8), windup(2, 15), windup(3, 30),
                                                                     {'kind': 'cycle', 'key': '0x00490031',
                                                                      'anims': [{'anim': '0x03000001'}]}]}, {}, {})
        self.assertEqual(survey.windup_stages(inputs), [
            ('MagicPowerUp01', 8, ['0x32000010']),
            ('MagicPowerUp02', 15, ['0x32000010', '0x32000011']),
            ('MagicPowerUp03', 30, ['0x32000010', '0x32000011', '0x32000012'])])
        self.assertEqual(survey.gestures(inputs), [('MagicHeal', ['0x32000010', '0x32000011', '0x32000012'])])

    def test_a_casting_row_stages_each_windup_emitter_where_it_first_appears(self):
        clip = {'anim': '0x03000001', 'low_frame': 0, 'high_frame': 0}
        inputs = survey.Inputs([], PROGRAMS, {survey.PLAYER_MOTIONS: [
            windup(1, 8), windup(2, 15), windup(3, 30),
            # MagicBlast plays frame 0 only: its emitter is the hand trail every cast gesture shares.
            {'kind': 'cycle', 'key': '0x0049002B', 'anims': [clip]}]}, {}, {})
        row = survey.casting_row(inputs, 'windup')
        self.assertEqual(row['hands'], ['0x32000010'])
        # The hand trail is no stage; the others are staged where their windup first reaches them.
        self.assertEqual(row['stages'], {'0x32000011': {'stage': 2, 'set': 'white'},
                                         '0x32000012': {'stage': 3, 'set': 'white'}})
        self.assertTrue(row['system'].endswith('/NS_AcSpellWindup.NS_AcSpellWindup'))
        # The windup animation, to the furthest frame any stage reaches.
        self.assertEqual(row['animations'], {'0x03000001': 30})

    def test_each_clip_plays_only_its_own_frames(self):
        clip = {'anim': '0x03000001'}
        # A clip to the end keeps its last hook beside a short one; a clip from frame 10 skips frame 0's.
        self.assertEqual(survey.played_emitters(PROGRAMS, [{**clip, 'low_frame': 0, 'high_frame': 8},
                                                           {**clip, 'low_frame': 25, 'high_frame': -1}]),
                         ['0x32000010', '0x32000012'])
        self.assertEqual(survey.played_emitters(PROGRAMS, [{**clip, 'low_frame': 10, 'high_frame': 20}]),
                         ['0x32000011'])
        # A gesture is the link from Ready into its action (the first frames), then its cycle (the rest).
        inputs = survey.Inputs([], PROGRAMS, {survey.PLAYER_MOTIONS: [
            {'kind': 'link', 'from': survey.MAGIC_READY, 'to': '0x4000002B',
             'anims': [{**clip, 'low_frame': 0, 'high_frame': 5}]},
            {'kind': 'cycle', 'key': '0x0049002B', 'anims': [{**clip, 'low_frame': 20, 'high_frame': -1}]}]},
            {}, {})
        self.assertEqual(survey.gestures(inputs), [('MagicBlast', ['0x32000010', '0x32000012'])])


    def test_a_projectile_row_names_its_flight_and_impact_emitters_by_level(self):
        programs = {
            'scripts': {'0x33000010': program([create('0x32000020')]), '0x33000011': program([create('0x32000021')]),
                        '0x33000012': program([create('0x32000022')]),
                        # The same emitter at two levels keeps the lower.
                        '0x33000013': program([create('0x32000020')])},
            'script_tables': {'0x34000005': {'entries': [
                {'script_type': survey.LAUNCH, 'candidates': [{'mod': 0, 'script': '0x33000010'},
                                                              {'mod': 0.5, 'script': '0x33000011'},
                                                              {'mod': 1, 'script': '0x33000013'}]},
                {'script_type': survey.EXPLODE, 'candidates': [{'mod': 0.5, 'script': '0x33000012'}]},
                # A collision script is neither flight nor impact.
                {'script_type': 90, 'candidates': [{'mod': 1, 'script': '0x33000010'}]}]}},
            'setups': {}, 'animations': {}, 'emitter_infos': {}, 'meshes': {}}
        inputs = survey.Inputs([], programs, {}, {1499: {'wcid': 1499, 'name': 'Flame Bolt', 'setup': 0x0200040D,
                                                         'script_table': 0x34000005}},
                               {27: {'name': 'Flame Bolt I', 'wcid': 1499}})
        self.assertEqual(survey.matching_projectiles(inputs, 'flame'), [1499])
        row = survey.projectile_row(inputs, [1499], 'firebolt')
        self.assertEqual(row['setups'], ['0x0200040D'])
        self.assertEqual(row['flight'], {'0x32000020': 0, '0x32000021': 0.5})
        self.assertEqual(row['impact'], {'0x32000022': 0.5})
        self.assertTrue(row['system'].endswith('/NS_AcSpellFirebolt.NS_AcSpellFirebolt'))
        self.assertTrue(row['impact_system'].endswith('/NS_AcSpellFireboltImpact.NS_AcSpellFireboltImpact'))


    def test_an_element_keeps_only_the_weenies_that_deal_it(self):
        # Two weenies named Flame Bolt: one deals fire, the other pierce (a creature's curse).
        weenies = {1499: {'wcid': 1499, 'name': 'Flame Bolt'}, 22079: {'wcid': 22079, 'name': 'Flame Bolt'}}
        projectiles = {27: {'name': 'Flame Bolt I', 'wcid': 1499, 'damage_type': 16},
                       4000: {'name': "Priest's Curse", 'wcid': 22079, 'damage_type': 2}}
        inputs = survey.Inputs([], {}, {}, weenies, projectiles)
        self.assertEqual(survey.matching_projectiles(inputs, 'flame bolt'), [1499, 22079])
        self.assertEqual(survey.matching_projectiles(inputs, 'flame bolt', 'fire'), [1499])
        # One element's row carries its colour; a row of mixed elements carries none.
        self.assertEqual(survey.projectile_row(inputs, [1499], 'firebolt')['colour'], survey.ELEMENT_COLOURS['fire'])
        self.assertNotIn('colour', survey.projectile_row(inputs, [1499, 22079], 'mixed'))
        self.assertEqual(survey.matching_projectiles(inputs, '22079', 'pierce'), [22079])

    def test_a_family_row_tints_each_colour_and_keeps_the_lowest_level(self):
        red, blue = survey.type_id('AttribUpRed'), survey.type_id('AttribUpBlue')
        spells = [{'name': 'Strength Other I', 'school': 4, 'caster_effect': 0, 'target_effect': red},
                  {'name': 'Focus Other I', 'school': 4, 'caster_effect': 0, 'target_effect': blue},
                  {'name': 'Heal Self I', 'school': 2, 'caster_effect': 0, 'target_effect': 31}]
        programs = {'scripts': {}, 'setups': {}, 'animations': {}, 'emitter_infos': {}, 'meshes': {},
                    'script_tables': {
                        '0x34000004': {'entries': [
                            {'script_type': red, 'candidates': [{'mod': 0, 'script': '0x3300007A'},
                                                                {'mod': 0.5, 'script': '0x33000046'}]},
                            {'script_type': blue, 'candidates': [{'mod': 1, 'script': '0x3300002C'},
                                                                 {'mod': 0, 'script': '0x00000000'}]},
                            {'script_type': 31, 'candidates': [{'mod': 0, 'script': '0x33000099'}]}]},
                        # A creature's table plays the red script at a higher threshold: the lowest is kept.
                        '0x34000021': {'entries': [
                            {'script_type': red, 'candidates': [{'mod': 1, 'script': '0x3300007A'}]}]}}}
        row = survey.family_row(survey.Inputs(spells, programs, {}, {}, {}), 'Attrib Up', 'attribup')
        self.assertEqual(row['scripts'], {'0x3300002C': {'level': 1, 'tint': survey.TINTS['Blue']},
                                          '0x33000046': {'level': 0.5, 'tint': survey.TINTS['Red']},
                                          '0x3300007A': {'level': 0, 'tint': survey.TINTS['Red']}})
        self.assertEqual(row['types'], ['AttribUpBlue', 'AttribUpRed'])
        self.assertTrue(row['system'].endswith('/SpellAuras/NS_AcSpellAttribup.NS_AcSpellAttribup'))

    def test_a_family_row_takes_its_tint_from_the_texture_retail_draws(self):
        from PIL import Image
        red, blue = survey.type_id('AttribUpRed'), survey.type_id('AttribUpBlue')
        spells = [{'name': 'Strength Other I', 'school': 4, 'caster_effect': 0, 'target_effect': red},
                  {'name': 'Focus Other I', 'school': 4, 'caster_effect': 0, 'target_effect': blue}]

        def emitter(software, hardware, cap, every, life, initial=0):
            return {'gfx_id': software, 'hw_gfx_id': hardware, 'max_particles': cap, 'emitter_type': 1,
                    'birthrate': every, 'lifespan': life, 'initial_particles': initial}
        programs = {'setups': {}, 'animations': {},
                    'scripts': {'0x33000046': program([create('0x32000001'), create('0x32000002')]),
                                '0x3300002C': program([create('0x32000003'), create('0x32000004')])},
                    # The swarm: twenty a second for two seconds, thirty at most in the air.
                    'emitter_infos': {'0x32000001': emitter('0x01000001', '0x01000002', 30, 0.05, 2),
                                      # A flash beside it with room for a hundred, but two or three in the air at
                                      # once: its cap is the larger, yet it is not the script's colour.
                                      '0x32000002': emitter('0x01000001', '0x01000003', 100, 1.0, 0.5, 2),
                                      # Its hardware texture is not in the dump.
                                      '0x32000003': emitter('0x01000001', '0x01000004', 60, 0.05, 2),
                                      # No cap: it draws nothing, so its (white) texture colours nothing.
                                      '0x32000004': emitter('0x01000001', '0x01000003', 0, 0.05, 2, 50)},
                    # The software GfxObj's texture (green here) is never drawn.
                    'meshes': {'0x01000001': {'tex': '0x06000001'}, '0x01000002': {'tex': '0x06000002'},
                               '0x01000003': {'tex': '0x06000003'}, '0x01000004': {'tex': '0x06000004'}},
                    'script_tables': {'0x34000004': {'entries': [
                        {'script_type': red, 'candidates': [{'mod': 0.5, 'script': '0x33000046'}]},
                        {'script_type': blue, 'candidates': [{'mod': 1, 'script': '0x3300002C'}]}]}}}
        with tempfile.TemporaryDirectory() as scratch:
            textures = Path(scratch)
            Image.new('RGBA', (4, 4), (0, 255, 0, 255)).save(textures / '06000001.png')
            # A dim orange-red middle in a black, mostly transparent sprite: its colour at full brightness.
            sprite = Image.new('RGBA', (4, 4), (0, 0, 0, 0))
            sprite.putpixel((1, 1), (128, 64, 0, 255))
            sprite.putpixel((2, 2), (128, 64, 0, 128))
            sprite.putpixel((3, 3), (0, 0, 0, 255))
            sprite.save(textures / '06000002.png')
            Image.new('RGBA', (4, 4), (255, 255, 255, 255)).save(textures / '06000003.png')
            row = survey.family_row(survey.Inputs(spells, programs, {}, {}, {}), 'Attrib Up', 'attribup', textures)
            # The script whose texture the dump lacks is the one a caller is warned about.
            self.assertEqual(survey.guessed_tints(programs, row, textures), ['0x3300002C'])
            self.assertEqual(survey.describe_emitter({**programs, 'emitter_infos': {'0x32000001': {
                **programs['emitter_infos']['0x32000001'], 'particle_type': 5, 'start_scale': 1, 'final_scale': 0,
                'start_trans': 0, 'final_trans': 1}}},
                '0x32000001').rsplit('; ', 1)[1], 'gfx 0x01000002 texture 0x06000002')
            # A sprite's texture by default; on real geometry (not a billboard) it is what a player reads first,
            # however few of it there are: a ward's plates before its stars.
            solid = {**programs, 'meshes': {**programs['meshes'], '0x01000003': {'tex': '0x06000003', 'billboard': False}}}
            plates = survey.family_row(survey.Inputs(spells, solid, {}, {}, {}), 'Attrib Up', 'attribup', textures)
            # Plates retail lays over the picture instead of adding to it (an Armor ward's charcoal) keep their
            # texture's colour as it is: at full brightness it would be called white.
            Image.new('RGBA', (4, 4), (53, 53, 53, 255)).save(textures / '06000005.png')
            laid = {**programs, 'meshes': {**programs['meshes'], '0x01000003': {
                'tex': '0x06000005', 'billboard': False, 'additive': False}}}
            dark = survey.family_row(survey.Inputs(spells, laid, {}, {}, {}), 'Attrib Up', 'attribup', textures)
            # Its blend is the chosen texture's own. A sparse flash of the same tint (another grey, here), added as
            # light and earlier by its id, does not make the plates light; nor does an emitter that draws nothing.
            Image.new('RGBA', (4, 4), (200, 200, 200, 255)).save(textures / '06000006.png')
            crowded = {**laid, 'meshes': {**laid['meshes'], '0x01000002': {'tex': '0x06000006', 'additive': True},
                                          '0x01000000': {'tex': '0x06000005', 'additive': True}},
                       'emitter_infos': {**laid['emitter_infos'],
                                         '0x32000001': emitter('0x01000001', '0x01000002', 2, 1.0, 0.5, 2),
                                         '0x32000000': emitter('0x01000001', '0x01000000', 0, 0.05, 2, 50)},
                       'scripts': {**laid['scripts'], '0x33000046': program([
                           create('0x32000000'), create('0x32000001'), create('0x32000002')])}}
            still_dark = survey.family_row(survey.Inputs(spells, crowded, {}, {}, {}), 'Attrib Up', 'attribup',
                                           textures)
        self.assertEqual(still_dark['scripts']['0x33000046'], {'level': 0.5, 'tint': '#353535', 'blend': 'over'})
        self.assertEqual(dark['scripts']['0x33000046'],
                         {'level': 0.5, 'tint': '#353535', 'blend': 'over', 'tint2': '#FF8000'})
        # The script's second colour rides along: the flash's white beside the swarm's orange.
        self.assertEqual(row['scripts'], {'0x33000046': {'level': 0.5, 'tint': '#FF8000', 'tint2': '#FFFFFF'},
                                          '0x3300002C': {'level': 1, 'tint': survey.TINTS['Blue']}})
        self.assertEqual(plates['scripts']['0x33000046'], {'level': 0.5, 'tint': '#FFFFFF', 'tint2': '#FF8000'})

    def test_a_texture_says_how_its_hue_varies(self):
        from PIL import Image
        with tempfile.TemporaryDirectory() as scratch:
            # One hue (a red, some of it dim): no accent, no drift.
            plain = Image.new('RGB', (10, 10), (200, 0, 0))
            plain.putpixel((0, 0), (90, 0, 0))
            plain.save(Path(scratch) / 'plain.png')
            # A green, a fifth of it turned toward cyan (30 degrees), with two red flecks and some black between.
            varied = Image.new('RGB', (10, 10), (0, 200, 0))
            for x in range(10):
                varied.putpixel((x, 0), (0, 200, 100))
                varied.putpixel((x, 1), (0, 200, 100))
                varied.putpixel((x, 9), (0, 0, 0))
            varied.putpixel((0, 5), (220, 0, 0))
            varied.putpixel((1, 5), (220, 0, 0))
            varied.save(Path(scratch) / 'varied.png')
            # What a texture hides says nothing of it: a red with blue under its transparent half is a plain red.
            hidden = Image.new('RGBA', (10, 10), (200, 0, 0, 255))
            for x in range(10):
                for y in range(5):
                    hidden.putpixel((x, y), (0, 0, 220, 0))
            hidden.save(Path(scratch) / 'hidden.png')
            self.assertEqual(survey.texture_variety(Path(scratch) / 'hidden.png'), (None, 0))
            self.assertEqual(survey.texture_variety(Path(scratch) / 'plain.png'), (None, 0))
            accent, drift = survey.texture_variety(Path(scratch) / 'varied.png')
            self.assertEqual(survey.texture_variety(Path(scratch) / 'missing.png'), (None, 0))
        self.assertEqual(accent, '#FF0000')
        # The texture's own colour sits a little toward the turned part, so the turn from it is a little under 30.
        self.assertTrue(20 <= drift <= 30, drift)

    def test_an_emitter_counts_for_the_particles_it_has_in_the_air(self):
        room = {'max_particles': 100, 'lifespan': 2, 'initial_particles': 4}
        # Twenty a second for two seconds on top of its first four; then its cap, then its total.
        self.assertEqual(survey.emitter_population({**room, 'emitter_type': 1, 'birthrate': 0.05}), 44)
        self.assertEqual(survey.emitter_population({**room, 'emitter_type': 1, 'birthrate': 0.01}), 100)
        self.assertEqual(survey.emitter_population({**room, 'emitter_type': 1, 'birthrate': 0.05,
                                                    'total_particles': 10}), 10)
        # At its start only: the four, whatever room it has.
        self.assertEqual(survey.emitter_population({**room, 'emitter_type': 0, 'birthrate': 0.05}), 4)
        # By distance moved, or every tick: its cap is all there is to go on.
        self.assertEqual(survey.emitter_population({**room, 'emitter_type': 2, 'birthrate': 0.05}), 100)
        self.assertEqual(survey.emitter_population({**room, 'emitter_type': 1, 'birthrate': 0}), 100)
        # With no cap it draws nothing, whatever it would start with.
        self.assertEqual(survey.emitter_population({**room, 'max_particles': 0, 'emitter_type': 0}), 0)
        self.assertEqual(survey.emitter_population({**room, 'max_particles': 0, 'emitter_type': 1,
                                                    'birthrate': 0.05}), 0)

    def test_the_wake_table_names_every_projectile_and_keeps_tuned_wakes(self):
        inputs = survey.Inputs(spells=[], programs={}, motions={}, weenies={},
                               projectiles={64: {'wcid': 1634, 'damage_type': 4}, 97: {'wcid': 1636, 'damage_type': 1},
                                            27: {'wcid': 1499, 'damage_type': 16}})
        tuned = {'elements': {'blunt': {'strength': 1.6, 'reach_cm': 500, 'spread': 0.8}}}
        table = survey.wake_table(inputs, tuned)
        self.assertEqual(table['projectiles'], {'1499': 'fire', '1634': 'blunt', '1636': 'slash'})
        self.assertEqual(table['elements']['blunt'], tuned['elements']['blunt'])
        self.assertEqual(table['elements']['slash'], survey.WAKE_ELEMENTS['slash'])
        self.assertEqual(sorted(table['elements']), ['blunt', 'fire', 'slash'])


if __name__ == '__main__':
    unittest.main()
