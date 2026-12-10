import json
import unittest
from dataclasses import replace

from tools.rendition import catalog_v1 as catalog
from tools.rendition import representation_plan_v1 as representation


def _key(name="target", kind=catalog.AssetKind.GFX_OBJ):
    return catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        kind,
        catalog.AssetIdentity.project_slug(name),
    )


def _vector(default=catalog.Rendition.CLASSIC, **overrides):
    values = [default] * len(catalog.PresentationFamily)
    for name, value in overrides.items():
        values[int(catalog.PresentationFamily[name])] = value
    return tuple(values)


def _renderer(*, distance_fields=False, lumen=representation.LumenMode.DISABLED,
              require_rt_geometry=False):
    lumen_active = lumen != representation.LumenMode.DISABLED
    return representation.RendererCapabilityV1(
        feature_level=representation.FeatureLevel.SM6,
        platform_supports_distance_fields=True,
        platform_supports_hardware_ray_tracing=True,
        distance_fields_enabled=distance_fields,
        dynamic_gi_mode=(representation.DynamicGIMode.LUMEN if lumen_active else
                         representation.DynamicGIMode.NONE),
        reflection_mode=representation.ReflectionMode.NONE,
        lumen_mode=lumen,
        hardware_ray_tracing_enabled=lumen == representation.LumenMode.HARDWARE,
        route_requires_ray_tracing_geometry=require_rt_geometry,
    )


def _runtime_record(kind=representation.ArchiveRecordKind.ACSM_V1,
                    object_kind=representation.PresentationObjectKind.STATIC_MESH,
                    contract="acsm", version=1,
                    capabilities=representation.RendererCapability.NONE):
    runtime = representation.RuntimeRecordReference(
        artifact=representation.ExactArchiveArtifact(
            b"l" * 32, catalog.PackRole.LOCAL,
            "Runtime/representative.accontent", 4096, b"a" * 32),
        archive_contract=contract,
        archive_version=version,
        record_kind=kind,
        semantic_record_key=_key("record"),
        object_kind=object_kind,
    )
    return representation.RepresentationRecordV2(
        semantic_core_id=b"s" * 32,
        representation=representation.RepresentationKind.RUNTIME_ARCHIVE,
        runtime=runtime,
        provided_renderer_capabilities=capabilities,
    )


def _cooked_record():
    return representation.RepresentationRecordV2(
        semantic_core_id=b"s" * 32,
        representation=representation.RepresentationKind.COOKED_OBJECT,
        cooked_object_path="/Game/Mattekar/Representative.Representative",
    )


def _candidate(runtime_record=None):
    runtime_record = runtime_record or _runtime_record()
    cooked = representation.RepresentationRoute(
        representation.RepresentationKind.COOKED_OBJECT, (_cooked_record(),))
    runtime = representation.RepresentationRoute(
        representation.RepresentationKind.RUNTIME_ARCHIVE, (runtime_record,))
    return representation.CandidateRepresentationsV2(b"c" * 32, (runtime, cooked))


def _policy(preference=representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED,
            *, exact=()):
    scopes = () if exact else (representation.RepresentationPolicyScope(
        catalog.Namespace.MATTEKAR,
        catalog.PresentationFamily.WORLD_ART,
        catalog.Rendition.REMASTERED,
        preference,
        catalog.AssetKind.GFX_OBJ,
    ),)
    return representation.RepresentationPolicyV1(
        representation.CONTENT_CONTRACT_REVISION, scopes, exact)


class RepresentationPlanV1Tests(unittest.TestCase):
    def setUp(self):
        self.target = _key()
        self.candidate = _candidate()

    def test_runtime_source_unsupported_reason_is_portable(self):
        reason = representation.RouteFallbackReason.RUNTIME_SOURCE_UNSUPPORTED
        row = representation.RepresentationReasonRowV2(
            catalog.PresentationFamily.WORLD_ART, self.target, reason)
        self.assertEqual(reason.value, 11)
        self.assertEqual(row.row_bytes()[-1], 11)

    def test_replacement_recomputes_validated_route_identity(self):
        route = self.candidate.route(representation.RepresentationKind.COOKED_OBJECT)
        original = route.route_id()
        record = replace(route.records[0], cooked_object_path="/Game/Mattekar/New.New")
        self.assertNotEqual(replace(route, records=(record,)).route_id(), original)
        invalid = replace(record, cooked_object_path="/Other/Invalid")
        with self.assertRaises(representation.RepresentationPlanError):
            replace(route, records=(invalid,)).route_id()

    def test_runtime_route_revalidates_mutable_qualifiers(self):
        qualifiers = [catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 1)]
        record = _runtime_record()
        key = replace(record.runtime.semantic_record_key, qualifiers=qualifiers)
        record = replace(record, runtime=replace(record.runtime, semantic_record_key=key))
        route = representation.RepresentationRoute(record.representation, (record,))
        record_id = record.core_id()
        route_id = route.route_id()
        qualifiers[0] = catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, 2)
        self.assertNotEqual(record.core_id(), record_id)
        self.assertNotEqual(route.route_id(), route_id)
        qualifiers[0] = catalog.AssetQualifier(catalog.QualifierTag.PLACEMENT_VARIANT, -1)
        with self.assertRaises(catalog.CatalogError):
            route.route_id()

    def select(self, **kwargs):
        defaults = dict(
            candidate=self.candidate,
            policy=_policy(),
            target=self.target,
            family=catalog.PresentationFamily.WORLD_ART,
            rendition=catalog.Rendition.REMASTERED,
            renderer=_renderer(),
            participant_has_runtime_cache_v1=True,
        )
        defaults.update(kwargs)
        return representation.select_route(**defaults)

    def test_runtime_first_and_cooked_fallback_are_deterministic(self):
        selected = self.select()
        self.assertEqual(
            selected.route.representation,
            representation.RepresentationKind.RUNTIME_ARCHIVE)
        self.assertEqual(selected.reason, representation.RouteFallbackReason.SELECTED)

        unavailable = [selected.route.route_id()]
        fallback = self.select(unavailable_route_ids=unavailable)
        self.assertEqual(
            fallback.route.representation,
            representation.RepresentationKind.COOKED_OBJECT)
        self.assertEqual(fallback.reason, representation.RouteFallbackReason.COOKED_FALLBACK)
        self.assertNotEqual(selected.route.route_id(), fallback.route.route_id())

    def test_policy_defaults_to_cooked_and_exact_overrides_scope(self):
        no_rows = representation.RepresentationPolicyV1(
            representation.CONTENT_CONTRACT_REVISION)
        self.assertEqual(
            self.select(policy=no_rows).route.representation,
            representation.RepresentationKind.COOKED_OBJECT)
        exact = representation.RepresentationPolicyExact(
            self.target,
            catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.REMASTERED,
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED)
        self.assertEqual(
            self.select(policy=_policy(exact=(exact,))).route.representation,
            representation.RepresentationKind.RUNTIME_ARCHIVE)

    def test_runtime_policy_rejects_interface_art(self):
        invalid = representation.RepresentationPolicyV1(
            representation.CONTENT_CONTRACT_REVISION,
            (representation.RepresentationPolicyScope(
                catalog.Namespace.MATTEKAR,
                catalog.PresentationFamily.INTERFACE_ART,
                catalog.Rendition.REMASTERED,
                representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED),))
        with self.assertRaisesRegex(
                representation.RepresentationPlanError, "outside the allowed"):
            invalid.validate()

    def test_runtime_policy_accepts_audio_sources(self):
        # ADR 0033 P3 sounds slice: AudioSources is a runtime-eligible family.
        valid = representation.RepresentationPolicyV1(
            representation.CONTENT_CONTRACT_REVISION,
            (representation.RepresentationPolicyScope(
                catalog.Namespace.MATTEKAR,
                catalog.PresentationFamily.AUDIO_SOURCES,
                catalog.Rendition.REMASTERED,
                representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED),))
        valid.validate()  # must not raise

    def test_strict_policy_parser_accepts_canonical_rows_and_rejects_unknown_fields(self):
        value = {
            "schema": representation.POLICY_SCHEMA,
            "content_contract_revision": representation.CONTENT_CONTRACT_REVISION,
            "scopes": [{
                "namespace": int(catalog.Namespace.MATTEKAR),
                "semantic_kind": int(catalog.AssetKind.GFX_OBJ),
                "family": int(catalog.PresentationFamily.WORLD_ART),
                "rendition": int(catalog.Rendition.REMASTERED),
                "preference": int(
                    representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED),
            }],
            "exact": [],
        }
        payload = json.dumps(value, separators=(",", ":")).encode("ascii")
        parsed = representation.parse_policy(payload)
        self.assertEqual(
            parsed.resolve(self.target, catalog.PresentationFamily.WORLD_ART,
                           catalog.Rendition.REMASTERED),
            representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED)
        value["unknown"] = True
        with self.assertRaises(representation.RepresentationPlanError):
            representation.parse_policy(
                json.dumps(value, separators=(",", ":")).encode("ascii"))

    def test_participant_without_runtime_cache_always_selects_cooked(self):
        selected = self.select(participant_has_runtime_cache_v1=False)
        self.assertEqual(
            selected.route.representation,
            representation.RepresentationKind.COOKED_OBJECT)
        self.assertEqual(
            selected.runtime_failure,
            representation.RouteFallbackReason.PARTICIPANT_CAPABILITY_MISSING)
        self.assertEqual(
            selected.attempted_runtime_route_id,
            self.candidate.route(representation.RepresentationKind.RUNTIME_ARCHIVE).route_id())

    def test_unsupported_renderer_skips_runtime_before_prepare(self):
        selected = self.select(renderer=_renderer(distance_fields=True))
        self.assertEqual(
            selected.route.representation,
            representation.RepresentationKind.COOKED_OBJECT)
        self.assertEqual(
            selected.runtime_failure,
            representation.RouteFallbackReason.RENDERER_UNSUPPORTED)
        runtime = _runtime_record(capabilities=representation.RendererCapability.DISTANCE_FIELDS)
        selected = self.select(candidate=_candidate(runtime), renderer=_renderer(distance_fields=True))
        self.assertEqual(
            selected.route.representation,
            representation.RepresentationKind.RUNTIME_ARCHIVE)

    def test_runtime_texture_may_share_a_route_with_cooked_geometry(self):
        texture = _runtime_record(
            kind=representation.ArchiveRecordKind.ACTX_V2,
            object_kind=representation.PresentationObjectKind.TEXTURE,
            contract="actx",
            version=2)
        texture = representation.RepresentationRecordV2(
            semantic_core_id=b"t" * 32,
            representation=texture.representation,
            runtime=texture.runtime)
        cooked_geometry = _cooked_record()
        route = representation.RepresentationRoute(
            representation.RepresentationKind.RUNTIME_ARCHIVE,
            tuple(sorted((texture, cooked_geometry), key=lambda row: row.core_id())))
        cooked = self.candidate.route(representation.RepresentationKind.COOKED_OBJECT)
        candidate = representation.CandidateRepresentationsV2(
            b"c" * 32, (route, cooked))
        selected = self.select(candidate=candidate, renderer=_renderer(distance_fields=True))
        self.assertEqual(
            selected.route.representation,
            representation.RepresentationKind.RUNTIME_ARCHIVE)

    def test_allowlist_rejects_acan_v1_and_accepts_proved_v2(self):
        v1 = _runtime_record(
            kind=representation.ArchiveRecordKind.ACAN_V1,
            object_kind=representation.PresentationObjectKind.RIGID_ANIMATION,
            contract="acan", version=1)
        self.assertEqual(
            self.select(candidate=_candidate(v1)).route.representation,
            representation.RepresentationKind.COOKED_OBJECT)
        v2 = _runtime_record(
            kind=representation.ArchiveRecordKind.ACAN_V2,
            object_kind=representation.PresentationObjectKind.RIGID_ANIMATION,
            contract="acan", version=2)
        self.assertEqual(
            self.select(candidate=_candidate(v2)).route.representation,
            representation.RepresentationKind.RUNTIME_ARCHIVE)

    def test_allowlist_accepts_acrg_v1_skeletal_and_narrows_like_static(self):
        skeletal = _runtime_record(
            kind=representation.ArchiveRecordKind.ACRG_V1,
            object_kind=representation.PresentationObjectKind.SKELETAL_MESH,
            contract="acrg", version=1)
        self.assertEqual(
            self.select(candidate=_candidate(skeletal)).route.representation,
            representation.RepresentationKind.RUNTIME_ARCHIVE)
        # A runtime skeletal mesh carries no distance-field representation, so a renderer
        # that requires distance fields must retreat to cooked -- the static-mesh rule.
        narrowed = self.select(
            candidate=_candidate(skeletal),
            renderer=_renderer(distance_fields=True))
        self.assertEqual(
            narrowed.route.representation,
            representation.RepresentationKind.COOKED_OBJECT)
        self.assertEqual(
            narrowed.runtime_failure,
            representation.RouteFallbackReason.RENDERER_UNSUPPORTED)
        # An ACRG record with the wrong archive version is outside the allowlist.
        wrong_version = _runtime_record(
            kind=representation.ArchiveRecordKind.ACRG_V1,
            object_kind=representation.PresentationObjectKind.SKELETAL_MESH,
            contract="acrg", version=2)
        self.assertEqual(
            self.select(candidate=_candidate(wrong_version)).route.representation,
            representation.RepresentationKind.COOKED_OBJECT)

    def test_allowlist_accepts_acwv_v1_sound_without_renderer_narrowing(self):
        sound = _runtime_record(
            kind=representation.ArchiveRecordKind.ACWV_V1,
            object_kind=representation.PresentationObjectKind.SOUND,
            contract="acwv", version=1)
        self.assertEqual(
            self.select(candidate=_candidate(sound)).route.representation,
            representation.RepresentationKind.RUNTIME_ARCHIVE)
        # A sound record carries no renderer dependency, so a demanding renderer does NOT
        # force a retreat -- unlike the static/skeletal mesh narrowing.
        still_runtime = self.select(
            candidate=_candidate(sound),
            renderer=_renderer(distance_fields=True))
        self.assertEqual(
            still_runtime.route.representation,
            representation.RepresentationKind.RUNTIME_ARCHIVE)
        # An ACWV record with the wrong archive version is outside the allowlist.
        wrong_version = _runtime_record(
            kind=representation.ArchiveRecordKind.ACWV_V1,
            object_kind=representation.PresentationObjectKind.SOUND,
            contract="acwv", version=2)
        self.assertEqual(
            self.select(candidate=_candidate(wrong_version)).route.representation,
            representation.RepresentationKind.COOKED_OBJECT)

    def test_exact_archive_reference_rejects_loose_or_nonportable_names(self):
        for path in ("Runtime/data.bin", "../data.accontent", "Runtime\\data.accontent"):
            with self.subTest(path=path):
                value = representation.ExactArchiveArtifact(
                    b"l" * 32, catalog.PackRole.LOCAL, path, 1, b"a" * 32)
                with self.assertRaises(representation.RepresentationPlanError):
                    value.canonical_bytes()
        with self.assertRaisesRegex(
                representation.RepresentationPlanError, "active Local pack"):
            representation.ExactArchiveArtifact(
                b"b" * 32, catalog.PackRole.BASE,
                "Runtime/data.accontent", 1, b"a" * 32).canonical_bytes()

    def test_runtime_candidate_requires_ordered_cooked_counterpart(self):
        runtime = self.candidate.route(representation.RepresentationKind.RUNTIME_ARCHIVE)
        cooked = self.candidate.route(representation.RepresentationKind.COOKED_OBJECT)
        with self.assertRaisesRegex(representation.RepresentationPlanError, "equivalent cooked"):
            representation.CandidateRepresentationsV2(b"c" * 32, (runtime,)).validate()
        with self.assertRaisesRegex(representation.RepresentationPlanError, "runtime/cooked order"):
            representation.CandidateRepresentationsV2(
                b"c" * 32, (cooked, runtime)).validate()

    def test_route_and_v2_plan_identities_ignore_input_order_only_where_declared(self):
        texture = _runtime_record(
            kind=representation.ArchiveRecordKind.ACTX_V2,
            object_kind=representation.PresentationObjectKind.TEXTURE,
            contract="actx",
            version=2)
        mesh = _runtime_record()
        texture = representation.RepresentationRecordV2(
            semantic_core_id=b"t" * 32,
            representation=texture.representation,
            runtime=texture.runtime,
            provided_renderer_capabilities=texture.provided_renderer_capabilities)
        route = representation.RepresentationRoute(
            representation.RepresentationKind.RUNTIME_ARCHIVE,
            tuple(sorted((mesh, texture), key=lambda row: row.core_id())))
        route.validate()
        with self.assertRaisesRegex(representation.RepresentationPlanError, "noncanonical"):
            representation.RepresentationRoute(
                representation.RepresentationKind.RUNTIME_ARCHIVE,
                tuple(reversed(route.records))).validate()

        request = _vector(WORLD_ART=catalog.Rendition.REMASTERED)
        assignment_a = representation.TargetAssignmentV2(
            catalog.PresentationFamily.WORLD_ART, self.target, b"p" * 32, route.route_id())
        assignment_b = representation.TargetAssignmentV2(
            catalog.PresentationFamily.CHARACTERS, _key("character"), b"q" * 32,
            self.candidate.route(representation.RepresentationKind.COOKED_OBJECT).route_id())
        forward = representation.plan_hash_v2(
            b"n" * 32, request, request, None, (assignment_a, assignment_b), ())
        reverse = representation.plan_hash_v2(
            b"n" * 32, request, request, None, (assignment_b, assignment_a), ())
        self.assertEqual(forward, reverse)
        changed_route = representation.TargetAssignmentV2(
            assignment_a.family, assignment_a.target_key, assignment_a.provider_candidate_id,
            self.candidate.route(representation.RepresentationKind.COOKED_OBJECT).route_id())
        self.assertNotEqual(
            forward,
            representation.plan_hash_v2(
                b"n" * 32, request, request, None,
                (changed_route, assignment_b), ()))

        reason = representation.RepresentationReasonRowV2(
            catalog.PresentationFamily.WORLD_ART, self.target,
            representation.RouteFallbackReason.SELECTED)
        self.assertNotEqual(
            forward,
            representation.plan_hash_v2(
                b"n" * 32, request, request, None,
                (assignment_a, assignment_b), (reason,)))

        budget_reason = representation.RepresentationReasonRowV2(
            catalog.PresentationFamily.WORLD_ART, self.target,
            representation.RouteFallbackReason.RUNTIME_BUDGET_PRESSURE)
        budget_plan = representation.plan_hash_v2(
            b"n" * 32, request, request, None,
            (assignment_a, assignment_b), (budget_reason,))
        self.assertEqual(len(budget_plan), 32)
        self.assertNotEqual(budget_plan, forward)

    def test_schema_v2_domains_do_not_reinterpret_v1_preimages(self):
        cooked = self.candidate.route(representation.RepresentationKind.COOKED_OBJECT)
        self.assertNotEqual(cooked.records[0].core_id(), cooked.records[0].semantic_core_id)
        request = _vector()
        assignment = representation.TargetAssignmentV2(
            catalog.PresentationFamily.WORLD_ART, self.target, b"p" * 32, cooked.route_id())
        plan = representation.plan_hash_v2(
            b"n" * 32, request, request, None, (assignment,), ())
        chain = representation.plan_chain_id_v2((plan,))
        self.assertEqual(len(self.candidate.core_id()), 32)
        self.assertEqual(len(plan), 32)
        self.assertEqual(len(chain), 32)


if __name__ == "__main__":
    unittest.main()
