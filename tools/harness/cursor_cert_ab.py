"""Compare cursor observations with the diagnostic journal enabled and disabled."""

from dataclasses import dataclass, field


# --- Enabled-vs-disabled A/B equivalence (ADR 0024 sec.6, C1d-A) ------------

# The v59 cursor-state flag bits that are part of the externally-observable SEMANTIC/VISIBILITY
# state. VISIBLE and VALID are stable settled properties; POST_DISPATCH and HOOK_READY are
# transport/lifecycle incidentals that legitimately differ frame to frame, so they are excluded
# from the A/B comparison (a raw-flags compare would flap on them).
AB_FLAG_MASK = 0x1 | 0x4  # AC_CURSOR_FLAG_VISIBLE | AC_CURSOR_FLAG_VALID

# How much the enabled arm's transition latency may exceed the disabled arm's (or vice versa)
# before the journal is judged to have changed observable timing. Generous by design: the A/B
# guards against a GROSS slowdown, and the two arms measure latency by the same wall-clock v59
# poll whose granularity is tens of ms.
AB_LATENCY_TOLERANCE_MS = 400.0


@dataclass
class AbObservation:
    """The externally-observable final cursor state captured through READ-ONLY channels with the
    journal off or on -- the A/B comparison surface (ADR sec.6). All fields optional: a channel
    that could not be read is None, which the comparator treats as "equivalence unproven"
    (status 2) rather than a silent pass."""
    arm: str = ""                      # "disabled" | "enabled"
    v59_mode: int | None = None
    v59_role: int | None = None
    v59_source_did: int | None = None
    v59_flags: int | None = None
    win32_fingerprint: int | None = None
    win32_showing: bool | None = None
    win32_showing_valid: bool = False
    win32_hotspot: tuple | None = None
    win32_dims: tuple | None = None    # (mask_w, mask_h, color_w, color_h) -- a scale/DPI tell
    win32_fingerprint_samples: list = field(default_factory=list)  # distinct fps seen (animation tell)
    journal_win32_fingerprint: int | None = None  # enabled arm: the C producer's recorded fp (faithfulness)
    journal_scale_percent: int | None = None
    journal_dpi: int | None = None
    win32_color_fp: int | None = None  # hash of the full color plane (incl transparent-pixel RGB)
    win32_mask_fp: int | None = None   # hash of the mask plane only
    win32_visible_color_fp: int | None = None  # hash of opaque-pixel RGB (the VISIBLE cursor)
    win32_alpha_fp: int | None = None  # hash of the alpha channel
    describe_state: str | None = None  # best-effort UE DescribeState (informational)
    latency_ms: float | None = None    # stimulus -> expected v59 mode reached
    pre_mode: int | None = None        # v59 mode BEFORE the stimulus (must be DEFAULT; proves a real transition)

    @classmethod
    def from_report(cls, d: dict) -> "AbObservation":
        """Rebuild an AbObservation from a report dict (the enabled arm passes its capture back
        through certify_live's report). Ignores derived/extra keys like win32_fingerprint_hex."""
        fields = {f for f in cls.__dataclass_fields__}
        obs = cls(**{k: v for k, v in d.items() if k in fields})
        if isinstance(obs.win32_hotspot, list):
            obs.win32_hotspot = tuple(obs.win32_hotspot)
        return obs

    @property
    def semantic_visibility(self):
        """The (mode, role, did, masked-flags) tuple that must match across arms; None if any
        semantic field was unreadable."""
        if None in (self.v59_mode, self.v59_role, self.v59_source_did, self.v59_flags):
            return None
        return (self.v59_mode, self.v59_role, self.v59_source_did,
                self.v59_flags & AB_FLAG_MASK)


def evaluate_ab_equivalence(disabled: AbObservation, enabled: AbObservation,
                            latency_tolerance_ms: float = AB_LATENCY_TOLERANCE_MS) -> dict:
    """Grade whether enabling the diagnostic journal changed externally observable cursor
    behavior (ADR sec.6). Returns a report dict with an ADR 0011 `status`:
      * 2 (integrity) if a required comparison input is missing in either arm, OR the enabled
        arm's read-only probe fingerprint disagrees with the journal's recorded fingerprint (the
        WIN32 oracle is then untrustworthy) -- the run is invalid, never a silent pass;
      * 1 (behavioral) if the arms diverge on the semantic/visibility state, the Win32 cursor
        size/scale, the showing state, or the transition latency -- the journal changed
        observable behavior (ADR sec.6);
      * 0 (equivalent) otherwise.
    The exact per-pixel Win32 fingerprint is recorded as a DIAGNOSTIC but is NOT a cross-arm gate:
    two independent UE cursor renders (separate PIE sessions, and the journal-on vs -off arms have
    necessarily-different harness bring-up) are not bitwise-identical for the same resolved cursor,
    and the difference is reproducibly render/bring-up dependent with run-to-run non-determinism --
    while the journal producers are proven pure observers (the faithfulness check). The observable
    behavior is the semantic/visibility identity + size + showing + latency. Event-by-event
    ordering is certified only in the enabled run (per ADR)."""
    checks = []
    divergences = []
    missing = []

    def _need(name, value):
        if value is None:
            missing.append(name)
            return False
        return True

    # Semantic / visibility (v59), both arms.
    dsv, esv = disabled.semantic_visibility, enabled.semantic_visibility
    if not _need("disabled v59 semantic/visibility", dsv) or \
            not _need("enabled v59 semantic/visibility", esv):
        pass
    else:
        ok = dsv == esv
        checks.append(("semantic_visibility", ok, dsv, esv))
        if not ok:
            divergences.append(f"v59 semantic/visibility differs: disabled {dsv} vs enabled {esv}")

    # Win32 cursor SIZE/SCALE (dims), both arms -- deterministic and observable: a scale/DPI
    # change IS a behavior change. (The exact PIXEL hash is NOT gated; see the diagnostic below.)
    if _need("disabled win32 dims", disabled.win32_dims) and \
            _need("enabled win32 dims", enabled.win32_dims):
        ddim, edim = tuple(disabled.win32_dims), tuple(enabled.win32_dims)
        ok = ddim == edim
        checks.append(("win32_dims", ok, ddim, edim))
        if not ok:
            divergences.append(
                f"win32 cursor size/scale differs: disabled {ddim} vs enabled {edim}")

    # Win32 hotspot, both arms -- the cursor's click point IS observable behavior and is
    # deterministic for a given resolved cursor, so it is gated (unlike the raw pixel hash).
    if _need("disabled win32 hotspot", disabled.win32_hotspot) and \
            _need("enabled win32 hotspot", enabled.win32_hotspot):
        dh, eh = tuple(disabled.win32_hotspot), tuple(enabled.win32_hotspot)
        ok = dh == eh
        checks.append(("win32_hotspot", ok, dh, eh))
        if not ok:
            divergences.append(f"win32 hotspot differs: disabled {dh} vs enabled {eh}")

    # Win32 showing (visibility): REQUIRED evidence in both arms. A GetCursorInfo that could not
    # be trusted (showing_valid False) leaves visibility equivalence UNPROVEN -> status 2, never a
    # silent pass. (cross-review round 1 finding 2.)
    if not disabled.win32_showing_valid:
        missing.append("disabled win32 showing (untrustworthy GetCursorInfo)")
    if not enabled.win32_showing_valid:
        missing.append("enabled win32 showing (untrustworthy GetCursorInfo)")
    if disabled.win32_showing_valid and enabled.win32_showing_valid:
        ok = disabled.win32_showing == enabled.win32_showing
        checks.append(("win32_showing", ok, disabled.win32_showing, enabled.win32_showing))
        if not ok:
            divergences.append(
                f"win32 showing differs: disabled {disabled.win32_showing} vs "
                f"enabled {enabled.win32_showing}")

    # Transition latency within tolerance, both arms measured.
    if _need("disabled latency", disabled.latency_ms) and \
            _need("enabled latency", enabled.latency_ms):
        delta = abs(enabled.latency_ms - disabled.latency_ms)
        ok = delta <= latency_tolerance_ms
        checks.append(("latency", ok, disabled.latency_ms, enabled.latency_ms))
        if not ok:
            divergences.append(
                f"transition latency differs by {delta:.0f} ms (> {latency_tolerance_ms:.0f} ms "
                f"tolerance): disabled {disabled.latency_ms:.0f} vs enabled {enabled.latency_ms:.0f}")

    # FAITHFULNESS (integrity): REQUIRED for the enabled arm. Both the journal-recorded and the
    # read-only probe fingerprint must be PRESENT (a gap is missing evidence -> status 2), and they
    # must MATCH or the WIN32 oracle cannot be trusted (also status 2, below). This is what lets
    # the raw cross-arm pixel hash stay non-gating: it proves the enabled journal accurately
    # observes the installed cursor. (cross-review round 1 finding 2.)
    faithful = None
    if _need("enabled journal win32 fingerprint", enabled.journal_win32_fingerprint) and \
            _need("enabled probe win32 fingerprint", enabled.win32_fingerprint):
        faithful = enabled.win32_fingerprint == enabled.journal_win32_fingerprint
        checks.append(("enabled_probe_matches_journal", faithful,
                       enabled.journal_win32_fingerprint, enabled.win32_fingerprint))

    # Win32 exact-PIXEL fingerprint: DIAGNOSTIC, NOT a gate. Two independent UE cursor renders
    # (separate PIE sessions + necessarily-different harness bring-up for journal-on vs -off) are
    # not bitwise-identical even for the same resolved cursor: the difference is reproducibly
    # bring-up/render dependent AND shows run-to-run non-determinism, while the journal producers
    # are proven pure observers (faithfulness above). So bitwise cross-arm equality is not a sound
    # behavior gate -- the observable behavior is the semantic/visibility identity + size + showing
    # + latency gated above. Recorded so a reviewer sees the raw hashes.
    if disabled.win32_fingerprint is not None and enabled.win32_fingerprint is not None:
        checks.append(("win32_fingerprint_diagnostic",
                       disabled.win32_fingerprint == enabled.win32_fingerprint,
                       disabled.win32_fingerprint, enabled.win32_fingerprint))

    if missing:
        status = 2
        reason = "equivalence could not be proven; missing: " + "; ".join(missing)
    elif faithful is False:
        status = 2
        reason = ("the WIN32 oracle is not faithful: the enabled arm's probe fingerprint "
                  f"0x{enabled.win32_fingerprint:x} != the journal's recorded "
                  f"0x{enabled.journal_win32_fingerprint:x}, so the run is invalid")
    elif divergences:
        status = 1
        reason = "; ".join(divergences)
    else:
        status = 0
        reason = "the journal did not change observable cursor behavior"
    return {
        "status": status,
        "reason": reason,
        "latency_tolerance_ms": latency_tolerance_ms,
        "checks": [{"name": n, "ok": ok, "disabled": d, "enabled": e}
                   for (n, ok, d, e) in checks],
        "disabled": _ab_obs_to_dict(disabled),
        "enabled": _ab_obs_to_dict(enabled),
    }


def _ab_obs_to_dict(obs: AbObservation) -> dict:
    d = dict(obs.__dict__)
    if d.get("win32_fingerprint") is not None:
        d["win32_fingerprint_hex"] = f"0x{d['win32_fingerprint']:x}"
    return d
