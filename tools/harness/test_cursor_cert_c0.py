"""ADR 0024 C0 -- offline cursor-conformance journal, evaluator, and fixtures.

C0 is complete only when each known-bad trace deterministically fails at the
correct earliest boundary and the matching known-good trace passes, entirely
offline (no acclient, bridge, Unreal, or Windows runner). Every issue #453
behavioral failure has a negative trace fixture here:

  - stale publication            -> fails at BRIDGE
  - a repairing native event      -> fails at INPUT
  - one-frame Windows fallback    -> fails at WIN32
  - hidden-UI hit testing         -> fails at OWNERSHIP
  - failed title-bar movement     -> fails at OWNERSHIP

plus codec/ABI-drift, overflow, ordering, correlation, stability, reload-slot,
freshness, and fail-closed-on-missing-evidence fixtures that reject a bad or
incomplete journal before a live process opens the mapping.
"""

from __future__ import annotations

import json
import re
import unittest
from pathlib import Path

from tools.harness import cursor_cert as cc


ROOT = Path(__file__).resolve().parents[2]

# Header names whose Python twin is spelled differently, header values the
# Python side never needs, and the non-numeric #defines (mirrored separately or
# built from other macros).
_PYTHON_NAMES = {"PROTOCOL_VERSION": "CERT_PROTOCOL_VERSION", "MAGIC": "CERT_MAGIC"}
_HEADER_ONLY = {"OWNERSHIP_NONE"}
_NON_NUMERIC = {"SHMEM_PREFIX", "TOKEN_ENV", "CONTROL_DIR_ENV"}

_COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
_DEFINE = re.compile(r"^\s*#define\s+AC_CURSOR_CERT_([A-Z0-9_]+)\b(.*)$", re.M)
# A line-leading name followed by an optional initializer (which may continue onto
# later lines) and then `,` or `}`: an enumerator. Uses in expressions are
# followed by an operator instead and do not match.
_ENUMERATOR = re.compile(r"^\s*AC_CURSOR_CERT_([A-Z0-9_]+)\s*(=[^,;}]*)?[,}]", re.M)
_NUMBER = re.compile(
    r"\(?\s*(?:1[uUlL]*\s*<<\s*(\d+)|(0x[0-9A-Fa-f]+|\d+)[uUlL]*)\s*\)?")


def _header_constants(header: str) -> dict:
    """Numeric `AC_CURSOR_CERT_<NAME>` values from #defines and enumerators.

    Fails closed: a declaration whose value is not a plain number or `1 << N`
    raises instead of being skipped, so the mirror cannot pass vacuously."""
    header = _COMMENT.sub(" ", header)
    declarations = []
    for match in _DEFINE.finditer(header):
        name, rest = match.groups()
        if name not in _NON_NUMERIC:
            declarations.append((name, rest))
    for match in _ENUMERATOR.finditer(header):
        name, assignment = match.groups()
        if assignment is None:
            raise AssertionError(
                f"AC_CURSOR_CERT_{name} has an implicit value; spell it out for the mirror")
        declarations.append((name, assignment[1:]))
    values = {}
    for name, text in declarations:
        number = _NUMBER.fullmatch(text.strip())
        if number is None:
            raise AssertionError(f"cannot parse AC_CURSOR_CERT_{name} = {text.strip()!r}")
        shift, literal = number.groups()
        value = 1 << int(shift) if shift is not None else int(literal, 0)
        if name in values:
            raise AssertionError(f"AC_CURSOR_CERT_{name} is declared twice")
        values[name] = value
    return values


def _header_string(header: str, name: str) -> str:
    match = re.search(rf'#define\s+AC_CURSOR_CERT_{name}\s+"([^"]*)"', header)
    if match is None:
        raise AssertionError(f"AC_CURSOR_CERT_{name} string define not found")
    return match.group(1)


def _header_sizeof(header: str, struct_name: str) -> int:
    match = re.search(rf"sizeof\({struct_name}\)\s*==\s*(\d+)\s*,", header)
    if match is None:
        raise AssertionError(f"static_assert for sizeof({struct_name}) not found")
    return int(match.group(1))


_COMBAT_REQUIRED = (cc.BOUNDARY_UE, cc.BOUNDARY_WIN32)
# The client applies the combat cursor at this SetCursor application generation;
# the client-authored publication carries the same (no new application), so the
# non-regression relation holds with equality.
_APP_GEN = 7


class Trace:
    """Assembles a journal from an ordered event list, the way a live run would:
    global timestamps follow insertion order, each producer's sequence numbers
    are monotonic within its own ring, and bridge-boundary events carry the live
    bridge epoch unless a fixture overrides it."""

    def __init__(self, scenario_id: int, generation: int = 1, bridge_epoch: int = 1) -> None:
        self.scenario_id = scenario_id
        self.generation = generation
        self.bridge_epoch = bridge_epoch
        self._clock = 0
        self._seq = {p: 0 for p in range(cc.PRODUCER_COUNT)}
        self._events: list = []

    def add(self, boundary: int, producer: int, phase: int, **fields) -> "Trace":
        self._clock += 1
        self._seq[producer] += 1
        fields.setdefault("bridge_epoch", self.bridge_epoch)
        event = cc.Event(
            boundary=boundary,
            producer=producer,
            phase=phase,
            scenario_id=self.scenario_id,
            scenario_generation=self.generation,
            sequence=self._seq[producer],
            timestamp_ns=self._clock,
            **fields,
        )
        self._events.append(event)
        return self

    def journal(self, **control_overrides) -> cc.Journal:
        params = dict(
            scenario_id=self.scenario_id,
            scenario_generation=self.generation,
            active_bridge_epoch=self.bridge_epoch,
        )
        params.update(control_overrides)
        control = cc.Control(**params)
        rings = {p: cc.Ring(producer=p, bridge_epoch=self.bridge_epoch,
                            generation=self.generation)
                 for p in range(cc.PRODUCER_COUNT)}
        for event in self._events:
            rings[event.producer].events.append(event)
        return cc.build_journal(control, rings.values())


def _combat_spec(scenario_id: int, name: str, **kw) -> cc.ScenarioSpec:
    params = dict(expected_mode=cc.MODE_COMBAT, required_boundaries=_COMBAT_REQUIRED,
                  expected_terminal_win32=cc.WIN32_KIND_CUSTOM)
    params.update(kw)
    return cc.ScenarioSpec(scenario_id, name, **params)


def _combat_keypress(trace: Trace, producer: int = cc.PRODUCER_BRIDGE) -> None:
    """A declared keypress entering combat, and the client applying the red combat
    cursor with a stationary pointer (no SetCursor from pointer motion)."""
    trace.add(cc.BOUNDARY_INPUT, cc.PRODUCER_CONTROLLER, cc.PHASE_ACTION,
              event_flags=cc.EVENT_SYNTHETIC, native_message=0x0100)  # WM_KEYDOWN 'C'
    trace.add(cc.BOUNDARY_CLIENT, producer, cc.PHASE_ACTION,
              mode=cc.MODE_COMBAT, role=1, source_did=0x06004D6A,
              application_generation=_APP_GEN)


def _combat_published(trace: Trace, commit_seq: int = 5,
                      producer: int = cc.PRODUCER_BRIDGE) -> None:
    """The bridge publishing the combat transition on its own authority
    (client-authored, input_fence 0), then UE resolving and Win32 installing it."""
    trace.add(cc.BOUNDARY_BRIDGE, producer, cc.PHASE_ACTION,
              mode=cc.MODE_COMBAT, commit_seq=commit_seq, input_fence=0,
              application_generation=_APP_GEN)
    # The resolver carries the v59 commit it read: the same commit the bridge just
    # published. That (bridge_epoch, commit_seq) join is what proves UE resolved
    # AFTER the publication rather than merely agreeing with it.
    trace.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ACTION, mode=cc.MODE_COMBAT,
              commit_seq=commit_seq)
    trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
              cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xC0)


class CursorCertC0Tests(unittest.TestCase):

    # --- Codec / ABI ------------------------------------------------------

    def test_codec_sizes_match_the_c_abi(self) -> None:
        self.assertEqual(cc.EVENT_SIZE, 192)
        self.assertEqual(cc.CONTROL_SIZE, 64)
        self.assertEqual(cc.RING_SIZE, 32 + 512 * 192)
        # protocol v3: the journal is control + rings + a parallel per-producer cost-stats
        # directory (72 bytes each), appended after the rings (C1d-A).
        self.assertEqual(cc.COST_SIZE, 72)
        self.assertEqual(cc.JOURNAL_SIZE, 64 + 4 * (32 + 512 * 192) + 4 * 72)

    def test_event_round_trip_preserves_signed_and_64bit_fields(self) -> None:
        event = cc.Event(
            boundary=cc.BOUNDARY_WIN32, producer=cc.PRODUCER_UE,
            busy_counter=-3, hotspot_x=-1, rect_left=-100,
            handle_id=0x1122334455667788, fingerprint=0xABCDEF0123456789,
        )
        self.assertEqual(cc.Event.unpack(event.pack()), event)

    def test_journal_round_trip(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        restored = cc.Journal.unpack(trace.journal().pack())
        self.assertEqual(restored.control.scenario_id, 1)
        self.assertEqual(len(cc.merge_generation(restored, 1, 1)), 2)

    def test_protocol_header_and_python_mirror_agree(self) -> None:
        # Every numeric AC_CURSOR_CERT_* constant in the header has a Python twin
        # with the same value, so a moved bit or a new enumerator without a mirror
        # fails here instead of silently miscertifying.
        header = (ROOT / "shared/include/ac_bridge_protocol.h").read_text(
            encoding="ascii"
        )
        constants = _header_constants(header)
        self.assertGreater(len(constants), 50)
        for name, value in constants.items():
            if name in _HEADER_ONLY:
                continue
            python_name = _PYTHON_NAMES.get(name, name)
            with self.subTest(constant=name):
                self.assertTrue(hasattr(cc, python_name),
                                f"AC_CURSOR_CERT_{name} has no Python mirror")
                self.assertEqual(getattr(cc, python_name), value)
        self.assertEqual(_header_string(header, "TOKEN_ENV"), cc.CERT_TOKEN_ENV)
        for struct_name, python_size in (
                ("AcCursorCertEvent", cc.EVENT_SIZE),
                ("AcCursorCertControl", cc.CONTROL_SIZE),
                ("AcCursorCertCostStats", cc.COST_SIZE)):
            with self.subTest(struct=struct_name):
                self.assertEqual(_header_sizeof(header, struct_name), python_size)
        ring = re.search(r"sizeof\(AcCursorCertRing\)\s*==\s*(\d+)\s*\+", header)
        self.assertIsNotNone(ring, "AcCursorCertRing size assert not found")
        self.assertEqual(int(ring.group(1)), cc.RING_HEADER_SIZE)

    # --- Journal integrity (fails closed at boundary NONE) ----------------

    def test_ring_overflow_fails_closed(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        journal = trace.journal()
        journal.rings[cc.PRODUCER_BRIDGE].overflow = 1
        result = cc.evaluate_journal(journal, cc.ScenarioSpec(1, "overflow"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("overflow", result.reason)

    def test_bad_control_metadata_fails_closed(self) -> None:
        for override, needle in (
            ({"magic": 0xDEADBEEF}, "magic"),
            ({"version": 99}, "version"),  # any version != the current one fails closed
            ({"event_size": 191}, "event_size"),
            ({"controller_heartbeat": 0}, "heartbeat"),
            ({"seq": 3}, "seqlock"),
            ({"scenario_id": 9}, "scenario"),
            ({"phase": cc.PHASE_ACTION}, "did not complete"),
        ):
            trace = Trace(scenario_id=1)
            _combat_keypress(trace)
            journal = trace.journal(**override)
            result = cc.evaluate_journal(journal, cc.ScenarioSpec(1, "integrity"))
            self.assertFalse(result.passed, override)
            self.assertEqual(result.boundary, cc.BOUNDARY_NONE, override)
            self.assertIn(needle, result.reason, override)

    def test_token_hash_mismatch_fails_closed(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        _combat_published(trace)
        journal = trace.journal(token_hash=0x1A2B3C4D)
        spec = _combat_spec(1, "token")
        # A live runner passing the wrong expected token rejects the mapping.
        bad = cc.evaluate_journal(journal, spec, expected_token_hash=0xDEADBEEF)
        self.assertFalse(bad.passed)
        self.assertEqual(bad.boundary, cc.BOUNDARY_NONE)
        self.assertIn("token", bad.reason)
        # The matching token evaluates normally.
        self.assertTrue(
            cc.evaluate_journal(journal, spec, expected_token_hash=0x1A2B3C4D).passed
        )

    def test_stale_ring_generation_fails_closed(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        journal = trace.journal()
        journal.rings[cc.PRODUCER_BRIDGE].generation = 0  # writer stalled on old gen
        result = cc.evaluate_journal(journal, cc.ScenarioSpec(1, "stale-ring"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("generation", result.reason)

    def test_stale_bridge_epoch_event_fails_closed(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        # A current-generation bridge event stamped with a dead epoch.
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5, bridge_epoch=2)
        result = cc.evaluate_journal(trace.journal(), cc.ScenarioSpec(1, "stale-epoch"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("epoch", result.reason)

    def test_invalid_fence_class_fails_closed(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        # POST_DISPATCH set but no proven fence -- a malformed commit class.
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5,
                  event_flags=cc.EVENT_POST_DISPATCH, input_fence=0)
        result = cc.evaluate_journal(trace.journal(), cc.ScenarioSpec(1, "fence"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("fence", result.reason)

    def test_bad_coalescing_fails_closed(self) -> None:
        for fields, needle in (
            ({"repeat_count": 4}, "EVENT_COALESCED"),
            ({"repeat_count": 4, "event_flags": cc.EVENT_COALESCED,
              "first_ts_ns": 10, "last_ts_ns": 20, "timestamp_ns": 30}, "outside"),
        ):
            trace = Trace(scenario_id=3)
            # timestamp_ns override must not violate ring monotonicity, so this is
            # the only event in the ring.
            ev = fields.pop("timestamp_ns", None)
            trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                      cursor_type=cc.WIN32_KIND_CUSTOM, **fields)
            if ev is not None:
                trace._events[-1].timestamp_ns = ev
            result = cc.evaluate_journal(trace.journal(), cc.ScenarioSpec(3, "coalesce"))
            self.assertFalse(result.passed, fields)
            self.assertEqual(result.boundary, cc.BOUNDARY_NONE, fields)
            self.assertIn(needle, result.reason, fields)

    def test_non_monotonic_producer_sequence_fails_closed(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        journal = trace.journal()
        journal.rings[cc.PRODUCER_BRIDGE].events[0].sequence = 9
        journal.rings[cc.PRODUCER_BRIDGE].events.append(
            cc.Event(boundary=cc.BOUNDARY_BRIDGE, producer=cc.PRODUCER_BRIDGE,
                     scenario_id=1, scenario_generation=1, sequence=1,
                     timestamp_ns=99, bridge_epoch=1)
        )
        result = cc.evaluate_journal(journal, cc.ScenarioSpec(1, "monotonic"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("monotonic", result.reason)

    def test_non_monotonic_producer_timestamp_fails_closed(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        journal = trace.journal()
        # A later-sequence bridge event with an earlier timestamp.
        journal.rings[cc.PRODUCER_BRIDGE].events.append(
            cc.Event(boundary=cc.BOUNDARY_BRIDGE, producer=cc.PRODUCER_BRIDGE,
                     scenario_id=1, scenario_generation=1, sequence=2,
                     timestamp_ns=1, bridge_epoch=1)  # before the client event
        )
        result = cc.evaluate_journal(journal, cc.ScenarioSpec(1, "ts-monotonic"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("timestamp went backwards", result.reason)

    def test_foreign_generation_events_are_ignored_not_reassigned(self) -> None:
        # A publication from a different generation must not satisfy this scenario.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        stale = cc.Event(
            boundary=cc.BOUNDARY_BRIDGE, producer=cc.PRODUCER_BRIDGE,
            scenario_id=1, scenario_generation=99, sequence=2, bridge_epoch=1,
            timestamp_ns=99, mode=cc.MODE_COMBAT, commit_seq=5,
        )
        journal = trace.journal()
        journal.rings[cc.PRODUCER_BRIDGE].events.append(stale)
        result = cc.evaluate_journal(journal, _combat_spec(1, "foreign-gen"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)

    # --- Bridge reload / spare ring selection -----------------------------

    def test_bridge_reload_promotes_the_spare_ring(self) -> None:
        # After the declared reload, spare_active=1 promotes the spare producer at
        # the new epoch; combat published on the spare certifies normally.
        trace = Trace(scenario_id=1, bridge_epoch=2)
        _combat_keypress(trace, producer=cc.PRODUCER_BRIDGE_SPARE)
        _combat_published(trace, producer=cc.PRODUCER_BRIDGE_SPARE)
        journal = trace.journal(spare_active=1)
        self.assertTrue(cc.evaluate_journal(journal, _combat_spec(1, "reload")).passed)

    def test_active_bridge_ring_epoch_must_match(self) -> None:
        # The live bridge ring's epoch must equal the control's active epoch.
        trace = Trace(scenario_id=1, bridge_epoch=2)
        _combat_keypress(trace, producer=cc.PRODUCER_BRIDGE_SPARE)
        _combat_published(trace, producer=cc.PRODUCER_BRIDGE_SPARE)
        journal = trace.journal(spare_active=1, active_bridge_epoch=3)
        result = cc.evaluate_journal(journal, _combat_spec(1, "reload-epoch"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("epoch", result.reason)

    def test_reload_rejects_a_still_joined_retired_primary(self) -> None:
        trace = Trace(scenario_id=1, bridge_epoch=2)
        _combat_keypress(trace, producer=cc.PRODUCER_BRIDGE_SPARE)
        _combat_published(trace, producer=cc.PRODUCER_BRIDGE_SPARE)
        journal = trace.journal(spare_active=1)
        journal.rings[cc.PRODUCER_BRIDGE].status = cc.RING_STATUS_JOINED
        result = cc.evaluate_journal(journal, _combat_spec(1, "dual-bridge"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("retired primary", result.reason)

    def test_retired_bridge_ring_does_not_satisfy_publication(self) -> None:
        # After reload (spare active), a combat publication left on the RETIRED
        # main-bridge ring is not authoritative and must not satisfy the scenario.
        trace = Trace(scenario_id=1, bridge_epoch=2)
        trace.add(cc.BOUNDARY_INPUT, cc.PRODUCER_CONTROLLER, cc.PHASE_ACTION,
                  event_flags=cc.EVENT_SYNTHETIC, native_message=0x0100)
        trace.add(cc.BOUNDARY_CLIENT, cc.PRODUCER_BRIDGE_SPARE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, role=1)
        # The only combat publication is on the retired producer (old epoch).
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5, input_fence=0, bridge_epoch=1)
        trace.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ACTION, mode=cc.MODE_COMBAT)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)
        result = cc.evaluate_journal(trace.journal(spare_active=1),
                                     _combat_spec(1, "retired-bridge"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("stale", result.reason)

    def test_ring_slot_identity_is_enforced(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        journal = trace.journal()
        journal.rings[cc.PRODUCER_UE].producer = cc.PRODUCER_BRIDGE  # wrong slot
        result = cc.evaluate_journal(journal, cc.ScenarioSpec(1, "slot"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("slot", result.reason)

    # --- Fail closed on missing / incomplete evidence ---------------------

    def test_empty_trace_never_passes(self) -> None:
        journal = Trace(scenario_id=1).journal()
        result = cc.evaluate_journal(journal, _combat_spec(1, "empty"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_CLIENT)  # earliest required
        self.assertIn("no boundary evidence", result.reason)

    def test_missing_required_boundary_fails_closed(self) -> None:
        # A full client -> bridge -> win32 chain but the resolver never ran.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5, input_fence=0,
                  application_generation=_APP_GEN)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "missing-ue"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_UE)
        self.assertIn("absent", result.reason)

    def test_resolver_must_reresolve_after_publication(self) -> None:
        # A default-mode resolver baseline during ARM does not satisfy the required
        # UE boundary; the resolver must re-resolve AFTER the publication.
        trace = Trace(scenario_id=1)
        trace.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ARM, mode=cc.MODE_DEFAULT)
        _combat_keypress(trace)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5, input_fence=0,
                  application_generation=_APP_GEN)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "no-reresolve"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_UE)
        self.assertIn("re-resolved", result.reason)

    def test_equal_timestamps_are_ordered_by_sequence(self) -> None:
        # Two events in one ring sharing a timestamp are legal (tie-broken by
        # sequence), not a monotonicity violation.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        _combat_published(trace)
        journal = trace.journal()
        ue_ring = journal.rings[cc.PRODUCER_UE]
        ue_ring.events[-1].timestamp_ns = ue_ring.events[0].timestamp_ns  # tie
        self.assertTrue(cc.evaluate_journal(journal, _combat_spec(1, "tie")).passed)

    def test_preexisting_arm_state_is_not_the_transition(self) -> None:
        # A scenario that is already in combat (recorded only in ARM) and never
        # performs the ACTION transition must not pass on later evidence alone.
        trace = Trace(scenario_id=1)
        trace.add(cc.BOUNDARY_CLIENT, cc.PRODUCER_BRIDGE, cc.PHASE_ARM,
                  mode=cc.MODE_COMBAT, role=1)  # pre-existing, before any action
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5, input_fence=0)
        trace.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ACTION, mode=cc.MODE_COMBAT)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "arm-only"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_CLIENT)
        self.assertIn("after the declared action", result.reason)

    # --- Issue #453 failures: known-bad fails, known-good passes ----------

    def test_stale_publication_bridge_boundary(self) -> None:
        spec = _combat_spec(1, "combat-stale")

        # Known-bad: the client applied combat but the bridge's last commit is
        # still the stale yellow default -- the transition was never published.
        bad = Trace(scenario_id=1)
        _combat_keypress(bad)
        bad.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                mode=cc.MODE_DEFAULT, commit_seq=4)
        bad_result = cc.evaluate_journal(bad.journal(), spec)
        self.assertFalse(bad_result.passed)
        self.assertEqual(bad_result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("stale", bad_result.reason)

        # Known-good: the bridge publishes the combat transition on its own
        # authority, stationary pointer, resolver + Win32 follow.
        good = Trace(scenario_id=1)
        _combat_keypress(good)
        _combat_published(good)
        good_result = cc.evaluate_journal(good.journal(), spec)
        self.assertTrue(good_result.passed, good_result.reason)

    def test_publication_must_advance_commit_sequence(self) -> None:
        # A "publication" with the same commit sequence as the prior state has not
        # actually committed a new semantic subset.
        trace = Trace(scenario_id=1)
        trace.add(cc.BOUNDARY_INPUT, cc.PRODUCER_CONTROLLER, cc.PHASE_ACTION,
                  event_flags=cc.EVENT_SYNTHETIC, native_message=0x0100)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ARM,
                  mode=cc.MODE_DEFAULT, commit_seq=5)  # baseline before the action
        trace.add(cc.BOUNDARY_CLIENT, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, role=1)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5, input_fence=0)  # not advanced
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "no-advance"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("commit sequence", result.reason)

    def test_state_must_stay_stable_through_the_dwell(self) -> None:
        # Reaching combat then reverting to default during the dwell must fail.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        _combat_published(trace)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_DWELL,
                  mode=cc.MODE_DEFAULT, commit_seq=6)  # regressed while stationary
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "combat-revert"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("did not hold", result.reason)

    def test_revert_then_return_during_dwell_is_not_stable(self) -> None:
        # Combat -> default -> combat within the dwell terminates on combat but is
        # not stable; checking only the final event would miss it.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        _combat_published(trace)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_DWELL,
                  mode=cc.MODE_DEFAULT, commit_seq=6)   # glitched to default
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_DWELL,
                  mode=cc.MODE_COMBAT, commit_seq=7)    # and back to combat
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "revert-return"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("did not hold", result.reason)

    def test_publication_generation_must_not_predate_the_client(self) -> None:
        # The client applied combat at application generation 7; a bridge record
        # carrying an OLDER generation predates that observation and must fail,
        # even though it is not required to advance (equality is fine).
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)  # client application_generation = 7
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5, input_fence=0,
                  application_generation=6)  # older than the client observation
        trace.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ACTION, mode=cc.MODE_COMBAT)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "gen-regress"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("application generation", result.reason)

    def test_application_generation_must_not_regress_after_publication(self) -> None:
        # A later dwell observation with the expected mode and a higher commit, but
        # an OLDER application generation, is still a regression.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        _combat_published(trace)  # publication generation = _APP_GEN (7)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_DWELL,
                  mode=cc.MODE_COMBAT, commit_seq=6, application_generation=6)
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "gen-regress-dwell"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("application generation regressed", result.reason)

    def test_commit_sequence_must_not_regress_after_publication(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        _combat_published(trace, commit_seq=5)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_DWELL,
                  mode=cc.MODE_COMBAT, commit_seq=4)  # same mode, older commit
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "commit-regress"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("regress", result.reason)

    def test_unknown_mode_ue_does_not_satisfy_required_resolution(self) -> None:
        # A resolver that only ever reports MODE_UNKNOWN after publication has not
        # actually resolved the expected mode.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5, input_fence=0,
                  application_generation=_APP_GEN)
        # Carries the published commit, so it genuinely enters the answered set and
        # exercises the MODE_UNKNOWN exemption -- not the provenance filter. Without
        # a commit it would be rejected as pre-publication and this would silently
        # become a duplicate of the stale-commit test.
        trace.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  mode=cc.MODE_UNKNOWN, commit_seq=5)  # never resolves to combat
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "unknown-ue"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_UE)
        self.assertIn("expected mode", result.reason)

    def test_invalid_spare_active_fails_closed(self) -> None:
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        journal = trace.journal(spare_active=2)  # neither 0 nor 1
        result = cc.evaluate_journal(journal, cc.ScenarioSpec(1, "spare"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_NONE)
        self.assertIn("spare_active", result.reason)

    def test_client_authored_transition_must_not_be_post_dispatch(self) -> None:
        # A stationary combat entry published as post-dispatch (claiming a proven
        # input fence) is mislabeled: nothing was dispatched.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        trace.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                  mode=cc.MODE_COMBAT, commit_seq=5,
                  event_flags=cc.EVENT_POST_DISPATCH, input_fence=42)
        trace.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ACTION, mode=cc.MODE_COMBAT)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "postdispatch"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("post-dispatch", result.reason)

    def test_post_dispatch_scenario_must_carry_a_proven_fence(self) -> None:
        # When a scenario expects a post-dispatch commit, a zero-fence publication
        # is a mislabeled client-authored commit and must fail; the correctly
        # fenced publication passes.
        spec = _combat_spec(1, "expect-postdispatch", client_authored=False)

        bad = Trace(scenario_id=1)
        _combat_keypress(bad)
        _combat_published(bad)  # client-authored: fence 0, no POST_DISPATCH
        bad_result = cc.evaluate_journal(bad.journal(), spec)
        self.assertFalse(bad_result.passed)
        self.assertEqual(bad_result.boundary, cc.BOUNDARY_BRIDGE)
        self.assertIn("proven fence", bad_result.reason)

        good = Trace(scenario_id=1)
        _combat_keypress(good)
        good.add(cc.BOUNDARY_BRIDGE, cc.PRODUCER_BRIDGE, cc.PHASE_ACTION,
                 mode=cc.MODE_COMBAT, commit_seq=5,
                 event_flags=cc.EVENT_POST_DISPATCH, input_fence=11,
                 application_generation=_APP_GEN)
        good.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ACTION, mode=cc.MODE_COMBAT,
                 commit_seq=5)
        good.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                 cursor_type=cc.WIN32_KIND_CUSTOM)
        self.assertTrue(cc.evaluate_journal(good.journal(), spec).passed)

    def test_repairing_native_event_input_boundary(self) -> None:
        spec = _combat_spec(2, "combat-native")

        # Known-bad: the full chain resolves correctly, but ONLY because an
        # undeclared native mouse move entered the interval and re-ran the client
        # selection -- the exact masking the ADR forbids.
        bad = Trace(scenario_id=2)
        _combat_keypress(bad)
        bad.add(cc.BOUNDARY_INPUT, cc.PRODUCER_CONTROLLER, cc.PHASE_ACTION,
                event_flags=cc.EVENT_NATIVE, native_message=0x0200)  # WM_MOUSEMOVE
        _combat_published(bad)
        bad_result = cc.evaluate_journal(bad.journal(), spec)
        self.assertFalse(bad_result.passed)
        self.assertEqual(bad_result.boundary, cc.BOUNDARY_INPUT)
        self.assertIn("native", bad_result.reason)

        # Known-good: only the declared keypress; the bridge publishes without any
        # native input.
        good = Trace(scenario_id=2)
        _combat_keypress(good)
        _combat_published(good)
        good_result = cc.evaluate_journal(good.journal(), spec)
        self.assertTrue(good_result.passed, good_result.reason)

    def test_native_flag_is_not_masked_by_a_synthetic_flag(self) -> None:
        # An EVENT_NATIVE flag is undeclared by definition; combining it with a
        # SYNTHETIC marker must not launder it into an accepted event.
        trace = Trace(scenario_id=2)
        _combat_keypress(trace)
        trace.add(cc.BOUNDARY_INPUT, cc.PRODUCER_CONTROLLER, cc.PHASE_ACTION,
                  event_flags=cc.EVENT_NATIVE | cc.EVENT_SYNTHETIC,
                  native_message=0x0200)
        _combat_published(trace)
        result = cc.evaluate_journal(trace.journal(), _combat_spec(2, "native-masked"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_INPUT)

    def test_one_frame_windows_fallback_win32_boundary(self) -> None:
        spec = cc.ScenarioSpec(3, "drag-fallback",
                               required_boundaries=(cc.BOUNDARY_WIN32,),
                               expected_terminal_win32=cc.WIN32_KIND_CUSTOM)

        # Known-bad: a transient Windows cursor between two custom installs.
        bad = Trace(scenario_id=3)
        bad.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        bad.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                cursor_type=cc.WIN32_KIND_WINDOWS)
        bad.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        bad_result = cc.evaluate_journal(bad.journal(), spec)
        self.assertFalse(bad_result.passed)
        self.assertEqual(bad_result.boundary, cc.BOUNDARY_WIN32)

        # Known-good: every install is the custom drag cursor.
        good = Trace(scenario_id=3)
        for _ in range(3):
            good.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                     cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        self.assertTrue(cc.evaluate_journal(good.journal(), spec).passed)

        # ARM is fixture preparation. A transient there is not attributable to the
        # declared action; the same Windows frame in ACTION above remains status 1.
        preparing = Trace(scenario_id=3)
        preparing.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ARM,
                      cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        preparing.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ARM,
                      cursor_type=cc.WIN32_KIND_WINDOWS, handle_id=0xA2)
        preparing.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                      cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        self.assertTrue(cc.evaluate_journal(preparing.journal(), spec).passed)

        relabeled = Trace(scenario_id=3)
        relabeled.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                      cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        relabeled.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ARM,
                      cursor_type=cc.WIN32_KIND_WINDOWS, handle_id=0xA2)
        relabeled.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                      cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        result = cc.evaluate_journal(relabeled.journal(), spec)
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_WIN32)

    def test_terminal_cursor_must_be_the_resolved_state(self) -> None:
        # A Win32-only scenario that ends on a Windows cursor must fail even with
        # no mid-interval fallback frame.
        spec = cc.ScenarioSpec(3, "terminal-windows",
                               required_boundaries=(cc.BOUNDARY_WIN32,),
                               expected_terminal_win32=cc.WIN32_KIND_CUSTOM)
        trace = Trace(scenario_id=3)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_DWELL,
                  cursor_type=cc.WIN32_KIND_WINDOWS)  # ended on the Windows cursor
        result = cc.evaluate_journal(trace.journal(), spec)
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_WIN32)
        self.assertIn("terminal", result.reason)

    def test_terminal_none_is_actually_asserted(self) -> None:
        # WIN32_KIND_NONE is 0, so it must be asserted via an explicit sentinel:
        # a hide scenario that ends on a CUSTOM cursor must fail the terminal check.
        spec = cc.ScenarioSpec(3, "terminal-none-mismatch", dwell="active_capture",
                               expected_terminal_win32=cc.WIN32_KIND_NONE)
        trace = Trace(scenario_id=3)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)  # expected NONE
        result = cc.evaluate_journal(trace.journal(), spec)
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_WIN32)
        self.assertIn("terminal", result.reason)

    def test_declared_mouselook_hide_is_not_a_fallback(self) -> None:
        # A hidden (NONE) frame during a mouse-look active-capture dwell is the
        # declared hide, tagged a causal descendant -- not a stray fallback.
        spec = cc.ScenarioSpec(3, "mouselook-hide", dwell="active_capture",
                               required_boundaries=(cc.BOUNDARY_WIN32,),
                               expected_terminal_win32=cc.WIN32_KIND_NONE)
        trace = Trace(scenario_id=3)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_NONE,
                  event_flags=cc.EVENT_CAUSAL_DESCENDANT)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_DWELL,
                  cursor_type=cc.WIN32_KIND_NONE,
                  event_flags=cc.EVENT_CAUSAL_DESCENDANT)
        self.assertTrue(cc.evaluate_journal(trace.journal(), spec).passed)

    def test_quiescent_dwell_hidden_frame_is_still_a_fallback(self) -> None:
        # The same hidden frame in a QUIESCENT dwell has no legitimate cause and
        # must still fail -- the causal exemption is active-capture only.
        spec = cc.ScenarioSpec(3, "quiescent-hide",
                               required_boundaries=(cc.BOUNDARY_WIN32,))
        trace = Trace(scenario_id=3)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_NONE,
                  event_flags=cc.EVENT_CAUSAL_DESCENDANT)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM, handle_id=0xA1)
        result = cc.evaluate_journal(trace.journal(), spec)
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_WIN32)

    def test_hidden_ui_hit_testing_ownership_boundary(self) -> None:
        spec = cc.ScenarioSpec(4, "original-view-hittest",
                               original_view_exclusive=True)

        # Known-bad: a hidden Remastered widget still participates in hit testing
        # beneath the exclusive Original View.
        bad = Trace(scenario_id=4)
        bad.add(cc.BOUNDARY_OWNERSHIP, cc.PRODUCER_UE, cc.PHASE_ACTION,
                event_flags=cc.EVENT_HIDDEN_HIT, slate_hit_path=0xBEEF)
        bad_result = cc.evaluate_journal(bad.journal(), spec)
        self.assertFalse(bad_result.passed)
        self.assertEqual(bad_result.boundary, cc.BOUNDARY_OWNERSHIP)
        self.assertIn("hit testing", bad_result.reason)

        # Known-good: the hit path resolves only to Original View.
        good = Trace(scenario_id=4)
        good.add(cc.BOUNDARY_OWNERSHIP, cc.PRODUCER_UE, cc.PHASE_ACTION,
                 slate_hit_path=0x1234)
        self.assertTrue(cc.evaluate_journal(good.journal(), spec).passed)

    def test_original_view_exclusive_requires_ownership_evidence(self) -> None:
        # Declaring exclusivity with no ownership evidence at all fails closed.
        spec = cc.ScenarioSpec(4, "ov-no-evidence", original_view_exclusive=True)
        trace = Trace(scenario_id=4)
        trace.add(cc.BOUNDARY_WIN32, cc.PRODUCER_UE, cc.PHASE_ACTION,
                  cursor_type=cc.WIN32_KIND_CUSTOM)
        result = cc.evaluate_journal(trace.journal(), spec)
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_OWNERSHIP)

    def test_failed_title_bar_move_ownership_boundary(self) -> None:
        spec = cc.ScenarioSpec(5, "title-bar-drag", title_bar_move=True,
                               required_boundaries=(cc.BOUNDARY_OWNERSHIP,))

        # Known-bad: the viewport captured the non-client area, so the window cannot be dragged
        # by its title bar. (OV active + nonzero viewport_generation so the C1c-4a integrity/
        # OV-active gates pass and the behavioural capture defect is what fails.)
        bad = Trace(scenario_id=5)
        bad.add(cc.BOUNDARY_OWNERSHIP, cc.PRODUCER_UE, cc.PHASE_ACTION,
                event_flags=cc.EVENT_NONCLIENT | cc.EVENT_CAPTURED, viewport_generation=9,
                ownership_flags=cc.OWNERSHIP_ORIGINAL_VIEW,
                rect_left=100, rect_top=100, rect_right=900, rect_bottom=700)
        bad_result = cc.evaluate_journal(bad.journal(), spec)
        self.assertFalse(bad_result.passed)
        self.assertEqual(bad_result.boundary, cc.BOUNDARY_OWNERSHIP)
        self.assertIn("title bar", bad_result.reason)

        # Known-good: OV active, the pointer is in the non-client area, the viewport has released
        # capture, and the drag MOVED the window position, so it stays draggable (C1c-4a).
        good = Trace(scenario_id=5)
        good.add(cc.BOUNDARY_OWNERSHIP, cc.PRODUCER_UE, cc.PHASE_ACTION,
                 event_flags=cc.EVENT_NONCLIENT, viewport_generation=9,
                 ownership_flags=cc.OWNERSHIP_ORIGINAL_VIEW,
                 rect_left=100, rect_top=100, rect_right=900, rect_bottom=700)
        good.add(cc.BOUNDARY_OWNERSHIP, cc.PRODUCER_UE, cc.PHASE_DWELL,
                 event_flags=cc.EVENT_NONCLIENT, viewport_generation=9,
                 ownership_flags=cc.OWNERSHIP_ORIGINAL_VIEW,
                 rect_left=150, rect_top=130, rect_right=950, rect_bottom=730)
        self.assertTrue(cc.evaluate_journal(good.journal(), spec).passed)

    def test_quiescent_dwell_must_stay_quiet(self) -> None:
        # A causal descendant firing during a quiescent dwell is an instability.
        trace = Trace(scenario_id=1)
        _combat_keypress(trace)
        _combat_published(trace)
        trace.add(cc.BOUNDARY_INPUT, cc.PRODUCER_UE, cc.PHASE_DWELL,
                  event_flags=cc.EVENT_CAUSAL_DESCENDANT)  # recenter after settle
        result = cc.evaluate_journal(trace.journal(), _combat_spec(1, "quiet-dwell"))
        self.assertFalse(result.passed)
        self.assertEqual(result.boundary, cc.BOUNDARY_INPUT)

    def test_arm_baseline_ue_observation_does_not_false_fail(self) -> None:
        # A default-mode resolver observation during ARM (before publication) is a
        # legitimate baseline and must not be judged against the terminal mode, as
        # long as a post-publication resolution also exists.
        trace = Trace(scenario_id=1)
        trace.add(cc.BOUNDARY_UE, cc.PRODUCER_UE, cc.PHASE_ARM, mode=cc.MODE_DEFAULT)
        _combat_keypress(trace)
        _combat_published(trace)
        self.assertTrue(
            cc.evaluate_journal(trace.journal(), _combat_spec(1, "arm-baseline")).passed
        )

    # --- Result serialization --------------------------------------------

    def test_results_serialize_to_json_and_junit(self) -> None:
        good = Trace(scenario_id=1)
        _combat_keypress(good)
        _combat_published(good)
        good_result = cc.evaluate_journal(good.journal(), _combat_spec(1, "good"))
        bad = Trace(scenario_id=4)
        bad.add(cc.BOUNDARY_OWNERSHIP, cc.PRODUCER_UE, cc.PHASE_ACTION,
                event_flags=cc.EVENT_HIDDEN_HIT)
        bad_result = cc.evaluate_journal(
            bad.journal(),
            cc.ScenarioSpec(4, "bad", original_view_exclusive=True))

        payload = json.loads(cc.results_to_json([good_result, bad_result]))
        self.assertEqual(payload["schema"], "mattekar.cursor-cert.result.v1")
        self.assertFalse(payload["passed"])
        self.assertEqual(len(payload["scenarios"]), 2)

        junit = cc.results_to_junit([good_result, bad_result])
        self.assertIn("<testsuite", junit)
        self.assertIn('failures="1"', junit)
        self.assertIn("<failure", junit)
        self.assertIn("[ownership]", junit)


if __name__ == "__main__":
    unittest.main()
