"""ADR 0024 cursor-conformance evaluator core.

_EvalContext holds the merge-ordered interval, the boundary index, and the
cross-phase accumulators; evaluate() drives the ordered boundary phases
(defined here and in the cursor_cert_eval_* segment modules) against one
instance and returns the earliest failing boundary, or an ok Result."""
from __future__ import annotations

try:  # package import, or flat/file-path load
    from .cursor_cert_model import *  # noqa: F401,F403
    from .cursor_cert_model import (  # noqa: F401
        _CATALOG_ROLE, _interval,
    )
except ImportError:  # pragma: no cover
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
    from cursor_cert_model import *  # type: ignore[no-redef]  # noqa
    from cursor_cert_model import (  # type: ignore[no-redef]  # noqa
        _CATALOG_ROLE, _interval,
    )

try:  # sibling evaluate segments
    from .cursor_cert_eval_semantic import _phase_semantic
    from .cursor_cert_eval_cursor import (
        _phase_cursor_size_tours, _phase_monitor_dpi, _phase_original_view)
    from .cursor_cert_eval_boundary import (
        _phase_bridge, _phase_ue, _phase_win32, _phase_ownership)
except ImportError:  # pragma: no cover
    from cursor_cert_eval_semantic import _phase_semantic
    from cursor_cert_eval_cursor import (
        _phase_cursor_size_tours, _phase_monitor_dpi, _phase_original_view)
    from cursor_cert_eval_boundary import (
        _phase_bridge, _phase_ue, _phase_win32, _phase_ownership)


class _EvalContext:
    """Mutable per-trace grading context: the merge-ordered interval, the
    boundary index, and the cross-phase accumulators the boundary phases
    read and write. evaluate() drives the phases against one instance."""

    def __init__(self, events, spec, active_bridge=PRODUCER_BRIDGE,
                 ue_ring_status=None):
        self.events = events
        self.spec = spec
        self.active_bridge = active_bridge
        self.ue_ring_status = ue_ring_status
        self.interval = _interval(events)
        self.by_boundary = {}
        for e in self.interval:
            self.by_boundary.setdefault(e.boundary, []).append(e)
        self.order = {id(e): i for i, e in enumerate(self.interval)}
        self.known_action_marker_flags = (
            EVENT_SETTINGS_SHELL_OPEN | EVENT_SETTINGS_SHELL_CLOSE |
            EVENT_SETTINGS_SHELL_ACCEPTED | EVENT_SETTINGS_CURSOR_SIZE_PREVIEW |
            EVENT_SETTINGS_CURSOR_SIZE_APPLY | EVENT_SETTINGS_CURSOR_SIZE_CANCEL |
            EVENT_SETTINGS_CURSOR_SIZE_ACCEPTED | EVENT_ORIGINAL_VIEW_ENTER_REQUEST |
            EVENT_ORIGINAL_VIEW_EXIT_REQUEST | EVENT_ORIGINAL_VIEW_REQUEST_ACCEPTED |
            EVENT_SEMANTIC_COMBAT_REQUEST | EVENT_SEMANTIC_SPELL_REQUEST |
            EVENT_SEMANTIC_REQUEST_ACCEPTED | EVENT_DPI_MONITOR_MOVE_REQUEST |
            EVENT_DPI_MONITOR_MOVE_ACCEPTED)
        # Cross-phase state. Phases overwrite these; the defaults keep the
        # pass-path assembly and short-circuit guards safe for phases that
        # do not run for this scenario.
        self.required = None
        self.cursor_size_evidence = {}
        self.semantic_evidence = {}
        self.cache_owner_key = None
        self.lifecycle_transition_event = None
        self.lifecycle_action_control = None
        self.lifecycle_latency_ms = None
        self.lifecycle_win32_latency_ms = None
        self.shell_first_active = None
        self.shell_last_active = None
        self.shell_close_event = None
        self.shell_restore_latency_ms = None
        self.shell_ue_stages = None
        self.shell_open_action = None
        self.shell_close_action = None
        self.shell_ownership_surface = None
        self.client_reach = None
        self.client_txn = None
        self.client_busy_cycles = None
        self.local_role_reach_pos = None
        self.published = None
        self.published_pos = None
        self.bridge_busy_cycles = None
        self.busy_ue_cycles = None
        self.busy_ue_resolutions = None
        self.fixed_resolution = None

    def fail(self, boundary: int, reason: str, **evidence) -> Result:
        return Result(False, boundary, reason, self.spec.scenario_id, self.spec.name, evidence)

    def require_present(self, boundary: int) -> Result | None:
        if boundary in self.required and boundary not in self.by_boundary:
            return self.fail(boundary, f"required {BOUNDARY_NAME[boundary]} evidence is absent")
        return None

    def coherent_owner_before(self, event: Event) -> Event | None:
        candidates = [candidate for candidate in self.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                      if candidate.producer == PRODUCER_UE
                      and self.order[id(candidate)] <= self.order[id(event)]
                      and candidate.ownership_flags & OWNERSHIP_SAMPLE_VALID]
        return candidates[-1] if candidates else None


def _phase_validation(ctx):
    if ctx.spec.expected_catalog_mapping:
        mapping = CURSOR_MAPPING_ORACLE.get(ctx.spec.expected_catalog_mapping)
        if mapping is None:
            return ctx.fail(
                BOUNDARY_NONE,
                "the scenario names an unknown checked-in cursor catalog mapping",
                mapping=ctx.spec.expected_catalog_mapping,
            )
        expected_mapping_role = _CATALOG_ROLE.get(str(mapping.get("role", "")))
        if expected_mapping_role is None or expected_mapping_role != ctx.spec.expected_role:
            return ctx.fail(
                BOUNDARY_NONE,
                "the scenario catalog mapping disagrees with its expected role",
                mapping=ctx.spec.expected_catalog_mapping,
                mapping_role=expected_mapping_role,
                expected_role=ctx.spec.expected_role,
            )
    if ctx.spec.required_hotspot_clickpoint:
        point = tuple(ctx.spec.hotspot_click_point)
        if (len(point) != 2 or any(type(value) is not int for value in point)):
            return ctx.fail(BOUNDARY_NONE, "the scenario hotspot click point is malformed")


def _phase_cache(ctx):
    if (ctx.spec.cursor_size_preview_tours or ctx.spec.required_original_view_scale_cycle
            or ctx.spec.required_monitor_dpi_transition):
        malformed_cache_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                              if e.producer == PRODUCER_UE
                              and e.phase in (PHASE_ARM, PHASE_ACTION, PHASE_DWELL)
                              and (e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                                   or not e.has_flag(EVENT_VISIBLE)
                                   or e.handle_id == 0)]
        if malformed_cache_ue:
            return ctx.fail(
                BOUNDARY_UE,
                "cursor-cache UE evidence contains a hidden or unresolved transition",
                sequences=[e.sequence for e in malformed_cache_ue],
            )
        malformed_cache_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                                 if e.cursor_type == WIN32_KIND_CUSTOM
                                 and not (e.producer == PRODUCER_UE
                                          and e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                                          and e.has_flag(EVENT_WIN32_SHOWING_VALID)
                                          and e.has_flag(EVENT_VISIBLE)
                                          and e.fingerprint != 0 and e.handle_id != 0)]
        if malformed_cache_win32:
            return ctx.fail(
                BOUNDARY_NONE,
                "cursor-cache CUSTOM evidence is not verified as visibly installed",
                sequences=[e.sequence for e in malformed_cache_win32],
            )
        cache_handle_fingerprints = {}
        for event in ctx.by_boundary.get(BOUNDARY_WIN32, []):
            if (event.producer == PRODUCER_UE
                    and event.phase in (PHASE_ARM, PHASE_ACTION, PHASE_DWELL)
                    and event.cursor_type == WIN32_KIND_CUSTOM):
                cache_handle_fingerprints.setdefault(event.handle_id, set()).add(
                    event.fingerprint)
        unstable_cache_handles = {
            handle: sorted(fingerprints)
            for handle, fingerprints in cache_handle_fingerprints.items()
            if len(fingerprints) != 1}
        if unstable_cache_handles:
            return ctx.fail(
                BOUNDARY_WIN32,
                "one cache handle installed different artwork within the interval",
                handle_fingerprints=unstable_cache_handles,
            )
        cache_arm_owners = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                            if e.producer == PRODUCER_UE and e.phase == PHASE_ARM
                            and e.ownership_flags & OWNERSHIP_SAMPLE_VALID
                            and e.owner_window != 0 and e.viewport_generation != 0]
        if not cache_arm_owners:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "cursor-cache certification has no coherent ARM viewport owner")
        ctx.cache_owner_key = (cache_arm_owners[-1].owner_window,
                           cache_arm_owners[-1].viewport_generation)
        foreign_cache_installs = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                                  if e.producer == PRODUCER_UE
                                  and e.phase in (PHASE_ARM, PHASE_ACTION, PHASE_DWELL)
                                  and e.cursor_type == WIN32_KIND_CUSTOM
                                  and e.owner_window != ctx.cache_owner_key[0]]
        if foreign_cache_installs:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "a cursor-cache install used a foreign owner within the interval",
                expected_owner=ctx.cache_owner_key,
                observed_owners=[e.owner_window for e in foreign_cache_installs],
            )
        cache_ownership = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                           if e.producer == PRODUCER_UE
                           and e.phase in (PHASE_ARM, PHASE_ACTION, PHASE_DWELL)]
        invalid_ownership = [e for e in cache_ownership
                             if not (e.ownership_flags & OWNERSHIP_SAMPLE_VALID)
                             or (e.owner_window, e.viewport_generation) != ctx.cache_owner_key]
        if invalid_ownership:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "cursor-cache viewport ownership changed within the assertion interval",
                expected_owner=ctx.cache_owner_key,
                observed_owners=[(e.owner_window, e.viewport_generation)
                                 for e in invalid_ownership],
            )
        dwell_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                    if e.producer == PRODUCER_UE and e.phase == PHASE_DWELL
                    and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                    and e.has_flag(EVENT_VISIBLE) and e.handle_id != 0]
        dwell_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                       if e.producer == PRODUCER_UE and e.phase == PHASE_DWELL
                       and e.cursor_type == WIN32_KIND_CUSTOM]
        cache_dwell_scale = (ctx.spec.monitor_dpi_scale_percent
                             if ctx.spec.required_monitor_dpi_transition
                             else (ctx.spec.required_cursor_size_buckets[-1]
                                   if ctx.spec.cursor_size_preview_tours
                                   else ctx.spec.required_cursor_size_buckets[0]))
        if any(e.scale_percent != cache_dwell_scale for e in dwell_ue):
            return ctx.fail(
                BOUNDARY_UE,
                "cursor-cache DWELL contained a transient wrong scale",
                expected_scale=cache_dwell_scale,
                ue_scales=[e.scale_percent for e in dwell_ue],
            )
        dwell_semantic_keys = {(e.source_did, e.role, e.mode, e.classification,
                                e.dpi, e.scale_percent) for e in dwell_ue}
        if len(dwell_semantic_keys) != 1:
            return ctx.fail(
                BOUNDARY_UE,
                "cursor-cache DWELL changed semantic cursor identity",
                semantic_keys=sorted(dwell_semantic_keys),
            )
        if any(e.scale_percent != cache_dwell_scale for e in dwell_win32):
            return ctx.fail(
                BOUNDARY_WIN32,
                "cursor-cache DWELL installed a transient wrong scale",
                expected_scale=cache_dwell_scale,
                win32_scales=[e.scale_percent for e in dwell_win32],
            )
        cache_ue_resolutions = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                                if e.producer == PRODUCER_UE
                                and e.phase in (PHASE_ARM, PHASE_ACTION, PHASE_DWELL)
                                and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                                and e.has_flag(EVENT_VISIBLE) and e.handle_id != 0]
        cache_semantic_handles = {}
        for event in cache_ue_resolutions:
            semantic_key = (event.source_did, event.role, event.mode,
                            event.classification, event.dpi, event.scale_percent)
            cache_semantic_handles.setdefault(semantic_key, set()).add(event.handle_id)
        unstable_semantics = {str(key): sorted(handles)
                              for key, handles in cache_semantic_handles.items()
                              if len(handles) != 1}
        if unstable_semantics:
            return ctx.fail(
                BOUNDARY_UE,
                "one semantic cursor resource used multiple handles within the interval",
                semantic_handles=unstable_semantics,
            )
        if not dwell_ue:
            return ctx.fail(BOUNDARY_UE, "cursor-cache DWELL has no visible UE resolution")
        if not dwell_win32:
            return ctx.fail(BOUNDARY_WIN32, "cursor-cache DWELL has no CUSTOM install")
        foreign_dwell = [e for e in dwell_win32
                         if e.owner_window != ctx.cache_owner_key[0]]
        if foreign_dwell:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "a DWELL cursor install used a foreign viewport owner",
                expected_owner=ctx.cache_owner_key,
                observed_owners=[e.owner_window for e in foreign_dwell],
            )
        uncorrelated_dwell = []
        for event in dwell_win32:
            prior_resolutions = [ue for ue in cache_ue_resolutions
                                 if ctx.order[id(ue)] <= ctx.order[id(event)]]
            latest = prior_resolutions[-1] if prior_resolutions else None
            if (latest is None or latest.handle_id != event.handle_id
                    or latest.dpi != event.dpi
                    or latest.scale_percent != event.scale_percent):
                uncorrelated_dwell.append(event)
        if uncorrelated_dwell:
            return ctx.fail(
                BOUNDARY_WIN32,
                "a DWELL cursor install is not correlated to a UE resolution",
                observed_handles=[e.handle_id for e in uncorrelated_dwell],
            )


def _phase_detach(ctx):
    if ctx.spec.require_ue_detached:
        if ctx.ue_ring_status is None:
            return ctx.fail(
                BOUNDARY_NONE,
                "the evaluator was not given authoritative UE ring-lifetime evidence")
        if not (ctx.ue_ring_status & RING_STATUS_WAS_JOINED):
            return ctx.fail(
                BOUNDARY_NONE,
                "the UE ring was never joined, so its apparent detach is not teardown evidence")
        if ctx.ue_ring_status & RING_STATUS_JOINED:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the UE producer remained joined after the declared viewport teardown")
    elif ctx.spec.lifecycle_transition != LIFECYCLE_NONE:
        required_ue_status = RING_STATUS_JOINED | RING_STATUS_WAS_JOINED
        if ctx.ue_ring_status is None:
            return ctx.fail(
                BOUNDARY_NONE,
                "the evaluator was not given authoritative UE ring-lifetime evidence")
        if ctx.ue_ring_status & required_ue_status != required_ue_status:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the UE producer did not remain joined through the lifecycle assertion",
                ue_ring_status=ctx.ue_ring_status,
            )


def _phase_required_and_empty(ctx):
    # No boundary evidence is never a pass. Attribute an empty interval to the
    # earliest boundary the scenario required (or NONE if it declared none).
    ctx.required = set(ctx.spec.required_boundaries)
    if ctx.spec.expected_mode:
        ctx.required |= {BOUNDARY_CLIENT, BOUNDARY_BRIDGE}
    if ctx.spec.required_busy_lifecycle:
        ctx.required |= {BOUNDARY_CLIENT, BOUNDARY_BRIDGE, BOUNDARY_UE, BOUNDARY_WIN32}
    if ctx.spec.lifecycle_transition != LIFECYCLE_NONE:
        ctx.required |= {BOUNDARY_UE, BOUNDARY_WIN32, BOUNDARY_OWNERSHIP}
    if ctx.spec.expected_role and not ctx.spec.expected_mode:
        # Local presentation scenarios (inventory drag / world hover) have no
        # client-authored mode transition, but they do assert the UE resolver's
        # winning semantic role.
        ctx.required |= {BOUNDARY_UE}
    if ctx.spec.original_view_exclusive:
        # Certifying exclusivity requires ownership evidence to reason over. Full
        # positive proof of exclusive hit-test/input ownership is a live-Slate
        # property exercised in C1; here the negative (a hidden widget in the hit
        # path) plus mandatory ownership evidence is the offline bar.
        ctx.required |= {BOUNDARY_OWNERSHIP}
    if ctx.spec.expected_terminal_win32 is not None:
        ctx.required |= {BOUNDARY_WIN32}
    if ctx.spec.required_fixture_flags and ctx.spec.required_fixture_boundary != BOUNDARY_NONE:
        ctx.required |= {ctx.spec.required_fixture_boundary}
    if not ctx.interval:
        first = min(ctx.required) if ctx.required else BOUNDARY_NONE
        return ctx.fail(first, "no boundary evidence in the assertion interval")


def _phase_fixture_integrity(ctx):
    # FIXTURE INTEGRITY precedes every behavioural boundary. A cursor cannot be
    # convicted when the declared held drag or valid world target was absent.
    # Require the cert-only observation bit throughout DWELL so an ACTION-only
    # transient cannot masquerade as the held fixture.
    if (ctx.spec.required_fixture_flags
            and ctx.spec.required_fixture_boundary != BOUNDARY_NONE):
        boundary = ctx.spec.required_fixture_boundary
        producer = (ctx.active_bridge if boundary in (BOUNDARY_CLIENT, BOUNDARY_BRIDGE)
                    else PRODUCER_UE)
        all_fixture_events = [e for e in ctx.by_boundary.get(boundary, [])
                              if e.producer == producer
                              and (e.event_flags & ctx.spec.required_fixture_event_flags)
                              == ctx.spec.required_fixture_event_flags]
        if ctx.spec.fixture_flags_must_be_absent_in_arm:
            arm_fixture_events = [e for e in all_fixture_events if e.phase == PHASE_ARM]
            if not arm_fixture_events:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "the fixture observer produced no off-target ARM control sample",
                    fixture_boundary=boundary,
                    required_fixture_flags=ctx.spec.required_fixture_flags,
                )
            if any((e.ownership_flags & ctx.spec.required_fixture_flags)
                   for e in arm_fixture_events):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "the fixture observer was already positive at the off-target ARM control",
                    fixture_boundary=boundary,
                    required_fixture_flags=ctx.spec.required_fixture_flags,
                )
        fixture_events = [e for e in all_fixture_events if e.phase != PHASE_ARM]
        dwell_events = [e for e in fixture_events if e.phase == PHASE_DWELL]
        selected_drag_flag = ctx.spec.required_fixture_flags & OWNERSHIP_DRAG_FAMILY_MASK
        if selected_drag_flag and any(
                e.ownership_flags & OWNERSHIP_DRAG_FAMILY_MASK & ~selected_drag_flag
                for e in all_fixture_events):
            return ctx.fail(
                BOUNDARY_NONE,
                "the fixture observer reported a competing drag family",
                fixture_boundary=boundary,
                required_fixture_flags=ctx.spec.required_fixture_flags,
            )
        if not dwell_events or any(
                (e.ownership_flags & ctx.spec.required_fixture_flags)
                != ctx.spec.required_fixture_flags for e in dwell_events):
            return ctx.fail(
                BOUNDARY_NONE,
                "the declared fixture was not proven continuously through DWELL",
                fixture_boundary=boundary,
                required_fixture_flags=ctx.spec.required_fixture_flags,
                dwell_samples=len(dwell_events),
            )


def _phase_lifecycle(ctx):
    # C2 presenter lifecycle. This is intentionally separate from ordinary
    # in-viewport ownership provenance: exit/focus-loss/teardown terminal samples
    # are expected to be outside or inactive and therefore cannot carry
    # OWNERSHIP_SAMPLE_VALID. The lifecycle marker is the producer-version guard;
    # without it, absent state bits are untrusted and the run is invalid.
    ctx.lifecycle_transition_event = None
    ctx.lifecycle_action_control = None
    ctx.lifecycle_latency_ms = None
    ctx.lifecycle_win32_latency_ms = None
    if ctx.spec.lifecycle_transition != LIFECYCLE_NONE:
        own = ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
        if not own:
            return ctx.fail(BOUNDARY_OWNERSHIP, "required lifecycle ownership evidence is absent")
        for e in own:
            if e.producer != PRODUCER_UE:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a lifecycle OWNERSHIP event was not written by the UE producer",
                    producer=e.producer,
                )
            if not (e.ownership_flags & OWNERSHIP_LIFECYCLE_STATE_VALID):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a lifecycle OWNERSHIP event carries no state-valid version marker",
                    ownership_flags=e.ownership_flags,
                )
            if e.viewport_generation == 0:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a lifecycle OWNERSHIP event carries no viewport generation",
                )
            if e.ownership_flags & OWNERSHIP_SAMPLE_VALID and (
                    e.owner_window == 0 or e.pointer_window == 0
                    or e.rect_right <= e.rect_left or e.rect_bottom <= e.rect_top):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a valid lifecycle ownership sample lacks foreground/pointer HWND "
                    "and valid viewport rectangle",
                    owner_window=e.owner_window, pointer_window=e.pointer_window,
                )
        viewport_generations = {e.viewport_generation for e in own}
        if len(viewport_generations) != 1:
            return ctx.fail(
                BOUNDARY_NONE,
                "viewport generation changed during one lifecycle assertion",
                viewport_generations=sorted(viewport_generations),
            )
        if any(e.ownership_flags & OWNERSHIP_DRAG_FAMILY_MASK for e in own):
            return ctx.fail(
                BOUNDARY_NONE,
                "a quiescent lifecycle assertion carried a competing drag owner",
            )

        def lifecycle_matches(e, required_flags, forbidden_flags):
            return ((e.ownership_flags & required_flags) == required_flags
                    and not (e.ownership_flags & forbidden_flags))

        arm_events = [e for e in own if e.phase == PHASE_ARM]
        arm_control = max(arm_events, key=lambda e: ctx.order[id(e)]) if arm_events else None
        if arm_control is None or not lifecycle_matches(
                arm_control, ctx.spec.lifecycle_arm_required_flags,
                ctx.spec.lifecycle_arm_forbidden_flags):
            return ctx.fail(
                BOUNDARY_NONE,
                "the lifecycle final ARM control state was not proven",
                required_flags=ctx.spec.lifecycle_arm_required_flags,
                forbidden_flags=ctx.spec.lifecycle_arm_forbidden_flags,
                arm_samples=len(arm_events),
            )
        terminal_candidates = [e for e in own
                               if e.phase in (PHASE_ACTION, PHASE_DWELL)
                               and lifecycle_matches(
                                   e, ctx.spec.lifecycle_terminal_required_flags,
                                   ctx.spec.lifecycle_terminal_forbidden_flags)]
        action_controls = [e for e in own if e.phase == PHASE_ACTION
                           and lifecycle_matches(
                               e, ctx.spec.lifecycle_arm_required_flags,
                               ctx.spec.lifecycle_arm_forbidden_flags)]
        if not action_controls:
            return ctx.fail(
                BOUNDARY_NONE,
                "the UE producer did not publish the acknowledged ACTION control state",
            )
        if not terminal_candidates:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the presenter lifecycle transition never reached its terminal state",
                required_flags=ctx.spec.lifecycle_terminal_required_flags,
                forbidden_flags=ctx.spec.lifecycle_terminal_forbidden_flags,
            )
        causal_controls = [e for e in action_controls
                           if ctx.order[id(arm_control)] < ctx.order[id(e)]]
        if not causal_controls:
            return ctx.fail(
                BOUNDARY_NONE,
                "the lifecycle final ARM control did not precede ACTION provenance",
            )
        # The live controller acknowledges the first ACTION ownership sample before
        # dispatching the stimulus. A later duplicate arm-state sample must not move
        # the latency origin forward and rescue an over-budget transition.
        ctx.lifecycle_action_control = min(
            causal_controls, key=lambda e: ctx.order[id(e)])
        causal_terminals = [e for e in terminal_candidates
                            if ctx.order[id(ctx.lifecycle_action_control)] < ctx.order[id(e)]]
        if not causal_terminals:
            return ctx.fail(
                BOUNDARY_NONE,
                "the lifecycle terminal sample preceded its ACTION control provenance",
            )
        ctx.lifecycle_transition_event = min(
            causal_terminals, key=lambda e: ctx.order[id(e)])
        preterminal_action = [
            e for e in own if e.phase == PHASE_ACTION
            and ctx.order[id(ctx.lifecycle_action_control)] <= ctx.order[id(e)]
            and ctx.order[id(e)] < ctx.order[id(ctx.lifecycle_transition_event)]]
        clear_mask = (ctx.spec.lifecycle_arm_required_flags &
                      ctx.spec.lifecycle_terminal_forbidden_flags)
        set_mask = (ctx.spec.lifecycle_arm_forbidden_flags &
                    ctx.spec.lifecycle_terminal_required_flags)
        always_required = (ctx.spec.lifecycle_arm_required_flags &
                           ctx.spec.lifecycle_terminal_required_flags)
        always_forbidden = (ctx.spec.lifecycle_arm_forbidden_flags &
                            ctx.spec.lifecycle_terminal_forbidden_flags)
        prior_flags = ctx.lifecycle_action_control.ownership_flags
        for e in preterminal_action:
            flags = e.ownership_flags
            if ((flags & always_required) != always_required
                    or flags & always_forbidden
                    or ((prior_flags & clear_mask) != clear_mask
                        and flags & clear_mask & ~prior_flags)
                    or ((prior_flags & set_mask) and
                        (prior_flags & set_mask & ~flags))):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "the lifecycle ACTION state did not progress monotonically toward terminal",
                    action_samples=len(preterminal_action),
                    ownership_flags=flags,
                )
            prior_flags = flags
        if ctx.spec.max_lifecycle_transition_ms <= 0:
            return ctx.fail(
                BOUNDARY_NONE,
                "the lifecycle spec has no positive transition-latency budget",
            )
        delta_ns = (ctx.lifecycle_transition_event.timestamp_ns -
                    ctx.lifecycle_action_control.timestamp_ns)
        if delta_ns < 0:
            return ctx.fail(BOUNDARY_NONE, "lifecycle event timestamps regressed")
        ctx.lifecycle_latency_ms = delta_ns / 1_000_000.0
        if ctx.lifecycle_latency_ms > ctx.spec.max_lifecycle_transition_ms:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the presenter lifecycle transition exceeded its immediate-response budget",
                latency_ms=ctx.lifecycle_latency_ms,
                budget_ms=ctx.spec.max_lifecycle_transition_ms,
            )
        terminal_phase_events = [e for e in own
                                 if e.phase == ctx.spec.lifecycle_terminal_phase
                                 and ctx.order[id(e)] >= ctx.order[id(ctx.lifecycle_transition_event)]]
        stable_events = [e for e in own
                         if ctx.order[id(e)] >= ctx.order[id(ctx.lifecycle_transition_event)]
                         and e.phase <= ctx.spec.lifecycle_terminal_phase]
        # OS pointer ownership and Slate presenter state change asynchronously at a
        # lifecycle edge. Preparatory ARM samples and monotonic ACTION intermediates
        # may therefore disagree briefly. Require coherent provenance at the final ARM
        # control and every settled terminal sample. The ACTION control proves causal
        # ordering and monotonic state progression, but its OS sample may already see
        # the new pointer/focus state before Slate has consumed the transition.
        checkpoints = [arm_control, *stable_events]
        coherent_state = (
            OWNERSHIP_VIEWPORT_ATTACHED | OWNERSHIP_POINTER_INSIDE |
            OWNERSHIP_APPLICATION_ACTIVE)
        coherent_windows = {
            e.owner_window for e in own
            if e.ownership_flags & OWNERSHIP_SAMPLE_VALID}
        seen_checkpoints = set()
        for e in checkpoints:
            if id(e) in seen_checkpoints:
                continue
            seen_checkpoints.add(id(e))
            should_be_coherent = (
                e.ownership_flags & coherent_state) == coherent_state
            sample_is_coherent = bool(e.ownership_flags & OWNERSHIP_SAMPLE_VALID)
            if sample_is_coherent != should_be_coherent:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "lifecycle presenter state disagrees with exact viewport ownership "
                    "provenance at a causal checkpoint",
                    ownership_flags=e.ownership_flags,
                    sample_valid=sample_is_coherent,
                    phase=e.phase,
                )
            if should_be_coherent:
                if (e.owner_window == 0 or e.pointer_window == 0
                        or e.rect_right <= e.rect_left
                        or e.rect_bottom <= e.rect_top):
                    return ctx.fail(
                        BOUNDARY_NONE,
                        "a root-coherent lifecycle state lacks foreground/pointer HWND "
                        "and valid viewport rectangle",
                        owner_window=e.owner_window, pointer_window=e.pointer_window,
                    )
        if len(coherent_windows) != 1:
            return ctx.fail(
                BOUNDARY_NONE,
                "exact viewport HWND changed during one lifecycle assertion",
                coherent_windows=sorted(coherent_windows),
            )
        if not terminal_phase_events or any(
                not lifecycle_matches(
                    e, ctx.spec.lifecycle_terminal_required_flags,
                    ctx.spec.lifecycle_terminal_forbidden_flags)
                for e in stable_events):
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the presenter lifecycle terminal state did not remain stable through "
                "the required phase",
                terminal_phase=ctx.spec.lifecycle_terminal_phase,
                samples=len(terminal_phase_events),
            )


def _phase_shell(ctx):
    # C2 ADR 0021 system-menu shell lifecycle. The shell flag is observational,
    # emitted from the exact role+visibility lease pair. Prove one contiguous open
    # interval and a stable closed DWELL before inspecting the resolver/Win32 joins.
    ctx.shell_first_active = None
    ctx.shell_last_active = None
    ctx.shell_close_event = None
    ctx.shell_restore_latency_ms = None
    ctx.shell_ue_stages = None
    ctx.shell_open_action = None
    ctx.shell_close_action = None
    ctx.shell_ownership_surface = None
    if ctx.spec.required_shell_lifecycle:
        own = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
               if e.producer == PRODUCER_UE]
        if not own:
            return ctx.fail(BOUNDARY_OWNERSHIP, "required system-menu ownership evidence is absent")
        for e in own:
            if (not (e.ownership_flags & OWNERSHIP_SAMPLE_VALID)
                    or e.viewport_generation == 0 or e.owner_window == 0
                    or e.pointer_window == 0 or e.rect_right <= e.rect_left
                    or e.rect_bottom <= e.rect_top):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a system-menu ownership sample lacks coherent viewport provenance",
                    ownership_flags=e.ownership_flags,
                )
            if e.ownership_flags & OWNERSHIP_ORIGINAL_VIEW:
                return ctx.fail(BOUNDARY_NONE, "the system-menu row entered Original View")
            if e.ownership_flags & OWNERSHIP_DRAG_FAMILY_MASK:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a drag family competed with the system-menu cursor shell",
                    ownership_flags=e.ownership_flags,
                )
        ownership_surfaces = {
            (e.viewport_generation, e.owner_window, e.pointer_window,
             e.hotspot_x, e.hotspot_y,
             e.rect_left, e.rect_top, e.rect_right, e.rect_bottom)
            for e in own
        }
        if len(ownership_surfaces) != 1:
            return ctx.fail(
                BOUNDARY_NONE,
                "the stationary system-menu interval changed viewport/HWND ownership",
                ownership_surfaces=sorted(ownership_surfaces),
            )
        ctx.shell_ownership_surface = next(iter(ownership_surfaces))
        arm = [e for e in own if e.phase == PHASE_ARM]
        if not arm or any(e.ownership_flags & OWNERSHIP_SETTINGS_SHELL_ACTIVE for e in arm):
            return ctx.fail(
                BOUNDARY_NONE,
                "the system-menu shell was not proven absent in the final ARM baseline",
            )
        post = [e for e in own if e.phase in (PHASE_ACTION, PHASE_DWELL)]
        active_indices = [i for i, e in enumerate(post)
                          if e.ownership_flags & OWNERSHIP_SETTINGS_SHELL_ACTIVE]
        if not active_indices:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the production system-menu shell never acquired its cursor leases",
            )
        first_index, last_index = active_indices[0], active_indices[-1]
        if any(not (post[i].ownership_flags & OWNERSHIP_SETTINGS_SHELL_ACTIVE)
               for i in range(first_index, last_index + 1)):
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the system-menu cursor lease flickered during its held interval",
            )
        ctx.shell_first_active = post[first_index]
        ctx.shell_last_active = post[last_index]
        closed = [e for e in post[last_index + 1:]
                  if not (e.ownership_flags & OWNERSHIP_SETTINGS_SHELL_ACTIVE)]
        dwell = [e for e in post if e.phase == PHASE_DWELL]
        if not closed or not dwell or any(
                e.ownership_flags & OWNERSHIP_SETTINGS_SHELL_ACTIVE for e in dwell):
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the system-menu cursor leases were not cleared and held closed through DWELL",
            )
        ctx.shell_close_event = closed[0]

        actions = [e for e in ctx.by_boundary.get(BOUNDARY_INPUT, [])
                   if e.producer == PRODUCER_UE and e.phase == PHASE_ACTION]
        marker_mask = EVENT_SETTINGS_SHELL_OPEN | EVENT_SETTINGS_SHELL_CLOSE
        markers = [e for e in actions if e.event_flags & (
            marker_mask | EVENT_SETTINGS_SHELL_ACCEPTED)]
        if any(e.event_flags not in (
                EVENT_SYNTHETIC | EVENT_SETTINGS_SHELL_OPEN,
                EVENT_SYNTHETIC | EVENT_SETTINGS_SHELL_CLOSE,
                EVENT_SYNTHETIC | EVENT_SETTINGS_SHELL_OPEN |
                    EVENT_SETTINGS_SHELL_ACCEPTED,
                EVENT_SYNTHETIC | EVENT_SETTINGS_SHELL_CLOSE |
                    EVENT_SETTINGS_SHELL_ACCEPTED)
               for e in markers):
            return ctx.fail(
                BOUNDARY_NONE,
                "a system-menu action marker is not a mutually-exclusive declared synthetic event",
            )
        opens = [e for e in markers if e.event_flags ==
                 EVENT_SYNTHETIC | EVENT_SETTINGS_SHELL_OPEN]
        closes = [e for e in markers if e.event_flags ==
                  EVENT_SYNTHETIC | EVENT_SETTINGS_SHELL_CLOSE]
        accepted_opens = [e for e in markers if e.event_flags ==
                          EVENT_SYNTHETIC | EVENT_SETTINGS_SHELL_OPEN |
                          EVENT_SETTINGS_SHELL_ACCEPTED]
        accepted_closes = [e for e in markers if e.event_flags ==
                           EVENT_SYNTHETIC | EVENT_SETTINGS_SHELL_CLOSE |
                           EVENT_SETTINGS_SHELL_ACCEPTED]
        if (len(opens) != 1 or len(closes) != 1
                or len(accepted_opens) != 1 or len(accepted_closes) != 1):
            return ctx.fail(
                BOUNDARY_NONE,
                "the system-menu interval lacks one authoritative action/accepted pair",
                open_actions=len(opens), close_actions=len(closes),
                accepted_opens=len(accepted_opens), accepted_closes=len(accepted_closes),
            )
        ctx.shell_open_action = opens[0]
        ctx.shell_close_action = closes[0]
        shell_open_accepted = accepted_opens[0]
        shell_close_accepted = accepted_closes[0]
        if (ctx.order[id(ctx.shell_open_action)] >= ctx.order[id(ctx.shell_first_active)]
                or ctx.order[id(ctx.shell_open_action)] >= ctx.order[id(shell_open_accepted)]
                or ctx.order[id(shell_open_accepted)] >= ctx.order[id(ctx.shell_first_active)]
                or ctx.order[id(ctx.shell_close_action)] <= ctx.order[id(ctx.shell_last_active)]
                or ctx.order[id(ctx.shell_close_action)] >= ctx.order[id(shell_close_accepted)]
                or ctx.order[id(shell_close_accepted)] >= ctx.order[id(ctx.shell_close_event)]):
            return ctx.fail(
                BOUNDARY_NONE,
                "the system-menu action markers do not causally bracket shell ownership",
            )


def _phase_client(ctx):
    # CLIENT -- the declared action must reach, and then HOLD, the expected state.
    # Only the live bridge producer carries authority, the transition must occur in
    # ACTION/DWELL (a pre-existing state recorded in ARM is not the declared
    # action's transition), and every observation from the transition onward must
    # still be the expected state -- a revert-then-return mid-dwell is not stable.
    ctx.client_reach = None  # merge-order position of the transition
    ctx.client_txn = None    # the client transition event itself
    ctx.local_role_reach_pos = None
    busy_client_open = None
    busy_client_close = None
    if ctx.spec.required_busy_lifecycle:
        missing = ctx.require_present(BOUNDARY_CLIENT)
        if missing:
            return missing
        client_events = [e for e in ctx.by_boundary.get(BOUNDARY_CLIENT, [])
                         if e.producer == ctx.active_bridge]
        baseline = [e for e in client_events if e.phase == PHASE_ARM
                    and e.mode == ctx.spec.expected_mode and e.busy_counter == 0]
        if not baseline:
            return ctx.fail(
                BOUNDARY_NONE,
                "the client-authored busy baseline was not proven before the action",
                expected_mode=ctx.spec.expected_mode,
            )
        ctx.client_busy_cycles = []
        open_event = None
        last_client_gen = max(
            (e.application_generation for e in baseline), default=0)
        for e in (event for event in client_events if event.phase != PHASE_ARM):
            if e.application_generation < last_client_gen:
                return ctx.fail(
                    BOUNDARY_CLIENT,
                    "application generation regressed during the client busy lifecycle",
                    application_generation=e.application_generation, prior=last_client_gen,
                )
            last_client_gen = e.application_generation
            is_busy = e.mode == MODE_BUSY and e.busy_counter > 0
            is_restored = e.mode == ctx.spec.expected_mode and e.busy_counter == 0
            if not is_busy and not is_restored:
                return ctx.fail(
                    BOUNDARY_CLIENT,
                    "the client published an invalid state during the busy lifecycle",
                    observed_mode=e.mode, busy_counter=e.busy_counter,
                    expected_mode=ctx.spec.expected_mode,
                )
            if is_busy and open_event is None:
                open_event = e
            elif is_restored and open_event is not None:
                ctx.client_busy_cycles.append((open_event, e))
                open_event = None
        if not ctx.client_busy_cycles:
            return ctx.fail(BOUNDARY_CLIENT, "the client never completed a declared busy interval")
        if open_event is not None:
            return ctx.fail(
                BOUNDARY_CLIENT,
                "the client never closed and restored its final busy interval",
                busy_counter=open_event.busy_counter,
            )
        busy_client_open = ctx.client_busy_cycles[0][0]
        busy_client_close = ctx.client_busy_cycles[-1][1]
        ctx.client_reach = ctx.order[id(busy_client_close)]
        ctx.client_txn = busy_client_close
    elif (ctx.spec.required_shell_lifecycle or ctx.spec.cursor_size_preview_tours
          or ctx.spec.required_original_view_scale_cycle
          or ctx.spec.required_monitor_dpi_transition):
        missing = ctx.require_present(BOUNDARY_CLIENT)
        if missing:
            return missing
        client_events = [e for e in ctx.by_boundary.get(BOUNDARY_CLIENT, [])
                         if e.producer == ctx.active_bridge]
        baseline = [e for e in client_events if e.phase == PHASE_ARM
                    and e.mode == ctx.spec.expected_mode]
        if not baseline:
            return ctx.fail(
                BOUNDARY_NONE,
                "the client-authored semantic baseline was not proven before the local cursor transaction",
                expected_mode=ctx.spec.expected_mode,
            )
        ctx.client_txn = baseline[-1]
        ctx.client_reach = ctx.order[id(ctx.client_txn)]
        checked_client_events = (client_events if ctx.spec.required_shell_lifecycle else
                                 [e for e in client_events
                                  if ctx.order[id(e)] >= ctx.order[id(ctx.client_txn)]])
        if any(e.mode != ctx.spec.expected_mode for e in checked_client_events):
            return ctx.fail(
                BOUNDARY_CLIENT,
                "the client semantic changed during a local cursor-only transaction",
                expected_mode=ctx.spec.expected_mode,
            )
    elif ctx.spec.expected_mode:
        missing = ctx.require_present(BOUNDARY_CLIENT)
        if missing:
            return missing
        client_events = [e for e in ctx.by_boundary.get(BOUNDARY_CLIENT, [])
                         if e.producer == ctx.active_bridge]
        for e in client_events:
            if e.phase == PHASE_ARM:
                continue
            if e.mode == ctx.spec.expected_mode and (
                    not ctx.spec.expected_role or e.role == ctx.spec.expected_role):
                ctx.client_reach = ctx.order[id(e)]
                ctx.client_txn = e
                break
        if ctx.client_reach is None:
            return ctx.fail(
                BOUNDARY_CLIENT,
                "client never applied the expected mode/role after the declared action",
                expected_mode=ctx.spec.expected_mode, expected_role=ctx.spec.expected_role,
            )
        for e in client_events:
            if ctx.order[id(e)] < ctx.client_reach:
                continue
            if e.mode != ctx.spec.expected_mode:
                return ctx.fail(
                    BOUNDARY_CLIENT,
                    "client did not hold the expected mode through the interval",
                    observed_mode=e.mode, expected_mode=ctx.spec.expected_mode,
                )
            if ctx.spec.expected_role and e.role != ctx.spec.expected_role:
                return ctx.fail(
                    BOUNDARY_CLIENT,
                    "client did not hold the expected role through the interval",
                    observed_role=e.role, expected_role=ctx.spec.expected_role,
                )


def _phase_input(ctx):
    # INPUT -- an EVENT_NATIVE flag is undeclared by definition and always fails;
    # declared input never carries it. A quiescent dwell must additionally contain
    # no further actions or causal descendants after it settles.
    missing = ctx.require_present(BOUNDARY_INPUT)
    if missing:
        return missing
    for e in ctx.by_boundary.get(BOUNDARY_INPUT, []):
        if e.has_flag(EVENT_NATIVE):
            return ctx.fail(
                BOUNDARY_INPUT,
                "an undeclared native mouse/focus event entered the assertion "
                "interval and could mask a stale-state failure",
                native_message=e.native_message,
            )
        if ctx.spec.dwell == "quiescent" and e.phase == PHASE_DWELL and (
            e.has_flag(EVENT_SYNTHETIC) or e.has_flag(EVENT_CAUSAL_DESCENDANT)
        ):
            return ctx.fail(
                BOUNDARY_INPUT,
                "the quiescent dwell was not quiet: a new action or causal "
                "descendant occurred after the interval settled",
                native_message=e.native_message,
            )


def _build_pass_result(ctx):
    pass_evidence = {}
    pass_evidence.update(ctx.cursor_size_evidence)
    pass_evidence.update(ctx.semantic_evidence)
    if ctx.lifecycle_latency_ms is not None:
        pass_evidence["lifecycle_transition_ms"] = ctx.lifecycle_latency_ms
        pass_evidence["lifecycle_win32_transition_ms"] = ctx.lifecycle_win32_latency_ms
        pass_evidence["lifecycle_budget_ms"] = ctx.spec.max_lifecycle_transition_ms
        pass_evidence["lifecycle_terminal_phase"] = ctx.spec.lifecycle_terminal_phase
    if ctx.shell_restore_latency_ms is not None and ctx.shell_ue_stages is not None:
        baseline_resolution, shell_resolution, restored_resolution = ctx.shell_ue_stages
        pass_evidence["shell_restore_ms"] = ctx.shell_restore_latency_ms
        pass_evidence["shell_restore_budget_ms"] = ctx.spec.max_shell_restore_ms
        pass_evidence["shell_baseline_handle"] = baseline_resolution.handle_id
        pass_evidence["shell_override_handle"] = shell_resolution.handle_id
        pass_evidence["shell_restored_handle"] = restored_resolution.handle_id
    return Result(
        True, BOUNDARY_COUNT, "ok", ctx.spec.scenario_id, ctx.spec.name, pass_evidence)


def evaluate_journal(journal: Journal, spec: ScenarioSpec,
                     expected_token_hash: int | None = None) -> Result:
    """Merge the journal for the spec's scenario/generation, then evaluate. A
    journal-integrity violation is reported as an earliest-boundary (NONE)
    failure rather than raising. The live runner passes expected_token_hash to
    reject a foreign or stale mapping; offline fixtures leave it None."""
    try:
        if not isinstance(journal.rings, list):
            raise CursorCertError("journal rings must be a list")
        if len(journal.rings) != PRODUCER_COUNT:
            raise CursorCertError(
                f"journal must carry exactly {PRODUCER_COUNT} rings, "
                f"got {len(journal.rings)}")
        if any(not isinstance(ring, Ring) for ring in journal.rings):
            raise CursorCertError("journal ring directory contains a non-Ring slot")
        if spec.required_stationary_semantic_transition:
            active_bridge = active_bridge_producer(journal.control)
            for producer, label in ((active_bridge, "active bridge"),
                                    (PRODUCER_UE, "UE")):
                if not (journal.rings[producer].status & RING_STATUS_JOINED):
                    raise CursorCertError(
                        f"the stopped-pointer semantic {label} producer is not joined")
        merged = merge_generation(
            journal, spec.scenario_id, journal.control.scenario_generation,
            expected_token_hash,
        )
    except CursorCertError as exc:
        return Result(False, BOUNDARY_NONE, str(exc), spec.scenario_id, spec.name)
    return evaluate(
        merged, spec, active_bridge_producer(journal.control),
        ue_ring_status=journal.rings[PRODUCER_UE].status)




_PHASES = (
    _phase_validation,
    _phase_cache,
    _phase_detach,
    _phase_required_and_empty,
    _phase_semantic,
    _phase_cursor_size_tours,
    _phase_monitor_dpi,
    _phase_original_view,
    _phase_fixture_integrity,
    _phase_lifecycle,
    _phase_shell,
    _phase_client,
    _phase_bridge,
    _phase_ue,
    _phase_win32,
    _phase_ownership,
    _phase_input,
)


def evaluate(events, spec, active_bridge=PRODUCER_BRIDGE,
             ue_ring_status=None) -> Result:
    """Grade one merged, ordered trace, returning the earliest failing boundary.
    active_bridge is the live bridge producer (post-reload it is the spare); only
    that producer's client/bridge events carry cursor authority."""
    ctx = _EvalContext(events, spec, active_bridge, ue_ring_status)
    for _phase in _PHASES:
        _result = _phase(ctx)
        if _result is not None:
            return _result
    return _build_pass_result(ctx)
