"""ADR 0024 BRIDGE/UE/OWNERSHIP boundary graders and Win32 re-exports (evaluate segments).
Each _phase_* returns the earliest failing Result or None to continue."""
from __future__ import annotations

try:  # package import, or flat/file-path load
    from .cursor_cert_model import *  # noqa: F401,F403
    from .cursor_cert_eval_win32 import (
        _win32_integrity, _win32_behavioral, _phase_win32,
    )
except ImportError:  # pragma: no cover
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
    from cursor_cert_model import *  # type: ignore[no-redef]  # noqa
    from cursor_cert_eval_win32 import (
        _win32_integrity, _win32_behavioral, _phase_win32,
    )


def _phase_bridge(ctx):
    # BRIDGE -- the client transition must be published to v59 within the interval
    # on the bridge's own authority (no native input required), advancing the
    # commit sequence, with the correct fence class, and it must HOLD through the
    # dwell (expected mode, no commit-sequence regression) on every later
    # observation. A busy_counter_only publication that retains the prior DID/role
    # is accepted (it carries the changed mode/flags/busy).
    ctx.published = None
    ctx.published_pos = None
    busy_published = None
    busy_published_pos = None
    if ctx.spec.required_busy_lifecycle:
        missing = ctx.require_present(BOUNDARY_BRIDGE)
        if missing:
            return missing
        bridge_events = [e for e in ctx.by_boundary.get(BOUNDARY_BRIDGE, [])
                         if e.producer == ctx.active_bridge
                         and not e.has_flag(EVENT_FIXTURE_OBSERVATION)]
        baseline = [e for e in bridge_events if e.phase == PHASE_ARM
                    and e.mode == ctx.spec.expected_mode and e.busy_counter == 0]
        if not baseline:
            return ctx.fail(
                BOUNDARY_NONE,
                "the published busy baseline was not proven before the action",
                expected_mode=ctx.spec.expected_mode,
            )
        prior_commit = max((e.commit_seq for e in baseline), default=0)
        ctx.bridge_busy_cycles = []
        for cycle_index, (client_open, client_close) in enumerate(ctx.client_busy_cycles):
            client_open_pos = ctx.order[id(client_open)]
            bridge_open = next((e for e in bridge_events
                                if ctx.order[id(e)] >= client_open_pos
                                and ctx.order[id(e)] <= ctx.order[id(client_close)]
                                and e.commit_seq > prior_commit
                                and e.mode == MODE_BUSY
                                and e.busy_counter > 0), None)
            if bridge_open is None:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "a client busy-open transition was never published",
                    cycle=cycle_index,
                )
            client_close_pos = ctx.order[id(client_close)]
            bridge_close = next((e for e in bridge_events
                                 if ctx.order[id(e)] >= client_close_pos
                                 and ctx.order[id(e)] > ctx.order[id(bridge_open)]
                                 and e.commit_seq > bridge_open.commit_seq
                                 and e.mode == ctx.spec.expected_mode
                                 and e.busy_counter == 0), None)
            if bridge_close is None:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "a client busy-close transition was never published",
                    cycle=cycle_index, expected_mode=ctx.spec.expected_mode,
                )
            for transition, client_event, label in (
                    (bridge_open, client_open, "busy-open"),
                    (bridge_close, client_close, "busy-close")):
                if transition.input_fence != 0 or transition.has_flag(EVENT_POST_DISPATCH):
                    return ctx.fail(
                        BOUNDARY_BRIDGE,
                        f"the client-authored {label} transition was published as post-dispatch",
                        cycle=cycle_index, input_fence=transition.input_fence,
                    )
                if transition.application_generation < client_event.application_generation:
                    return ctx.fail(
                        BOUNDARY_BRIDGE,
                        f"the {label} publication predates its client observation",
                        cycle=cycle_index,
                        published_generation=transition.application_generation,
                        client_generation=client_event.application_generation,
                    )
            ctx.bridge_busy_cycles.append((bridge_open, bridge_close))
            prior_commit = bridge_close.commit_seq

        open_event = None
        parsed_bridge_cycles = 0
        last_commit = max((e.commit_seq for e in baseline), default=0)
        last_gen = max((e.application_generation for e in baseline), default=0)
        for e in (event for event in bridge_events if event.phase != PHASE_ARM):
            is_busy = e.mode == MODE_BUSY and e.busy_counter > 0
            is_restored = e.mode == ctx.spec.expected_mode and e.busy_counter == 0
            if not is_busy and not is_restored:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "the bridge published an invalid state during the busy lifecycle",
                    observed_mode=e.mode, busy_counter=e.busy_counter,
                    expected_mode=ctx.spec.expected_mode,
                )
            if is_busy and open_event is None:
                open_event = e
            elif is_restored and open_event is not None:
                parsed_bridge_cycles += 1
                open_event = None
            if e.commit_seq < last_commit:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "commit sequence regressed during the busy lifecycle",
                    commit_seq=e.commit_seq, prior=last_commit,
                )
            if e.application_generation < last_gen:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "application generation regressed during the busy lifecycle",
                    application_generation=e.application_generation, prior=last_gen,
                )
            last_commit = e.commit_seq
            last_gen = e.application_generation
        if open_event is not None or parsed_bridge_cycles != len(ctx.client_busy_cycles):
            return ctx.fail(
                BOUNDARY_BRIDGE,
                "the published busy lifecycle does not match the client-authored cycles",
                client_cycles=len(ctx.client_busy_cycles), bridge_cycles=parsed_bridge_cycles,
                bridge_still_busy=open_event is not None,
            )
        busy_published = ctx.bridge_busy_cycles[0][0]
        busy_published_pos = ctx.order[id(busy_published)]
        ctx.published = ctx.bridge_busy_cycles[-1][1]
        ctx.published_pos = ctx.order[id(ctx.published)]
    elif (ctx.spec.required_shell_lifecycle or ctx.spec.cursor_size_preview_tours
          or ctx.spec.required_original_view_scale_cycle
          or ctx.spec.required_monitor_dpi_transition):
        missing = ctx.require_present(BOUNDARY_BRIDGE)
        if missing:
            return missing
        bridge_events = [e for e in ctx.by_boundary.get(BOUNDARY_BRIDGE, [])
                         if e.producer == ctx.active_bridge
                         and not e.has_flag(EVENT_FIXTURE_OBSERVATION)]
        baseline = [e for e in bridge_events if e.phase == PHASE_ARM
                    and e.mode == ctx.spec.expected_mode]
        if not baseline:
            return ctx.fail(
                BOUNDARY_NONE,
                "the published semantic baseline was not proven before the local cursor transaction",
                expected_mode=ctx.spec.expected_mode,
            )
        ctx.published = baseline[-1]
        ctx.published_pos = ctx.order[id(ctx.published)]
        last_commit = ctx.published.commit_seq
        last_gen = ctx.published.application_generation
        checked_bridge_events = (bridge_events if ctx.spec.required_shell_lifecycle else
                                 [e for e in bridge_events
                                  if ctx.order[id(e)] >= ctx.order[id(ctx.published)]])
        for e in checked_bridge_events:
            if e.mode != ctx.spec.expected_mode:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "the bridge semantic changed during a local cursor-only transaction",
                    expected_mode=ctx.spec.expected_mode, observed_mode=e.mode,
                )
            if e.commit_seq < last_commit or e.application_generation < last_gen:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "the published semantic provenance regressed during the local cursor transaction",
                    commit_seq=e.commit_seq, prior_commit=last_commit,
                    application_generation=e.application_generation,
                    prior_generation=last_gen,
                )
            last_commit = e.commit_seq
            last_gen = e.application_generation
    elif ctx.spec.expected_mode:
        missing = ctx.require_present(BOUNDARY_BRIDGE)
        if missing:
            return missing
        bridge_events = [e for e in ctx.by_boundary.get(BOUNDARY_BRIDGE, [])
                         if e.producer == ctx.active_bridge
                         and not e.has_flag(EVENT_FIXTURE_OBSERVATION)]
        prior_commit = max(
            (e.commit_seq for e in bridge_events if ctx.order[id(e)] < ctx.client_reach),
            default=0,
        )
        for e in bridge_events:
            if e.phase == PHASE_ARM or ctx.order[id(e)] < ctx.client_reach:
                continue
            if e.mode == ctx.spec.expected_mode and (
                    not ctx.spec.expected_role or e.role == ctx.spec.expected_role):
                ctx.published = e
                ctx.published_pos = ctx.order[id(e)]
                break
        if ctx.published is None:
            return ctx.fail(
                BOUNDARY_BRIDGE,
                "cursor state is stale: the client transition was never published "
                "to the v59 channel within the interval",
                expected_mode=ctx.spec.expected_mode,
            )
        if ctx.published.commit_seq <= prior_commit:
            return ctx.fail(
                BOUNDARY_BRIDGE,
                "publication did not advance the commit sequence",
                commit_seq=ctx.published.commit_seq, prior_commit=prior_commit,
            )
        if ctx.spec.client_authored:
            if ctx.published.input_fence != 0 or ctx.published.has_flag(EVENT_POST_DISPATCH):
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "a client-authored transition was published as post-dispatch "
                    "(input_fence/POST_DISPATCH set)",
                    input_fence=ctx.published.input_fence,
                )
        else:
            if ctx.published.input_fence == 0 or not ctx.published.has_flag(EVENT_POST_DISPATCH):
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "a post-dispatch transition was published without a proven fence "
                    "and POST_DISPATCH flag",
                    input_fence=ctx.published.input_fence,
                )
        if ctx.published.application_generation < ctx.client_txn.application_generation:
            return ctx.fail(
                BOUNDARY_BRIDGE,
                "publication carries an application generation older than the "
                "client observation it publishes",
                published_generation=ctx.published.application_generation,
                client_generation=ctx.client_txn.application_generation,
            )
        last_commit = ctx.published.commit_seq
        last_gen = ctx.published.application_generation
        for e in bridge_events:
            if ctx.order[id(e)] < ctx.published_pos:
                continue
            if e.mode != ctx.spec.expected_mode:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "cursor state did not hold the expected mode after publication",
                    observed_mode=e.mode, expected_mode=ctx.spec.expected_mode,
                )
            if ctx.spec.expected_role and e.role != ctx.spec.expected_role:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "cursor state did not hold the expected role after publication",
                    observed_role=e.role, expected_role=ctx.spec.expected_role,
                )
            if e.commit_seq < last_commit:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "commit sequence regressed after publication",
                    commit_seq=e.commit_seq, prior=last_commit,
                )
            if e.application_generation < last_gen:
                return ctx.fail(
                    BOUNDARY_BRIDGE,
                    "application generation regressed after publication",
                    application_generation=e.application_generation, prior=last_gen,
                )
            last_commit = e.commit_seq
            last_gen = e.application_generation


def _phase_ue(ctx):
    # UE -- the resolver must re-resolve to the expected mode AFTER publication, and
    # no observation that HAS the publication may contradict it. A pre-publication
    # (ARM baseline) observation neither satisfies nor is judged. MODE_UNKNOWN (0)
    # is a non-asserting observation: it never contradicts, but it also never
    # satisfies the required exact-mode resolution on its own.
    #
    # "After publication" is a PROVENANCE test, not a wall-clock one. Each UE event
    # carries the (bridge_epoch, commit_seq) of the v59 client commit the resolver
    # actually read (AcCursorCertUe_EmitResolution). Requiring that commit to be the
    # published one or later is what proves the resolution answered THIS publication;
    # a merge-order-only rule would accept a resolution that merely happened to be
    # timestamped after the publication while still holding a STALE commit -- and,
    # symmetrically, would wrongly convict a stale-commit resolution that legitimately
    # still shows the old mode of contradicting. A resolution that has not yet ingested
    # the publication is neither a satisfaction nor a contradiction.
    missing = ctx.require_present(BOUNDARY_UE)
    if missing:
        return missing
    busy_ue_resolution = None
    ctx.busy_ue_resolutions = []
    ctx.busy_ue_cycles = []
    if ctx.spec.required_busy_lifecycle and ctx.bridge_busy_cycles:
        ue_events = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                     if e.producer == PRODUCER_UE]
        for cycle_index, (bridge_open, bridge_close) in enumerate(ctx.bridge_busy_cycles):
            next_open_commit = (ctx.bridge_busy_cycles[cycle_index + 1][0].commit_seq
                                if cycle_index + 1 < len(ctx.bridge_busy_cycles) else None)
            busy_answered = [e for e in ue_events
                             if ctx.order[id(e)] >= ctx.order[id(bridge_open)]
                             and e.bridge_epoch == bridge_open.bridge_epoch
                             and bridge_open.commit_seq <= e.commit_seq < bridge_close.commit_seq]
            busy_resolutions = [e for e in busy_answered if e.mode == MODE_BUSY]
            if not busy_resolutions:
                return ctx.fail(
                    BOUNDARY_UE,
                    "the resolver never resolved a published busy-open commit",
                    cycle=cycle_index, busy_commit=bridge_open.commit_seq,
                )
            for e in busy_answered:
                if e.mode not in (MODE_UNKNOWN, MODE_BUSY):
                    return ctx.fail(
                        BOUNDARY_UE,
                        "UE resolved a mode that contradicts an active busy interval",
                        cycle=cycle_index, resolved_mode=e.mode,
                        resolved_commit=e.commit_seq,
                    )
            for e in busy_resolutions:
                if (ctx.spec.expected_busy_source_dids
                        and e.source_did not in ctx.spec.expected_busy_source_dids):
                    return ctx.fail(
                        BOUNDARY_UE,
                        "UE resolved BUSY with the wrong client-authored artwork",
                        cycle=cycle_index, source_did=e.source_did,
                        expected_source_dids=ctx.spec.expected_busy_source_dids,
                    )
            restored_answered = [e for e in ue_events
                                 if ctx.order[id(e)] >= ctx.order[id(bridge_close)]
                                 and e.bridge_epoch == bridge_close.bridge_epoch
                                 and e.commit_seq >= bridge_close.commit_seq
                                 and (next_open_commit is None
                                      or e.commit_seq < next_open_commit)]
            restored_resolutions = [e for e in restored_answered
                                    if e.mode == ctx.spec.expected_mode]
            if not restored_resolutions:
                return ctx.fail(
                    BOUNDARY_UE,
                    "the resolver never restored the semantic after a busy-close commit",
                    cycle=cycle_index, close_commit=bridge_close.commit_seq,
                    expected_mode=ctx.spec.expected_mode,
                )
            for e in restored_answered:
                if e.mode not in (MODE_UNKNOWN, ctx.spec.expected_mode):
                    return ctx.fail(
                        BOUNDARY_UE,
                        "UE resolved a mode that contradicts a closed busy interval",
                        cycle=cycle_index, resolved_mode=e.mode,
                        resolved_commit=e.commit_seq,
                    )
            ctx.busy_ue_cycles.append((busy_resolutions, restored_resolutions))
            ctx.busy_ue_resolutions.extend(busy_resolutions)
        busy_ue_resolution = ctx.busy_ue_resolutions[-1]
    if ctx.spec.required_shell_lifecycle and ctx.published is not None:
        def answers_shell_publication(e) -> bool:
            return (e.producer == PRODUCER_UE
                    and e.bridge_epoch == ctx.published.bridge_epoch
                    and e.commit_seq >= ctx.published.commit_seq)

        answered = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                    if ctx.order[id(e)] >= ctx.published_pos and answers_shell_publication(e)]
        baseline_candidates = [e for e in answered
                               if ctx.order[id(e)] < ctx.order[id(ctx.shell_open_action)]
                               and e.mode == ctx.spec.expected_mode
                               and e.handle_id != 0 and e.has_flag(EVENT_VISIBLE)]
        if not baseline_candidates:
            return ctx.fail(
                BOUNDARY_UE,
                "UE never resolved the stationary semantic before the system-menu override",
                expected_mode=ctx.spec.expected_mode,
            )
        # A warmup/stance transition may legitimately publish more than one semantic
        # resolution before the declared open. A->B->A means the LAST settled handle
        # immediately before the production call, not the first answer to an older
        # publication in the same ARM window.
        baseline_resolution = baseline_candidates[-1]
        shell_resolution = next((e for e in answered
                                 if ctx.order[id(e)] > ctx.order[id(ctx.shell_open_action)]
                                 and e.mode == ctx.spec.shell_override_mode
                                 and e.role == ctx.spec.shell_override_role
                                 and e.source_did == 0 and e.handle_id != 0
                                 and e.has_flag(EVENT_VISIBLE)), None)
        if shell_resolution is None or ctx.order[id(shell_resolution)] > ctx.order[id(ctx.shell_first_active)]:
            return ctx.fail(
                BOUNDARY_UE,
                "UE never resolved the system-menu shell before its ownership interval",
                expected_mode=ctx.spec.shell_override_mode,
                expected_role=ctx.spec.shell_override_role,
            )
        restored_resolution = next((e for e in answered
                                    if ctx.order[id(e)] > ctx.order[id(shell_resolution)]
                                    and ctx.order[id(e)] > ctx.order[id(ctx.shell_last_active)]
                                    and e.mode == ctx.spec.expected_mode
                                    and e.handle_id != 0 and e.has_flag(EVENT_VISIBLE)), None)
        if restored_resolution is None or ctx.order[id(restored_resolution)] > ctx.order[id(ctx.shell_close_event)]:
            return ctx.fail(
                BOUNDARY_UE,
                "UE did not restore the stationary semantic when the system menu closed",
                expected_mode=ctx.spec.expected_mode,
            )
        if shell_resolution.handle_id == baseline_resolution.handle_id:
            return ctx.fail(
                BOUNDARY_UE,
                "the system-menu override reused the underlying semantic handle",
                handle_id=shell_resolution.handle_id,
            )
        if restored_resolution.handle_id != baseline_resolution.handle_id:
            return ctx.fail(
                BOUNDARY_UE,
                "system-menu close recreated or changed the pre-menu cursor handle",
                baseline_handle=baseline_resolution.handle_id,
                restored_handle=restored_resolution.handle_id,
            )
        if ctx.order[id(restored_resolution)] <= ctx.order[id(ctx.shell_close_action)]:
            return ctx.fail(
                BOUNDARY_NONE,
                "the restored semantic predates the declared system-menu close action",
            )
        delta_ns = restored_resolution.timestamp_ns - ctx.shell_close_action.timestamp_ns
        if delta_ns < 0:
            return ctx.fail(BOUNDARY_NONE, "system-menu restoration timestamps regressed")
        ctx.shell_restore_latency_ms = delta_ns / 1_000_000.0
        if ctx.spec.max_shell_restore_ms <= 0:
            return ctx.fail(BOUNDARY_NONE, "the system-menu spec has no positive restore budget")
        if ctx.shell_restore_latency_ms > ctx.spec.max_shell_restore_ms:
            return ctx.fail(
                BOUNDARY_UE,
                "system-menu close exceeded its immediate semantic-restore budget",
                latency_ms=ctx.shell_restore_latency_ms,
                budget_ms=ctx.spec.max_shell_restore_ms,
            )
        for e in answered:
            pos = ctx.order[id(e)]
            if pos < ctx.order[id(shell_resolution)]:
                allowed_modes = (MODE_UNKNOWN, ctx.spec.expected_mode)
            elif pos < ctx.order[id(restored_resolution)]:
                allowed_modes = (MODE_UNKNOWN, ctx.spec.shell_override_mode)
            else:
                allowed_modes = (MODE_UNKNOWN, ctx.spec.expected_mode)
            if e.mode not in allowed_modes:
                return ctx.fail(
                    BOUNDARY_UE,
                    "UE resolved a mode outside the declared system-menu lifecycle",
                    observed_mode=e.mode,
                )
        ctx.shell_ue_stages = (
            baseline_resolution, shell_resolution, restored_resolution)
    elif ctx.spec.expected_mode and ctx.published is not None:
        def answers_publication(e) -> bool:
            return (e.bridge_epoch == ctx.published.bridge_epoch
                    and e.commit_seq >= ctx.published.commit_seq)

        answered = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                    if ctx.order[id(e)] >= ctx.published_pos and answers_publication(e)]
        if BOUNDARY_UE in ctx.required and not any(
            e.mode == ctx.spec.expected_mode and (
                not ctx.spec.expected_role or e.role == ctx.spec.expected_role
            ) for e in answered
        ):
            return ctx.fail(
                BOUNDARY_UE,
                "the resolver never re-resolved to the expected mode/role from the "
                "published commit",
                expected_mode=ctx.spec.expected_mode,
                expected_role=ctx.spec.expected_role,
                published_commit=ctx.published.commit_seq,
                published_epoch=ctx.published.bridge_epoch,
            )
        for e in answered:
            if e.mode not in (MODE_UNKNOWN, ctx.spec.expected_mode):
                return ctx.fail(
                    BOUNDARY_UE,
                    "UE resolved a mode that contradicts the published cursor state",
                    resolved_mode=e.mode, expected_mode=ctx.spec.expected_mode,
                    resolved_commit=e.commit_seq,
                )
            if (ctx.spec.expected_role and e.mode == ctx.spec.expected_mode
                    and e.role not in (ROLE_UNKNOWN, ctx.spec.expected_role)):
                return ctx.fail(
                    BOUNDARY_UE,
                    "UE resolved a role that contradicts the published cursor state",
                    resolved_role=e.role, expected_role=ctx.spec.expected_role,
                    resolved_commit=e.commit_seq,
                )
    elif ctx.spec.expected_role:
        # Local-role scenarios do not have a CLIENT/BRIDGE publication to join.
        # Require the UE producer to reach the expected role after ARM and hold
        # it through the terminal observation. A role-less or foreign-producer
        # trace is not evidence of the production resolver.
        # An item drag starts on a hovered item, whose hover lease already shows the
        # action cursor the drag holds (#1953), so an ARM role cannot prove causation
        # there. Its causal proof is the drag's own lease winning the role through
        # DWELL, checked below.
        item_drag_row = bool(ctx.spec.required_fixture_flags & OWNERSHIP_DRAG_FAMILY_MASK)
        arm_role_events = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                           if e.producer == PRODUCER_UE and e.phase == PHASE_ARM
                           and e.role == ctx.spec.expected_role]
        if ctx.spec.expected_catalog_mapping and arm_role_events and not item_drag_row:
            return ctx.fail(
                BOUNDARY_NONE,
                "the catalog local role was already active in the ARM control",
                mapping=ctx.spec.expected_catalog_mapping,
            )
        ue_events = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                     if e.producer == PRODUCER_UE and e.phase != PHASE_ARM]
        if not ue_events:
            return ctx.fail(
                BOUNDARY_NONE,
                "the UE role fixture produced no post-ARM resolver evidence",
                expected_role=ctx.spec.expected_role,
            )
        reached = next((i for i, e in enumerate(ue_events)
                        if e.role == ctx.spec.expected_role), None)
        if reached is None:
            return ctx.fail(
                BOUNDARY_UE,
                "UE never resolved the expected local cursor role after the declared action",
                expected_role=ctx.spec.expected_role,
                terminal_role=ue_events[-1].role,
            )
        ctx.local_role_reach_pos = ctx.order[id(ue_events[reached])]
        ctx.fixed_resolution = ue_events[reached]
        fixed_identity = (
            ctx.fixed_resolution.handle_id, ctx.fixed_resolution.dpi,
            ctx.fixed_resolution.scale_percent, ctx.fixed_resolution.mode,
            ctx.fixed_resolution.bridge_epoch, ctx.fixed_resolution.commit_seq,
        )
        for e in ue_events[reached:]:
            if e.role != ctx.spec.expected_role:
                return ctx.fail(
                    BOUNDARY_UE,
                    "UE did not hold the expected local cursor role through the interval",
                    expected_role=ctx.spec.expected_role, observed_role=e.role,
                )
            if ctx.spec.expected_catalog_mapping:
                contract = catalog_artwork_contract(
                    ctx.spec.expected_catalog_mapping, e.dpi, e.scale_percent)
                if contract is None:
                    return ctx.fail(
                        BOUNDARY_NONE,
                        "the checked-in artwork oracle has no local-role DPI/scale variant",
                        mapping=ctx.spec.expected_catalog_mapping,
                        dpi=e.dpi,
                        scale=e.scale_percent,
                    )
                # A local role is lease-owned, and the resolver zeroes the client DID
                # under a lease; the artwork identity is the classification, the
                # hotspot and the Win32 fingerprint.
                if (e.source_did != 0
                        or e.role != contract["role"]
                        or e.classification != contract["classification"]
                        or e.cursor_flags != 0
                        or e.mode == MODE_UNKNOWN
                        or e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                        or not e.has_flag(EVENT_VISIBLE)
                        or e.handle_id == 0
                        or e.bridge_epoch == 0
                        or e.commit_seq == 0
                        or e.event_flags & ~(EVENT_VISIBLE | EVENT_COALESCED)
                        or (e.hotspot_x, e.hotspot_y) != contract["hotspot"]):
                    return ctx.fail(
                        BOUNDARY_UE,
                        "the local-role UE resolution does not match its catalog artwork",
                        mapping=ctx.spec.expected_catalog_mapping,
                        sequence=e.sequence,
                    )
                if (e.handle_id, e.dpi, e.scale_percent, e.mode,
                        e.bridge_epoch, e.commit_seq) != fixed_identity:
                    return ctx.fail(
                        BOUNDARY_UE,
                        "the catalog local-role resource changed after reaching terminal",
                        mapping=ctx.spec.expected_catalog_mapping,
                        sequence=e.sequence,
                    )
        if (ctx.spec.expected_catalog_mapping
                and not any(e.phase == PHASE_DWELL for e in ue_events[reached:])):
            return ctx.fail(
                BOUNDARY_UE,
                "the catalog local-role UE resource has no DWELL observation",
            )
        if item_drag_row:
            dwell_owners = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                            if e.producer == PRODUCER_UE and e.phase == PHASE_DWELL]
            if not dwell_owners or any(
                    not (e.ownership_flags & OWNERSHIP_DRAG_CURSOR_LEASE)
                    for e in dwell_owners):
                return ctx.fail(
                    BOUNDARY_OWNERSHIP,
                    "the held item drag's own cursor lease did not win the role through DWELL",
                    dwell_samples=len(dwell_owners),
                )


def _phase_ownership(ctx):
    # OWNERSHIP -- Original View must be hit-test exclusive, and a title-bar move
    # must leave the window draggable (viewport not capturing the non-client area).
    missing = ctx.require_present(BOUNDARY_OWNERSHIP)
    if missing:
        return missing
    # Record-tier provenance/integrity FIRST (C1b-3, gated on require_ownership_provenance):
    # malformed or incoherent evidence, or an OV-active trace this non-OV slice does not
    # certify, is an invalid run (status 2 / BOUNDARY_NONE) BEFORE any behavioural verdict.
    if ctx.spec.require_ownership_provenance:
        for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, []):
            if e.producer != PRODUCER_UE:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "an OWNERSHIP event was not written by the UE producer",
                    producer=e.producer,
                )
            if not (e.ownership_flags & OWNERSHIP_SAMPLE_VALID):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "an OWNERSHIP sample was not a coherent in-viewport foreground "
                    "observation (foreground/pointer not the viewport, or pointer outside)",
                    ownership_flags=e.ownership_flags,
                )
            if e.viewport_generation == 0:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "an OWNERSHIP event carries no viewport generation",
                )
            if e.ownership_flags & OWNERSHIP_ORIGINAL_VIEW and not ctx.spec.original_view_exclusive:
                # A NON-OV scenario (e.g. stance) does not certify OV -> an OV-active trace is an
                # invalid run. An OV-EXCLUSIVE scenario (C1c-3) requires OV instead (below).
                return ctx.fail(
                    BOUNDARY_NONE,
                    "Original View was active; this scenario certifies only the non-OV path",
                    ownership_flags=e.ownership_flags,
                )
        if ctx.spec.original_view_exclusive:
            # OV-EXCLUSIVE (C1c-3): OV must have SETTLED to fully-Original by the end. Among the
            # provenance-bearing OWNERSHIP events (all UE-produced + SAMPLE_VALID per the loop
            # above), the TERMINAL one (highest sequence) must carry ORIGINAL_VIEW_SETTLED;
            # transitional Remastered ARM / pre-enter-ACTION events are exempt. The controller
            # awaits a completed terminal flush before grading, so the terminal event is not stale.
            terminal = max(ctx.by_boundary[BOUNDARY_OWNERSHIP], key=lambda e: e.sequence)
            if not (terminal.ownership_flags & OWNERSHIP_ORIGINAL_VIEW_SETTLED):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "an Original-View-exclusive scenario did not settle to Original "
                    "(the terminal ownership sample was not settled-OV)",
                    ownership_flags=terminal.ownership_flags,
                )
    if ctx.spec.required_hotspot_clickpoint:
        click_point = tuple(ctx.spec.hotspot_click_point)
        owned = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                 if ctx.local_role_reach_pos is not None
                 and ctx.order[id(e)] >= ctx.local_role_reach_pos]
        if not owned or not any(e.phase == PHASE_DWELL for e in owned):
            return ctx.fail(
                BOUNDARY_NONE,
                "the catalog hotspot click point was not held through DWELL",
            )
        for event in owned:
            if ((event.hotspot_x, event.hotspot_y) != click_point
                    or event.event_flags & ~EVENT_COALESCED
                    or not (event.rect_left <= click_point[0] < event.rect_right)
                    or not (event.rect_top <= click_point[1] < event.rect_bottom)):
                return ctx.fail(
                    BOUNDARY_OWNERSHIP,
                    "the installed cursor was not correlated to the declared screen-space click point",
                    expected_click_point=click_point,
                    observed_pointer=(event.hotspot_x, event.hotspot_y),
                )
    # Title-bar recovery (C1c-4a) is graded SELF-CONTAINED, deliberately NOT under
    # require_ownership_provenance: during the drag the pointer is over the non-client title
    # bar, so those samples are legitimately not in-client SAMPLE_VALID, and OV is active --
    # neither is an error for THIS scenario. Integrity is only that the evidence is UE-produced
    # with a real viewport generation (a foreign writer / no viewport is status 2, BEFORE the
    # behavioural verdict below).
    if ctx.spec.title_bar_move:
        own = ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
        for e in own:
            if e.producer != PRODUCER_UE:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a title-bar OWNERSHIP event was not written by the UE producer",
                    producer=e.producer,
                )
            if e.viewport_generation == 0:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a title-bar OWNERSHIP event carries no viewport generation",
                )
        # NOTE on the "non-client" model: the ADR's title bar is OS non-client chrome, but the
        # live editor-preview window is SLATE-BORDERLESS -- its draggable title bar is a widget
        # INSIDE the OS client rect, so a genuine title-bar drag there emits NO EVENT_NONCLIENT.
        # Requiring it would make the scenario unrunnable on the real surface. Instead the drag's
        # SUCCESS is the evidence: a blocked drag (viewport captured input) does not move the
        # window -> the positive below fails (status 2), never a silent pass. The NONCLIENT+
        # CAPTURED negative (loop below) is retained as a defensive check for an OS-caption
        # window, where it is the direct defect signature.
    for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, []):
        if e.has_flag(EVENT_HIDDEN_HIT):
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "a hidden Remastered widget participated in cursor hit testing "
                "beneath the exclusive view",
                slate_hit_path=e.slate_hit_path,
            )
        if ctx.spec.title_bar_move and e.has_flag(EVENT_NONCLIENT) and e.has_flag(EVENT_CAPTURED):
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the game viewport captured the non-client area, so the window "
                "cannot be dragged by its title bar",
            )
    if ctx.spec.title_bar_move:
        # POSITIVE: the DECLARED ACTION (the title-bar drag) must have MOVED the window WHILE
        # Original View was active. No capture-of-non-client fired above (the loop returns on that
        # behavioural defect), so a window not moved by the action means the drag was not observed
        # to recover movement -- an unconfirmed stimulus (status 2), never a silent pass. The move
        # is bound to the action, not to setup, by three guards:
        #   * OV-ACTIVE only -- samples carrying ORIGINAL_VIEW; a Remastered move does NOT count.
        #   * ATTRIBUTED TO THE ACTION -- a NEW position must appear in an ACTION/DWELL sample that
        #     was not already the ARM (pre-drag) baseline. A move that happened entirely in ARM
        #     (OV-enter / foreground setup) with a stationary ACTION/DWELL does NOT count -- this
        #     is what binds replay grading to the drag (no live driver before/after gate there).
        #   * POSITION (left, top), not the full rect (a resize is not a move); and only among
        #     NON-DEGENERATE rects (a failed GetWindowRect leaves 0,0,0,0 with SAMPLE_VALID unset,
        #     which this SAMPLE_VALID-skipping path would otherwise treat as a position).
        def _ov_positions(phases):
            return {(e.rect_left, e.rect_top) for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                    if e.phase in phases
                    and e.rect_right > e.rect_left and e.rect_bottom > e.rect_top
                    and (e.ownership_flags & OWNERSHIP_ORIGINAL_VIEW)}
        arm_positions = _ov_positions({PHASE_ARM})
        action_positions = _ov_positions({PHASE_ACTION, PHASE_DWELL})
        moved = (any(p not in arm_positions for p in action_positions)
                 if arm_positions else len(action_positions) > 1)
        if not moved:
            return ctx.fail(
                BOUNDARY_NONE,
                "the title-bar drag was not observed to move the top-level window position "
                "while Original View was active during the declared action, so the recovery "
                "is unconfirmed",
                arm_positions=len(arm_positions), action_positions=len(action_positions),
            )
