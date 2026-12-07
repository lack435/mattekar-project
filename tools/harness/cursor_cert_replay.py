#!/usr/bin/env python3
"""ADR 0024 C1c-2: offline replay of recorded/synthetic cursor-cert journals.

A faithful, checked-in fixture format (`mattekar.cursor-cert.journal.v1`) that stores a whole
journal as base64 of `cc.Journal.pack()` plus the grading spec and its registry identity, and a
`grade_replay()` grader that validates the fixture against the registry and runs the SAME offline
evaluator the live path uses. This makes the harness CI-wireable with NO client/bridge/UE.

Grading here is TRACE-SHAPE ONLY (`evidence["tier"] == "replay-trace-only"`): it reproduces the
evaluator verdict but NOT the live corroboration (declared-action fence, independent v59 channel)
or the deadline. A replay PASS is therefore deliberately WEAKER than a live PASS.

Platform-neutral: imports only `cursor_cert` + `cursor_cert_scenarios`, never the live runner.
"""
from __future__ import annotations

import base64
import binascii
import json
from pathlib import Path

try:
    from . import cursor_cert as cc
    from . import cursor_cert_scenarios as scenarios
except ImportError:  # direct script execution
    import cursor_cert as cc  # type: ignore[no-redef]
    import cursor_cert_scenarios as scenarios  # type: ignore[no-redef]


# Stable fixture-family identifier. The integer schema_version below owns additive
# record revisions so existing v1 fixtures remain readable without an identifier fork.
SCHEMA = "mattekar.cursor-cert.journal.v1"
SCHEMA_VERSION = 9
REPLAY_TIER = "replay-trace-only"

# Every replay-supported ScenarioSpec field, in a fixed order. Version 2 adds the
# busy-family grading fields. Version 3 adds the fixture-observation constraints.
# Version 4 pins lifecycle pre/terminal state, latency, and intentional UE detach.
# Version 5 pins the ADR 0021 system-menu override/restoration lifecycle.
_SPEC_FIELDS_V1 = (
    "scenario_id", "name", "expected_mode", "expected_role", "dwell",
    "original_view_exclusive", "title_bar_move", "required_boundaries",
    "client_authored", "expected_terminal_win32", "require_win32_provenance",
    "require_ownership_provenance",
)
_SPEC_FIELDS_V2 = _SPEC_FIELDS_V1 + (
    "required_busy_lifecycle", "expected_busy_source_dids",
)
_SPEC_FIELDS_V3 = _SPEC_FIELDS_V2 + (
    "required_fixture_boundary", "required_fixture_flags",
    "required_fixture_event_flags", "fixture_flags_must_be_absent_in_arm",
)
_SPEC_FIELDS_V4 = _SPEC_FIELDS_V3 + (
    "lifecycle_transition", "lifecycle_arm_required_flags",
    "lifecycle_arm_forbidden_flags", "lifecycle_terminal_required_flags",
    "lifecycle_terminal_forbidden_flags", "lifecycle_terminal_phase",
    "max_lifecycle_transition_ms", "require_ue_detached",
)
_SPEC_FIELDS_V5 = _SPEC_FIELDS_V4 + (
    "required_shell_lifecycle", "shell_override_mode", "shell_override_role",
    "max_shell_restore_ms",
)
_SPEC_FIELDS_V6 = _SPEC_FIELDS_V5 + (
    "required_cursor_size_buckets", "cursor_size_preview_tours",
    "required_original_view_scale_cycle",
)
_SPEC_FIELDS_V7 = _SPEC_FIELDS_V6 + (
    "required_stationary_semantic_transition", "max_semantic_transition_ms",
)
_SPEC_FIELDS_V8 = _SPEC_FIELDS_V7 + (
    "required_monitor_dpi_transition", "monitor_dpi_buckets",
    "monitor_dpi_scale_percent", "monitor_dpi_transition_tours",
)
_SPEC_FIELDS = _SPEC_FIELDS_V8 + (
    "expected_catalog_mapping", "required_hotspot_clickpoint", "hotspot_click_point",
)


class ReplayError(ValueError):
    """A fixture is malformed or disagrees with the registry (an INVALID run, status 2)."""


# --- spec codec -----------------------------------------------------------------------

def spec_to_record(spec) -> dict:
    """Serialize a ScenarioSpec to a JSON-safe dict (tuple -> list; None preserved)."""
    record = {}
    for name in _SPEC_FIELDS:
        value = getattr(spec, name)
        if name in ("required_boundaries", "expected_busy_source_dids",
                    "required_cursor_size_buckets", "hotspot_click_point"):
            value = list(value)
        record[name] = value
    return record


def _is_int(value) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def spec_from_record(record: dict, schema_version: int = SCHEMA_VERSION):
    """Rebuild a ScenarioSpec from a record. FAIL-CLOSED: a fixture must carry EVERY
    field in its schema version (a missing field could silently weaken the spec via a
    permissive default), no extras, and each field must be STRICTLY typed -- a float
    3.0 for expected_mode would otherwise pass `== 3` equality and sneak a weakened
    spec through. Raises ReplayError otherwise."""
    if not isinstance(record, dict):
        raise ReplayError(f"spec record must be an object, got {type(record).__name__}")
    fields_by_version = {
        1: _SPEC_FIELDS_V1, 2: _SPEC_FIELDS_V2, 3: _SPEC_FIELDS_V3,
          4: _SPEC_FIELDS_V4, 5: _SPEC_FIELDS_V5, 6: _SPEC_FIELDS_V6,
          7: _SPEC_FIELDS_V7, 8: _SPEC_FIELDS_V8, 9: _SPEC_FIELDS,
    }
    fields = fields_by_version.get(schema_version)
    if fields is None:
        raise ReplayError(f"unsupported spec schema_version {schema_version}")
    missing = [name for name in fields if name not in record]
    if missing:
        raise ReplayError(f"spec record is missing required fields: {missing}")
    unexpected = [key for key in record if key not in fields]
    if unexpected:
        raise ReplayError(f"spec record has unexpected fields: {unexpected}")

    def _need(name, ok, what):
        if not ok:
            raise ReplayError(f"spec {name} must be {what}, got {record[name]!r}")
    for name in ("scenario_id", "expected_mode", "expected_role"):
        _need(name, _is_int(record[name]), "an integer")
    _need("name", isinstance(record["name"], str), "a string")
    _need("dwell", isinstance(record["dwell"], str), "a string")
    for name in ("original_view_exclusive", "title_bar_move", "client_authored",
                 "require_win32_provenance", "require_ownership_provenance"):
        _need(name, isinstance(record[name], bool), "a boolean")
    if schema_version >= 2:
        _need("required_busy_lifecycle",
              isinstance(record["required_busy_lifecycle"], bool), "a boolean")
    if schema_version >= 3:
        for name in ("required_fixture_boundary", "required_fixture_flags",
                     "required_fixture_event_flags"):
            _need(name, _is_int(record[name]), "an integer")
        _need("fixture_flags_must_be_absent_in_arm",
              isinstance(record["fixture_flags_must_be_absent_in_arm"], bool), "a boolean")
    if schema_version >= 4:
        for name in (
                "lifecycle_transition", "lifecycle_arm_required_flags",
                "lifecycle_arm_forbidden_flags", "lifecycle_terminal_required_flags",
                "lifecycle_terminal_forbidden_flags", "lifecycle_terminal_phase",
                "max_lifecycle_transition_ms"):
            _need(name, _is_int(record[name]), "an integer")
        _need("require_ue_detached",
              isinstance(record["require_ue_detached"], bool), "a boolean")
    if schema_version >= 5:
        _need("required_shell_lifecycle",
              isinstance(record["required_shell_lifecycle"], bool), "a boolean")
        for name in ("shell_override_mode", "shell_override_role",
                     "max_shell_restore_ms"):
            _need(name, _is_int(record[name]), "an integer")
    if schema_version >= 6:
        _need("cursor_size_preview_tours",
              _is_int(record["cursor_size_preview_tours"]), "an integer")
        _need("required_original_view_scale_cycle",
              isinstance(record["required_original_view_scale_cycle"], bool), "a boolean")
    if schema_version >= 7:
        _need("required_stationary_semantic_transition",
              isinstance(record["required_stationary_semantic_transition"], bool),
              "a boolean")
        _need("max_semantic_transition_ms",
              _is_int(record["max_semantic_transition_ms"]), "an integer")
    if schema_version >= 8:
        _need("required_monitor_dpi_transition",
              isinstance(record["required_monitor_dpi_transition"], bool),
              "a boolean")
        for name in ("monitor_dpi_scale_percent", "monitor_dpi_transition_tours"):
            _need(name, _is_int(record[name]), "an integer")
    if schema_version >= 9:
        _need("expected_catalog_mapping",
              isinstance(record["expected_catalog_mapping"], str), "a string")
        _need("required_hotspot_clickpoint",
              isinstance(record["required_hotspot_clickpoint"], bool), "a boolean")
    _need("expected_terminal_win32",
          record["expected_terminal_win32"] is None or _is_int(record["expected_terminal_win32"]),
          "null or an integer")
    boundaries = record["required_boundaries"]
    _need("required_boundaries",
          isinstance(boundaries, (list, tuple)) and all(_is_int(b) for b in boundaries),
          "a list of integers")
    kwargs = dict(record)
    kwargs["required_boundaries"] = tuple(boundaries)
    if schema_version >= 2:
        busy_dids = record["expected_busy_source_dids"]
        _need("expected_busy_source_dids",
              isinstance(busy_dids, (list, tuple)) and all(_is_int(v) for v in busy_dids),
              "a list of integers")
        kwargs["expected_busy_source_dids"] = tuple(busy_dids)
    if schema_version >= 6:
        size_buckets = record["required_cursor_size_buckets"]
        _need("required_cursor_size_buckets",
              isinstance(size_buckets, (list, tuple))
              and all(_is_int(v) for v in size_buckets),
              "a list of integers")
        kwargs["required_cursor_size_buckets"] = tuple(size_buckets)
    if schema_version >= 8:
        dpi_buckets = record["monitor_dpi_buckets"]
        _need("monitor_dpi_buckets",
              isinstance(dpi_buckets, (list, tuple))
              and all(_is_int(v) for v in dpi_buckets),
              "a list of integers")
        kwargs["monitor_dpi_buckets"] = tuple(dpi_buckets)
    if schema_version >= 9:
        click_point = record["hotspot_click_point"]
        _need("hotspot_click_point",
              isinstance(click_point, (list, tuple))
              and all(_is_int(value) for value in click_point),
              "a list of integers")
        kwargs["hotspot_click_point"] = tuple(click_point)
    try:
        return cc.ScenarioSpec(**kwargs)
    except TypeError as exc:
        raise ReplayError(f"spec record has an unexpected field: {exc}")


# --- journal-fixture codec ------------------------------------------------------------

def _norm_token(value) -> int:
    """Normalize a token hash: JSON null and 0 are EQUIVALENT (both mean 'no token')."""
    return int(value or 0)


def journal_fixture_to_json(journal, spec, registry_name: str, generation: int,
                            token_hash=None) -> str:
    """Serialize a journal + its grading spec + registry identity to the fixture JSON string
    (ascii, sort_keys). `journal_b64` is base64 of the exact `JOURNAL_SIZE`-byte packing."""
    payload = {
        "schema": SCHEMA,
        "schema_version": SCHEMA_VERSION,
        "protocol_version": cc.CERT_PROTOCOL_VERSION,
        "scenario": {
            "name": registry_name,
            "scenario_id": int(spec.scenario_id),
            "generation": int(generation),
        },
        "token_hash": (None if token_hash in (None, 0) else int(token_hash)),
        "spec": spec_to_record(spec),
        "journal_b64": base64.b64encode(journal.pack()).decode("ascii"),
    }
    return json.dumps(payload, indent=2, sort_keys=True)


def load_journal_fixture(path):
    """Load and FULLY validate a fixture. Returns (journal, spec, registry_name, generation,
    top_level_token_hash). Raises ReplayError on any malformed/inconsistent shape (never an
    unhandled OSError/JSON/base64 error -- all are wrapped)."""
    path = Path(path)
    try:
        raw = path.read_text(encoding="ascii")
    except OSError as exc:
        raise ReplayError(f"cannot read fixture: {exc}")
    except UnicodeDecodeError as exc:
        raise ReplayError(f"fixture is not ASCII: {exc}")
    try:
        payload = json.loads(raw)
    except (json.JSONDecodeError, ValueError) as exc:
        raise ReplayError(f"fixture is not valid JSON: {exc}")
    if not isinstance(payload, dict):
        raise ReplayError("fixture root must be an object")
    if payload.get("schema") != SCHEMA:
        raise ReplayError(f"schema {payload.get('schema')!r} != {SCHEMA!r}")
    # Strict int (reject bool: True == 1 would otherwise pass). Version 1 remains
    # readable so checked-in fixtures keep their original fail-closed field sets;
    # version 2 adds busy lifecycle and version 3 adds fixture-observation semantics.
    if (not _is_int(payload.get("schema_version"))
            or payload["schema_version"] not in range(1, SCHEMA_VERSION + 1)):
        raise ReplayError(
            f"schema_version {payload.get('schema_version')!r} is not supported")
    if (not _is_int(payload.get("protocol_version"))
            or payload["protocol_version"] != cc.CERT_PROTOCOL_VERSION):
        raise ReplayError(
            f"protocol_version {payload.get('protocol_version')!r} != "
            f"{cc.CERT_PROTOCOL_VERSION}")
    scenario = payload.get("scenario")
    if not isinstance(scenario, dict):
        raise ReplayError("fixture 'scenario' must be an object")
    name = scenario.get("name")
    if not isinstance(name, str):
        raise ReplayError("fixture scenario.name must be a string")
    # The scenario block MUST carry its own scenario_id (a mandatory identity field, not
    # optional): a missing/mismatched id is a tampered fixture.
    if not isinstance(scenario.get("scenario_id"), int) or isinstance(
            scenario.get("scenario_id"), bool):
        raise ReplayError("fixture scenario.scenario_id must be an integer")
    generation = scenario.get("generation")
    if not isinstance(generation, int) or isinstance(generation, bool):
        raise ReplayError("fixture scenario.generation must be an integer")
    # Generations STRICTLY increase from 1; the live controller never arms generation 0 (that
    # is the IDLE baseline). A generation-0 journal must not grade.
    if generation <= 0:
        raise ReplayError(f"fixture generation {generation} must be positive")
    token_hash = payload.get("token_hash")
    if token_hash is not None and (not isinstance(token_hash, int)
                                   or isinstance(token_hash, bool)):
        raise ReplayError("fixture token_hash must be null or an integer")
    b64 = payload.get("journal_b64")
    if not isinstance(b64, str):
        raise ReplayError("journal_b64 must be a string")
    try:
        buf = base64.b64decode(b64, validate=True)
    except (binascii.Error, ValueError) as exc:
        raise ReplayError(f"journal_b64 is not valid base64: {exc}")
    if len(buf) != cc.JOURNAL_SIZE:
        raise ReplayError(
            f"decoded journal is {len(buf)} bytes, expected {cc.JOURNAL_SIZE}")
    try:
        journal = cc.Journal.unpack(buf)
    except cc.CursorCertError as exc:
        raise ReplayError(f"journal does not decode: {exc}")
    if journal.control.scenario_generation <= 0:
        raise ReplayError(
            f"packed control.scenario_generation {journal.control.scenario_generation} "
            "must be positive")
    # Reject a structurally impossible ring: Ring.unpack clamps the event count to capacity
    # with min(write_seq, RING_CAPACITY), so a crafted write_seq > capacity would smuggle in
    # a full ring of events without tripping the evaluator's overflow-flag check. A real run
    # never exceeds per-generation capacity without overflow; reject it fail-closed.
    for ring in journal.rings:
        if ring.write_seq > cc.RING_CAPACITY:
            raise ReplayError(
                f"ring producer {ring.producer} write_seq {ring.write_seq} exceeds "
                f"capacity {cc.RING_CAPACITY}")
    # Use the same constrained-ABI validator as a live merge. Keeping replay stricter than
    # live would let malformed shared-memory evidence pass certification while its saved
    # fixture correctly failed.
    for slot, ring in enumerate(journal.rings):
        for event in ring.events:
            if (event.scenario_id != journal.control.scenario_id
                    or event.scenario_generation != journal.control.scenario_generation):
                continue  # not part of the graded generation; merge_generation drops it
            try:
                cc.validate_event_abi_shape(event, slot)
            except cc.CursorCertError as exc:
                raise ReplayError(str(exc)) from exc
    spec = spec_from_record(payload.get("spec"), payload["schema_version"])
    if scenario["scenario_id"] != spec.scenario_id:
        raise ReplayError(
            f"scenario block scenario_id {scenario['scenario_id']} != spec scenario_id "
            f"{spec.scenario_id}")
    return (journal, spec, name, generation, token_hash)


# --- the grader -----------------------------------------------------------------------

def grade_replay(path, *, strict_token: bool = False, expect_token=None):
    """Grade a recorded/synthetic journal fixture offline. Returns a `cc.Result` for EVERY
    path (never raises): a malformed/inconsistent fixture is an INVALID run
    (`boundary == NONE`, `evidence["status"] == 2`), a valid one is graded by the same
    offline evaluator the live path uses.

    strict_token: assert INTERNAL CONSISTENCY only -- the fixture's top-level token_hash equals
      the packed control.token_hash (None and 0 equivalent). NOT external authentication.
    expect_token: an EXTERNAL expected token hash passed to `evaluate_journal` (real auth)."""
    # Seed the identity metadata BEFORE parsing so an early failure never references an unbound
    # name/id (the fixture may be unreadable/garbage).
    name = ""
    scenario_id = 0
    try:
        journal, spec, name, generation, token_hash = load_journal_fixture(path)
        scenario_id = spec.scenario_id
        entry = scenarios.get(name)
        valid_spec_names = {entry.name}
        if entry.name == scenarios.STANCE.name:
            valid_spec_names.update({"stationary_combat_stance", "stationary_magic_stance",
                                     "stationary_melee_stance"})
        if spec.name not in valid_spec_names:
            raise ReplayError(
                f"spec name {spec.name!r} is not a registered identity for {entry.name!r}")
        # Triple id agreement: registry == fixture scenario block == packed control.
        if entry.scenario_id != scenario_id:
            raise ReplayError(
                f"registry id {entry.scenario_id} != fixture scenario_id {scenario_id}")
        if journal.control.scenario_id != scenario_id:
            raise ReplayError(
                f"packed control.scenario_id {journal.control.scenario_id} != "
                f"fixture scenario_id {scenario_id}")
        entry.validate_spec(spec)
        # Generation is cross-checked, never used to OVERRIDE the packed generation.
        if generation != journal.control.scenario_generation:
            raise ReplayError(
                f"fixture generation {generation} != packed "
                f"control.scenario_generation {journal.control.scenario_generation}")
        if strict_token and _norm_token(token_hash) != _norm_token(journal.control.token_hash):
            raise ReplayError(
                f"--strict-token: top-level token 0x{_norm_token(token_hash):08X} != packed "
                f"control.token_hash 0x{_norm_token(journal.control.token_hash):08X}")
        # The ENTIRE grading path stays inside the fail-closed handler -- a bad expect_token or
        # an unexpected evaluator error must be a status-2 Result, never a raise.
        expected = None if expect_token is None else _norm_token(expect_token)
        result = cc.evaluate_journal(journal, spec, expected)
        # Title-bar RECOVERY (the positive) is certifiable only LIVE: proving the DECLARED drag
        # CAUSED the window to move needs the controller's causal before/after (the live driver
        # gate), which a stored journal does not carry -- an unrelated window/layout move during
        # ACTION/DWELL would be indistinguishable from the drag. So a replay that would PASS a
        # title_bar_move spec is downgraded to a NON-CERTIFYING invalid run (status 2). The
        # capture DEFECT (status 1) and integrity failures (status 2) stay journal-provable and
        # are returned unchanged. (Cross-review C1c-4a round-4 finding.)
        if spec.title_bar_move and result.passed:
            result = cc.Result(
                False, cc.BOUNDARY_NONE,
                "title-bar recovery cannot be certified from a stored journal: the causal link "
                "from the declared drag to the window move requires the live driver's "
                "before/after, which replay does not have",
                spec.scenario_id, spec.name)
        result.evidence.setdefault("tier", REPLAY_TIER)
        result.evidence["status"] = scenarios.result_status(result)
        return result
    except Exception as exc:  # noqa: BLE001 -- fail-closed grader: NEVER raises
        # Every fixture-/argument-driven failure is an invalid run (status 2). A broad catch is
        # deliberate: OverflowError (int(inf)), RecursionError (deeply nested JSON), and any
        # other ordinary error must degrade to status 2, not escape the documented contract.
        return cc.Result(False, cc.BOUNDARY_NONE, f"invalid fixture: {exc}",
                         scenario_id, name, evidence={"status": scenarios.STATUS_UNSAFE,
                                                      "tier": REPLAY_TIER})
