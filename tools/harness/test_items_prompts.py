"""Remastered item imagegen prompts (tools/items/prompts.py): what each visual tier carries."""
import unittest

from tools.items import prompts

SWORD = {
    'name': 'Long Sword', 'view': 'front',
    'description': 'A straight double-edged steel blade and a brass crossguard.',
    'signature': 'a crossguard with flared terminals',
    'proportions': 'the blade is about four fifths of the overall length',
    'primary': 'a straight double-edged blade',
    'grip': 'the one-hand grip',
    'colours': 'bright steel blade, brass-yellow crossguard',
}


class ItemPromptTest(unittest.TestCase):
    def test_common_tier_carries_the_signature_and_holds_the_outline(self):
        text = prompts.build(SWORD, 'common')
        self.assertIn('Signature: a crossguard with flared terminals.', text)
        self.assertIn('the blade is about four fifths of the overall length', text)
        self.assertIn('Keep the one-hand grip exactly where it is', text)
        self.assertIn('bright steel blade, brass-yellow crossguard', text)
        self.assertNotIn('room around it', text)

    def test_endgame_tier_breaks_the_silhouette_but_locks_the_core(self):
        text = prompts.build(SWORD, 'endgame')
        self.assertNotIn('Signature:', text)
        self.assertIn('a straight double-edged blade in the same place and proportion', text)
        self.assertIn('room around it for the adornments', text)

    def test_items_without_a_grip_get_no_grip_rule(self):
        shield = dict(SWORD, name='Kite Shield', view='threequarter')
        del shield['grip']
        text = prompts.build(shield, 'high')
        self.assertNotIn('a hand can hold it', text)
        self.assertIn('the same three-quarter view', text)

    def test_charms_are_an_end_game_opt_in(self):
        self.assertIn('no chains, hanging charms', prompts.build(SWORD, 'endgame'))
        special = prompts.build(dict(SWORD, charms=True), 'endgame')
        self.assertIn('charms hanging on short chains', special)
        self.assertNotIn('no chains', special)
        self.assertNotIn('chains', prompts.build(dict(SWORD, charms=True), 'common'))

    def test_sharp_and_smooth_name_which_angles_survive(self):
        for plain in (prompts.build(SWORD, 'common'), prompts.build(dict(SWORD, sharp='', smooth=''), 'common')):
            self.assertNotIn('crisp and exact', plain)
            self.assertNotIn('Smooth these', plain)
        shaped = dict(SWORD, sharp='the clipped tip', smooth='the kinked blade curve')
        for tier in prompts.TIERS:
            text = prompts.build(shaped, tier)
            self.assertIn('Keep these deliberate angles crisp and exact: the clipped tip.', text)
            self.assertIn('no corner, angle or crease left anywhere along it, since its facets only come from the '
                          'low polygon count: the kinked blade curve.', text)

    def test_every_tier_takes_only_layout_and_colour_from_the_blurred_reference(self):
        for tier in prompts.TIERS:
            text = prompts.build(SWORD, tier)
            self.assertIn('deliberately blurred render of a 1999 model', text)
            self.assertIn('do not trace its straight polygon segments', text)

    def test_incomplete_specs_unknown_tiers_and_views_are_refused(self):
        with self.assertRaises(ValueError):
            prompts.build({k: v for k, v in SWORD.items() if k != 'colours'}, 'common')
        with self.assertRaises(ValueError):
            prompts.build(SWORD, 'mythic')
        with self.assertRaises(ValueError):
            prompts.build(dict(SWORD, view='side'), 'common')


if __name__ == '__main__':
    unittest.main()
