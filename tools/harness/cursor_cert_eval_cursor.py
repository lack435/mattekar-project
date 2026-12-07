"""ADR 0024 cursor-size / DPI / Original-View capability graders (evaluate
segments). Each _phase_* returns the earliest failing Result or None."""
from __future__ import annotations

try:  # package import, or flat/file-path load
    from .cursor_cert_model import *  # noqa: F401,F403
except ImportError:  # pragma: no cover
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
    from cursor_cert_model import *  # type: ignore[no-redef]  # noqa


def _phase_cursor_size_tours(ctx):
    if ctx.spec.cursor_size_preview_tours:
        buckets = tuple(ctx.spec.required_cursor_size_buckets)
        if (ctx.spec.cursor_size_preview_tours <= 0 or not buckets
                or len(set(buckets)) != len(buckets)
                or any(bucket not in (100, 125, 150, 200) for bucket in buckets)):
            return ctx.fail(BOUNDARY_NONE, "the cursor-size preview spec is malformed")
        expected_scales = buckets * ctx.spec.cursor_size_preview_tours
        preview_mask = (EVENT_SETTINGS_CURSOR_SIZE_PREVIEW |
                        EVENT_SETTINGS_CURSOR_SIZE_APPLY |
                        EVENT_SETTINGS_CURSOR_SIZE_CANCEL)
        preview_markers = [e for e in ctx.by_boundary.get(BOUNDARY_INPUT, [])
                           if e.phase == PHASE_ACTION
                           and e.event_flags & EVENT_SETTINGS_CURSOR_SIZE_PREVIEW]
        if len(preview_markers) != len(expected_scales) * 2:
            return ctx.fail(
                BOUNDARY_NONE,
                "the production cursor-size preview marker sequence is incomplete",
                expected=len(expected_scales) * 2, observed=len(preview_markers),
            )
        action_owners = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                         if e.producer == PRODUCER_UE and e.phase == PHASE_ACTION
                         and e.ownership_flags & OWNERSHIP_SAMPLE_VALID
                         and e.owner_window != 0]
        if not action_owners:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "cursor-size previews have no fresh ACTION ownership evidence")
        action_owner_windows = {e.owner_window for e in action_owners}
        action_owner_keys = {(e.owner_window, e.viewport_generation) for e in action_owners}
        if action_owner_keys != {ctx.cache_owner_key}:
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "viewport ownership changed during cursor-size cache stress",
                owners=sorted(action_owner_keys), expected_owner=ctx.cache_owner_key,
            )
        bucket_handles = {}
        bucket_fingerprints = {}
        bucket_dpis = {}
        handle_fingerprints = {}
        action_nonces = set()
        for index, scale in enumerate(expected_scales):
            intent = preview_markers[index * 2]
            accepted = preview_markers[index * 2 + 1]
            if (intent.native_message == 0 or
                    accepted.native_message != intent.native_message or
                    intent.native_message in action_nonces):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "a cursor-size preview marker is not bound to one declared action",
                    index=index, intent_nonce=intent.native_message,
                    accepted_nonce=accepted.native_message,
                )
            action_nonces.add(intent.native_message)
            for marker, should_accept in ((intent, False), (accepted, True)):
                marker_types = marker.event_flags & preview_mask
                expected_marker_flags = (EVENT_SETTINGS_CURSOR_SIZE_PREVIEW |
                                         (EVENT_SETTINGS_CURSOR_SIZE_ACCEPTED
                                          if should_accept else 0))
                if (marker.producer != PRODUCER_UE or marker.phase != PHASE_ACTION
                        or not marker.has_flag(EVENT_SYNTHETIC)
                        or marker_types != EVENT_SETTINGS_CURSOR_SIZE_PREVIEW
                        or marker.scale_percent != scale
                        or marker.has_flag(EVENT_SETTINGS_CURSOR_SIZE_ACCEPTED) != should_accept
                        or marker.event_flags & ctx.known_action_marker_flags !=
                        expected_marker_flags):
                    return ctx.fail(
                        BOUNDARY_NONE,
                        "a cursor-size preview marker is malformed or out of order",
                        index=index, expected_scale=scale,
                        observed_scale=marker.scale_percent,
                        event_flags=marker.event_flags, producer=marker.producer,
                        phase=marker.phase,
                    )
            between_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                          if ctx.order[id(intent)] < ctx.order[id(e)] < ctx.order[id(accepted)]]
            matching_ue = [e for e in between_ue
                           if e.producer == PRODUCER_UE
                           and e.scale_percent == scale and e.handle_id != 0
                           and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                           and e.has_flag(EVENT_VISIBLE)]
            semantic_handles = {}
            for event in matching_ue:
                semantic_key = (event.source_did, event.role, event.mode,
                                event.dpi, event.scale_percent)
                semantic_handles.setdefault(semantic_key, set()).add(event.handle_id)
            if any(len(handles) != 1 for handles in semantic_handles.values()):
                return ctx.fail(
                    BOUNDARY_UE,
                    "a cursor-size preview recreated one semantic resource within an action",
                    index=index,
                    semantic_handles={str(key): sorted(handles)
                                      for key, handles in semantic_handles.items()},
                )
            if not matching_ue:
                return ctx.fail(
                    BOUNDARY_UE,
                    "a production cursor-size preview did not resolve its requested bucket",
                    index=index, expected_scale=scale,
                    observed_scales=[e.scale_percent for e in between_ue],
                )
            resolution = matching_ue[-1]
            if any(e.producer == PRODUCER_UE and
                   (e.handle_id == 0 or e.scale_percent != scale
                    or e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                    or not e.has_flag(EVENT_VISIBLE))
                   for e in between_ue):
                return ctx.fail(
                    BOUNDARY_UE,
                    "a cursor-size preview resolved an undeclared intermediate bucket",
                    index=index, expected_scale=scale,
                    observed_scales=[e.scale_percent for e in between_ue],
                )
            between_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                             if ctx.order[id(intent)] < ctx.order[id(e)] < ctx.order[id(accepted)]]
            custom_win32 = [e for e in between_win32
                            if e.producer == PRODUCER_UE
                            and e.cursor_type == WIN32_KIND_CUSTOM]
            if (any(e.scale_percent != scale
                    or not e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                    or not e.has_flag(EVENT_WIN32_SHOWING_VALID)
                    or not e.has_flag(EVENT_VISIBLE) or e.fingerprint == 0
                    or not any(ue.handle_id == e.handle_id and ue.dpi == e.dpi
                               and ctx.order[id(ue)] <= ctx.order[id(e)]
                               for ue in matching_ue)
                    for e in custom_win32)):
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "a transient wrong CUSTOM cursor appeared during size preview",
                    index=index, expected_scale=scale,
                    observed_handles=[e.handle_id for e in custom_win32],
                )
            if any(e.owner_window not in action_owner_windows for e in custom_win32):
                return ctx.fail(
                    BOUNDARY_OWNERSHIP,
                    "a transient cursor-size install used a foreign window",
                    index=index, observed_owners=[e.owner_window for e in custom_win32],
                    viewport_owner=action_owners[-1].owner_window,
                )
            for event in custom_win32:
                handle_fingerprints.setdefault(event.handle_id, set()).add(event.fingerprint)
            matching_win32 = [e for e in between_win32
                              if e.producer == PRODUCER_UE
                              and e.cursor_type == WIN32_KIND_CUSTOM
                              and e.handle_id == resolution.handle_id
                              and e.scale_percent == scale
                              and e.dpi == resolution.dpi
                              and e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                              and e.has_flag(EVENT_WIN32_SHOWING_VALID)
                              and e.fingerprint != 0]
            if not matching_win32:
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "a production cursor-size preview was not installed with verified artwork",
                    index=index, expected_scale=scale,
                    resolved_handle=resolution.handle_id,
                )
            installed = matching_win32[-1]
            if installed.owner_window not in action_owner_windows:
                return ctx.fail(
                    BOUNDARY_OWNERSHIP,
                    "a cursor-size preview install is not owned by the coherent viewport",
                    index=index, installed_owner=installed.owner_window,
                    viewport_owner=action_owners[-1].owner_window,
                )
            bucket_handles.setdefault(scale, []).append(resolution.handle_id)
            bucket_fingerprints.setdefault(scale, []).append(installed.fingerprint)
            bucket_dpis.setdefault(scale, []).append(installed.dpi)
        first_handles = {scale: values[0] for scale, values in bucket_handles.items()}
        first_fingerprints = {
            scale: values[0] for scale, values in bucket_fingerprints.items()}
        if len(set(first_handles.values())) != len(buckets):
            return ctx.fail(
                BOUNDARY_UE,
                "distinct cursor-size buckets reused one hardware handle",
                handles=first_handles,
            )
        unstable_handles = {handle: sorted(values)
                            for handle, values in handle_fingerprints.items()
                            if len(values) != 1}
        if unstable_handles:
            return ctx.fail(
                BOUNDARY_WIN32,
                "one cursor handle installed different artwork during cache stress",
                handle_fingerprints=unstable_handles,
            )
        if len(set(first_fingerprints.values())) != len(buckets):
            return ctx.fail(
                BOUNDARY_WIN32,
                "distinct cursor-size buckets did not install distinct artwork",
                fingerprints=first_fingerprints,
            )
        for scale in buckets:
            if any(value != first_handles[scale] for value in bucket_handles[scale]):
                return ctx.fail(
                    BOUNDARY_UE,
                    "a warmed cursor-size bucket recreated its hardware handle",
                    scale=scale, handles=bucket_handles[scale],
                )
            if any(value != first_fingerprints[scale]
                   for value in bucket_fingerprints[scale]):
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "a warmed cursor-size bucket changed its installed artwork",
                    scale=scale, fingerprints=bucket_fingerprints[scale],
                )
            if len(set(bucket_dpis[scale])) != 1:
                return ctx.fail(
                    BOUNDARY_NONE,
                    "the platform DPI bucket changed during cursor-size cache stress",
                    scale=scale, dpis=bucket_dpis[scale],
                )
        ctx.cursor_size_evidence.update({
            "cursor_size_buckets": list(buckets),
            "cursor_size_preview_tours": ctx.spec.cursor_size_preview_tours,
            "cursor_size_handles": first_handles,
            "cursor_size_fingerprints": first_fingerprints,
        })
        final_scale = expected_scales[-1]
        terminal_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                       if e.producer == PRODUCER_UE
                       and e.phase == PHASE_DWELL
                       and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                       and e.has_flag(EVENT_VISIBLE) and e.handle_id != 0]
        if (not terminal_ue or terminal_ue[-1].scale_percent != final_scale
                or terminal_ue[-1].handle_id != first_handles[final_scale]
                or terminal_ue[-1].dpi != bucket_dpis[final_scale][0]):
            return ctx.fail(
                BOUNDARY_UE,
                "the cursor-size cache did not remain on its final bucket through DWELL",
                expected_scale=final_scale,
                terminal_scale=(terminal_ue[-1].scale_percent if terminal_ue else 0),
                terminal_handle=(terminal_ue[-1].handle_id if terminal_ue else 0),
            )
        terminal_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                          if e.producer == PRODUCER_UE
                          and e.phase == PHASE_DWELL
                          and e.cursor_type == WIN32_KIND_CUSTOM]
        terminal_owners = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                           if e.producer == PRODUCER_UE and e.phase == PHASE_DWELL
                           and e.ownership_flags & OWNERSHIP_SAMPLE_VALID]
        terminal_owner = terminal_owners[-1] if terminal_owners else None
        if (not terminal_win32 or terminal_win32[-1].scale_percent != final_scale
                or terminal_win32[-1].handle_id != first_handles[final_scale]
                or terminal_win32[-1].fingerprint != first_fingerprints[final_scale]
                or terminal_win32[-1].dpi != bucket_dpis[final_scale][0]
                or not terminal_win32[-1].has_flag(EVENT_WIN32_SHOWING_VALID)):
            return ctx.fail(
                BOUNDARY_WIN32,
                "the installed cursor reverted after the final cursor-size preview",
                expected_scale=final_scale,
                terminal_scale=(terminal_win32[-1].scale_percent if terminal_win32 else 0),
                terminal_handle=(terminal_win32[-1].handle_id if terminal_win32 else 0),
            )
        if (terminal_owner is None
                or (terminal_owner.owner_window, terminal_owner.viewport_generation) !=
                ctx.cache_owner_key
                or terminal_win32[-1].owner_window == 0
                or terminal_win32[-1].owner_window != terminal_owner.owner_window):
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the terminal cursor-size install is not owned by the coherent viewport",
                installed_owner=terminal_win32[-1].owner_window,
                viewport_owner=(terminal_owner.owner_window if terminal_owner else 0),
            )


def _phase_monitor_dpi(ctx):
    if ctx.spec.required_monitor_dpi_transition:
        dpis = tuple(ctx.spec.monitor_dpi_buckets)
        scale = ctx.spec.monitor_dpi_scale_percent
        tours = ctx.spec.monitor_dpi_transition_tours
        if (len(dpis) != 2 or dpis[0] == dpis[1]
                or any(value not in (96, 120, 144, 192) for value in dpis)
                or scale not in (100, 125, 150, 200) or tours != 2):
            return ctx.fail(BOUNDARY_NONE, "the monitor-DPI transition spec is malformed")
        source_dpi, target_dpi = dpis
        expected_moves = (target_dpi, source_dpi, target_dpi)
        marker_mask = (EVENT_DPI_MONITOR_MOVE_REQUEST |
                       EVENT_DPI_MONITOR_MOVE_ACCEPTED)
        markers = [e for e in ctx.by_boundary.get(BOUNDARY_INPUT, [])
                   if e.event_flags & marker_mask]
        if len(markers) != len(expected_moves) * 2:
            return ctx.fail(
                BOUNDARY_NONE,
                "the DPI-monitor move marker sequence is incomplete",
                expected=len(expected_moves) * 2, observed=len(markers),
            )
        all_inputs = ctx.by_boundary.get(BOUNDARY_INPUT, [])
        if len(all_inputs) != len(markers) or {id(e) for e in all_inputs} != {id(e) for e in markers}:
            return ctx.fail(
                BOUNDARY_NONE,
                "the monitor-DPI interval contains an undeclared INPUT action")
        owner_required = (OWNERSHIP_SAMPLE_VALID | OWNERSHIP_LIFECYCLE_STATE_VALID |
                          OWNERSHIP_VIEWPORT_ATTACHED | OWNERSHIP_POINTER_INSIDE |
                          OWNERSHIP_APPLICATION_ACTIVE | OWNERSHIP_CUSTOM_INSTALLED)
        owner_forbidden = (OWNERSHIP_ORIGINAL_VIEW | OWNERSHIP_ORIGINAL_VIEW_SETTLED |
                           OWNERSHIP_WORLD_HOVER_TARGET | OWNERSHIP_DRAG_FAMILY_MASK |
                           OWNERSHIP_SETTINGS_SHELL_ACTIVE)
        owner_event_forbidden = EVENT_CAPTURED | EVENT_NONCLIENT | EVENT_HIDDEN_HIT
        ue_allowed_flags = EVENT_VISIBLE | EVENT_COALESCED
        win32_allowed_flags = (EVENT_VISIBLE | EVENT_COALESCED |
                               EVENT_WIN32_FINGERPRINT_VALID |
                               EVENT_WIN32_SHOWING_VALID)
        def local_authority_key(event):
            # The authority may retain a hovered DID/role while UE canonicalizes the
            # stable viewport output to D68 Arrow. Pin exact CLIENT<->BRIDGE identity
            # and no local-action mutation; do not incorrectly require authority D68.
            return (event.bridge_epoch, event.source_did, event.hotspot_x,
                    event.hotspot_y, event.role, event.mode, event.cursor_flags,
                    event.busy_counter, event.classification,
                    event.application_generation, event.input_fence)

        client_authority = [e for e in ctx.by_boundary.get(BOUNDARY_CLIENT, [])
                            if e.producer == ctx.active_bridge]
        bridge_authority = [e for e in ctx.by_boundary.get(BOUNDARY_BRIDGE, [])
                            if e.producer == ctx.active_bridge
                            and not e.has_flag(EVENT_FIXTURE_OBSERVATION)]
        if (not client_authority or not bridge_authority
                or [local_authority_key(e) for e in client_authority] !=
                [local_authority_key(e) for e in bridge_authority]):
            return ctx.fail(
                BOUNDARY_BRIDGE,
                "the monitor-DPI CLIENT and BRIDGE authority paths do not exactly join")
        authority_baseline = local_authority_key(client_authority[0])
        if (authority_baseline[5] != MODE_DEFAULT or authority_baseline[7] != 0
                or any(local_authority_key(e) != authority_baseline
                       for e in client_authority + bridge_authority)):
            return ctx.fail(
                BOUNDARY_BRIDGE,
                "a local monitor move changed retained cursor authority provenance")
        bridge_commit = bridge_authority[0].commit_seq
        if bridge_commit == 0 or any(e.commit_seq != bridge_commit for e in bridge_authority):
            return ctx.fail(
                BOUNDARY_BRIDGE,
                "a local monitor move changed the bridge cursor publication")
        arm_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                  if e.producer == PRODUCER_UE and e.phase == PHASE_ARM]
        arm_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                     if e.producer == PRODUCER_UE and e.phase == PHASE_ARM]
        arm_owners = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                      if e.producer == PRODUCER_UE and e.phase == PHASE_ARM]
        if (not arm_ue or any(e.source_did != 0x06004D68 or e.mode != MODE_DEFAULT
                or e.role != ROLE_ARROW or e.classification != CLASS_KNOWN
                or e.cursor_flags != 0
                or e.dpi != source_dpi or e.scale_percent != scale
                or e.hotspot_x != 0 or e.hotspot_y != 0
                or e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                or not e.has_flag(EVENT_VISIBLE) or e.event_flags & ~ue_allowed_flags
                or e.handle_id == 0 for e in arm_ue)):
            return ctx.fail(BOUNDARY_UE, "the monitor-DPI ARM resource is not canonical default")
        baseline_handle = arm_ue[-1].handle_id
        expected_source_fp = WIN32_FINGERPRINT_ORACLE.get(
            ("default_arrow", source_dpi, scale))
        if expected_source_fp is None:
            return ctx.fail(BOUNDARY_NONE, "the artwork oracle lacks the source DPI variant")
        if (not arm_win32 or any(e.cursor_type != WIN32_KIND_CUSTOM
                or e.handle_id != baseline_handle or e.dpi != source_dpi
                or e.scale_percent != scale or e.hotspot_x != 0 or e.hotspot_y != 0
                or e.fingerprint != expected_source_fp
                or e.bridge_epoch != arm_ue[-1].bridge_epoch
                or e.commit_seq != arm_ue[-1].commit_seq
                or e.owner_window != ctx.cache_owner_key[0]
                or not e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                or not e.has_flag(EVENT_WIN32_SHOWING_VALID)
                or not e.has_flag(EVENT_VISIBLE)
                or e.event_flags & ~win32_allowed_flags for e in arm_win32)):
            return ctx.fail(BOUNDARY_WIN32, "the monitor-DPI ARM install is not oracle-pinned")
        if (not arm_owners or any((e.ownership_flags & owner_required) != owner_required
                or e.ownership_flags & owner_forbidden
                or e.event_flags & owner_event_forbidden or e.capture_owner != 0
                or (e.owner_window, e.viewport_generation) != ctx.cache_owner_key
                for e in arm_owners)):
            return ctx.fail(BOUNDARY_OWNERSHIP, "the monitor-DPI ARM owner is not coherent")
        owner_hit_path = arm_owners[-1].slate_hit_path
        if owner_hit_path == 0 or any(e.slate_hit_path != owner_hit_path for e in arm_owners):
            return ctx.fail(BOUNDARY_OWNERSHIP, "the monitor-DPI ARM Slate path is not stable")

        handles = {source_dpi: [baseline_handle], target_dpi: []}
        fingerprints = {source_dpi: [expected_source_fp], target_dpi: []}
        nonces = set()
        target_rects = []
        for index, expected_dpi in enumerate(expected_moves):
            request = markers[index * 2]
            accepted = markers[index * 2 + 1]
            work_rect = (request.rect_left, request.rect_top,
                         request.rect_right, request.rect_bottom)
            if (request.native_message == 0 or accepted.native_message != request.native_message
                    or request.native_message in nonces
                    or work_rect[2] <= work_rect[0] or work_rect[3] <= work_rect[1]):
                return ctx.fail(BOUNDARY_NONE, "a DPI-monitor move is not bound to one target")
            nonces.add(request.native_message)
            target_rects.append(work_rect)
            for marker, should_accept in ((request, False), (accepted, True)):
                expected_flags = (EVENT_DPI_MONITOR_MOVE_REQUEST |
                                  (EVENT_DPI_MONITOR_MOVE_ACCEPTED
                                   if should_accept else 0))
                if (marker.producer != PRODUCER_UE or marker.phase != PHASE_ACTION
                        or marker.dpi != expected_dpi
                        or (marker.rect_left, marker.rect_top,
                            marker.rect_right, marker.rect_bottom) != work_rect
                        or marker.event_flags != (EVENT_SYNTHETIC | expected_flags)):
                    return ctx.fail(
                        BOUNDARY_NONE, "a DPI-monitor move marker is malformed or out of order",
                        index=index, expected_dpi=expected_dpi,
                    )
            between_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                          if ctx.order[id(request)] < ctx.order[id(e)] < ctx.order[id(accepted)]]
            if (not between_ue or any(e.producer != PRODUCER_UE
                    or e.source_did != 0x06004D68 or e.mode != MODE_DEFAULT
                    or e.role != ROLE_ARROW or e.classification != CLASS_KNOWN
                    or e.cursor_flags != 0
                    or e.dpi != expected_dpi or e.scale_percent != scale
                    or e.hotspot_x != 0 or e.hotspot_y != 0
                    or e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                    or not e.has_flag(EVENT_VISIBLE) or e.event_flags & ~ue_allowed_flags
                    or e.handle_id == 0
                    for e in between_ue)):
                return ctx.fail(
                    BOUNDARY_UE, "a monitor move resolved an undeclared DPI or resource",
                    index=index, expected_dpi=expected_dpi,
                )
            resolution = between_ue[-1]
            expected_fp = WIN32_FINGERPRINT_ORACLE.get(
                ("default_arrow", expected_dpi, scale))
            if expected_fp is None:
                return ctx.fail(BOUNDARY_NONE, "the artwork oracle lacks a moved DPI variant")
            between_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                             if ctx.order[id(request)] < ctx.order[id(e)] < ctx.order[id(accepted)]]
            if (not between_win32 or any(e.producer != PRODUCER_UE
                    or e.cursor_type != WIN32_KIND_CUSTOM
                    or e.handle_id != resolution.handle_id or e.dpi != expected_dpi
                    or e.scale_percent != scale or e.hotspot_x != 0 or e.hotspot_y != 0
                    or e.fingerprint != expected_fp
                    or e.bridge_epoch != resolution.bridge_epoch
                    or e.commit_seq != resolution.commit_seq
                    or not e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                    or not e.has_flag(EVENT_WIN32_SHOWING_VALID)
                    or not e.has_flag(EVENT_VISIBLE)
                    or e.event_flags & ~win32_allowed_flags
                    or not any(ue.handle_id == e.handle_id and ue.dpi == e.dpi
                               and ctx.order[id(ue)] <= ctx.order[id(e)] for ue in between_ue)
                    for e in between_win32)):
                return ctx.fail(
                    BOUNDARY_WIN32, "a monitor move did not install its oracle DPI artwork",
                    index=index, expected_dpi=expected_dpi,
                )
            installed = between_win32[-1]
            between_owners = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                              if ctx.order[id(request)] < ctx.order[id(e)] < ctx.order[id(accepted)]]
            left, top, right, bottom = work_rect
            if (not between_owners or any((e.ownership_flags & owner_required) != owner_required
                    or e.ownership_flags & owner_forbidden
                    or e.event_flags & owner_event_forbidden or e.capture_owner != 0
                    or (e.owner_window, e.viewport_generation) != ctx.cache_owner_key
                    or e.pointer_window != ctx.cache_owner_key[0]
                    or e.slate_hit_path != owner_hit_path
                    or e.rect_right <= e.rect_left or e.rect_bottom <= e.rect_top
                    or not (left <= e.rect_left and e.rect_right <= right
                            and top <= e.rect_top and e.rect_bottom <= bottom)
                    or not (left <= e.hotspot_x < right and top <= e.hotspot_y < bottom)
                    or installed.owner_window != e.owner_window for e in between_owners)):
                return ctx.fail(
                    BOUNDARY_OWNERSHIP,
                    "a monitor move is not proven on its declared viewport work area",
                    index=index, target_rect=list(work_rect),
                )
            handles[expected_dpi].append(resolution.handle_id)
            fingerprints[expected_dpi].append(installed.fingerprint)
        source_rect = next(rect for dpi, rect in zip(expected_moves, target_rects)
                           if dpi == source_dpi)
        if any(e.pointer_window != ctx.cache_owner_key[0]
               or e.rect_right <= e.rect_left or e.rect_bottom <= e.rect_top
               or not (source_rect[0] <= e.rect_left and e.rect_right <= source_rect[2]
                       and source_rect[1] <= e.rect_top and e.rect_bottom <= source_rect[3])
               or not (source_rect[0] <= e.hotspot_x < source_rect[2]
                       and source_rect[1] <= e.hotspot_y < source_rect[3])
               for e in arm_owners):
            return ctx.fail(
                BOUNDARY_OWNERSHIP,
                "the monitor-DPI ARM pointer/window geometry is not on the source monitor")
        if (any(len(set(values)) != 1 for values in handles.values())
                or handles[source_dpi][0] == handles[target_dpi][0]):
            return ctx.fail(
                BOUNDARY_UE, "the warmed monitor-DPI handles were recreated or aliased",
                handles=handles,
            )
        if any(len(set(values)) != 1 for values in fingerprints.values()):
            return ctx.fail(
                BOUNDARY_WIN32, "the warmed monitor-DPI artwork changed on reuse",
                fingerprints=fingerprints,
            )
        work_by_dpi = {dpi: rect for dpi, rect in zip(expected_moves, target_rects)}
        current_dpi = source_dpi
        pending_dpi = None
        action_stream = sorted(
            [e for e in ctx.interval if e.phase == PHASE_ACTION and
             (e.boundary in (BOUNDARY_UE, BOUNDARY_WIN32, BOUNDARY_OWNERSHIP)
              or (e.boundary == BOUNDARY_INPUT
                  and e.event_flags & EVENT_DPI_MONITOR_MOVE_REQUEST))],
            key=lambda e: ctx.order[id(e)])
        for event in action_stream:
            if event.boundary == BOUNDARY_INPUT:
                if event.has_flag(EVENT_DPI_MONITOR_MOVE_ACCEPTED):
                    if pending_dpi != event.dpi:
                        return ctx.fail(BOUNDARY_NONE, "a DPI-monitor acceptance has no open request")
                    current_dpi = pending_dpi
                    pending_dpi = None
                else:
                    if pending_dpi is not None:
                        return ctx.fail(BOUNDARY_NONE, "DPI-monitor move requests overlapped")
                    pending_dpi = event.dpi
                continue
            expected_dpi = pending_dpi if pending_dpi is not None else current_dpi
            if event.boundary == BOUNDARY_UE:
                expected_handle = handles[expected_dpi][0]
                if (event.dpi != expected_dpi or event.handle_id != expected_handle
                        or event.source_did != 0x06004D68 or event.mode != MODE_DEFAULT
                        or event.role != ROLE_ARROW or event.classification != CLASS_KNOWN
                        or event.cursor_flags != 0
                        or event.scale_percent != scale or event.hotspot_x != 0
                        or event.hotspot_y != 0 or not event.has_flag(EVENT_VISIBLE)
                        or event.event_flags & ~ue_allowed_flags):
                    return ctx.fail(BOUNDARY_UE, "an unmarked ACTION resolution changed DPI resource")
            elif event.boundary == BOUNDARY_WIN32:
                expected_handle = handles[expected_dpi][0]
                expected_fp = fingerprints[expected_dpi][0]
                if (event.dpi != expected_dpi or event.handle_id != expected_handle
                        or event.fingerprint != expected_fp or event.scale_percent != scale
                        or event.hotspot_x != 0 or event.hotspot_y != 0
                        or event.owner_window != ctx.cache_owner_key[0]
                        or event.event_flags & ~win32_allowed_flags):
                    return ctx.fail(BOUNDARY_WIN32, "an unmarked ACTION install changed DPI artwork")
            else:
                expected_rect = work_by_dpi.get(expected_dpi)
                if expected_rect is None and expected_dpi == source_dpi:
                    continue
                left, top, right, bottom = expected_rect
                if ((event.ownership_flags & owner_required) != owner_required
                        or event.ownership_flags & owner_forbidden
                        or event.event_flags & owner_event_forbidden
                        or event.capture_owner != 0
                        or (event.owner_window, event.viewport_generation) != ctx.cache_owner_key
                        or event.pointer_window != ctx.cache_owner_key[0]
                        or event.slate_hit_path != owner_hit_path
                        or event.rect_right <= event.rect_left
                        or event.rect_bottom <= event.rect_top
                        or not (left <= event.rect_left and event.rect_right <= right
                                and top <= event.rect_top and event.rect_bottom <= bottom)):
                    return ctx.fail(
                        BOUNDARY_OWNERSHIP,
                        "an unmarked ACTION ownership sample left the active monitor")
        if pending_dpi is not None:
            return ctx.fail(BOUNDARY_NONE, "the final DPI-monitor request was never accepted")
        target_handle = handles[target_dpi][0]
        target_fp = fingerprints[target_dpi][0]
        dwell_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                    if e.producer == PRODUCER_UE and e.phase == PHASE_DWELL]
        dwell_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                       if e.producer == PRODUCER_UE and e.phase == PHASE_DWELL]
        dwell_owners = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                        if e.producer == PRODUCER_UE and e.phase == PHASE_DWELL]
        final_rect = target_rects[-1]
        if (not dwell_ue or any(e.handle_id != target_handle or e.dpi != target_dpi
                or e.scale_percent != scale or e.source_did != 0x06004D68
                or e.mode != MODE_DEFAULT or e.role != ROLE_ARROW
                or e.classification != CLASS_KNOWN or e.cursor_flags != 0
                or e.hotspot_x != 0
                or e.hotspot_y != 0 or e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                or not e.has_flag(EVENT_VISIBLE) or e.event_flags & ~ue_allowed_flags
                for e in dwell_ue)):
            return ctx.fail(BOUNDARY_UE, "the final monitor-DPI resource did not hold through DWELL")
        if (not dwell_win32 or any(e.handle_id != target_handle or e.fingerprint != target_fp
                or e.dpi != target_dpi or e.scale_percent != scale
                or e.hotspot_x != 0 or e.hotspot_y != 0
                or e.owner_window != ctx.cache_owner_key[0]
                or e.bridge_epoch != dwell_ue[-1].bridge_epoch
                or e.commit_seq != dwell_ue[-1].commit_seq
                or not e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                or not e.has_flag(EVENT_WIN32_SHOWING_VALID)
                or not e.has_flag(EVENT_VISIBLE)
                or e.event_flags & ~win32_allowed_flags for e in dwell_win32)):
            return ctx.fail(BOUNDARY_WIN32, "the final monitor-DPI artwork did not hold through DWELL")
        if (not dwell_owners or any((e.ownership_flags & owner_required) != owner_required
                or e.ownership_flags & owner_forbidden
                or e.event_flags & owner_event_forbidden or e.capture_owner != 0
                or (e.owner_window, e.viewport_generation) != ctx.cache_owner_key
                or e.pointer_window != ctx.cache_owner_key[0]
                or e.slate_hit_path != owner_hit_path
                or e.rect_right <= e.rect_left or e.rect_bottom <= e.rect_top
                or not (final_rect[0] <= e.rect_left and e.rect_right <= final_rect[2]
                        and final_rect[1] <= e.rect_top and e.rect_bottom <= final_rect[3])
                or not (final_rect[0] <= e.hotspot_x < final_rect[2]
                        and final_rect[1] <= e.hotspot_y < final_rect[3])
                for e in dwell_owners)):
            return ctx.fail(BOUNDARY_OWNERSHIP, "the final monitor owner did not hold through DWELL")
        ctx.cursor_size_evidence.update({
            "monitor_dpi_buckets": list(dpis),
            "monitor_dpi_scale_percent": scale,
            "monitor_dpi_handles": {key: values[0] for key, values in handles.items()},
            "monitor_dpi_fingerprints": {
                key: values[0] for key, values in fingerprints.items()},
            "monitor_dpi_moves": list(expected_moves),
        })


def _phase_original_view(ctx):
    if ctx.spec.required_original_view_scale_cycle:
        buckets = tuple(ctx.spec.required_cursor_size_buckets)
        if len(buckets) != 2 or buckets[1] != 100 or buckets[0] == buckets[1]:
            return ctx.fail(BOUNDARY_NONE, "the Original View scale-cycle spec is malformed")
        selected_scale, native_scale = buckets
        request_mask = (EVENT_ORIGINAL_VIEW_ENTER_REQUEST |
                        EVENT_ORIGINAL_VIEW_EXIT_REQUEST)
        request_markers = [e for e in ctx.by_boundary.get(BOUNDARY_INPUT, [])
                           if e.event_flags & request_mask]
        expected_actions = (True, False, True, False)
        if len(request_markers) != len(expected_actions) * 2:
            return ctx.fail(
                BOUNDARY_NONE,
                "the Original View enter/exit marker sequence is incomplete",
                expected=len(expected_actions) * 2, observed=len(request_markers),
            )
        accepted_markers = []
        action_nonces = set()
        for index, enter in enumerate(expected_actions):
            intent = request_markers[index * 2]
            accepted = request_markers[index * 2 + 1]
            if (intent.native_message == 0 or
                    accepted.native_message != intent.native_message or
                    intent.native_message in action_nonces):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "an Original View marker is not bound to one declared action",
                    index=index, intent_nonce=intent.native_message,
                    accepted_nonce=accepted.native_message,
                )
            action_nonces.add(intent.native_message)
            expected_flag = (EVENT_ORIGINAL_VIEW_ENTER_REQUEST if enter
                             else EVENT_ORIGINAL_VIEW_EXIT_REQUEST)
            for marker, should_accept in ((intent, False), (accepted, True)):
                expected_marker_flags = (expected_flag |
                                         (EVENT_ORIGINAL_VIEW_REQUEST_ACCEPTED
                                          if should_accept else 0))
                if (marker.producer != PRODUCER_UE or marker.phase != PHASE_ACTION
                        or not marker.has_flag(EVENT_SYNTHETIC)
                        or marker.event_flags & request_mask != expected_flag
                        or marker.has_flag(EVENT_ORIGINAL_VIEW_REQUEST_ACCEPTED) != should_accept
                        or marker.event_flags & ctx.known_action_marker_flags !=
                        expected_marker_flags):
                    return ctx.fail(
                        BOUNDARY_NONE,
                        "an Original View request marker is malformed or out of order",
                        index=index, enter=enter, event_flags=marker.event_flags,
                        producer=marker.producer, phase=marker.phase,
                    )
            accepted_markers.append(accepted)
        arm_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                  if e.producer == PRODUCER_UE and e.phase == PHASE_ARM
                  and e.scale_percent == selected_scale and e.handle_id != 0
                  and e.cursor_type == UE_CURSOR_TYPE_CUSTOM and e.has_flag(EVENT_VISIBLE)]
        arm_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                     if e.producer == PRODUCER_UE and e.phase == PHASE_ARM
                     and e.scale_percent == selected_scale
                     and e.cursor_type == WIN32_KIND_CUSTOM
                     and e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                     and e.fingerprint != 0]
        arm_pairs = [(ue, win32) for ue in arm_ue for win32 in arm_win32
                     if ue.handle_id == win32.handle_id and ue.dpi == win32.dpi]
        if not arm_pairs:
            return ctx.fail(BOUNDARY_NONE, "the selected Mattekar scale has no valid ARM baseline")
        # The ARM selected-scale sample can legitimately carry a different semantic
        # resource key (settings shell or world-hover role). Keep it as a scale
        # baseline, but compare cache identity only across equivalent enter actions
        # and equivalent exit actions.
        arm_selected_ue, arm_selected_win32 = arm_pairs[-1]
        arm_selected_handle = arm_selected_ue.handle_id
        arm_selected_fingerprint = arm_selected_win32.fingerprint
        scale_handles = {selected_scale: [], native_scale: []}
        scale_fingerprints = {selected_scale: [], native_scale: []}
        handle_fingerprints = {}
        for index, (enter, accepted) in enumerate(zip(expected_actions, accepted_markers)):
            end = (request_markers[(index + 1) * 2]
                   if index + 1 < len(expected_actions) else None)
            target_scale = native_scale if enter else selected_scale
            ue_segment = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                          if ctx.order[id(e)] > ctx.order[id(accepted)]
                          and (end is None or ctx.order[id(e)] < ctx.order[id(end)])]
            if any(e.producer == PRODUCER_UE
                   and (e.handle_id == 0 or e.scale_percent != target_scale
                        or e.cursor_type != UE_CURSOR_TYPE_CUSTOM
                        or not e.has_flag(EVENT_VISIBLE))
                   for e in ue_segment):
                return ctx.fail(
                    BOUNDARY_UE,
                    "Original View produced a transient wrong scale or cursor identity",
                    index=index, enter=enter, expected_scale=target_scale,
                    observed_scales=[e.scale_percent for e in ue_segment],
                )
            resolutions = [e for e in ue_segment
                           if e.producer == PRODUCER_UE and e.scale_percent == target_scale
                           and e.handle_id != 0 and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                           and e.has_flag(EVENT_VISIBLE)]
            semantic_handles = {}
            for event in resolutions:
                semantic_key = (event.source_did, event.role, event.mode,
                                event.dpi, event.scale_percent)
                semantic_handles.setdefault(semantic_key, set()).add(event.handle_id)
            if any(len(handles) != 1 for handles in semantic_handles.values()):
                return ctx.fail(
                    BOUNDARY_UE,
                    "Original View recreated one semantic resource within an action",
                    index=index,
                    semantic_handles={str(key): sorted(handles)
                                      for key, handles in semantic_handles.items()},
                )
            if not resolutions:
                return ctx.fail(
                    BOUNDARY_UE,
                    "Original View did not resolve the declared scale after its request",
                    index=index, enter=enter, expected_scale=target_scale,
                    observed_scales=[e.scale_percent for e in ue_segment],
                )
            # Bind the request to the first causal resolution. The same settled key
            # may be emitted again at the DWELL phase edge while the unchanged WIN32
            # observation remains change-coalesced; selecting that later duplicate
            # would falsely demand a second physical install.
            resolution = resolutions[0]
            win32_segment = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                             if ctx.order[id(e)] >= ctx.order[id(resolution)]
                             and (end is None or ctx.order[id(e)] < ctx.order[id(end)])]
            custom_win32 = [e for e in win32_segment
                            if e.producer == PRODUCER_UE
                            and e.cursor_type == WIN32_KIND_CUSTOM]
            target_resolutions = [e for e in ue_segment
                                  if e.producer == PRODUCER_UE
                                  and e.scale_percent == target_scale
                                  and e.handle_id != 0
                                  and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                                  and e.has_flag(EVENT_VISIBLE)]
            if (any(e.scale_percent != target_scale
                    or not e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                    or not e.has_flag(EVENT_WIN32_SHOWING_VALID)
                    or not e.has_flag(EVENT_VISIBLE) or e.fingerprint == 0
                    or not any(ue.handle_id == e.handle_id and ue.dpi == e.dpi
                               and ctx.order[id(ue)] <= ctx.order[id(e)]
                               for ue in target_resolutions)
                    for e in custom_win32)):
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "a transient wrong CUSTOM cursor appeared during Original View scale isolation",
                    index=index, expected_scale=target_scale,
                    observed_handles=[e.handle_id for e in custom_win32],
                )
            installs = [e for e in win32_segment
                        if e.producer == PRODUCER_UE and e.cursor_type == WIN32_KIND_CUSTOM
                        and e.scale_percent == target_scale
                        and e.handle_id == resolution.handle_id
                          and e.dpi == resolution.dpi
                          and e.has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                          and e.has_flag(EVENT_WIN32_SHOWING_VALID)
                          and e.fingerprint != 0]
            if not installs:
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "Original View scale isolation was not installed with verified artwork",
                    index=index, enter=enter, expected_scale=target_scale,
                    resolved_handle=resolution.handle_id,
                )
            ownership = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                         if e.producer == PRODUCER_UE
                         and ctx.order[id(e)] > ctx.order[id(accepted)]
                         and (end is None or ctx.order[id(e)] < ctx.order[id(end)])]
            if not ownership or any(not (e.ownership_flags & OWNERSHIP_SAMPLE_VALID)
                                    for e in ownership):
                return ctx.fail(
                    BOUNDARY_NONE,
                    "the Original View scale cycle lacks coherent ownership evidence",
                    index=index, enter=enter,
                )
            terminal_ownership = ownership[-1]
            if ((terminal_ownership.owner_window,
                 terminal_ownership.viewport_generation) != ctx.cache_owner_key):
                return ctx.fail(
                    BOUNDARY_OWNERSHIP,
                    "Original View ownership changed viewport generation during the scale cycle",
                    index=index,
                    observed_owner=(terminal_ownership.owner_window,
                                    terminal_ownership.viewport_generation),
                    expected_owner=ctx.cache_owner_key,
                )
            if any(e.owner_window != terminal_ownership.owner_window
                   for e in custom_win32):
                return ctx.fail(
                    BOUNDARY_OWNERSHIP,
                    "Original View installed a transient cursor on a foreign window",
                    index=index,
                    observed_owners=[e.owner_window for e in custom_win32],
                    viewport_owner=terminal_ownership.owner_window,
                )
            for event in custom_win32:
                handle_fingerprints.setdefault(event.handle_id, set()).add(event.fingerprint)
            if (installs[-1].owner_window == 0
                    or installs[-1].owner_window != terminal_ownership.owner_window):
                return ctx.fail(
                    BOUNDARY_OWNERSHIP,
                    "Original View installed the cursor on a foreign window",
                    index=index, installed_owner=installs[-1].owner_window,
                    viewport_owner=terminal_ownership.owner_window,
                )
            if enter and not (terminal_ownership.ownership_flags &
                              OWNERSHIP_ORIGINAL_VIEW_SETTLED):
                return ctx.fail(BOUNDARY_OWNERSHIP, "Original View did not settle after enter")
            if not enter and (terminal_ownership.ownership_flags & OWNERSHIP_ORIGINAL_VIEW):
                return ctx.fail(BOUNDARY_OWNERSHIP, "Original View remained active after exit")
            scale_handles[target_scale].append(resolution.handle_id)
            scale_fingerprints[target_scale].append(installs[-1].fingerprint)
        unstable_handles = {handle: sorted(values)
                            for handle, values in handle_fingerprints.items()
                            if len(values) != 1}
        if unstable_handles:
            return ctx.fail(
                BOUNDARY_WIN32,
                "one Original View cursor handle installed different artwork",
                handle_fingerprints=unstable_handles,
            )
        terminal_scale = selected_scale
        terminal_ue = [e for e in ctx.by_boundary.get(BOUNDARY_UE, [])
                       if e.producer == PRODUCER_UE
                       and e.phase == PHASE_DWELL
                       and e.cursor_type == UE_CURSOR_TYPE_CUSTOM
                       and e.has_flag(EVENT_VISIBLE) and e.handle_id != 0]
        terminal_win32 = [e for e in ctx.by_boundary.get(BOUNDARY_WIN32, [])
                          if e.producer == PRODUCER_UE
                          and e.phase == PHASE_DWELL
                          and e.cursor_type == WIN32_KIND_CUSTOM]
        if (not terminal_ue or terminal_ue[-1].scale_percent != terminal_scale
                or terminal_ue[-1].handle_id == 0):
            return ctx.fail(
                BOUNDARY_UE,
                "the cursor scale did not remain restored after Original View exit",
                expected_scale=terminal_scale,
                terminal_scale=(terminal_ue[-1].scale_percent if terminal_ue else 0),
            )
        terminal_owners = [e for e in ctx.by_boundary.get(BOUNDARY_OWNERSHIP, [])
                           if e.producer == PRODUCER_UE and e.phase == PHASE_DWELL
                           and e.ownership_flags & OWNERSHIP_SAMPLE_VALID]
        terminal_owner = terminal_owners[-1] if terminal_owners else None
        if (not terminal_win32 or terminal_win32[-1].scale_percent != terminal_scale
                or terminal_win32[-1].handle_id != terminal_ue[-1].handle_id
                or terminal_win32[-1].dpi != terminal_ue[-1].dpi
                or not terminal_win32[-1].has_flag(EVENT_WIN32_FINGERPRINT_VALID)
                or not terminal_win32[-1].has_flag(EVENT_WIN32_SHOWING_VALID)
                or terminal_win32[-1].fingerprint == 0
                or terminal_owner is None
                or (terminal_owner.owner_window, terminal_owner.viewport_generation) !=
                ctx.cache_owner_key
                or terminal_win32[-1].owner_window != terminal_owner.owner_window):
            return ctx.fail(
                BOUNDARY_WIN32,
                "the installed cursor reverted after Original View exit",
                expected_scale=terminal_scale,
                terminal_scale=(terminal_win32[-1].scale_percent
                                if terminal_win32 else 0),
                terminal_ue_handle=(terminal_ue[-1].handle_id if terminal_ue else 0),
                terminal_win32_handle=(terminal_win32[-1].handle_id
                                       if terminal_win32 else 0),
            )
        for scale in buckets:
            if len(set(scale_handles[scale])) != 1:
                return ctx.fail(
                    BOUNDARY_UE,
                    "an Original/Remastered toggle recreated a warmed cursor handle",
                    scale=scale, handles=scale_handles[scale],
                )
            if len(set(scale_fingerprints[scale])) != 1:
                return ctx.fail(
                    BOUNDARY_WIN32,
                    "an Original/Remastered toggle changed warmed cursor artwork",
                    scale=scale, fingerprints=scale_fingerprints[scale],
                )
        if scale_handles[selected_scale][0] == scale_handles[native_scale][0]:
            return ctx.fail(BOUNDARY_UE, "Original View reused the selected Mattekar-size handle")
        if scale_fingerprints[selected_scale][0] == scale_fingerprints[native_scale][0]:
            return ctx.fail(BOUNDARY_WIN32, "Original View did not install native-size artwork")
        ctx.cursor_size_evidence.update({
            "original_view_selected_scale": selected_scale,
            "original_view_native_scale": native_scale,
            "original_view_arm_selected_handle": arm_selected_handle,
            "original_view_arm_selected_fingerprint": arm_selected_fingerprint,
            "original_view_scale_handles": {
                scale: values[0] for scale, values in scale_handles.items()},
            "original_view_scale_fingerprints": {
                scale: values[0] for scale, values in scale_fingerprints.items()},
        })
