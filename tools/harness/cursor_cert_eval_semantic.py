"""ADR 0024 stopped-pointer semantic-transition grader (evaluate segment).

The four segments share a _SemanticScratch instance and each returns the
earliest failing Result or None to continue. _phase_semantic drives them."""
from __future__ import annotations

try:  # package import, or flat/file-path load
    from .cursor_cert_model import *  # noqa: F401,F403
except ImportError:  # pragma: no cover
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
    from cursor_cert_model import *  # type: ignore[no-redef]  # noqa


class _SemanticScratch:
    """Cross-segment locals of the stopped-pointer semantic grader."""


def _semantic_markers(ctx, s):
    """Validate the stopped-pointer authority, the input intent/accepted marker
    pair, and the single stationary ownership surface.
    Returns the earliest failing Result, or None to continue."""
    zero_epoch_authority = next((e for e in ctx.interval
                                 if e.producer == ctx.active_bridge
                                 and e.boundary in (BOUNDARY_CLIENT, BOUNDARY_BRIDGE)
                                 and e.bridge_epoch == 0), None)
    if zero_epoch_authority is not None:
        return ctx.fail(
            BOUNDARY_NONE,
            "the stopped-pointer semantic authority carries an invalid zero bridge epoch",
            authority_boundary=BOUNDARY_NAME[zero_epoch_authority.boundary],
            sequence=zero_epoch_authority.sequence,
        )
    if (ctx.spec.expected_mode not in (MODE_COMBAT, MODE_SPELL)
            or ctx.spec.max_semantic_transition_ms <= 0):
        return ctx.fail(
            BOUNDARY_NONE,
            "the stopped-pointer semantic transition spec is malformed",
            expected_mode=ctx.spec.expected_mode,
            budget_ms=ctx.spec.max_semantic_transition_ms,
        )
    request_flag = (EVENT_SEMANTIC_COMBAT_REQUEST
                    if ctx.spec.expected_mode == MODE_COMBAT
                    else EVENT_SEMANTIC_SPELL_REQUEST)
    request_mask = EVENT_SEMANTIC_COMBAT_REQUEST | EVENT_SEMANTIC_SPELL_REQUEST
    semantic_marker_mask = request_mask | EVENT_SEMANTIC_REQUEST_ACCEPTED
    markers = [e for e in ctx.by_boundary.get(BOUNDARY_INPUT, [])
               if e.event_flags & semantic_marker_mask]
    if len(markers) != 2:
        return ctx.fail(
            BOUNDARY_NONE,
            "the production semantic-toggle marker pair is incomplete",
            expected=2, observed=len(markers),
        )
    s.intent, s.accepted = markers
    if (s.intent.native_message == 0
            or s.accepted.native_message != s.intent.native_message
            or ctx.order[id(s.accepted)] <= ctx.order[id(s.intent)]):
        return ctx.fail(
            BOUNDARY_NONE,
            "the semantic-toggle markers are not bound to one ordered action",
            intent_nonce=s.intent.native_message,
            accepted_nonce=s.accepted.native_message,
        )
    for marker, should_accept in ((s.intent, False), (s.accepted, True)):
        expected_flags = (request_flag |
                          (EVENT_SEMANTIC_REQUEST_ACCEPTED
                           if should_accept else 0))
        full_expected_flags = EVENT_SYNTHETIC | expected_flags
        if (marker.producer != PRODUCER_UE or marker.phase != PHASE_ACTION
                or not marker.has_flag(EVENT_SYNTHETIC)
                or marker.event_flags & request_mask != request_flag
                or marker.has_flag(EVENT_SEMANTIC_REQUEST_ACCEPTED) != should_accept
                or marker.mode != ctx.spec.expected_mode
                or marker.event_flags != full_expected_flags):
            return ctx.fail(
                BOUNDARY_NONE,
                "a semantic-toggle marker is malformed or names the wrong stance",
                event_flags=marker.event_flags, producer=marker.producer,
                phase=marker.phase, expected_mode=ctx.spec.expected_mode,
            )
    ownership = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                 if e.phase in (PHASE_ARM, PHASE_ACTION, PHASE_DWELL)]
    if (not any(e.phase == PHASE_ARM for e in ownership)
            or not any(e.phase == PHASE_ACTION for e in ownership)
            or not any(e.phase == PHASE_DWELL for e in ownership)):
        return ctx.fail(
            BOUNDARY_OWNERSHIP,
            "the stopped-pointer interval lacks ownership evidence in every phase",
        )
    forbidden_ownership = (
        OWNERSHIP_ORIGINAL_VIEW | OWNERSHIP_DRAG_FAMILY_MASK)
    required_ownership = (
        OWNERSHIP_SAMPLE_VALID | OWNERSHIP_LIFECYCLE_STATE_VALID |
        OWNERSHIP_VIEWPORT_ATTACHED | OWNERSHIP_POINTER_INSIDE |
        OWNERSHIP_APPLICATION_ACTIVE | OWNERSHIP_CUSTOM_INSTALLED)
    stationary_surfaces = set()
    for event in ownership:
        if (event.producer != PRODUCER_UE
                or (event.ownership_flags & required_ownership) != required_ownership
                or event.viewport_generation == 0 or event.owner_window == 0
                or event.pointer_window == 0
                or event.rect_right <= event.rect_left
                or event.rect_bottom <= event.rect_top):
            return ctx.fail(
                BOUNDARY_NONE,
                "a stopped-pointer ownership sample is not a coherent viewport observation",
                ownership_flags=event.ownership_flags,
            )
        if (event.ownership_flags & forbidden_ownership
                or event.has_flag(EVENT_CAPTURED)
                or event.has_flag(EVENT_NONCLIENT)
                or event.capture_owner != 0):
            return ctx.fail(
                BOUNDARY_NONE,
                "a competing owner or capture contaminated the stopped-pointer interval",
                ownership_flags=event.ownership_flags,
                event_flags=event.event_flags,
            )
        stationary_surfaces.add((
            event.viewport_generation, event.owner_window, event.pointer_window,
            event.slate_hit_path,
            event.hotspot_x, event.hotspot_y,
            event.rect_left, event.rect_top, event.rect_right, event.rect_bottom,
        ))
    if len(stationary_surfaces) != 1:
        return ctx.fail(
            BOUNDARY_OWNERSHIP,
            "the semantic transition moved the pointer or changed its viewport/HWND surface",
            surfaces=sorted(stationary_surfaces),
        )
    s.stationary_surface = next(iter(stationary_surfaces))


def _semantic_authority(ctx, s):
    """Build the per-boundary authority baselines/terminals/paths and prove the
    CLIENT and BRIDGE authority paths agree.
    Returns the earliest failing Result, or None to continue."""
    s.boundary_latencies = {}
    s.authority_baselines = {}
    s.authority_terminals = {}
    s.authority_paths = {}
    s.authority_arm_paths = {}
    for boundary in (BOUNDARY_CLIENT, BOUNDARY_BRIDGE):
        authored = [e for e in ctx.by_boundary.get(boundary, [])
                    if e.producer == ctx.active_bridge]
        arm = [e for e in authored if e.phase == PHASE_ARM]
        if not arm or arm[-1].mode != MODE_DEFAULT or arm[-1].busy_counter != 0:
            return ctx.fail(
                BOUNDARY_NONE,
                "the semantic transition has no idle DEFAULT authority baseline",
                authority_boundary=BOUNDARY_NAME[boundary],
                arm_mode=(arm[-1].mode if arm else MODE_UNKNOWN),
              )
        if any(e.mode not in (MODE_DEFAULT, ctx.spec.expected_mode)
               or e.busy_counter != 0 for e in arm):
            return ctx.fail(
                boundary,
                "the semantic ARM fixture published an undeclared authority state",
                observed=[(e.mode, e.busy_counter) for e in arm],
            )
        s.authority_arm_paths[boundary] = arm
        if boundary == BOUNDARY_BRIDGE:
            for previous, current in zip(arm, arm[1:]):
                if current.commit_seq <= previous.commit_seq:
                    return ctx.fail(
                        boundary,
                        "the semantic ARM authority commits did not advance monotonically",
                        prior_commit=previous.commit_seq,
                        commit_seq=current.commit_seq,
                    )
        s.authority_baselines[boundary] = arm[-1]
        post = [e for e in authored if ctx.order[id(e)] > ctx.order[id(s.intent)]]
        terminal = next((e for e in post
                         if e.phase == PHASE_ACTION
                         and e.mode == ctx.spec.expected_mode
                         and e.busy_counter == 0), None)
        if terminal is None:
            return ctx.fail(
                boundary,
                "the production toggle never reached the requested semantic mode",
                expected_mode=ctx.spec.expected_mode,
            )
        if ctx.order[id(terminal)] <= ctx.order[id(s.accepted)]:
            return ctx.fail(
                BOUNDARY_NONE,
                "the semantic authority transition predates request acceptance",
                authority_boundary=BOUNDARY_NAME[boundary],
            )
        if any(e.mode not in (MODE_DEFAULT, ctx.spec.expected_mode)
               or e.busy_counter != 0 for e in post):
            return ctx.fail(
                boundary,
                "the stopped-pointer authority path published an undeclared intermediate",
                observed=[(e.mode, e.busy_counter) for e in post],
            )
        terminal_pos = ctx.order[id(terminal)]
        if any(e.bridge_epoch != terminal.bridge_epoch
               or e.source_did != terminal.source_did
               or e.hotspot_x != terminal.hotspot_x
               or e.hotspot_y != terminal.hotspot_y
               or e.role != terminal.role
               or e.mode != terminal.mode
               or e.busy_counter != terminal.busy_counter
               or e.application_generation != terminal.application_generation
               or e.input_fence != terminal.input_fence
               or (boundary == BOUNDARY_BRIDGE
                   and e.commit_seq != terminal.commit_seq)
               for e in authored if ctx.order[id(e)] >= terminal_pos):
            return ctx.fail(
                boundary,
                "the semantic authority reverted after reaching its terminal mode",
                expected_mode=ctx.spec.expected_mode,
            )
        latency_ms = (terminal.timestamp_ns - s.intent.timestamp_ns) / 1_000_000.0
        if latency_ms < 0:
            return ctx.fail(BOUNDARY_NONE, "semantic transition timestamps regressed")
        if latency_ms > ctx.spec.max_semantic_transition_ms:
            return ctx.fail(
                boundary,
                "the stopped-pointer semantic authority transition exceeded its budget",
                latency_ms=latency_ms,
                budget_ms=ctx.spec.max_semantic_transition_ms,
            )
        s.boundary_latencies[BOUNDARY_NAME[boundary]] = latency_ms
        s.authority_terminals[boundary] = terminal
        s.authority_paths[boundary] = [
            e for e in post
            if ctx.order[id(e)] > ctx.order[id(s.accepted)]
            and ctx.order[id(e)] <= terminal_pos
        ]
    def authority_join(event) -> tuple:
        return (
            event.bridge_epoch,
            event.source_did,
            event.hotspot_x,
            event.hotspot_y,
            event.role,
            event.mode,
            event.busy_counter,
            event.application_generation,
              event.input_fence,
        )

    for label, client_event, bridge_event in (
            ("DEFAULT baseline", s.authority_baselines[BOUNDARY_CLIENT],
             s.authority_baselines[BOUNDARY_BRIDGE]),
            ("semantic terminal", s.authority_terminals[BOUNDARY_CLIENT],
             s.authority_terminals[BOUNDARY_BRIDGE])):
        client_join = authority_join(client_event)
        bridge_join = authority_join(bridge_event)
        if bridge_join != client_join:
            return ctx.fail(
                BOUNDARY_BRIDGE,
                f"the {label} BRIDGE publication does not exactly join its CLIENT authority",
                client_join=list(client_join),
                  bridge_join=list(bridge_join),
              )
    client_path = [authority_join(e) for e in s.authority_paths[BOUNDARY_CLIENT]]
    bridge_path = [authority_join(e) for e in s.authority_paths[BOUNDARY_BRIDGE]]
    if client_path != bridge_path:
        return ctx.fail(
            BOUNDARY_BRIDGE,
            "the CLIENT and BRIDGE semantic authority paths do not exactly join",
            client_path=[list(value) for value in client_path],
              bridge_path=[list(value) for value in bridge_path],
          )
    client_arm_path = [authority_join(e)
                       for e in s.authority_arm_paths[BOUNDARY_CLIENT]]
    bridge_arm_path = [authority_join(e)
                       for e in s.authority_arm_paths[BOUNDARY_BRIDGE]]
    if client_arm_path != bridge_arm_path:
        return ctx.fail(
            BOUNDARY_BRIDGE,
            "the CLIENT and BRIDGE semantic ARM fixture paths do not exactly join",
            client_path=[list(value) for value in client_arm_path],
            bridge_path=[list(value) for value in bridge_arm_path],
        )


def _semantic_ue(ctx, s):
    """Grade the UE resolver arm baseline and the terminal semantic resolution
    that answers the stopped-pointer publication.
    Returns the earliest failing Result, or None to continue."""
    s.ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
          if e.producer == PRODUCER_UE]
    invalid_arm_ue = [e for e in s.ue
                      if e.phase == PHASE_ARM
                      and (e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                           or e.handle_id == 0
                           or not e.has_flag(EVENT_VISIBLE))]
    if invalid_arm_ue:
        invalid = invalid_arm_ue[0]
        return ctx.fail(
            BOUNDARY_UE,
            "the semantic ARM fixture did not hold a visible custom UE cursor",
            sequence=invalid.sequence,
            cursor_type=invalid.cursor_type,
            handle_id=invalid.handle_id,
            event_flags=invalid.event_flags,
        )
    baseline_publication = s.authority_baselines[BOUNDARY_BRIDGE]
    ue_arm = [e for e in s.ue if e.phase == PHASE_ARM and e.mode == MODE_DEFAULT
              and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
              and e.handle_id != 0 and e.has_flag(EVENT_VISIBLE)]
    joined_arm = [e for e in ue_arm
                  if e.bridge_epoch == baseline_publication.bridge_epoch
                  and e.commit_seq == baseline_publication.commit_seq
                  and ctx.order[id(e)] >= ctx.order[id(baseline_publication)]]
    expected_arm = [e for e in joined_arm
                    if e.source_did == 0x06004D68
                    and e.role == ROLE_ARROW
                    and e.cursor_flags == 0
                    and e.classification == CLASS_KNOWN
                    and e.dpi != 0 and e.scale_percent != 0
                    and e.hotspot_x == 0 and e.hotspot_y == 0]
    if not expected_arm:
        return ctx.fail(
            BOUNDARY_UE,
            "the ARM UE DEFAULT resolution is not the expected joined catalog resource",
            joined_candidates=[(e.source_did, e.role, e.classification,
                                e.hotspot_x, e.hotspot_y) for e in joined_arm],
        )
    s.baseline_resolution = expected_arm[-1]
    expected_arm_semantic_did = (0x06004D6A
                                 if ctx.spec.expected_mode == MODE_COMBAT else 0x06004D6C)
    bridge_action_path = s.authority_paths[BOUNDARY_BRIDGE]
    prior_action_commit = baseline_publication.commit_seq
    for index, publication in enumerate(bridge_action_path):
        if publication.commit_seq <= prior_action_commit:
            return ctx.fail(
                BOUNDARY_BRIDGE,
                "the semantic ACTION authority commits did not advance monotonically",
                prior_commit=prior_action_commit,
                commit_seq=publication.commit_seq,
            )
        prior_action_commit = publication.commit_seq
        next_publication_pos = (
            ctx.order[id(bridge_action_path[index + 1])]
            if index + 1 < len(bridge_action_path) else len(ctx.interval))
        expected_publication_did = (
            0x06004D68 if publication.mode == MODE_DEFAULT
            else expected_arm_semantic_did)
        publication_resolution = next((resolution for resolution in s.ue
                                       if resolution.phase == PHASE_ACTION
                                       and ctx.order[id(resolution)] >= ctx.order[id(publication)]
                                       and ctx.order[id(resolution)] < next_publication_pos
                                       and resolution.mode == publication.mode
                                       and resolution.bridge_epoch == publication.bridge_epoch
                                       and resolution.commit_seq == publication.commit_seq
                                       and resolution.source_did == expected_publication_did
                                       and resolution.role == ROLE_ARROW
                                       and resolution.cursor_flags == 0
                                       and resolution.classification == CLASS_KNOWN
                                       and resolution.cursor_type == UE_CURSOR_TYPE_CUSTOM
                                       and resolution.handle_id != 0
                                       and resolution.has_flag(EVENT_VISIBLE)), None)
        if publication_resolution is None:
            return ctx.fail(
                BOUNDARY_UE,
                "a semantic ACTION authority publication has no joined UE resolution",
                mode=publication.mode,
                bridge_epoch=publication.bridge_epoch,
                commit_seq=publication.commit_seq,
            )
    arm_semantic_resolutions = []
    s.first_arm_publication_pos = min(
        ctx.order[id(publication)]
        for publication in s.authority_arm_paths[BOUNDARY_BRIDGE])
    for resolution in s.ue:
        if (resolution.phase != PHASE_ARM
                or resolution.cursor_type != UE_CURSOR_TYPE_CUSTOM
                or not resolution.has_flag(EVENT_VISIBLE)):
            continue
        common_ok = (resolution.role == ROLE_ARROW
                     and resolution.cursor_flags == 0
                     and resolution.classification == CLASS_KNOWN
                     and resolution.dpi == s.baseline_resolution.dpi
                     and resolution.scale_percent == s.baseline_resolution.scale_percent
                     and resolution.hotspot_x == s.baseline_resolution.hotspot_x
                     and resolution.hotspot_y == s.baseline_resolution.hotspot_y)
        default_ok = (resolution.mode == MODE_DEFAULT
                      and resolution.source_did == 0x06004D68
                      and resolution.handle_id == s.baseline_resolution.handle_id)
        semantic_ok = (resolution.mode == ctx.spec.expected_mode
                       and resolution.source_did == expected_arm_semantic_did
                       and resolution.handle_id != 0
                       and resolution.handle_id != s.baseline_resolution.handle_id)
        publication_joined = any(
            publication.mode == resolution.mode
            and publication.bridge_epoch == resolution.bridge_epoch
            and publication.commit_seq == resolution.commit_seq
            and ctx.order[id(resolution)] >= ctx.order[id(publication)]
            for publication in s.authority_arm_paths[BOUNDARY_BRIDGE])
        canonical_default_carry_in = (
            default_ok
            and ctx.order[id(resolution)] < s.first_arm_publication_pos)
        if (not common_ok
                or not (publication_joined or canonical_default_carry_in)
                or not (default_ok or semantic_ok)):
            return ctx.fail(
                BOUNDARY_UE,
                "the semantic ARM fixture resolved undeclared or unjoined catalog artwork",
                source_did=resolution.source_did,
                role=resolution.role,
                mode=resolution.mode,
                handle_id=resolution.handle_id,
                bridge_epoch=resolution.bridge_epoch,
                commit_seq=resolution.commit_seq,
            )
        if semantic_ok:
            arm_semantic_resolutions.append(resolution)
    baseline_metadata = (
        s.baseline_resolution.source_did,
        s.baseline_resolution.role,
        s.baseline_resolution.mode,
        s.baseline_resolution.cursor_flags,
        s.baseline_resolution.bridge_epoch,
        s.baseline_resolution.commit_seq,
        s.baseline_resolution.application_generation,
        s.baseline_resolution.classification,
        s.baseline_resolution.handle_id,
        s.baseline_resolution.dpi,
        s.baseline_resolution.scale_percent,
        s.baseline_resolution.hotspot_x,
        s.baseline_resolution.hotspot_y,
    )
    for resolution in s.ue:
        if (resolution.phase != PHASE_ARM
                or ctx.order[id(resolution)] <= ctx.order[id(s.baseline_resolution)]
                or resolution.cursor_type != UE_CURSOR_TYPE_CUSTOM
                or not resolution.has_flag(EVENT_VISIBLE)):
            continue
        observed_metadata = (
            resolution.source_did, resolution.role, resolution.mode,
            resolution.cursor_flags, resolution.bridge_epoch,
            resolution.commit_seq, resolution.application_generation,
            resolution.classification, resolution.handle_id, resolution.dpi,
            resolution.scale_percent, resolution.hotspot_x, resolution.hotspot_y,
        )
        if observed_metadata != baseline_metadata:
            return ctx.fail(
                BOUNDARY_UE,
                "the UE DEFAULT catalog baseline changed before semantic intent",
                observed_metadata=list(observed_metadata),
                baseline_metadata=list(baseline_metadata),
            )
    ue_post = [e for e in s.ue if ctx.order[id(e)] > ctx.order[id(s.intent)]]
    invalid_post_resolution = next((e for e in ue_post
                                    if e.phase not in (PHASE_ACTION, PHASE_DWELL)
                                    or e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                                    or e.handle_id == 0
                                    or not e.has_flag(EVENT_VISIBLE)), None)
    if invalid_post_resolution is not None:
        return ctx.fail(
            BOUNDARY_UE,
            "UE published a hidden or unresolved cursor after semantic intent",
            sequence=invalid_post_resolution.sequence,
            phase=invalid_post_resolution.phase,
            cursor_type=invalid_post_resolution.cursor_type,
            handle_id=invalid_post_resolution.handle_id,
            event_flags=invalid_post_resolution.event_flags,
        )
    s.terminal_resolution = next((e for e in ue_post
                                if e.phase == PHASE_ACTION
                                and e.mode == ctx.spec.expected_mode
                                and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                                and e.handle_id != 0 and e.has_flag(EVENT_VISIBLE)), None)
    if s.terminal_resolution is None:
        return ctx.fail(
            BOUNDARY_UE,
            "UE never resolved the requested stopped-pointer semantic",
            expected_mode=ctx.spec.expected_mode,
        )
    if ctx.order[id(s.terminal_resolution)] <= ctx.order[id(s.accepted)]:
        return ctx.fail(BOUNDARY_NONE, "the UE semantic resolution predates request acceptance")
    semantic_publication = s.authority_terminals[BOUNDARY_BRIDGE]
    expected_semantic_did = (0x06004D6A if ctx.spec.expected_mode == MODE_COMBAT
                             else 0x06004D6C)
    if (s.terminal_resolution.bridge_epoch != semantic_publication.bridge_epoch
            or s.terminal_resolution.commit_seq != semantic_publication.commit_seq
            or ctx.order[id(s.terminal_resolution)] < ctx.order[id(semantic_publication)]
            or s.terminal_resolution.source_did != expected_semantic_did
            or s.terminal_resolution.role != ROLE_ARROW
            or s.terminal_resolution.cursor_flags != 0
            or s.terminal_resolution.classification != CLASS_KNOWN
            or s.terminal_resolution.hotspot_x != 0
            or s.terminal_resolution.hotspot_y != 0
            or s.terminal_resolution.application_generation !=
                s.baseline_resolution.application_generation):
        return ctx.fail(
            BOUNDARY_UE,
            "the ACTION UE semantic resolution is not the expected joined catalog resource",
            resolved_epoch=s.terminal_resolution.bridge_epoch,
            published_epoch=semantic_publication.bridge_epoch,
            resolved_commit=s.terminal_resolution.commit_seq,
            published_commit=semantic_publication.commit_seq,
            resolved_source_did=s.terminal_resolution.source_did,
              expected_source_did=expected_semantic_did,
          )
    if (not arm_semantic_resolutions
            or any(e.handle_id != s.terminal_resolution.handle_id
                   for e in arm_semantic_resolutions)):
        return ctx.fail(
            BOUNDARY_UE,
            "the graded ARM fixture did not prime the terminal semantic artwork",
        )
    if any(e.mode not in (MODE_UNKNOWN, MODE_DEFAULT, ctx.spec.expected_mode)
           for e in ue_post):
        return ctx.fail(
            BOUNDARY_UE,
            "UE resolved an undeclared semantic during the stopped-pointer transition",
            observed_modes=[e.mode for e in ue_post],
        )
    s.terminal_resolution_pos = ctx.order[id(s.terminal_resolution)]
    for resolution in ue_post:
        if (ctx.order[id(resolution)] > s.terminal_resolution_pos
                or resolution.cursor_type != UE_CURSOR_TYPE_CUSTOM
                or not resolution.has_flag(EVENT_VISIBLE)):
            continue
        if resolution.phase != PHASE_ACTION:
            return ctx.fail(
                BOUNDARY_UE,
                "a stopped-pointer UE resolution was spliced from outside ACTION",
            )
        if resolution is s.terminal_resolution:
            continue
        if (resolution.mode != MODE_DEFAULT
                or resolution.handle_id != s.baseline_resolution.handle_id
                or resolution.bridge_epoch != s.baseline_resolution.bridge_epoch
                or resolution.commit_seq != s.baseline_resolution.commit_seq
                or resolution.application_generation !=
                    s.baseline_resolution.application_generation
                or resolution.source_did != s.baseline_resolution.source_did
                or resolution.role != s.baseline_resolution.role
                or resolution.cursor_flags != s.baseline_resolution.cursor_flags
                or resolution.classification != s.baseline_resolution.classification
                or resolution.dpi != s.baseline_resolution.dpi
                or resolution.scale_percent != s.baseline_resolution.scale_percent
                or resolution.hotspot_x != s.baseline_resolution.hotspot_x
                or resolution.hotspot_y != s.baseline_resolution.hotspot_y):
            return ctx.fail(
                BOUNDARY_UE,
                "an undeclared UE resource appeared before the semantic terminal resolution",
            )


def _semantic_win32(ctx, s):
    """Grade the WIN32 baseline/terminal installs against the catalog artwork,
    bound the transition latency, and record the pass evidence.
    Returns the earliest failing Result, or None to continue."""
    terminal_metadata = (
        s.terminal_resolution.source_did,
        s.terminal_resolution.role,
        s.terminal_resolution.mode,
        s.terminal_resolution.cursor_flags,
        s.terminal_resolution.bridge_epoch,
        s.terminal_resolution.commit_seq,
        s.terminal_resolution.application_generation,
        s.terminal_resolution.classification,
        s.terminal_resolution.handle_id,
        s.terminal_resolution.dpi,
        s.terminal_resolution.scale_percent,
        s.terminal_resolution.hotspot_x,
        s.terminal_resolution.hotspot_y,
    )
    for resolution in s.ue:
        if (ctx.order[id(resolution)] < s.terminal_resolution_pos
                or resolution.cursor_type != UE_CURSOR_TYPE_CUSTOM
                or not resolution.has_flag(EVENT_VISIBLE)):
            continue
        observed_metadata = (
            resolution.source_did,
            resolution.role,
            resolution.mode,
            resolution.cursor_flags,
            resolution.bridge_epoch,
            resolution.commit_seq,
            resolution.application_generation,
            resolution.classification,
            resolution.handle_id,
            resolution.dpi,
            resolution.scale_percent,
            resolution.hotspot_x,
            resolution.hotspot_y,
        )
        if (resolution.phase not in (PHASE_ACTION, PHASE_DWELL)
                or observed_metadata != terminal_metadata):
            return ctx.fail(
                BOUNDARY_UE,
                "the visible semantic UE resolution changed after reaching terminal",
                observed_phase=resolution.phase,
                observed_metadata=list(observed_metadata),
                terminal_metadata=list(terminal_metadata),
            )
    if any(e.mode not in (MODE_UNKNOWN, ctx.spec.expected_mode)
           for e in s.ue if ctx.order[id(e)] >= s.terminal_resolution_pos):
        return ctx.fail(
            BOUNDARY_UE,
            "UE reverted after resolving the requested stopped-pointer semantic",
        )
    ue_dwell = [e for e in s.ue if e.phase == PHASE_DWELL]
    if not ue_dwell or any(e.mode not in (MODE_UNKNOWN, ctx.spec.expected_mode)
                          for e in ue_dwell):
        return ctx.fail(BOUNDARY_UE, "UE did not hold the requested semantic through DWELL")
    if s.terminal_resolution.handle_id == s.baseline_resolution.handle_id:
        return ctx.fail(
            BOUNDARY_UE,
            "the combat/spell semantic reused the DEFAULT hardware resource",
            handle_id=s.terminal_resolution.handle_id,
        )
    win32_observations = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                          if e.producer == PRODUCER_UE]
    invalid_arm_win32 = [e for e in win32_observations
                         if e.phase == PHASE_ARM
                         and e.cursor_type != WIN32_KIND_CUSTOM]
    if invalid_arm_win32:
        invalid = invalid_arm_win32[0]
        return ctx.fail(
            BOUNDARY_WIN32,
            "the semantic ARM fixture observed a Windows or empty cursor",
            sequence=invalid.sequence,
            cursor_type=invalid.cursor_type,
            handle_id=invalid.handle_id,
            event_flags=invalid.event_flags,
        )
    win32 = [e for e in win32_observations
             if e.cursor_type == WIN32_KIND_CUSTOM]
    required_win32_flags = (EVENT_VISIBLE | EVENT_WIN32_FINGERPRINT_VALID |
                            EVENT_WIN32_SHOWING_VALID)
    invalid_win32 = [e for e in win32
                     if (e.event_flags & required_win32_flags) != required_win32_flags]
    if invalid_win32:
        return ctx.fail(
            BOUNDARY_WIN32,
            "the stopped-pointer Win32 artwork observation is not visible and verified",
            sequence=invalid_win32[0].sequence,
            event_flags=invalid_win32[0].event_flags,
        )
    baseline_installs = [e for e in win32 if e.phase == PHASE_ARM
                         and e.handle_id == s.baseline_resolution.handle_id]
    terminal_installs = [e for e in win32
                         if ctx.order[id(e)] >= s.terminal_resolution_pos
                         and e.phase == PHASE_ACTION
                         and e.handle_id == s.terminal_resolution.handle_id]
    if not baseline_installs:
        return ctx.fail(BOUNDARY_WIN32, "the DEFAULT ARM resource was not installed")
    if not terminal_installs:
        return ctx.fail(BOUNDARY_WIN32, "the requested semantic resource was not installed")
    baseline_install = baseline_installs[-1]
    terminal_install = terminal_installs[0]
    if (baseline_install.bridge_epoch != s.baseline_resolution.bridge_epoch
            or baseline_install.commit_seq != s.baseline_resolution.commit_seq
            or terminal_install.bridge_epoch != s.terminal_resolution.bridge_epoch
            or terminal_install.commit_seq != s.terminal_resolution.commit_seq):
        return ctx.fail(
            BOUNDARY_WIN32,
            "the installed semantic cursor is not joined to its UE publication",
        )
    if (baseline_install.hotspot_x != s.baseline_resolution.hotspot_x
            or baseline_install.hotspot_y != s.baseline_resolution.hotspot_y
            or terminal_install.hotspot_x != s.terminal_resolution.hotspot_x
            or terminal_install.hotspot_y != s.terminal_resolution.hotspot_y
            or baseline_install.dpi != s.baseline_resolution.dpi
            or baseline_install.scale_percent != s.baseline_resolution.scale_percent
            or terminal_install.dpi != s.terminal_resolution.dpi
            or terminal_install.scale_percent != s.terminal_resolution.scale_percent):
        return ctx.fail(
            BOUNDARY_WIN32,
            "the installed semantic cursor hotspot does not match its catalog resolution",
        )
    if (baseline_install.fingerprint == 0 or terminal_install.fingerprint == 0
            or baseline_install.fingerprint == terminal_install.fingerprint):
        return ctx.fail(
            BOUNDARY_WIN32,
            "the combat/spell transition did not install distinct verified artwork",
            baseline_fingerprint=baseline_install.fingerprint,
              terminal_fingerprint=terminal_install.fingerprint,
          )
    terminal_mapping = ("combat_arrow" if ctx.spec.expected_mode == MODE_COMBAT
                        else "spell_arrow")
    expected_baseline_fingerprint = WIN32_FINGERPRINT_ORACLE.get((
        "default_arrow", baseline_install.dpi, baseline_install.scale_percent))
    expected_terminal_fingerprint = WIN32_FINGERPRINT_ORACLE.get((
        terminal_mapping, terminal_install.dpi, terminal_install.scale_percent))
    if (expected_baseline_fingerprint is None
            or expected_terminal_fingerprint is None):
        return ctx.fail(
            BOUNDARY_NONE,
            "the checked-in Win32 artwork oracle has no matching cursor variant",
            baseline_dpi=baseline_install.dpi,
            baseline_scale=baseline_install.scale_percent,
            terminal_mapping=terminal_mapping,
        )
    if (baseline_install.fingerprint != expected_baseline_fingerprint
            or terminal_install.fingerprint != expected_terminal_fingerprint):
        return ctx.fail(
            BOUNDARY_WIN32,
            "the installed semantic cursor does not match the checked-in artwork oracle",
            baseline_fingerprint=baseline_install.fingerprint,
            expected_baseline_fingerprint=expected_baseline_fingerprint,
            terminal_fingerprint=terminal_install.fingerprint,
              expected_terminal_fingerprint=expected_terminal_fingerprint,
          )
    for event in win32:
        if event.phase != PHASE_ARM:
            continue
        if event.handle_id == baseline_install.handle_id:
            expected_fingerprint = expected_baseline_fingerprint
            expected_hotspot = (baseline_install.hotspot_x, baseline_install.hotspot_y)
        elif event.handle_id == terminal_install.handle_id:
            expected_fingerprint = expected_terminal_fingerprint
            expected_hotspot = (terminal_install.hotspot_x, terminal_install.hotspot_y)
        else:
            expected_fingerprint = None
            expected_hotspot = None
        joined_resolution = next((resolution for resolution in s.ue
                                  if resolution.phase == PHASE_ARM
                                  and ctx.order[id(resolution)] <= ctx.order[id(event)]
                                  and resolution.handle_id == event.handle_id
                                  and resolution.bridge_epoch == event.bridge_epoch
                                  and resolution.commit_seq == event.commit_seq
                                  and resolution.dpi == event.dpi
                                  and resolution.scale_percent == event.scale_percent
                                  and resolution.hotspot_x == event.hotspot_x
                                  and resolution.hotspot_y == event.hotspot_y), None)
        carry_in_resolution = next((resolution for resolution in s.ue
                                    if resolution.phase == PHASE_ARM
                                    and ctx.order[id(resolution)] < s.first_arm_publication_pos
                                    and resolution.mode == MODE_DEFAULT
                                    and resolution.source_did == 0x06004D68
                                    and resolution.role == ROLE_ARROW
                                    and resolution.cursor_flags == 0
                                    and resolution.classification == CLASS_KNOWN
                                    and resolution.handle_id == event.handle_id
                                    and resolution.bridge_epoch == event.bridge_epoch
                                    and resolution.commit_seq == event.commit_seq
                                    and resolution.dpi == event.dpi
                                    and resolution.scale_percent == event.scale_percent
                                    and resolution.hotspot_x == event.hotspot_x
                                    and resolution.hotspot_y == event.hotspot_y), None)
        canonical_default_carry_in = (
            ctx.order[id(event)] < s.first_arm_publication_pos
            and event.handle_id == baseline_install.handle_id
            and event.fingerprint == expected_baseline_fingerprint
            and carry_in_resolution is not None)
        if (event.fingerprint != expected_fingerprint
                or (event.hotspot_x, event.hotspot_y) != expected_hotspot
                or event.dpi != baseline_install.dpi
                or event.scale_percent != baseline_install.scale_percent
                or event.owner_window != s.stationary_surface[1]
                or (joined_resolution is None and not canonical_default_carry_in)):
            return ctx.fail(
                BOUNDARY_WIN32,
                "the semantic ARM fixture installed undeclared or unjoined artwork",
                handle_id=event.handle_id,
                fingerprint=event.fingerprint,
            )
    if {(e.owner_window, e.scale_percent, e.dpi) for e in
            (baseline_install, terminal_install)} != {
                (baseline_install.owner_window, baseline_install.scale_percent,
                 baseline_install.dpi)}:
        return ctx.fail(
            BOUNDARY_NONE,
            "the stopped-pointer transition changed its owner/scale/DPI surface",
        )
    if (baseline_install.owner_window != s.stationary_surface[1]
            or terminal_install.owner_window != s.stationary_surface[1]):
        return ctx.fail(
            BOUNDARY_NONE,
            "the stopped-pointer Win32 owner does not match the ownership surface",
        )
    terminal_install_pos = ctx.order[id(terminal_install)]
    declared_artwork = {
        baseline_install.handle_id: baseline_install.fingerprint,
        terminal_install.handle_id: terminal_install.fingerprint,
    }
    post_intent_installs = [e for e in win32
                           if ctx.order[id(e)] > ctx.order[id(s.intent)]]
    for event in win32:
        if (event.phase == PHASE_ARM
                and ctx.order[id(event)] > ctx.order[id(baseline_install)]
                and (event.handle_id != baseline_install.handle_id
                     or event.fingerprint != baseline_install.fingerprint
                     or event.hotspot_x != baseline_install.hotspot_x
                     or event.hotspot_y != baseline_install.hotspot_y
                     or event.bridge_epoch != baseline_install.bridge_epoch
                     or event.commit_seq != baseline_install.commit_seq
                     or event.dpi != baseline_install.dpi
                     or event.scale_percent != baseline_install.scale_percent)):
            return ctx.fail(
                BOUNDARY_WIN32,
                "the installed DEFAULT artwork changed before semantic intent",
                handle_id=event.handle_id,
                fingerprint=event.fingerprint,
            )
    for event in post_intent_installs:
        expected_fingerprint = declared_artwork.get(event.handle_id)
        if (expected_fingerprint is None
                or event.fingerprint != expected_fingerprint):
            return ctx.fail(
                BOUNDARY_WIN32,
                "an undeclared cursor resource was installed during the semantic transition",
                handle_id=event.handle_id,
                fingerprint=event.fingerprint,
            )
        if ((event.owner_window, event.scale_percent, event.dpi) !=
                (baseline_install.owner_window, baseline_install.scale_percent,
                 baseline_install.dpi)):
            return ctx.fail(
                BOUNDARY_NONE,
                "an intermediate semantic install changed its owner/scale/DPI surface",
            )
        prior_resolutions = [resolution for resolution in s.ue
                             if resolution.cursor_type == UE_CURSOR_TYPE_CUSTOM
                             and resolution.has_flag(EVENT_VISIBLE)
                             and ctx.order[id(resolution)] <= ctx.order[id(event)]]
        latest_resolution = prior_resolutions[-1] if prior_resolutions else None
        if (latest_resolution is None
                or latest_resolution.handle_id != event.handle_id
                or latest_resolution.scale_percent != event.scale_percent
                or latest_resolution.dpi != event.dpi
                or latest_resolution.hotspot_x != event.hotspot_x
                or latest_resolution.hotspot_y != event.hotspot_y
                or latest_resolution.bridge_epoch != event.bridge_epoch
                or latest_resolution.commit_seq != event.commit_seq):
            return ctx.fail(
                BOUNDARY_WIN32,
                "a semantic Win32 install is not correlated to its latest UE resolution",
                handle_id=event.handle_id,
            )
    if any(e.handle_id != terminal_install.handle_id
           or e.fingerprint != terminal_install.fingerprint
           or e.owner_window != terminal_install.owner_window
           or e.scale_percent != terminal_install.scale_percent
           or e.dpi != terminal_install.dpi
           or e.hotspot_x != terminal_install.hotspot_x
           or e.hotspot_y != terminal_install.hotspot_y
           or e.bridge_epoch != terminal_install.bridge_epoch
           or e.commit_seq != terminal_install.commit_seq
           for e in win32 if ctx.order[id(e)] >= terminal_install_pos):
        return ctx.fail(
            BOUNDARY_WIN32,
            "the installed semantic cursor changed after reaching terminal",
        )
    win32_dwell = [e for e in win32 if e.phase == PHASE_DWELL]
    if not win32_dwell:
        return ctx.fail(BOUNDARY_WIN32, "the installed semantic has no DWELL observation")
    install_latency_ms = (
        terminal_install.timestamp_ns - s.intent.timestamp_ns) / 1_000_000.0
    if install_latency_ms < 0:
        return ctx.fail(BOUNDARY_NONE, "semantic Win32 timestamps regressed")
    if install_latency_ms > ctx.spec.max_semantic_transition_ms:
        return ctx.fail(
            BOUNDARY_WIN32,
            "the stopped-pointer semantic install exceeded its immediate-response budget",
            latency_ms=install_latency_ms,
            budget_ms=ctx.spec.max_semantic_transition_ms,
        )
    s.boundary_latencies[BOUNDARY_NAME[BOUNDARY_UE]] = (
        s.terminal_resolution.timestamp_ns - s.intent.timestamp_ns) / 1_000_000.0
    s.boundary_latencies[BOUNDARY_NAME[BOUNDARY_WIN32]] = install_latency_ms
    ctx.semantic_evidence = {
        "semantic_action_nonce": s.intent.native_message,
        "semantic_baseline_mode": MODE_DEFAULT,
        "semantic_terminal_mode": ctx.spec.expected_mode,
        "semantic_transition_ms": s.boundary_latencies,
        "semantic_transition_budget_ms": ctx.spec.max_semantic_transition_ms,
        "semantic_baseline_handle": s.baseline_resolution.handle_id,
        "semantic_terminal_handle": s.terminal_resolution.handle_id,
        "semantic_baseline_fingerprint": baseline_install.fingerprint,
        "semantic_terminal_fingerprint": terminal_install.fingerprint,
        "stationary_surface": list(s.stationary_surface),
    }


def _phase_semantic(ctx):
    if not ctx.spec.required_stationary_semantic_transition:
        return None
    s = _SemanticScratch()
    for _step in (_semantic_markers, _semantic_authority, _semantic_ue,
                  _semantic_win32):
        _result = _step(ctx, s)
        if _result is not None:
            return _result
    return None
