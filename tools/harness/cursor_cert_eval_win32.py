"""ADR 0024 Win32 cursor integrity, provenance, and behavioral graders."""
from __future__ import annotations

try:  # package import, or flat/file-path load
    from .cursor_cert_model import *  # noqa: F401,F403
except ImportError:  # pragma: no cover
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
    from cursor_cert_model import *  # type: ignore[no-redef]  # noqa


def _win32_integrity(ctx, win32):
    """WIN32 record-tier integrity/provenance: catalog pre-install, CUSTOM/NONE
    artwork provenance, the shell restore joins, and the busy-cycle installs.
    Returns the earliest failing Result, or None to continue."""
    # An item drag starts on a hovered item that already shows the drag's action
    # artwork; its causal proof is the drag lease bit (the UE local-role grade).
    if (ctx.spec.expected_catalog_mapping
            and not ctx.spec.required_fixture_flags & OWNERSHIP_DRAG_FAMILY_MASK):
        arm_mapping_installs = []
        for event in win32:
            if event.phase != PHASE_ARM:
                continue
            contract = catalog_artwork_contract(
                ctx.spec.expected_catalog_mapping, event.dpi, event.scale_percent)
            if contract is not None and event.fingerprint == contract["fingerprint"]:
                arm_mapping_installs.append(event)
        if arm_mapping_installs:
            return ctx.fail(
                BOUNDARY_NONE,
                "the catalog local-role artwork was already installed in the ARM control",
                mapping=ctx.spec.expected_catalog_mapping,
            )

    # INTEGRITY/PROVENANCE FIRST (C1b-2, gated on require_win32_provenance). ADR 0011
    # requires malformed or unpopulated evidence to be judged an invalid run (status
    # 2 / BOUNDARY_NONE) BEFORE any behavioural verdict -- otherwise a bad CUSTOM
    # followed by a one-frame fallback would be reported as a status-1 cursor failure
    # when the real problem is that the evidence itself cannot be trusted. The WIN32
    # evidence must be REAL, not merely a kind label: UE-produced, and every CUSTOM
    # carrying a verified nonzero artwork fingerprint + handle.
    if ctx.spec.require_win32_provenance:
        for e in win32:
            if e.producer != PRODUCER_UE:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a WIN32 event was not written by the UE producer",
                    producer=e.producer,
                )
            if e.cursor_type == WIN32_KIND_CUSTOM and not (
                e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                and e.has_flag(EVENT_WIN32_SHOWING_VALID)
                and e.has_flag(EVENT_VISIBLE)
                and e.fingerprint != 0 and e.handle_id != 0
            ):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a CUSTOM WIN32 event lacks verified visible artwork evidence",
                    fingerprint=e.fingerprint, handle_id=e.handle_id,
                )
            if e.cursor_type == WIN32_KIND_WINDOWS and e.handle_id == 0:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a WINDOWS WIN32 event carries no observed cursor handle",
                )
            # A WIN32 NONE frame is legitimate in this slice ONLY as a RESOLVER-verified
            # hidden sentinel (the resolver decided hidden). OS-verified-hidden is deferred
            # to C1c, so a bare NONE carries no provenance and must not be trusted as
            # terminal evidence -- it is an invalid run, not a "no cursor shown" verdict.
            if e.cursor_type == WIN32_KIND_NONE and not e.has_flag(
                EVENT_WIN32_RESOLVER_HIDDEN
            ):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a WIN32 NONE frame carries no resolver-hidden provenance "
                    "(OS-verified-hidden is deferred to C1c), so it is unverified",
                    event_flags=e.event_flags,
                )
            # The resolver-hidden sentinel proves resolver INTENT, not OS-hidden state, so
            # it must never claim a verified artwork fingerprint (it does not fingerprint).
            if e.cursor_type == WIN32_KIND_NONE and (
                  e.has_flag(EVENT_WIN32_FINGERPRINT_VALID) or e.fingerprint != 0
              ):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a WIN32 NONE frame claims an artwork fingerprint it cannot have",
                    fingerprint=e.fingerprint, event_flags=e.event_flags,
                )

    if ctx.spec.required_shell_lifecycle and ctx.shell_ue_stages is not None:
        baseline_resolution, shell_resolution, restored_resolution = ctx.shell_ue_stages

        def matching_custom(resolution, before=None):
            return [e for e in win32
                    if e.cursor_type == WIN32_KIND_CUSTOM
                    and e.handle_id == resolution.handle_id
                    and ctx.order[id(e)] >= ctx.order[id(resolution)]
                    and (before is None or ctx.order[id(e)] < ctx.order[id(before)])]

        baseline_installs = matching_custom(baseline_resolution, shell_resolution)
        shell_installs = matching_custom(shell_resolution, restored_resolution)
        restored_installs = matching_custom(restored_resolution)
        if not baseline_installs or not shell_installs or not restored_installs:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the system-menu semantic/shell/restored resolutions were not all installed",
                baseline_installs=len(baseline_installs),
                shell_installs=len(shell_installs),
                restored_installs=len(restored_installs),
            )
        baseline_install = baseline_installs[-1]
        shell_install = shell_installs[-1]
        restored_install = restored_installs[0]
        surfaces = {(e.owner_window, e.scale_percent, e.dpi)
                    for e in (baseline_install, shell_install, restored_install)}
        if len(surfaces) != 1:
            return ctx.fail(
                BOUNDARY_NONE,
                "the system-menu cursor lifecycle changed owner/scale/DPI surface",
                surfaces=sorted(surfaces),
            )
        if (ctx.shell_ownership_surface is None
                or baseline_install.owner_window != ctx.shell_ownership_surface[1]):
            return ctx.fail(
                BOUNDARY_NONE,
                "the system-menu Win32 surface does not match the ownership foreground HWND",
                win32_owner=baseline_install.owner_window,
                ownership_owner=(ctx.shell_ownership_surface[1]
                                 if ctx.shell_ownership_surface is not None else 0),
            )
        stage_installs = (
            (ctx.order[id(baseline_resolution)], ctx.order[id(shell_resolution)], baseline_install),
            (ctx.order[id(shell_resolution)], ctx.order[id(restored_resolution)], shell_install),
            (ctx.order[id(restored_resolution)], None, restored_install),
        )
        for event in win32:
            pos = ctx.order[id(event)]
            if event.cursor_type != WIN32_KIND_CUSTOM or pos < stage_installs[0][0]:
                continue
            expected_install = next(
                expected for start, end, expected in stage_installs
                if pos >= start and (end is None or pos < end))
            if (event.handle_id != expected_install.handle_id
                    or event.fingerprint != expected_install.fingerprint):
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "a transient CUSTOM cursor contradicted the active system-menu stage",
                    observed_handle=event.handle_id,
                    expected_handle=expected_install.handle_id,
                    observed_fingerprint=event.fingerprint,
                    expected_fingerprint=expected_install.fingerprint,
                )
            if (event.owner_window, event.scale_percent, event.dpi) != (
                    baseline_install.owner_window,
                    baseline_install.scale_percent,
                    baseline_install.dpi):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a system-menu CUSTOM observation changed owner/scale/DPI mid-stage",
                    owner_window=event.owner_window,
                    scale_percent=event.scale_percent,
                    dpi=event.dpi,
                )
        if shell_install.fingerprint == baseline_install.fingerprint:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the system-menu override did not install distinct shell artwork",
                fingerprint=shell_install.fingerprint,
            )
        if (restored_install.handle_id != baseline_install.handle_id
                or restored_install.fingerprint != baseline_install.fingerprint):
            return ctx.fail(
                BOUNDARY_WIN32,
                "system-menu close did not restore the exact pre-menu cursor artwork",
                baseline_handle=baseline_install.handle_id,
                restored_handle=restored_install.handle_id,
                baseline_fingerprint=baseline_install.fingerprint,
                restored_fingerprint=restored_install.fingerprint,
            )

    # Busy-family positive: every client-authored BUSY cycle must install one of
    # its provenance-valid UE handles before the matching close publication, then
    # install the restored handle before the next BUSY open (or scenario end).
    # This covers Recall's two normal busy cycles without accepting a terminal-only
    # snapshot or requiring one arbitrary BUSY variant when several were resolved.
    if ctx.spec.required_busy_lifecycle and ctx.busy_ue_cycles:
        for cycle_index, ((bridge_open, bridge_close), ue_cycle) in enumerate(
                zip(ctx.bridge_busy_cycles, ctx.busy_ue_cycles)):
            busy_resolutions, restored_resolutions = ue_cycle
            busy_end = ctx.order[id(bridge_close)]
            busy_installs = [e for e in win32
                             if ctx.order[id(e)] < busy_end
                             and e.cursor_type == WIN32_KIND_CUSTOM
                             and any(ctx.order[id(resolution)] <= ctx.order[id(e)]
                                     and resolution.handle_id == e.handle_id
                                     for resolution in busy_resolutions)]
            if not busy_installs:
                candidate_win32 = [e.handle_id for e in win32
                                   if ctx.order[id(e)] < busy_end
                                   and e.cursor_type == WIN32_KIND_CUSTOM]
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "a resolved busy cursor was never installed during its authored interval",
                    cycle=cycle_index,
                    resolved_handles=[e.handle_id for e in busy_resolutions],
                    installed_handles=candidate_win32,
                    busy_commit=bridge_open.commit_seq,
                )
            restore_end = (ctx.order[id(ctx.bridge_busy_cycles[cycle_index + 1][0])]
                           if cycle_index + 1 < len(ctx.bridge_busy_cycles) else len(ctx.interval))
            restored_installs = [e for e in win32
                                 if ctx.order[id(e)] < restore_end
                                 and e.cursor_type == WIN32_KIND_CUSTOM
                                 and any(ctx.order[id(resolution)] <= ctx.order[id(e)]
                                         and resolution.handle_id == e.handle_id
                                         for resolution in restored_resolutions)]
            if not restored_installs:
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "the restored cursor was never installed after a busy interval closed",
                    cycle=cycle_index,
                    resolved_handles=[e.handle_id for e in restored_resolutions],
                    close_commit=bridge_close.commit_seq,
                )


def _win32_behavioral(ctx, win32):
    """WIN32 behavioural verdict: the lifecycle transition install, the
    one-frame-fallback flicker rule, and the terminal causal WIN32<-UE join.
    Returns the earliest failing Result, or None on a clean WIN32 boundary."""
    if ctx.spec.lifecycle_transition != LIFECYCLE_NONE:
        # Lifecycle rows intentionally transition between Windows and Mattekar
        # artwork, so the ordinary "no Windows between CUSTOM installs" rule is
        # the wrong shape. Require the opposite ARM baseline, one causal terminal
        # transition after the acknowledged ACTION control, and no reversion.
        expected_kind = ctx.spec.expected_terminal_win32
        opposite_kind = (WIN32_KIND_WINDOWS if expected_kind == WIN32_KIND_CUSTOM
                         else WIN32_KIND_CUSTOM)
        delayed_arm_win32 = [e for e in win32 if e.phase == PHASE_ARM
                             and ctx.order[id(e)] >= ctx.order[id(ctx.lifecycle_action_control)]]
        if delayed_arm_win32:
            return ctx.fail(
                BOUNDARY_NONE,
                "a lifecycle Win32 ARM sample did not precede ACTION provenance",
            )
        arm_win32 = [e for e in win32 if e.phase == PHASE_ARM
                     and ctx.order[id(e)] < ctx.order[id(ctx.lifecycle_action_control)]
                     and e.cursor_type == opposite_kind]
        if not arm_win32:
            return ctx.fail(
                BOUNDARY_NONE,
                "the lifecycle Win32 ARM control state was not proven",
                expected_arm_kind=opposite_kind,
            )
        arm_win32_control = max(arm_win32, key=lambda e: ctx.order[id(e)])
        post_control_win32 = [e for e in win32
                              if ctx.lifecycle_action_control is not None
                              and ctx.order[id(e)] > ctx.order[id(ctx.lifecycle_action_control)]]
        def baseline_identity(e):
            return (
                e.cursor_type, e.handle_id, e.owner_window,
                e.scale_percent, e.dpi,
                e.fingerprint if e.cursor_type == WIN32_KIND_CUSTOM else 0,
            )
        preterminal_opposite = [
            e for e in post_control_win32
            if ctx.order[id(e)] < ctx.order[id(ctx.lifecycle_transition_event)]
            and e.cursor_type == opposite_kind]
        for changed_baseline in preterminal_opposite:
            if baseline_identity(changed_baseline) == baseline_identity(arm_win32_control):
                continue
            same_surface = (
                changed_baseline.owner_window == arm_win32_control.owner_window
                and changed_baseline.scale_percent == arm_win32_control.scale_percent
                and changed_baseline.dpi == arm_win32_control.dpi)
            backed_custom_change = (
                same_surface and opposite_kind == WIN32_KIND_CUSTOM
                and changed_baseline.handle_id != arm_win32_control.handle_id
                and any(
                    resolution.producer == PRODUCER_UE
                    and resolution.phase == PHASE_ACTION
                    and ctx.order[id(ctx.lifecycle_action_control)] < ctx.order[id(resolution)]
                    and ctx.order[id(resolution)] <= ctx.order[id(changed_baseline)]
                    and resolution.handle_id == changed_baseline.handle_id
                    and resolution.cursor_type == UE_CURSOR_TYPE_CUSTOM
                    and resolution.has_flag(EVENT_VISIBLE)
                    for resolution in ctx.by_boundary.get(BOUNDARY_UE, [])))
            if not backed_custom_change:
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "the pre-terminal lifecycle cursor changed from the final ARM "
                    "Win32 baseline without a matching ACTION UE resolution",
                    expected_handle=arm_win32_control.handle_id,
                    observed_handle=changed_baseline.handle_id,
                    expected_owner=arm_win32_control.owner_window,
                    observed_owner=changed_baseline.owner_window,
                )
        terminal_win32 = next(
            (e for e in post_control_win32 if e.cursor_type == expected_kind), None)
        if terminal_win32 is None:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the presenter lifecycle transition never reached its Win32 terminal state",
                expected_kind=expected_kind,
            )
        win32_delta_ns = (terminal_win32.timestamp_ns -
                          ctx.lifecycle_action_control.timestamp_ns)
        if win32_delta_ns < 0:
            return ctx.fail(BOUNDARY_NONE, "lifecycle Win32 event timestamps regressed")
        ctx.lifecycle_win32_latency_ms = win32_delta_ns / 1_000_000.0
        if ctx.lifecycle_win32_latency_ms > ctx.spec.max_lifecycle_transition_ms:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the presenter lifecycle Win32 transition exceeded its "
                "immediate-response budget",
                latency_ms=ctx.lifecycle_win32_latency_ms,
                budget_ms=ctx.spec.max_lifecycle_transition_ms,
            )
        # ACTION is acknowledged before the driver performs the OS pointer/focus/PIE
        # stimulus, so the opposite baseline may remain visible until the presenter
        # reaches terminal. The latency budget bounds that transition. From presenter
        # terminal onward, any wrong kind is a real fallback and remains forbidden.
        after_presenter_terminal = [
            e for e in post_control_win32
            if ctx.order[id(e)] >= ctx.order[id(ctx.lifecycle_transition_event)]]
        if any(e.cursor_type != expected_kind for e in after_presenter_terminal):
            return ctx.fail(
                BOUNDARY_WIN32,
                "a visible wrong-kind cursor remained after the presenter reached "
                "its lifecycle terminal state",
                expected_kind=expected_kind,
                observed=[e.cursor_type for e in after_presenter_terminal],
            )
        after_terminal = [e for e in post_control_win32
                          if ctx.order[id(e)] >= ctx.order[id(terminal_win32)]]
        if any(e.cursor_type != expected_kind for e in after_terminal):
            return ctx.fail(
                BOUNDARY_WIN32,
                "the presenter lifecycle Win32 state reverted after reaching terminal",
                expected_kind=expected_kind,
                observed=[e.cursor_type for e in after_terminal],
            )
        phase_win32 = [e for e in after_terminal
                       if e.phase == ctx.spec.lifecycle_terminal_phase]
        if not phase_win32:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the presenter lifecycle Win32 state was not observed in the required phase",
                terminal_phase=ctx.spec.lifecycle_terminal_phase,
            )
        if expected_kind == WIN32_KIND_WINDOWS:
            if any(not e.has_flag(EVENT_WIN32_SHOWING_VALID)
                   or not e.has_flag(EVENT_VISIBLE) for e in phase_win32):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a lifecycle Windows-cursor terminal lacks trustworthy visible-state evidence",
                )
        else:
            resolutions = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                           if e.producer == PRODUCER_UE
                           and ctx.order[id(e)] > ctx.order[id(ctx.lifecycle_action_control)]
                           and ctx.order[id(e)] <= ctx.order[id(terminal_win32)]
                           and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                           and e.handle_id != 0 and e.has_flag(EVENT_VISIBLE)]
            if not resolutions or terminal_win32.handle_id != resolutions[-1].handle_id:
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "the lifecycle CUSTOM terminal is not backed by a post-action UE resolution",
                    installed_handle=terminal_win32.handle_id,
                    resolved_handle=(resolutions[-1].handle_id if resolutions else 0),
                )

    # BEHAVIOURAL (status 1 / BOUNDARY_WIN32): no non-terminal VISIBLE-wrong cursor between
    # CUSTOM installs. The defect this catches is a visible Windows-arrow (WIN32_KIND_WINDOWS)
    # flickering where the resolved Mattekar cursor should be (the one-frame OS fallback). A
    # DECLARED visibility hide is legitimate ONLY under an active-capture dwell (mouse-look/drag),
    # where the cursor is HIDDEN for the duration. The exemption is confined to a HIDDEN (NONE)
    # frame: the resolver publishes SEVERAL during a sustained mouse-look hide (each hide re-emits,
    # and per-tick OWNERSHIP samples interleave on the same UE ring, breaking the coalescing run),
    # and a mouse-look recentering child is a hidden NONE. A hidden NONE qualifies when it carries
    # RESOLVER-HIDDEN provenance OR is a causal descendant (a recenter child). A visible Windows-
    # arrow (WIN32_KIND_WINDOWS) is NEVER exempt -- not even with EVENT_CAUSAL_DESCENDANT, since it
    # is exactly the visible flicker this rule catches -- and a quiescent scenario has no legitimate
    # hidden/transient frame at all. The terminal install must be the resolved state (checked below).
    win32_behavior_in_scope = (
        BOUNDARY_WIN32 in ctx.spec.required_boundaries
        or ctx.spec.expected_terminal_win32 is not None
        or ctx.spec.require_win32_provenance
    )
    if (win32_behavior_in_scope
            and ctx.spec.lifecycle_transition == LIFECYCLE_NONE
            and not ctx.spec.title_bar_move):
        non_arm_orders = [ctx.order[id(e)] for e in win32 if e.phase != PHASE_ARM]
        first_non_arm_order = min(non_arm_orders) if non_arm_orders else -1
        for i, e in enumerate(win32[:-1]):
            preparatory_arm = (e.phase == PHASE_ARM and first_non_arm_order >= 0
                               and ctx.order[id(e)] < first_non_arm_order)
            if (not preparatory_arm
                    and e.cursor_type in (WIN32_KIND_WINDOWS, WIN32_KIND_NONE)):
                exempt = (ctx.spec.dwell == "active_capture"
                          and e.cursor_type == WIN32_KIND_NONE
                          and (e.has_flag(EVENT_WIN32_RESOLVER_HIDDEN)
                               or e.has_flag(EVENT_CAUSAL_DESCENDANT)))
                if not exempt:
                    prior_ownership = [ownership for ownership in
                                       ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                                       if ctx.order[id(ownership)] <= ctx.order[id(e)]]
                    ownership = prior_ownership[-1] if prior_ownership else None
                    return ctx.fail(
                        BOUNDARY_WIN32,
                        "a transient Windows/empty cursor appeared between custom installs",
                        frame_index=i, cursor_type=e.cursor_type,
                        native_message=e.native_message,
                        ownership_flags=(ownership.ownership_flags if ownership else 0),
                        ownership_phase=(ownership.phase if ownership else PHASE_IDLE),
                    )
    if win32 and ctx.spec.expected_terminal_win32 is not None:
        if win32[-1].cursor_type != ctx.spec.expected_terminal_win32:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the terminal installed cursor is not the resolved state",
                terminal_kind=win32[-1].cursor_type,
                expected_kind=ctx.spec.expected_terminal_win32,
            )

    # The terminal CUSTOM install must be the handle the resolver answered the
    # publication with -- the causal WIN32<-UE join, proving the installed artwork is
    # the resolved one. The answering resolution must lie in [publication, terminal
    # install]: a resolution that occurs AFTER the terminal install cannot have
    # produced it, so restricting the window (and taking the latest prior resolution)
    # rejects the non-causal `UE(good) -> WIN32(bad) -> UE(bad)` interleaving.
    if (ctx.spec.require_win32_provenance and win32
            and win32[-1].cursor_type == WIN32_KIND_CUSTOM and ctx.published is not None):
        terminal_pos = ctx.order[id(win32[-1])]
        answering = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                     if ctx.published_pos <= ctx.order[id(e)] <= terminal_pos
                     and e.bridge_epoch == ctx.published.bridge_epoch
                     and e.commit_seq >= ctx.published.commit_seq
                     and e.mode == ctx.spec.expected_mode
                     and (not ctx.spec.expected_role or e.role == ctx.spec.expected_role)]
        if not answering:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the terminal cursor was installed with no resolver decision "
                "preceding it to answer the publication",
            )
        if win32[-1].handle_id != answering[-1].handle_id:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the installed cursor handle is not the resolved UE handle",
                installed_handle=win32[-1].handle_id,
                resolved_handle=answering[-1].handle_id,
            )
    elif (ctx.spec.require_win32_provenance and win32
          and win32[-1].cursor_type == WIN32_KIND_CUSTOM
          and ctx.spec.expected_role and not ctx.spec.expected_mode):
        # Local-role scenarios have no new v59 publication, but the installed
        # handle must still be causally backed by the latest matching UE
        # resolution at or before the terminal Win32 observation.
        terminal_pos = ctx.order[id(win32[-1])]
        answering = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                     if ctx.order[id(e)] <= terminal_pos
                     and e.producer == PRODUCER_UE
                     and e.phase != PHASE_ARM
                     and e.role == ctx.spec.expected_role]
        if not answering:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the terminal cursor was installed with no matching local-role "
                "resolver decision preceding it",
                expected_role=ctx.spec.expected_role,
            )
        if win32[-1].handle_id != answering[-1].handle_id:
            return ctx.fail(
                BOUNDARY_WIN32,
                "the installed cursor handle is not the resolved local-role UE handle",
                installed_handle=win32[-1].handle_id,
                resolved_handle=answering[-1].handle_id,
            )
        if ctx.spec.expected_catalog_mapping:
            scoped_win32 = [e for e in win32
                            if ctx.local_role_reach_pos is not None
                            and ctx.order[id(e)] >= ctx.local_role_reach_pos]
            if not scoped_win32:
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "the catalog local role has no installed Win32 observation",
                )
            expected_handle = scoped_win32[0].handle_id
            for event in scoped_win32:
                contract = catalog_artwork_contract(
                    ctx.spec.expected_catalog_mapping, event.dpi, event.scale_percent)
                if contract is None:
                    return ctx.fail(
                        BOUNDARY_NONE,
                        "the checked-in artwork oracle has no installed local-role variant",
                        dpi=event.dpi,
                        scale=event.scale_percent,
                    )
                if (event.cursor_type != WIN32_KIND_CUSTOM
                        or event.handle_id != expected_handle
                        or event.fingerprint != contract["fingerprint"]
                        or event.bridge_epoch != ctx.fixed_resolution.bridge_epoch
                        or event.commit_seq != ctx.fixed_resolution.commit_seq
                        or event.event_flags & ~(
                            EVENT_VISIBLE | EVENT_WIN32_FINGERPRINT_VALID |
                            EVENT_WIN32_SHOWING_VALID | EVENT_COALESCED)
                        or (event.hotspot_x, event.hotspot_y) != contract["hotspot"]):
                    return ctx.fail(
                        BOUNDARY_WIN32,
                        "the installed local-role cursor does not match its catalog artwork",
                        mapping=ctx.spec.expected_catalog_mapping,
                        sequence=event.sequence,
                        observed={
                            "cursor_type": event.cursor_type,
                            "handle": event.handle_id,
                            "fingerprint": hex(event.fingerprint),
                            "hotspot": [event.hotspot_x, event.hotspot_y],
                            "event_flags": hex(event.event_flags),
                            "bridge_epoch": event.bridge_epoch,
                            "commit_seq": event.commit_seq,
                        },
                        expected={
                            "handle": expected_handle,
                            "fingerprint": hex(contract["fingerprint"]),
                            "hotspot": list(contract["hotspot"]),
                            "bridge_epoch": ctx.fixed_resolution.bridge_epoch,
                            "commit_seq": ctx.fixed_resolution.commit_seq,
                        },
                    )


def _phase_win32(ctx):
    # WIN32 -- no single non-terminal WINDOWS/NONE frame between CUSTOM installs
    # (the one-frame Windows fallback). A declared visibility hide is exempt ONLY
    # under an active-capture dwell (mouse-look/drag); a quiescent scenario has no
    # legitimate hidden transient. The terminal install must be the resolved state.
    missing = ctx.require_present(BOUNDARY_WIN32)
    if missing:
        return missing
    win32 = ctx.by_boundary.get(BOUNDARY_WIN32, [])
    result = _win32_integrity(ctx, win32)
    if result is not None:
        return result
    return _win32_behavioral(ctx, win32)
