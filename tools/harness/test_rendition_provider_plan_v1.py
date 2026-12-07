import unittest

from tools.rendition import authority_v1 as authority
from tools.rendition import catalog_v1 as catalog
from tools.rendition import provider_plan_v1 as plan


def _key(name="bundle"):
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.SETUP,
        catalog.AssetIdentity.project_slug(name),
    )


def _vector(default=catalog.Rendition.CLASSIC, **overrides):
    values = [default] * len(catalog.PresentationFamily)
    for name, value in overrides.items():
        values[int(catalog.PresentationFamily[name])] = value
    return tuple(values)


class ProviderPlanIdentityV1Tests(unittest.TestCase):
    def setUp(self):
        self.base = plan.AcceptedPack(catalog.PackRole.BASE, "base", b"b" * 32)
        self.local = plan.AcceptedPack(catalog.PackRole.LOCAL, "local", b"l" * 32)
        self.snapshot = plan.catalog_snapshot_id(7, [self.base, self.local])
        self.target = _key("target")

    def test_snapshot_and_provider_identity_ignore_input_order(self):
        self.assertEqual(
            self.snapshot,
            plan.catalog_snapshot_id(7, [self.local, self.base]),
        )
        dep_a = plan.ResolvedDependency(
            "mesh", _key("mesh"), catalog.Rendition.RESTORED, b"a" * 32, b"1" * 32)
        dep_b = plan.ResolvedDependency(
            "texture", _key("texture"), catalog.Rendition.CLASSIC, b"c" * 32, b"2" * 32)
        self.assertEqual(
            plan.provider_candidate_id(b"q" * 32, b"p" * 32, [dep_a, dep_b]),
            plan.provider_candidate_id(b"q" * 32, b"p" * 32, [dep_b, dep_a]),
        )

    def test_snapshot_requires_one_pack_per_active_role_and_base(self):
        with self.assertRaisesRegex(plan.ProviderPlanError, "one Base"):
            plan.catalog_snapshot_id(7, [self.local])
        with self.assertRaisesRegex(plan.ProviderPlanError, "one pack per"):
            plan.catalog_snapshot_id(7, [
                self.base,
                plan.AcceptedPack(catalog.PackRole.BASE, "base-two", b"c" * 32),
            ])

    def test_plan_identity_sorts_assignments_and_reasons(self):
        request = _vector(WORLD_ART=catalog.Rendition.RESTORED)
        assignment_a = plan.TargetAssignment(
            catalog.PresentationFamily.WORLD_ART, self.target, b"1" * 32)
        assignment_b = plan.TargetAssignment(
            catalog.PresentationFamily.INTERFACE_ART, _key("ui"), b"2" * 32)
        reason_a = plan.ReasonRow(
            catalog.PresentationFamily.WORLD_ART, self.target, plan.PlanReason.EXACT)
        reason_b = plan.ReasonRow(
            catalog.PresentationFamily.INTERFACE_ART, _key("ui"), plan.PlanReason.EXACT)
        forward = plan.plan_hash(
            self.snapshot, request, request, None,
            [assignment_a, assignment_b], [reason_a, reason_b])
        reverse = plan.plan_hash(
            self.snapshot, request, request, None,
            [assignment_b, assignment_a], [reason_b, reason_a])
        self.assertEqual(forward, reverse)
        terminal = plan.plan_hash(
            self.snapshot, request, request, None, [],
            [plan.ReasonRow(catalog.PresentationFamily.WORLD_ART, self.target,
                            plan.PlanReason.TERMINAL_MISSING)])
        self.assertNotEqual(forward, terminal)
        self.assertNotEqual(
            plan.plan_chain_id([forward, terminal]),
            plan.plan_chain_id([terminal, forward]),
        )

    def test_plan_rejects_upward_and_duplicate_rows(self):
        requested = _vector()
        effective = _vector(WORLD_ART=catalog.Rendition.RESTORED)
        with self.assertRaisesRegex(plan.ProviderPlanError, "promotes"):
            plan.plan_hash(self.snapshot, requested, effective, None, [], [])
        row = plan.TargetAssignment(
            catalog.PresentationFamily.WORLD_ART, self.target, b"1" * 32)
        with self.assertRaisesRegex(plan.ProviderPlanError, "duplicate plan assignment"):
            plan.plan_hash(self.snapshot, requested, requested, None, [row, row], [])

    def test_authority_provider_ties_are_order_independent(self):
        override = authority.ExactOverride(
            self.target, catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.REMASTERED,
            authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE,
        )
        policy = authority.BaseAuthorityPolicy.create(
            content_contract_revision=7, exact_overrides=[override])
        target = (plan.CandidateTarget(catalog.PresentationFamily.WORLD_ART, self.target),)
        base = plan.ProviderChoice(
            b"a" * 32, self.base, _key(), catalog.Rendition.REMASTERED, 1, target)
        local = plan.ProviderChoice(
            b"z" * 32, self.local, _key(), catalog.Rendition.REMASTERED, 1, target)
        self.assertEqual(plan.choose_provider([base, local], policy), local)
        self.assertEqual(plan.choose_provider([local, base], policy), local)
        duplicate_local = plan.ProviderChoice(
            b"y" * 32,
            plan.AcceptedPack(catalog.PackRole.LOCAL, "local-two", b"m" * 32),
            _key(), catalog.Rendition.REMASTERED, 1, target)
        with self.assertRaisesRegex(plan.ProviderPlanError, "ambiguous"):
            plan.choose_provider([local, duplicate_local], policy)

    def test_conflicting_bundle_authority_preferences_reject(self):
        second_target = _key("second-target")
        policy = authority.BaseAuthorityPolicy.create(
            content_contract_revision=7,
            exact_overrides=[
                authority.ExactOverride(
                    self.target, catalog.PresentationFamily.WORLD_ART,
                    catalog.Rendition.REMASTERED,
                    authority.AuthorityMode.PREFER_LOCAL_ALLOW_BASE),
                authority.ExactOverride(
                    second_target, catalog.PresentationFamily.WORLD_ART,
                    catalog.Rendition.REMASTERED,
                    authority.AuthorityMode.PREFER_BASE_ALLOW_LOCAL),
            ])
        targets = tuple(sorted((
            plan.CandidateTarget(catalog.PresentationFamily.WORLD_ART, self.target),
            plan.CandidateTarget(catalog.PresentationFamily.WORLD_ART, second_target),
        ), key=plan.CandidateTarget.sort_key))
        base = plan.ProviderChoice(
            b"a" * 32, self.base, _key(), catalog.Rendition.REMASTERED, 1, targets)
        local = plan.ProviderChoice(
            b"z" * 32, self.local, _key(), catalog.Rendition.REMASTERED, 1, targets)
        with self.assertRaisesRegex(plan.ProviderPlanError, "conflicting"):
            plan.choose_provider([base, local], policy)

    def test_family_mask_rejects_omitted_or_hidden_family(self):
        targets = (plan.CandidateTarget(
            catalog.PresentationFamily.CHARACTERS, _key("character")),)
        choice = plan.ProviderChoice(
            b"a" * 32, self.base, _key(), catalog.Rendition.CLASSIC,
            1 << int(catalog.PresentationFamily.CHARACTERS), targets,
            dependency_family_masks=(1 << int(catalog.PresentationFamily.ANIMATION),))
        with self.assertRaisesRegex(plan.ProviderPlanError, "family mask"):
            choice.validate()

    def test_resolution_rejects_a_tuple_family_hidden_from_the_mask(self):
        requested = _vector(ANIMATION=catalog.Rendition.REMASTERED)
        effective = _vector(ANIMATION=catalog.Rendition.RESTORED)
        compatibility = catalog.CompatibilitySpec(requested, effective)
        with self.assertRaisesRegex(plan.ProviderPlanError, "hides a family"):
            plan.resolve_effective_vector(
                requested, 1 << int(catalog.PresentationFamily.CHARACTERS),
                [effective], [compatibility])


if __name__ == "__main__":
    unittest.main()
