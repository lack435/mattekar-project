#!/usr/bin/env python3
"""ADR 0024 C1c-2: the cursor-conformance scenario registry + shared verdict vocabulary.

A named catalog of the scenarios the harness can grade, plus the ONE classifier that maps an
evaluator `Result` to an ADR-0011 exit status. This module is deliberately PLATFORM-NEUTRAL --
it imports only `cursor_cert` (the frozen ABI/evaluator mirror), never the live runner -- so the
offline replay grader and the offline tests can import it with no client/Windows dependencies.

An entry carries only DATA + pure validation (`validate_spec`); the LIVE driver bindings for a
scenario (prepare/stimulus/observe) live in `cursor_cert_runner.py`, which registers them at its
own import time. That keeps this module free of live-stack imports and free of an import cycle.
"""
from __future__ import annotations

from dataclasses import dataclass
from typing import Callable

try:
    from . import cursor_cert as cc
except ImportError:  # direct script execution
    import cursor_cert as cc  # type: ignore[no-redef]


# --- ADR 0011 status vocabulary (canonical home; the runner rebinds these) ------------
# 0 pass, 1 executed behavioral failure, 2 unsafe/invalid run. Kept here so the offline
# replay path classifies identically to the live runner without importing it.
STATUS_PASS = 0
STATUS_FAIL = 1
STATUS_UNSAFE = 2


def result_status(result) -> int:
    """The single classifier used by live, disabled, AND replay paths. A behavioral failure
    at the integrity boundary (NONE) is an INVALID run (status 2), never a cursor verdict --
    exactly what `evaluate_journal` returns for overflow / stalled writer / stale epoch /
    foreign token / malformed journal / a non-COMPLETE phase."""
    if result.passed:
        return STATUS_PASS
    if result.boundary == cc.BOUNDARY_NONE:
        return STATUS_UNSAFE
    return STATUS_FAIL


def aggregate_status(statuses) -> int:
    """Roll several scenario statuses into one exit code with severity precedence
    2 > 1 > 0. An EMPTY selection is status 2: a vacuous run certifies nothing, so it must
    never report a clean pass."""
    statuses = list(statuses)
    if not statuses:
        return STATUS_UNSAFE
    if any(s == STATUS_UNSAFE for s in statuses):
        return STATUS_UNSAFE
    if any(s == STATUS_FAIL for s in statuses):
        return STATUS_FAIL
    return STATUS_PASS


# --- the registry ---------------------------------------------------------------------

class ScenarioError(ValueError):
    """A scenario/registry invariant was violated (a config or fixture problem, not a
    journal-integrity failure). Callers map this to an invalid run (status 2)."""


def _implied_boundaries(spec) -> set:
    """The boundaries a spec REQUIRES evidence at, beyond its explicit `required_boundaries` --
    so a fixture cannot smuggle in a boundary the registered scenario is not allowed to drive.
    Mirrors what the evaluator enforces: `expected_mode` needs CLIENT+BRIDGE; a terminal WIN32
    kind or WIN32 provenance needs WIN32; OV-exclusivity / title-bar / ownership provenance need
    OWNERSHIP."""
    implied = set(getattr(spec, "required_boundaries", ()) or ())
    if getattr(spec, "expected_mode", 0):
        implied.update({cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE})
    if getattr(spec, "required_busy_lifecycle", False):
        implied.update({cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE,
                        cc.BOUNDARY_UE, cc.BOUNDARY_WIN32})
    if getattr(spec, "lifecycle_transition", cc.LIFECYCLE_NONE) != cc.LIFECYCLE_NONE:
        implied.update({cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP})
    if getattr(spec, "required_shell_lifecycle", False):
        implied.update({cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE, cc.BOUNDARY_UE,
                        cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP})
    if getattr(spec, "expected_role", 0) and not getattr(spec, "expected_mode", 0):
        implied.add(cc.BOUNDARY_UE)
    if getattr(spec, "expected_terminal_win32", None) is not None:
        implied.add(cc.BOUNDARY_WIN32)
    if getattr(spec, "require_win32_provenance", False):
        implied.add(cc.BOUNDARY_WIN32)
    if getattr(spec, "expected_catalog_mapping", ""):
        implied.update({cc.BOUNDARY_UE, cc.BOUNDARY_WIN32})
    if (getattr(spec, "original_view_exclusive", False)
            or getattr(spec, "title_bar_move", False)
            or getattr(spec, "require_ownership_provenance", False)
            or getattr(spec, "required_hotspot_clickpoint", False)):
        implied.add(cc.BOUNDARY_OWNERSHIP)
    return implied


@dataclass(frozen=True)
class ScenarioEntry:
    """One registered scenario. DATA + pure validation only -- no live callables (those are
    supplied by the runner's live-plan adapter, keyed by `name`)."""

    name: str                 # stable family key (the CLI/MCP handle)
    scenario_id: int          # the ABI int written into Control.scenario_id
    summary: str              # one-line human description (for --list)
    max_boundary: int         # highest boundary this scenario is allowed to drive/require
    live_supported: bool      # True only when the runner has a live driver for it (C1c-2: stance)
    # A FLOOR: the spec MUST assert evidence up to at least this boundary. Without it a fixture
    # could be weakened (drop expected_mode / required boundaries) to a permissive spec that
    # grades PASS on a journal proving nothing. Every boundary in CLIENT..min_boundary must be
    # implied by the spec. Defaults to CLIENT (a spec must at least assert the client).
    min_boundary: int = 1     # cc.BOUNDARY_CLIENT
    # The SEMANTIC spec the registry owns for this scenario, so a fixture cannot weaken the
    # meaning while satisfying boundary PRESENCE. `allowed_modes` (non-empty) forces a real
    # terminal mode -- expected_mode=0 would make the evaluator skip the client/bridge mode
    # checks, so a trace with no correct mode could otherwise PASS. `required_terminal_win32`
    # (not None) pins the terminal cursor kind. Empty tuple / None = unconstrained.
    allowed_modes: tuple = ()
    allowed_roles: tuple = ()
    required_terminal_win32: object = None
    # `dwell` and `client_authored` also carry semantic weight the evaluator keys on (a
    # quiescent dwell forbids transient/causal frames; client_authored pins fence 0 / no
    # POST_DISPATCH). Bind them so a fixture cannot swap them to relax the grade. None =
    # unconstrained.
    required_dwell: object = None
    required_client_authored: object = None
    # A NON-CONTIGUOUS floor: when non-empty, the spec must imply EXACTLY these boundaries
    # (used INSTEAD of the contiguous min_boundary range) -- for scenarios like Original View
    # whose evidence is a single boundary (OWNERSHIP), not a CLIENT..X chain.
    required_boundaries: tuple = ()
    # Pin the OV / provenance / title-bar semantics so a tampered replay spec cannot request the
    # ownership evidence while disabling the semantic checks. None = unconstrained.
    required_original_view_exclusive: object = None
    required_ownership_provenance: object = None
    required_title_bar_move: object = None
    required_win32_provenance: object = None
    # Pin the complete client-authored busy lifecycle and its accepted client
    # hourglass DIDs. None/empty leaves non-busy scenarios unconstrained.
    required_busy_lifecycle: object = None
    required_busy_source_dids: tuple = ()
    # Fixture-observation semantics are exact registry-owned values for every row.
    # Replays must not drop or substitute these fields and thereby certify one
    # ownership family with evidence from another (or with no fixture evidence).
    required_fixture_boundary: int = cc.BOUNDARY_NONE
    required_fixture_flags: int = 0
    required_fixture_event_flags: int = 0
    fixture_flags_must_be_absent_in_arm: bool = False
    required_lifecycle_transition: int = cc.LIFECYCLE_NONE
    required_lifecycle_arm_flags: int = 0
    forbidden_lifecycle_arm_flags: int = 0
    required_lifecycle_terminal_flags: int = 0
    forbidden_lifecycle_terminal_flags: int = 0
    required_lifecycle_terminal_phase: int = cc.PHASE_DWELL
    required_max_lifecycle_transition_ms: int = 0
    required_ue_detached: bool = False
    required_shell_lifecycle: bool = False
    required_shell_override_mode: int = cc.MODE_UNKNOWN
    required_shell_override_role: int = cc.ROLE_UNKNOWN
    required_max_shell_restore_ms: int = 0
    required_cursor_size_buckets: tuple = ()
    required_cursor_size_preview_tours: int = 0
    required_original_view_scale_cycle: bool = False
    required_stationary_semantic_transition: bool = False
    required_max_semantic_transition_ms: int = 0
    required_monitor_dpi_transition: bool = False
    required_monitor_dpi_transition_tours: int = 0
    required_catalog_mapping: str = ""
    required_hotspot_clickpoint: bool = False
    # PRE-LAUNCH capability metadata (authoritative on the entry; the live runner reads these
    # BEFORE the destructive client launch to decide preflight + which channels to bring up).
    # Stance needs the frida combat channel + the cursor-VALID seed; Original View needs neither.
    needs_combat_channel: bool = True
    needs_cursor_seed: bool = True
    needs_original_view_readiness: bool = False

    def live_boundaries(self) -> set:
        """Authoritative boundary floor for live bring-up. This mirrors the semantic
        constraints validate_spec applies, but is available BEFORE a live plan/spec
        exists so `--all` cannot accidentally launch a weakened client-only row."""
        if self.required_boundaries:
            required = set(self.required_boundaries)
        else:
            required = set(range(cc.BOUNDARY_CLIENT, self.min_boundary + 1))
        if self.allowed_modes:
            required.update({cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE})
        if self.required_busy_lifecycle:
            required.update({cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE,
                             cc.BOUNDARY_UE, cc.BOUNDARY_WIN32})
        if self.required_lifecycle_transition != cc.LIFECYCLE_NONE:
            required.update({cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP})
        if self.required_shell_lifecycle:
            required.update({cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE, cc.BOUNDARY_UE,
                             cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP})
        if self.allowed_roles and not self.allowed_modes:
            required.add(cc.BOUNDARY_UE)
        if self.required_terminal_win32 is not None or self.required_win32_provenance:
            required.add(cc.BOUNDARY_WIN32)
        if self.required_catalog_mapping:
            required.update({cc.BOUNDARY_UE, cc.BOUNDARY_WIN32})
        if (self.required_original_view_exclusive
                or self.required_ownership_provenance
                or self.required_title_bar_move
                or self.required_hotspot_clickpoint):
            required.add(cc.BOUNDARY_OWNERSHIP)
        return required

    def validate_spec(self, spec) -> None:
        """Reject a spec that disagrees with this registered scenario (raises ScenarioError):
        wrong scenario_id, an out-of-range required boundary, an implied boundary ABOVE
        `max_boundary`, a spec below the `min_boundary` FLOOR, or a spec that weakens the
        scenario's semantics (mode / terminal kind / dwell). Used by the replay grader so a
        tampered or weakened fixture spec cannot grade against -- or under -- the registry."""
        if spec.scenario_id != self.scenario_id:
            raise ScenarioError(
                f"spec scenario_id {spec.scenario_id} != registered "
                f"{self.name!r} id {self.scenario_id}")
        # Boundary VALUES must be real boundaries (reject NONE/COUNT/out-of-range).
        for boundary in spec.required_boundaries:
            if boundary < cc.BOUNDARY_CLIENT or boundary > cc.BOUNDARY_INPUT:
                raise ScenarioError(
                    f"required_boundaries has invalid boundary {boundary} "
                    f"(must be CLIENT..INPUT)")
        if spec.dwell not in ("quiescent", "active_capture"):
            raise ScenarioError(f"spec dwell {spec.dwell!r} is not a known dwell")
        implied = _implied_boundaries(spec)
        over = sorted(b for b in implied if b > self.max_boundary)
        if over:
            names = ", ".join(cc.BOUNDARY_NAME.get(b, str(b)) for b in over)
            raise ScenarioError(
                f"spec requires boundaries [{names}] above {self.name!r} max "
                f"{cc.BOUNDARY_NAME.get(self.max_boundary, self.max_boundary)}")
        # Floor: an explicit non-contiguous set when given, else the contiguous min_boundary range.
        if self.required_boundaries:
            floor = set(self.required_boundaries)
            floor_desc = "its required boundaries"
        else:
            floor = set(range(cc.BOUNDARY_CLIENT, self.min_boundary + 1))
            floor_desc = f"min boundary {cc.BOUNDARY_NAME.get(self.min_boundary, self.min_boundary)}"
        missing = sorted(floor - implied)
        if missing:
            names = ", ".join(cc.BOUNDARY_NAME.get(b, str(b)) for b in missing)
            raise ScenarioError(
                f"spec is too weak for {self.name!r}: it does not assert [{names}] ({floor_desc})")
        if self.allowed_modes and spec.expected_mode not in self.allowed_modes:
            raise ScenarioError(
                f"spec expected_mode {spec.expected_mode} not in the modes "
                f"{self.name!r} allows {self.allowed_modes}")
        if self.allowed_roles and spec.expected_role not in self.allowed_roles:
            raise ScenarioError(
                f"spec expected_role {spec.expected_role} not in the roles "
                f"{self.name!r} allows {self.allowed_roles}")
        if (self.required_terminal_win32 is not None
                and spec.expected_terminal_win32 != self.required_terminal_win32):
            raise ScenarioError(
                f"spec expected_terminal_win32 {spec.expected_terminal_win32} != "
                f"{self.name!r} required {self.required_terminal_win32}")
        if self.required_dwell is not None and spec.dwell != self.required_dwell:
            raise ScenarioError(
                f"spec dwell {spec.dwell!r} != {self.name!r} required "
                f"{self.required_dwell!r}")
        if (self.required_client_authored is not None
                and bool(spec.client_authored) != self.required_client_authored):
            raise ScenarioError(
                f"spec client_authored {spec.client_authored} != {self.name!r} required "
                f"{self.required_client_authored}")
        if (self.required_original_view_exclusive is not None
                and bool(spec.original_view_exclusive) != self.required_original_view_exclusive):
            raise ScenarioError(
                f"spec original_view_exclusive {spec.original_view_exclusive} != {self.name!r} "
                f"required {self.required_original_view_exclusive}")
        if (self.required_ownership_provenance is not None
                and bool(spec.require_ownership_provenance) != self.required_ownership_provenance):
            raise ScenarioError(
                f"spec require_ownership_provenance {spec.require_ownership_provenance} != "
                f"{self.name!r} required {self.required_ownership_provenance}")
        if (self.required_title_bar_move is not None
                and bool(spec.title_bar_move) != self.required_title_bar_move):
            raise ScenarioError(
                f"spec title_bar_move {spec.title_bar_move} != {self.name!r} required "
                f"{self.required_title_bar_move}")
        if (self.required_win32_provenance is not None
                and bool(spec.require_win32_provenance) != self.required_win32_provenance):
            raise ScenarioError(
                f"spec require_win32_provenance {spec.require_win32_provenance} != "
                f"{self.name!r} "
                f"required {self.required_win32_provenance}")
        if (self.required_busy_lifecycle is not None
                and bool(spec.required_busy_lifecycle) != self.required_busy_lifecycle):
            raise ScenarioError(
                f"spec required_busy_lifecycle {spec.required_busy_lifecycle} != "
                f"{self.name!r} required {self.required_busy_lifecycle}")
        if (self.required_busy_source_dids
                and tuple(spec.expected_busy_source_dids) != self.required_busy_source_dids):
            raise ScenarioError(
                f"spec expected_busy_source_dids {spec.expected_busy_source_dids} != "
                f"{self.name!r} required {self.required_busy_source_dids}")
        for field_name in ("required_fixture_boundary", "required_fixture_flags",
                           "required_fixture_event_flags",
                           "fixture_flags_must_be_absent_in_arm"):
            actual = getattr(spec, field_name)
            required = getattr(self, field_name)
            if actual != required:
                raise ScenarioError(
                    f"spec {field_name} {actual} != {self.name!r} required {required}")
        lifecycle_fields = {
            "lifecycle_transition": self.required_lifecycle_transition,
            "lifecycle_arm_required_flags": self.required_lifecycle_arm_flags,
            "lifecycle_arm_forbidden_flags": self.forbidden_lifecycle_arm_flags,
            "lifecycle_terminal_required_flags": self.required_lifecycle_terminal_flags,
            "lifecycle_terminal_forbidden_flags": self.forbidden_lifecycle_terminal_flags,
            "lifecycle_terminal_phase": self.required_lifecycle_terminal_phase,
            "max_lifecycle_transition_ms": self.required_max_lifecycle_transition_ms,
            "require_ue_detached": self.required_ue_detached,
        }
        for field_name, required in lifecycle_fields.items():
            actual = getattr(spec, field_name)
            if actual != required:
                raise ScenarioError(
                    f"spec {field_name} {actual} != {self.name!r} required {required}")
        shell_fields = {
            "required_shell_lifecycle": self.required_shell_lifecycle,
            "shell_override_mode": self.required_shell_override_mode,
            "shell_override_role": self.required_shell_override_role,
            "max_shell_restore_ms": self.required_max_shell_restore_ms,
        }
        for field_name, required in shell_fields.items():
            actual = getattr(spec, field_name)
            if actual != required:
                raise ScenarioError(
                    f"spec {field_name} {actual} != {self.name!r} required {required}")
        cursor_cache_fields = {
            "required_cursor_size_buckets": self.required_cursor_size_buckets,
            "cursor_size_preview_tours": self.required_cursor_size_preview_tours,
            "required_original_view_scale_cycle": self.required_original_view_scale_cycle,
        }
        for field_name, required in cursor_cache_fields.items():
            actual = getattr(spec, field_name)
            if actual != required:
                raise ScenarioError(
                    f"spec {field_name} {actual} != {self.name!r} required {required}")
        semantic_fields = {
            "required_stationary_semantic_transition":
                self.required_stationary_semantic_transition,
            "max_semantic_transition_ms": self.required_max_semantic_transition_ms,
        }
        for field_name, required in semantic_fields.items():
            actual = getattr(spec, field_name)
            if actual != required:
                raise ScenarioError(
                    f"spec {field_name} {actual} != {self.name!r} required {required}")
        if (bool(spec.required_monitor_dpi_transition) !=
                self.required_monitor_dpi_transition):
            raise ScenarioError(
                f"spec required_monitor_dpi_transition "
                f"{spec.required_monitor_dpi_transition} != {self.name!r} required "
                f"{self.required_monitor_dpi_transition}")
        if (spec.monitor_dpi_transition_tours !=
                self.required_monitor_dpi_transition_tours):
            raise ScenarioError(
                f"spec monitor_dpi_transition_tours "
                f"{spec.monitor_dpi_transition_tours} != {self.name!r} required "
                f"{self.required_monitor_dpi_transition_tours}")
        if self.required_monitor_dpi_transition:
            buckets = tuple(spec.monitor_dpi_buckets)
            if (len(buckets) != 2 or buckets[0] == buckets[1]
                    or any(value not in (96, 120, 144, 192) for value in buckets)
                    or spec.monitor_dpi_scale_percent not in (100, 125, 150, 200)):
                raise ScenarioError(
                    f"spec has malformed monitor DPI fixture buckets={buckets} "
                    f"scale={spec.monitor_dpi_scale_percent}")
        if spec.expected_catalog_mapping != self.required_catalog_mapping:
            raise ScenarioError(
                f"spec expected_catalog_mapping {spec.expected_catalog_mapping!r} != "
                f"{self.name!r} required {self.required_catalog_mapping!r}")
        if bool(spec.required_hotspot_clickpoint) != self.required_hotspot_clickpoint:
            raise ScenarioError(
                f"spec required_hotspot_clickpoint {spec.required_hotspot_clickpoint} != "
                f"{self.name!r} required {self.required_hotspot_clickpoint}")
        if self.required_hotspot_clickpoint:
            point = tuple(spec.hotspot_click_point)
            if (len(point) != 2 or any(not isinstance(value, int) for value in point)):
                raise ScenarioError(
                    f"spec has malformed hotspot click point {spec.hotspot_click_point!r}")


SCENARIOS: dict = {}


def register(entry: ScenarioEntry) -> ScenarioEntry:
    """Register a scenario, enforcing name AND scenario_id uniqueness AT IMPORT TIME. A
    duplicate scenario_id would silently corrupt `merge_generation` (which keys on
    control.scenario_id), so it must fail loudly the moment a module registers it."""
    if entry.name in SCENARIOS:
        raise ScenarioError(f"scenario name {entry.name!r} already registered")
    for existing in SCENARIOS.values():
        if existing.scenario_id == entry.scenario_id:
            raise ScenarioError(
                f"scenario_id {entry.scenario_id} already used by "
                f"{existing.name!r}; cannot register {entry.name!r}")
    SCENARIOS[entry.name] = entry
    return entry


def get(name: str) -> ScenarioEntry:
    """Look up a registered scenario by name, or raise ScenarioError listing the valid names."""
    try:
        return SCENARIOS[name]
    except KeyError:
        valid = ", ".join(sorted(SCENARIOS)) or "(none registered)"
        raise ScenarioError(f"unknown scenario {name!r}; registered: {valid}")


def list_entries() -> list:
    """The registry as a list of PLAIN, JSON-serializable dicts (no callables), ordered by
    scenario_id for deterministic output. Backs `--list` and the MCP list mode."""
    return [
        {"name": e.name, "scenario_id": e.scenario_id, "summary": e.summary,
         "max_boundary": cc.BOUNDARY_NAME.get(e.max_boundary, e.max_boundary),
         "live_supported": e.live_supported}
        for e in sorted(SCENARIOS.values(), key=lambda e: e.scenario_id)
    ]


# --- the one scenario C1c-2 ships (the runner attaches its live driver) ---------------
# The stationary combat-stance transition proven since C1a/C1b: scenario_id 1, drivable up to
# the OWNERSHIP boundary, and the only scenario with a live driver in C1c-2.
STANCE = register(ScenarioEntry(
    name="stationary_stance",
    scenario_id=1,
    summary="stationary combat-stance transition (DEFAULT -> caster SPELL / melee COMBAT)",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    # A stance fixture must assert at least the client -> bridge -> UE -> WIN32 chain, terminate
    # on a caster SPELL or melee COMBAT mode (never a permissive expected_mode=0), and install a
    # CUSTOM Mattekar cursor -- a weaker/semantically-different spec cannot be graded as stance.
    min_boundary=cc.BOUNDARY_WIN32,
    allowed_modes=(cc.MODE_SPELL, cc.MODE_COMBAT),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
))


# --- C1c-3: Original View as a hit-path-exclusive ownership mode -----------------------
# Certifies that while OV is settled-active, no interactive Remastered widget appears in the
# Slate hover hit path beneath the opaque OV layer (the HIDDEN_HIT negative) + OV-active
# provenance. Evidence is a single boundary (OWNERSHIP), so the floor is non-contiguous.
OV = register(ScenarioEntry(
    name="original_view_exclusive",
    scenario_id=2,
    summary="Original View is a hit-path-exclusive ownership mode (no interactive Remastered "
            "widget beneath the OV layer)",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_OWNERSHIP,),
    required_original_view_exclusive=True,
    required_ownership_provenance=True,
    # OV drives via an editor console action and grades UE-side ownership geometry; it needs
    # neither the frida combat channel nor the client cursor-VALID seed.
    needs_combat_channel=False,
    needs_cursor_seed=False,
))


# --- C1c-4a: title-bar recovery in Original View --------------------------------------
# Certifies that while OV is active a title-bar drag moves the top-level window rect (the drag
# works) WITHOUT the game viewport capturing the non-client area (the #453 "window won't drag in
# OV" defect). Evidence is the single OWNERSHIP boundary. Graded self-contained -- NOT under
# require_ownership_provenance -- because the drag legitimately puts the pointer over the
# non-client title bar (not in-client SAMPLE_VALID) while OV is active.
TITLE_BAR = register(ScenarioEntry(
    name="title_bar_recovery",
    scenario_id=3,
    summary="a title-bar drag recovers window movement in Original View (viewport does not "
            "capture the non-client area)",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_OWNERSHIP,),
    required_title_bar_move=True,
    # Like OV, it drives via the editor (enter OV + a synthetic title-bar drag) and grades
    # UE-side ownership geometry; no frida combat channel, no client cursor-VALID seed.
    needs_combat_channel=False,
    needs_cursor_seed=False,
))


# --- C1c-4b: mouse-look visibility (active-capture) -----------------------------------
# Certifies that engaging mouse-look HIDES the cursor -- the terminal Win32 state is a
# RESOLVER-verified hidden NONE, with no transient Windows-frame flicker -- held through an
# active-capture dwell (recentering/clipping descendants are permitted; no new gesture). The
# evidence is the WIN32 boundary; the hide is graded record-tier (require_win32_provenance).
MOUSE_LOOK = register(ScenarioEntry(
    name="mouse_look_visibility",
    scenario_id=4,
    summary="mouse-look hides the cursor (resolver-verified NONE, no Windows-frame flicker) "
            "held through an active-capture dwell",
    max_boundary=cc.BOUNDARY_WIN32,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_WIN32,),
    required_terminal_win32=cc.WIN32_KIND_NONE,
    required_dwell="active_capture",
    required_win32_provenance=True,
    # Driven UE-side, not the frida combat channel: a synthetic OS RIGHT mouse button held over
    # the owned PIE viewport reaches the game's Slate input preprocessor (AcBridgeInput
    # HandleMouseButtonDownEvent -> SetLookCursorHidden), which drops the cursor visibility lease
    # so the resolver hides the cursor. The client cursor is seeded VALID first so the resolver
    # has a live client commit to resolve into the VISIBLE baseline the hide transitions away from.
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


# --- C1d-B: independent presentation defects ----------------------------------------
INVENTORY_DRAG = register(ScenarioEntry(
    name="inventory_drag_cursor",
    scenario_id=5,
    summary="a held production inventory drag's own lease holds the game's action cursor "
            "with no Windows fallback",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    allowed_roles=(cc.ROLE_ACTION,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="active_capture",
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_fixture_boundary=cc.BOUNDARY_OWNERSHIP,
    required_fixture_flags=cc.OWNERSHIP_INVENTORY_DRAG_ACTIVE,
    fixture_flags_must_be_absent_in_arm=True,
    required_catalog_mapping="default_action",
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


ORIGINAL_VIEW_HOVER = register(ScenarioEntry(
    name="original_view_world_hover",
    scenario_id=6,
    summary="Original View world hover resolves the same valid-object outline as Remastered",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    allowed_modes=(cc.MODE_DEFAULT,),
    allowed_roles=(cc.ROLE_ACTION,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=False,
    required_original_view_exclusive=True,
    required_ownership_provenance=True,
    required_win32_provenance=True,
    required_fixture_boundary=cc.BOUNDARY_BRIDGE,
    required_fixture_flags=cc.OWNERSHIP_WORLD_HOVER_TARGET,
    required_fixture_event_flags=cc.EVENT_FIXTURE_OBSERVATION,
    fixture_flags_must_be_absent_in_arm=True,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


# --- C2: restore the live semantic state across a real bridge hot reload -----------------
BRIDGE_RELOAD = register(ScenarioEntry(
    name="bridge_reload_restoration",
    scenario_id=7,
    summary="a bridge eject/build/reinject restores the current non-default semantic cursor",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    min_boundary=cc.BOUNDARY_WIN32,
    allowed_modes=(cc.MODE_SPELL, cc.MODE_COMBAT),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    # The registered WIN32 floor always launches PIE, so the production combat toggle can
    # prepare a non-default state without loading the frida action channel. The cursor seed
    # establishes the retained client cursor that the new bridge must re-stamp under its epoch.
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


# --- C2: complete client-authored busy intervals ---------------------------------------
BUSY_CURSOR_DIDS = (0x06004D74, 0x06004D75)

BUSY_CAST = register(ScenarioEntry(
    name="busy_spell_cast",
    scenario_id=8,
    summary="an accepted ordinary spell holds and restores the client-authored busy cursor",
    max_boundary=cc.BOUNDARY_WIN32,
    live_supported=True,
    min_boundary=cc.BOUNDARY_WIN32,
    allowed_modes=(cc.MODE_SPELL,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_busy_lifecycle=True,
    required_busy_source_dids=BUSY_CURSOR_DIDS,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))

BUSY_RECALL = register(ScenarioEntry(
    name="busy_lifestone_recall",
    scenario_id=9,
    summary="Lifestone Recall holds and restores the client-authored busy cursor",
    max_boundary=cc.BOUNDARY_WIN32,
    live_supported=True,
    min_boundary=cc.BOUNDARY_WIN32,
    allowed_modes=(cc.MODE_SPELL,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_busy_lifecycle=True,
    required_busy_source_dids=BUSY_CURSOR_DIDS,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))

BUSY_WORLD_USE = register(ScenarioEntry(
    name="busy_world_use",
    scenario_id=10,
    summary="a production door/use action holds and restores the client-authored busy cursor",
    max_boundary=cc.BOUNDARY_WIN32,
    live_supported=True,
    min_boundary=cc.BOUNDARY_WIN32,
    allowed_modes=(cc.MODE_DEFAULT,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_busy_lifecycle=True,
    required_busy_source_dids=BUSY_CURSOR_DIDS,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


# --- C2: remaining operation-scoped drag families -------------------------------------
EXTERNAL_DRAG = register(ScenarioEntry(
    name="external_container_drag_cursor",
    scenario_id=11,
    summary="a held external-container item drag's own lease holds the game's action cursor",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    allowed_roles=(cc.ROLE_ACTION,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="active_capture",
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_fixture_boundary=cc.BOUNDARY_OWNERSHIP,
    required_fixture_flags=cc.OWNERSHIP_EXTERNAL_DRAG_ACTIVE,
    fixture_flags_must_be_absent_in_arm=True,
    required_catalog_mapping="default_action",
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


SHORTCUT_DRAG = register(ScenarioEntry(
    name="item_shortcut_drag_cursor",
    scenario_id=12,
    summary="a held item-shortcut drag's own lease holds the game's action cursor",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    allowed_roles=(cc.ROLE_ACTION,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="active_capture",
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_fixture_boundary=cc.BOUNDARY_OWNERSHIP,
    required_fixture_flags=cc.OWNERSHIP_SHORTCUT_DRAG_ACTIVE,
    fixture_flags_must_be_absent_in_arm=True,
    required_catalog_mapping="default_action",
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


# --- C2: viewport presenter lifecycle -------------------------------------------------
_LIFECYCLE_VALID = cc.OWNERSHIP_LIFECYCLE_STATE_VALID
_LIFECYCLE_ACTIVE = (
    _LIFECYCLE_VALID |
    cc.OWNERSHIP_VIEWPORT_ATTACHED |
    cc.OWNERSHIP_POINTER_INSIDE |
    cc.OWNERSHIP_APPLICATION_ACTIVE |
    cc.OWNERSHIP_PRESENTER_OVERRIDE_MASK
)
_LIFECYCLE_CLEAN = cc.OWNERSHIP_PRESENTER_OVERRIDE_MASK

VIEWPORT_ENTER = register(ScenarioEntry(
    name="viewport_entry_resolution",
    scenario_id=13,
    summary="entering the stationary viewport immediately installs the resolved cursor",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_win32_provenance=True,
    required_ownership_provenance=False,
    required_lifecycle_transition=cc.LIFECYCLE_VIEWPORT_ENTER,
    required_lifecycle_arm_flags=(
        _LIFECYCLE_VALID | cc.OWNERSHIP_VIEWPORT_ATTACHED |
        cc.OWNERSHIP_APPLICATION_ACTIVE),
    forbidden_lifecycle_arm_flags=(
        cc.OWNERSHIP_POINTER_INSIDE | _LIFECYCLE_CLEAN),
    required_lifecycle_terminal_flags=_LIFECYCLE_ACTIVE,
    forbidden_lifecycle_terminal_flags=0,
    required_max_lifecycle_transition_ms=500,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))

VIEWPORT_REFOCUS = register(ScenarioEntry(
    name="viewport_refocus_resolution",
    scenario_id=14,
    summary="refocusing the stationary viewport immediately restores the resolved cursor",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_win32_provenance=True,
    required_ownership_provenance=False,
    required_lifecycle_transition=cc.LIFECYCLE_VIEWPORT_REFOCUS,
    required_lifecycle_arm_flags=(
        _LIFECYCLE_VALID | cc.OWNERSHIP_VIEWPORT_ATTACHED |
        cc.OWNERSHIP_POINTER_INSIDE),
    forbidden_lifecycle_arm_flags=(
        cc.OWNERSHIP_APPLICATION_ACTIVE | _LIFECYCLE_CLEAN),
    required_lifecycle_terminal_flags=_LIFECYCLE_ACTIVE,
    forbidden_lifecycle_terminal_flags=0,
    required_max_lifecycle_transition_ms=500,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))

POINTER_EXIT = register(ScenarioEntry(
    name="pointer_exit_cleanup",
    scenario_id=15,
    summary="pointer exit clears every presenter override and restores a Windows cursor",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    required_terminal_win32=cc.WIN32_KIND_WINDOWS,
    required_dwell="quiescent",
    required_win32_provenance=True,
    required_ownership_provenance=False,
    required_lifecycle_transition=cc.LIFECYCLE_POINTER_EXIT,
    required_lifecycle_arm_flags=_LIFECYCLE_ACTIVE,
    forbidden_lifecycle_arm_flags=0,
    required_lifecycle_terminal_flags=(
        _LIFECYCLE_VALID | cc.OWNERSHIP_VIEWPORT_ATTACHED |
        cc.OWNERSHIP_APPLICATION_ACTIVE),
    forbidden_lifecycle_terminal_flags=(
        cc.OWNERSHIP_POINTER_INSIDE | _LIFECYCLE_CLEAN),
    required_max_lifecycle_transition_ms=500,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))

APPLICATION_FOCUS_LOSS = register(ScenarioEntry(
    name="application_focus_loss_cleanup",
    scenario_id=16,
    summary="application focus loss clears every presenter override without pointer motion",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    required_terminal_win32=cc.WIN32_KIND_WINDOWS,
    required_dwell="quiescent",
    required_win32_provenance=True,
    required_ownership_provenance=False,
    required_lifecycle_transition=cc.LIFECYCLE_APPLICATION_FOCUS_LOSS,
    required_lifecycle_arm_flags=_LIFECYCLE_ACTIVE,
    forbidden_lifecycle_arm_flags=0,
    required_lifecycle_terminal_flags=(
        _LIFECYCLE_VALID | cc.OWNERSHIP_VIEWPORT_ATTACHED),
    forbidden_lifecycle_terminal_flags=(
        cc.OWNERSHIP_APPLICATION_ACTIVE | _LIFECYCLE_CLEAN),
    required_max_lifecycle_transition_ms=500,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))

VIEWPORT_TEARDOWN = register(ScenarioEntry(
    name="viewport_teardown_cleanup",
    scenario_id=17,
    summary="PIE viewport teardown clears every presenter override before the UE producer exits",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    required_terminal_win32=cc.WIN32_KIND_WINDOWS,
    required_dwell="quiescent",
    required_win32_provenance=True,
    required_ownership_provenance=False,
    required_lifecycle_transition=cc.LIFECYCLE_VIEWPORT_TEARDOWN,
    required_lifecycle_arm_flags=_LIFECYCLE_ACTIVE,
    forbidden_lifecycle_arm_flags=0,
    required_lifecycle_terminal_flags=_LIFECYCLE_VALID,
    forbidden_lifecycle_terminal_flags=(
        cc.OWNERSHIP_VIEWPORT_ATTACHED | cc.OWNERSHIP_POINTER_INSIDE |
        cc.OWNERSHIP_APPLICATION_ACTIVE | _LIFECYCLE_CLEAN),
    required_lifecycle_terminal_phase=cc.PHASE_ACTION,
    required_max_lifecycle_transition_ms=2000,
    required_ue_detached=True,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


# --- C2: ADR 0021 system-menu cursor override/restoration -------------------------------
SYSTEM_MENU = register(ScenarioEntry(
    name="system_menu_cursor_restoration",
    scenario_id=18,
    summary="the system-menu shell overrides a stationary stance and restores its exact cursor",
    max_boundary=cc.BOUNDARY_INPUT,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE, cc.BOUNDARY_UE,
                         cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP, cc.BOUNDARY_INPUT),
    allowed_modes=(cc.MODE_SPELL, cc.MODE_COMBAT),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_shell_lifecycle=True,
    required_shell_override_mode=cc.MODE_DEFAULT,
    required_shell_override_role=cc.ROLE_ARROW,
    required_max_shell_restore_ms=500,
    needs_combat_channel=True,
    needs_cursor_seed=True,
))


# --- C2: production cursor-size resource/cache coverage -------------------------------
CURSOR_SIZE_CACHE = register(ScenarioEntry(
    name="cursor_size_bucket_cache",
    scenario_id=19,
    summary="the ADR 0021 cursor-size transaction warms and reuses all four buckets",
    max_boundary=cc.BOUNDARY_INPUT,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE, cc.BOUNDARY_UE,
                         cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP, cc.BOUNDARY_INPUT),
    allowed_modes=(cc.MODE_DEFAULT,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_cursor_size_buckets=(100, 125, 150, 200),
    required_cursor_size_preview_tours=2,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))

ORIGINAL_VIEW_SCALE_CACHE = register(ScenarioEntry(
    name="original_view_scale_cache",
    scenario_id=20,
    summary="Original View keeps native 100% while Mattekar restores its selected cached size",
    max_boundary=cc.BOUNDARY_INPUT,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE, cc.BOUNDARY_UE,
                         cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP, cc.BOUNDARY_INPUT),
    allowed_modes=(cc.MODE_DEFAULT,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_cursor_size_buckets=(200, 100),
    required_original_view_scale_cycle=True,
    needs_combat_channel=False,
    needs_cursor_seed=True,
    needs_original_view_readiness=True,
))


# --- C2: explicit stopped-pointer semantic transitions ------------------------------
STATIONARY_COMBAT = register(ScenarioEntry(
    name="stationary_combat_transition",
    scenario_id=21,
    summary="a production peace-to-combat toggle resolves red without pointer movement",
    max_boundary=cc.BOUNDARY_INPUT,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE, cc.BOUNDARY_UE,
                         cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP, cc.BOUNDARY_INPUT),
    allowed_modes=(cc.MODE_COMBAT,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_stationary_semantic_transition=True,
    required_max_semantic_transition_ms=500,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))

STATIONARY_SPELL = register(ScenarioEntry(
    name="stationary_spell_transition",
    scenario_id=22,
    summary="a production peace-to-spell toggle resolves blue without pointer movement",
    max_boundary=cc.BOUNDARY_INPUT,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE, cc.BOUNDARY_UE,
                         cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP, cc.BOUNDARY_INPUT),
    allowed_modes=(cc.MODE_SPELL,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_stationary_semantic_transition=True,
    required_max_semantic_transition_ms=500,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


# --- C2: real preview-window transition across distinct platform-DPI buckets -------
DPI_MONITOR_TRANSITION = register(ScenarioEntry(
    name="dpi_monitor_transition_cache",
    scenario_id=23,
    summary="moving PIE between DPI-distinct monitors reuses each warmed cursor bucket",
    max_boundary=cc.BOUNDARY_INPUT,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_CLIENT, cc.BOUNDARY_BRIDGE, cc.BOUNDARY_UE,
                         cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP, cc.BOUNDARY_INPUT),
    allowed_modes=(cc.MODE_DEFAULT,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_client_authored=True,
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_monitor_dpi_transition=True,
    required_monitor_dpi_transition_tours=2,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))


# --- C2: production chat-entry text cursor and actual pointer point ------------
CHAT_TEXT_HOTSPOT = register(ScenarioEntry(
    name="chat_text_hotspot",
    scenario_id=24,
    summary="hovering the production chat entry installs the authored text cursor at its click point",
    max_boundary=cc.BOUNDARY_OWNERSHIP,
    live_supported=True,
    required_boundaries=(cc.BOUNDARY_UE, cc.BOUNDARY_WIN32, cc.BOUNDARY_OWNERSHIP),
    allowed_roles=(cc.ROLE_TEXT,),
    required_terminal_win32=cc.WIN32_KIND_CUSTOM,
    required_dwell="quiescent",
    required_win32_provenance=True,
    required_ownership_provenance=True,
    required_catalog_mapping="text",
    required_hotspot_clickpoint=True,
    needs_combat_channel=False,
    needs_cursor_seed=True,
))
