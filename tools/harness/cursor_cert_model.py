"""ADR 0024 cursor-conformance ABI codec, dataclasses, and journal/cost helpers.

This is the downhill base of the cursor-cert evaluator: it mirrors the
AC_CURSOR_CERT_* ABI in shared/include/ac_bridge_protocol.h, defines the journal
dataclasses (Event, Control, Ring, Journal, ScenarioSpec, Result, ...), and
carries the pure helpers that encode/decode/merge a certification journal and
grade its cost records. A/B observation types and comparison live in
cursor_cert_ab and are re-exported here. It selects no cursor and mutates no
state. cursor_cert.py re-exports every public and underscore symbol defined here,
and cursor_cert_eval.py imports it to grade a merged trace.
"""


import json
import struct
import xml.sax.saxutils as _xml
from dataclasses import dataclass, field
from pathlib import Path
from typing import Iterable

try:
    from . import cursor_hotspot_contract as _hotspot_contract
except ImportError:  # direct script execution
    import cursor_hotspot_contract as _hotspot_contract  # type: ignore[no-redef]


try:
    from .cursor_cert_ab import (
        AB_FLAG_MASK,
        AB_LATENCY_TOLERANCE_MS,
        AbObservation,
        evaluate_ab_equivalence,
        _ab_obs_to_dict,
    )
except ImportError:  # direct script execution
    from cursor_cert_ab import (
        AB_FLAG_MASK,
        AB_LATENCY_TOLERANCE_MS,
        AbObservation,
        evaluate_ab_equivalence,
        _ab_obs_to_dict,
    )


def _load_cursor_artwork_oracles() -> tuple[dict, dict]:
    try:
        catalog, _record, oracle = _hotspot_contract.load_checked_in_matrix()
        mappings = {str(entry["key"]): entry for entry in catalog["mappings"]}
        return mappings, oracle
    except RuntimeError as exc:
        raise RuntimeError("cursor Win32 fingerprint oracle is invalid") from exc


CURSOR_MAPPING_ORACLE, WIN32_FINGERPRINT_ORACLE = _load_cursor_artwork_oracles()


# --- Mirror of the C ABI constants -----------------------------------------

# Version 2 (R2): the ring header's former _reserved[0] carries `processed_phase`.
# Version 3 (C1d-A): the journal gains a trailing `costs[]` array (one CostStats per producer)
# for per-frame journal-cost telemetry. The layout grows, so old/new builds must fail closed on
# a mixed run (different mapping prefix AND a rejected version). Must equal
# AC_CURSOR_CERT_PROTOCOL_VERSION in the C header.
CERT_PROTOCOL_VERSION = 3
CERT_MAGIC = 0x54524343  # 'CCRT'
SHMEM_PREFIX = "Local\\Mattekar.CursorCert.v3."
RING_CAPACITY = 512
# The runner passes the raw token to each process through this env var at launch.
CERT_TOKEN_ENV = "AC_CURSOR_CERT_TOKEN"


def token_hash(token: str) -> int:
    """FNV-1a 32-bit over the token's ASCII bytes -- mirrors AcCursorCert_TokenHash
    in shared/include/ac_bridge_protocol.h so the runner and the producers derive
    the same mapping name from the same raw token."""
    h = 2166136261
    for b in token.encode("ascii"):
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def mapping_name(token: str) -> str:
    """The full Local\\ mapping name for a run token (prefix + lowercase-hex hash)."""
    return f"{SHMEM_PREFIX}{token_hash(token):08x}"


def cursor_fingerprint(color_width: int, color_height: int, color_bpp: int,
                       mask_width: int, mask_height: int,
                       mask_bits: bytes, color_bits: bytes = b"") -> int:
    """FNV-1a 64-bit over a cursor's extracted artwork -- an exact mirror of
    AcCursorFingerprint_Hash in shared/include/ac_cursor_fingerprint.h, so the C
    producer and this harness hash the same cursor to the same value. The
    serialization is the fixed contract documented in that header:
      color w/h/bpp (0/0/0 if no color plane), mask w/h, len-prefixed mask bytes,
      len-prefixed color bytes -- all u32 little-endian, byte arrays verbatim."""
    h = 0xcbf29ce484222325

    def feed_byte(acc: int, byte: int) -> int:
        return ((acc ^ (byte & 0xFF)) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF

    def feed_u32le(acc: int, value: int) -> int:
        for shift in (0, 8, 16, 24):
            acc = feed_byte(acc, (value >> shift) & 0xFF)
        return acc

    def feed_bytes(acc: int, data: bytes) -> int:
        for byte in data:
            acc = feed_byte(acc, byte)
        return acc

    h = feed_u32le(h, color_width)
    h = feed_u32le(h, color_height)
    h = feed_u32le(h, color_bpp)
    h = feed_u32le(h, mask_width)
    h = feed_u32le(h, mask_height)
    h = feed_u32le(h, len(mask_bits))
    h = feed_bytes(h, mask_bits)
    h = feed_u32le(h, len(color_bits))
    h = feed_bytes(h, color_bits)
    return h


def widget_path_digest(names) -> int:
    """FNV-1a-32 over a length-delimited stream of ASCII widget type names, root->leaf -- an
    exact mirror of AcCursorPathDigest_Hash in shared/include/ac_cursor_fingerprint.h. Each name
    is fed as u32le(len) then len ASCII bytes. Empty list -> 0; a non-ASCII byte -> 0 (untrusted).
    Diagnostic digest only. Used for the OWNERSHIP slate_hit_path / capture_owner fields."""
    if not names:
        return 0
    h = 2166136261

    def feed_byte(acc: int, byte: int) -> int:
        return ((acc ^ (byte & 0xFF)) * 16777619) & 0xFFFFFFFF

    def feed_u32le(acc: int, value: int) -> int:
        for shift in (0, 8, 16, 24):
            acc = feed_byte(acc, (value >> shift) & 0xFF)
        return acc

    for name in names:
        if any(ord(c) > 0x7F for c in name):
            return 0  # non-ASCII -> untrusted digest
        raw = name.encode("ascii")
        h = feed_u32le(h, len(raw))
        for b in raw:
            h = feed_byte(h, b)
    return h

# AcCursorCertBoundary
BOUNDARY_NONE = 0
BOUNDARY_CLIENT = 1
BOUNDARY_BRIDGE = 2
BOUNDARY_UE = 3
BOUNDARY_WIN32 = 4
BOUNDARY_OWNERSHIP = 5
BOUNDARY_INPUT = 6
BOUNDARY_COUNT = 7

BOUNDARY_NAME = {
    BOUNDARY_NONE: "integrity",
    BOUNDARY_CLIENT: "client",
    BOUNDARY_BRIDGE: "bridge",
    BOUNDARY_UE: "ue",
    BOUNDARY_WIN32: "win32",
    BOUNDARY_OWNERSHIP: "ownership",
    BOUNDARY_INPUT: "input",
    # A pass reports BOUNDARY_COUNT: no boundary failed, every one the scenario
    # asserted was proven. Naming it keeps a passing result from rendering as
    # "unknown" in the JSON/JUnit bundle.
    BOUNDARY_COUNT: "all",
}

# AcCursorCertProducer
PRODUCER_CONTROLLER = 0
PRODUCER_UE = 1
PRODUCER_BRIDGE = 2
PRODUCER_BRIDGE_SPARE = 3
PRODUCER_COUNT = 4

# AcCursorCertPhase
PHASE_IDLE = 0
PHASE_ARM = 1
PHASE_ACTION = 2
PHASE_DWELL = 3
PHASE_COMPLETE = 4

# AcCursorCertEventFlags
EVENT_NONE = 0
EVENT_POST_DISPATCH = 1 << 0
EVENT_BUSY_COUNTER_ONLY = 1 << 1
EVENT_SYNTHETIC = 1 << 2
EVENT_NATIVE = 1 << 3
EVENT_CAUSAL_DESCENDANT = 1 << 4
EVENT_COALESCED = 1 << 5
EVENT_VISIBLE = 1 << 6
EVENT_HIDDEN_HIT = 1 << 7
EVENT_NONCLIENT = 1 << 8
EVENT_CAPTURED = 1 << 9
# WIN32 evidence-validity bits (C1b-2). A CUSTOM WIN32 event without
# WIN32_FINGERPRINT_VALID is unpopulated evidence (status 2), not a pass.
EVENT_WIN32_FINGERPRINT_VALID = 1 << 10
EVENT_WIN32_SHOWING_VALID = 1 << 11
# A WIN32 NONE frame carrying this is a RESOLVER-verified hidden sentinel (resolver decided
# hidden; OS visibility NOT asserted). Distinguishes it from a bare WIN32_KIND_NONE. (C1b-3)
EVENT_WIN32_RESOLVER_HIDDEN = 1 << 12
EVENT_FIXTURE_OBSERVATION = 1 << 13
EVENT_SETTINGS_SHELL_OPEN = 1 << 14
EVENT_SETTINGS_SHELL_CLOSE = 1 << 15
EVENT_SETTINGS_SHELL_ACCEPTED = 1 << 16
EVENT_SETTINGS_CURSOR_SIZE_PREVIEW = 1 << 17
EVENT_SETTINGS_CURSOR_SIZE_APPLY = 1 << 18
EVENT_SETTINGS_CURSOR_SIZE_CANCEL = 1 << 19
EVENT_SETTINGS_CURSOR_SIZE_ACCEPTED = 1 << 20
EVENT_ORIGINAL_VIEW_ENTER_REQUEST = 1 << 21
EVENT_ORIGINAL_VIEW_EXIT_REQUEST = 1 << 22
EVENT_ORIGINAL_VIEW_REQUEST_ACCEPTED = 1 << 23
EVENT_SEMANTIC_COMBAT_REQUEST = 1 << 24
EVENT_SEMANTIC_SPELL_REQUEST = 1 << 25
EVENT_SEMANTIC_REQUEST_ACCEPTED = 1 << 26
EVENT_DPI_MONITOR_MOVE_REQUEST = 1 << 27
EVENT_DPI_MONITOR_MOVE_ACCEPTED = 1 << 28

# AcCursorCertOwnershipFlags -- carried in the event's ownership_flags field (C1b-3).
OWNERSHIP_ORIGINAL_VIEW = 1 << 0   # Original View active (incl. WaitingForFreshFrame transition)
OWNERSHIP_SAMPLE_VALID = 1 << 1    # a coherent in-viewport foreground observation
# Original View SETTLED to fully-Original (not the transition). The C1c-3 OV-exclusive grade
# keys on this narrower cert-only bit, not the transition-inclusive ORIGINAL_VIEW above.
OWNERSHIP_ORIGINAL_VIEW_SETTLED = 1 << 2
# C1d-B read-only fixture signals. Inventory drag is carried by UE OWNERSHIP
# observations; world-hover target presence is carried by the active bridge's
# BRIDGE observations because the authoritative picker lives in acclient.
OWNERSHIP_INVENTORY_DRAG_ACTIVE = 1 << 3
OWNERSHIP_WORLD_HOVER_TARGET = 1 << 4
OWNERSHIP_EXTERNAL_DRAG_ACTIVE = 1 << 5
OWNERSHIP_SHORTCUT_DRAG_ACTIVE = 1 << 6
OWNERSHIP_LIFECYCLE_STATE_VALID = 1 << 7
OWNERSHIP_VIEWPORT_ATTACHED = 1 << 8
OWNERSHIP_POINTER_INSIDE = 1 << 9
OWNERSHIP_APPLICATION_ACTIVE = 1 << 10
OWNERSHIP_CUSTOM_INSTALLED = 1 << 11
OWNERSHIP_STANDARD_SHAPES_OVERRIDDEN = 1 << 12
OWNERSHIP_WINDOWS_CLASS_OVERRIDDEN = 1 << 13
OWNERSHIP_SOFTWARE_CURSOR_CAPTURED = 1 << 14
OWNERSHIP_CONTROLLER_VISIBILITY_CAPTURED = 1 << 15
OWNERSHIP_SETTINGS_SHELL_ACTIVE = 1 << 16
# The active item drag's own operation lease wins the cursor role (#1953).
OWNERSHIP_DRAG_CURSOR_LEASE = 1 << 17
OWNERSHIP_DRAG_FAMILY_MASK = (
    OWNERSHIP_INVENTORY_DRAG_ACTIVE |
    OWNERSHIP_EXTERNAL_DRAG_ACTIVE |
    OWNERSHIP_SHORTCUT_DRAG_ACTIVE
)
OWNERSHIP_PRESENTER_OVERRIDE_MASK = (
    OWNERSHIP_CUSTOM_INSTALLED |
    OWNERSHIP_STANDARD_SHAPES_OVERRIDDEN |
    OWNERSHIP_WINDOWS_CLASS_OVERRIDDEN |
    OWNERSHIP_SOFTWARE_CURSOR_CAPTURED |
    OWNERSHIP_CONTROLLER_VISIBILITY_CAPTURED
)

# AcCursorCertRingStatus. JOINED is the only way to tell a claimed ring from an
# untouched one: a fresh claim leaves write_seq 0, and epoch zero is the ABI's
# legitimate value for the controller and UE lifetime rings.
RING_STATUS_NONE = 0
RING_STATUS_JOINED = 1 << 0
RING_STATUS_WAS_JOINED = 1 << 1

# Mirror of AC_CURSOR_CERT_FLUSH_STALE_NS in
# shared/include/ac_cursor_cert_producer.h: the longest a producer's open
# coalescing run may stay unpublished. A producer publishes its terminal run on a
# BREAK -- the controller moving to COMPLETE, or the run ageing past this bound --
# so the controller must outwait it before snapshotting, or the last observation of
# an interval can sit in an unpublished slot and be graded as if it never happened.
FLUSH_STALE_NS = 50_000_000

# AcCursorCertWin32Kind (carried in cursor_type for WIN32-boundary events)
WIN32_KIND_NONE = 0
WIN32_KIND_WINDOWS = 1
WIN32_KIND_CUSTOM = 2

# Unreal EMouseCursor::Type carried by UE-boundary resolution events.
UE_CURSOR_TYPE_CUSTOM = 14

# AcCursorMode (mirrored from the v59 cursor channel, for spec expectations)
MODE_UNKNOWN = 0
MODE_DEFAULT = 1
MODE_SPELL = 2
MODE_COMBAT = 3
MODE_BUSY = 4

# AcCursorRole values used by local presentation scenarios.
ROLE_UNKNOWN = 0
ROLE_ARROW = 1
ROLE_ACTION = 2
ROLE_TEXT = 3
ROLE_DRAG = 4
CLASS_KNOWN = 1
CLASS_AUTHORED_FALLBACK = 2

_CATALOG_ROLE = {
    "Arrow": ROLE_ARROW,
    "Action": ROLE_ACTION,
    "Text": ROLE_TEXT,
    "Drag": ROLE_DRAG,
}


def catalog_artwork_contract(mapping_key: str, dpi: int, scale_percent: int) -> dict | None:
    """Resolve one checked-in product mapping into exact UE/Win32 expectations."""
    mapping = CURSOR_MAPPING_ORACLE.get(mapping_key)
    fingerprint = WIN32_FINGERPRINT_ORACLE.get((mapping_key, dpi, scale_percent))
    role = _CATALOG_ROLE.get(str(mapping.get("role", ""))) if mapping else None
    if mapping is None or fingerprint is None or role is None:
        return None
    native_hotspot = tuple(int(value) for value in mapping["hotspot"])
    return {
        "mapping": mapping_key,
        "source_did": int(mapping["source_did"], 0) if mapping.get("source_did") else 0,
        "role": role,
        "classification": (CLASS_KNOWN if mapping["classification"] == "known"
                           else CLASS_AUTHORED_FALLBACK),
        "hotspot": (
            _hotspot_contract.scale_value(native_hotspot[0], dpi, scale_percent),
            _hotspot_contract.scale_value(native_hotspot[1], dpi, scale_percent),
        ),
        "fingerprint": fingerprint,
    }

# C2 lifecycle transition kinds. These are spec/replay vocabulary (not an ABI
# field): the OWNERSHIP lifecycle bits carry the production observation.
LIFECYCLE_NONE = 0
LIFECYCLE_VIEWPORT_ENTER = 1
LIFECYCLE_VIEWPORT_REFOCUS = 2
LIFECYCLE_POINTER_EXIT = 3
LIFECYCLE_APPLICATION_FOCUS_LOSS = 4
LIFECYCLE_VIEWPORT_TEARDOWN = 5


# --- Fixed-layout codec -----------------------------------------------------

# Packed little-endian layout of AcCursorCertEvent. The C struct's natural
# alignment introduces no padding (every uint64_t already lands on an 8-byte
# boundary), so a packed '<' format is byte-identical to the C record.
_EVENT_FORMAT = (
    "<"
    "IIIIIIII"   # boundary, event_flags, scenario_id, scenario_generation,
    #              sequence, producer, phase, repeat_count
    "QQQ"        # timestamp_ns, first_ts_ns, last_ts_ns
    "IIII"       # bridge_epoch, commit_seq, application_generation, input_fence
    "IIII"       # source_did, mode, role, cursor_flags
    "i"          # busy_counter
    "IIIII"      # classification, scale_percent, dpi, cursor_type, ownership_flags
    "QQQQ"       # handle_id, fingerprint, owner_window, pointer_window
    "iiiiii"     # hotspot_x, hotspot_y, rect_left, rect_top, rect_right, rect_bottom
    "IIII"       # slate_hit_path, capture_owner, viewport_generation, native_message
    "II"         # _reserved[2]
)
EVENT_SIZE = struct.calcsize(_EVENT_FORMAT)

# AcCursorCertControl: 16 uint32.
_CONTROL_FORMAT = "<16I"
CONTROL_SIZE = struct.calcsize(_CONTROL_FORMAT)

# AcCursorCertRing header: 8 uint32 before the event array.
_RING_HEADER_FORMAT = "<8I"
RING_HEADER_SIZE = struct.calcsize(_RING_HEADER_FORMAT)
RING_SIZE = RING_HEADER_SIZE + RING_CAPACITY * EVENT_SIZE

# AcCursorCertCostStats (C1d-A, protocol v3): seq, generation (u32); frames, sum_ns, max_ns
# (u64); 8 bucket counts (u32); 2 reserved (u32). 72 bytes, matching the C static_assert. The
# 64-bit accumulators sit at offset 8 (already 8-aligned after two u32) so '<' tight packing is
# byte-identical to the naturally-aligned C struct.
COST_BUCKET_COUNT = 8
_COST_FORMAT = "<2I3Q10I"
COST_SIZE = struct.calcsize(_COST_FORMAT)

# The journal is the control record, then the ring directory, then the parallel cost-stats
# directory (one CostStats per producer, appended after the rings so the ring layout is
# unchanged -- only the total size grows).
JOURNAL_SIZE = CONTROL_SIZE + PRODUCER_COUNT * RING_SIZE + PRODUCER_COUNT * COST_SIZE

# Fixed per-frame cost bucket boundaries (ns, exclusive upper bound for buckets 0..6; bucket 7
# is the >= 1ms outlier bucket). Mirrors AcCursorCert_CostBucket in the C header. The 100us
# boundary is the p95 budget line; bucket 7 is the no-1ms-outlier line.
COST_BUCKET_BOUNDS_NS = (10000, 25000, 50000, 100000, 250000, 500000, 1000000)


def cost_bucket(ns: int) -> int:
    """Bucket index for a per-frame cost in nanoseconds -- mirrors AcCursorCert_CostBucket."""
    for i, bound in enumerate(COST_BUCKET_BOUNDS_NS):
        if ns < bound:
            return i
    return COST_BUCKET_COUNT - 1


class CursorCertError(Exception):
    """A journal-integrity or codec violation (fails closed, boundary NONE)."""


# The event field order must match _EVENT_FORMAT exactly.
_EVENT_FIELDS = (
    "boundary", "event_flags", "scenario_id", "scenario_generation",
    "sequence", "producer", "phase", "repeat_count",
    "timestamp_ns", "first_ts_ns", "last_ts_ns",
    "bridge_epoch", "commit_seq", "application_generation", "input_fence",
    "source_did", "mode", "role", "cursor_flags",
    "busy_counter",
    "classification", "scale_percent", "dpi", "cursor_type", "ownership_flags",
    "handle_id", "fingerprint", "owner_window", "pointer_window",
    "hotspot_x", "hotspot_y", "rect_left", "rect_top", "rect_right", "rect_bottom",
    "slate_hit_path", "capture_owner", "viewport_generation", "native_message",
    "reserved0", "reserved1",
)


@dataclass
class Event:
    """One decoded AcCursorCertEvent. Fields default to zero, as in the ABI."""

    boundary: int = 0
    event_flags: int = 0
    scenario_id: int = 0
    scenario_generation: int = 0
    sequence: int = 0
    producer: int = 0
    phase: int = 0
    repeat_count: int = 1
    timestamp_ns: int = 0
    first_ts_ns: int = 0
    last_ts_ns: int = 0
    bridge_epoch: int = 0
    commit_seq: int = 0
    application_generation: int = 0
    input_fence: int = 0
    source_did: int = 0
    mode: int = 0
    role: int = 0
    cursor_flags: int = 0
    busy_counter: int = 0
    classification: int = 0
    scale_percent: int = 0
    dpi: int = 0
    cursor_type: int = 0
    ownership_flags: int = 0
    handle_id: int = 0
    fingerprint: int = 0
    owner_window: int = 0
    pointer_window: int = 0
    hotspot_x: int = 0
    hotspot_y: int = 0
    rect_left: int = 0
    rect_top: int = 0
    rect_right: int = 0
    rect_bottom: int = 0
    slate_hit_path: int = 0
    capture_owner: int = 0
    viewport_generation: int = 0
    native_message: int = 0
    reserved0: int = 0
    reserved1: int = 0

    def pack(self) -> bytes:
        return struct.pack(_EVENT_FORMAT, *(getattr(self, name) for name in _EVENT_FIELDS))

    @classmethod
    def unpack(cls, buf: bytes) -> "Event":
        values = struct.unpack(_EVENT_FORMAT, buf)
        return cls(**dict(zip(_EVENT_FIELDS, values)))

    def has_flag(self, flag: int) -> bool:
        return (self.event_flags & flag) != 0


@dataclass
class Control:
    magic: int = CERT_MAGIC
    version: int = CERT_PROTOCOL_VERSION
    seq: int = 2
    token_hash: int = 0
    scenario_id: int = 0
    scenario_generation: int = 0
    phase: int = PHASE_COMPLETE
    deadline_ms: int = 0
    controller_heartbeat: int = 1
    active_bridge_epoch: int = 0
    spare_active: int = 0
    producer_count: int = PRODUCER_COUNT
    ring_capacity: int = RING_CAPACITY
    event_size: int = EVENT_SIZE
    reserved0: int = 0
    reserved1: int = 0

    _ORDER = (
        "magic", "version", "seq", "token_hash", "scenario_id",
        "scenario_generation", "phase", "deadline_ms", "controller_heartbeat",
        "active_bridge_epoch", "spare_active", "producer_count", "ring_capacity",
        "event_size", "reserved0", "reserved1",
    )

    def pack(self) -> bytes:
        return struct.pack(_CONTROL_FORMAT, *(getattr(self, n) for n in self._ORDER))

    @classmethod
    def unpack(cls, buf: bytes) -> "Control":
        values = struct.unpack(_CONTROL_FORMAT, buf)
        return cls(**dict(zip(cls._ORDER, values)))


@dataclass
class Ring:
    producer: int = 0
    bridge_epoch: int = 0
    write_seq: int = 0
    overflow: int = 0
    generation: int = 0
    status: int = 0
    # AcCursorCertPhase the producer has processed for `generation` (R2 flush ack); word[6] of
    # the header, formerly _reserved[0]. word[7] stays reserved.
    processed_phase: int = 0
    events: list = field(default_factory=list)

    def pack(self) -> bytes:
        if len(self.events) > RING_CAPACITY:
            raise CursorCertError(
                f"ring for producer {self.producer} holds {len(self.events)} events, "
                f"capacity is {RING_CAPACITY}"
            )
        header = struct.pack(
            _RING_HEADER_FORMAT, self.producer, self.bridge_epoch,
            self.write_seq, self.overflow, self.generation, self.status,
            self.processed_phase, 0,
        )
        body = bytearray(RING_CAPACITY * EVENT_SIZE)
        for i, event in enumerate(self.events):
            body[i * EVENT_SIZE:(i + 1) * EVENT_SIZE] = event.pack()
        return header + bytes(body)

    @classmethod
    def unpack(cls, buf: bytes) -> "Ring":
        producer, bridge_epoch, write_seq, overflow, generation, status, processed_phase, _r1 = \
            struct.unpack(_RING_HEADER_FORMAT, buf[:RING_HEADER_SIZE])
        count = min(write_seq, RING_CAPACITY)
        events = []
        for i in range(count):
            off = RING_HEADER_SIZE + i * EVENT_SIZE
            events.append(Event.unpack(buf[off:off + EVENT_SIZE]))
        return cls(producer, bridge_epoch, write_seq, overflow, generation, status,
                   processed_phase, events)


@dataclass
class CostStats:
    """One producer's per-frame journal-cost accumulators (C1d-A, protocol v3). Mirrors
    AcCursorCertCostStats. `seq` is the producer's cost seqlock (even = stable); `generation`
    is the scenario generation these stats cover (the controller trusts them only when it
    matches the graded generation)."""
    seq: int = 0
    generation: int = 0
    frames: int = 0
    sum_ns: int = 0
    max_ns: int = 0
    buckets: list = field(default_factory=lambda: [0] * COST_BUCKET_COUNT)
    # AcCursorCertPhase the producer sealed cost at (COMPLETE once the bounded window closed; 0 =
    # not sealed). The controller waits for this before reading. (C1d-A round-2 finding 3.)
    sealed_phase: int = 0

    def pack(self) -> bytes:
        buckets = list(self.buckets)
        if len(buckets) != COST_BUCKET_COUNT:
            raise CursorCertError(
                f"cost stats must carry exactly {COST_BUCKET_COUNT} buckets, "
                f"got {len(buckets)}"
            )
        return struct.pack(_COST_FORMAT, self.seq, self.generation, self.frames,
                           self.sum_ns, self.max_ns, *buckets, self.sealed_phase, 0)

    @classmethod
    def unpack(cls, buf: bytes) -> "CostStats":
        values = struct.unpack(_COST_FORMAT, buf[:COST_SIZE])
        seq, generation, frames, sum_ns, max_ns = values[:5]
        buckets = list(values[5:5 + COST_BUCKET_COUNT])
        sealed_phase = values[5 + COST_BUCKET_COUNT]
        return cls(seq, generation, frames, sum_ns, max_ns, buckets, sealed_phase)


@dataclass
class Journal:
    control: Control = field(default_factory=Control)
    rings: list = field(default_factory=list)
    # One CostStats per producer, parallel to `rings`. Defaults to zeroed stats when a
    # hand-authored fixture omits them (cost is not graded by the evaluator; it is a separate
    # controller-side live-only check).
    costs: list = field(default_factory=list)

    def _padded_costs(self) -> list:
        costs = list(self.costs)
        if not costs:
            return [CostStats() for _ in range(PRODUCER_COUNT)]
        if len(costs) != PRODUCER_COUNT:
            raise CursorCertError(
                f"journal must carry exactly {PRODUCER_COUNT} cost slots, got {len(costs)}"
            )
        return costs

    def pack(self) -> bytes:
        rings = list(self.rings)
        if len(rings) != PRODUCER_COUNT:
            raise CursorCertError(
                f"journal must carry exactly {PRODUCER_COUNT} rings, got {len(rings)}"
            )
        out = bytearray(self.control.pack())
        for ring in rings:
            out += ring.pack()
        for cost in self._padded_costs():
            out += cost.pack()
        if len(out) != JOURNAL_SIZE:
            raise CursorCertError(
                f"packed journal is {len(out)} bytes, expected {JOURNAL_SIZE}"
            )
        return bytes(out)

    @classmethod
    def unpack(cls, buf: bytes) -> "Journal":
        if len(buf) != JOURNAL_SIZE:
            raise CursorCertError(
                f"journal buffer is {len(buf)} bytes, expected {JOURNAL_SIZE}"
            )
        control = Control.unpack(buf[:CONTROL_SIZE])
        rings = []
        for p in range(PRODUCER_COUNT):
            off = CONTROL_SIZE + p * RING_SIZE
            rings.append(Ring.unpack(buf[off:off + RING_SIZE]))
        costs = []
        costs_base = CONTROL_SIZE + PRODUCER_COUNT * RING_SIZE
        for p in range(PRODUCER_COUNT):
            off = costs_base + p * COST_SIZE
            costs.append(CostStats.unpack(buf[off:off + COST_SIZE]))
        return cls(control, rings, costs)


def build_journal(control: Control, rings: Iterable[Ring]) -> Journal:
    """Assemble a Journal, filling each producer's write_seq/generation from its
    events so a hand-authored fixture matches what a live producer would write."""
    slots = {p: Ring(producer=p) for p in range(PRODUCER_COUNT)}
    for ring in rings:
        slots[ring.producer] = ring
    ordered = []
    for p in range(PRODUCER_COUNT):
        ring = slots[p]
        ring.producer = p
        if ring.write_seq == 0:
            ring.write_seq = len(ring.events)
        if ring.generation == 0:
            ring.generation = control.scenario_generation
        ordered.append(ring)
    return Journal(control, ordered)


# --- Cost budget (ADR 0024 sec.6, C1d-A) ------------------------------------

# The enabled journal's per-frame cost budget: p95 aggregate journal cost <= 0.10 ms per frame,
# with no >= 1 ms outlier during the cursor matrix. Kept in the controller (not baked into the
# producer's buckets) so the policy can move without a producer rebuild.
COST_BUDGET_P95_NS = 100000       # 0.10 ms
COST_BUDGET_OUTLIER_NS = 1000000  # 1 ms
# p95 <= X is exactly "at most 5% of frames exceed X". With the fixed buckets, frames >= the
# 100us boundary live in buckets 4..7, so p95 <= 100us iff sum(buckets[4:]) <= 5% of frames.
COST_BUDGET_P95_FRACTION = 0.05
# Bucket index of the first bucket whose lower bound is >= the p95 budget (the 100us boundary is
# the bucket 3|4 split) and of the outlier bucket.
_COST_P95_FIRST_OVER_BUCKET = COST_BUCKET_BOUNDS_NS.index(COST_BUDGET_P95_NS) + 1
_COST_OUTLIER_BUCKET = COST_BUCKET_COUNT - 1


def _cost_p95_ceiling_ns(buckets, frames: int):
    """A conservative p95 estimate: the upper bound of the bucket where the cumulative frame
    count first reaches 95%. Returns None (unbounded) if that lands in the outlier bucket."""
    if frames <= 0:
        return 0
    target = frames * (1.0 - COST_BUDGET_P95_FRACTION)
    cumulative = 0
    for i in range(COST_BUCKET_COUNT):
        cumulative += buckets[i]
        if cumulative >= target:
            return (COST_BUCKET_BOUNDS_NS[i] if i < len(COST_BUCKET_BOUNDS_NS) else None)
    return None


def evaluate_cost(producer_costs, graded_generation: int) -> dict:
    """Grade the per-frame journal-cost budget over the joined producers' CostStats.

    Graded PER PRODUCER per frame, per the ADR sec.6 C1d-A amendment: the two producers are on
    separate processes/threads with no shared frame clock, so a summed cross-process "aggregate
    per frame" is ill-defined; each producer's own frame-loop cost is what the budget bounds.

    `producer_costs` is an iterable of (producer, CostStats) for the JOINED producers only.
    Returns a report dict carrying an ADR 0011 `status`:
      * 2 (integrity) if any joined producer's stats do not cover the graded generation or
        recorded zero frames -- the budget could not be measured, so the run is invalid;
      * 1 (behavioral) if every producer was measurable but one exceeded the p95 budget or
        produced a >= 1 ms outlier -- an over-budget journal is a real defect in the candidate
        binary (ADR sec.6: "Exceeding the cost ... is status 1");
      * 0 (pass) otherwise.

    A producer with no joined ring is simply absent from `producer_costs`; the caller decides
    whether the absence itself is an integrity failure (an expected producer that never joined)."""
    per_producer = []
    integrity_problems = []
    budget_problems = []
    for producer, cost in producer_costs:
        frames = int(cost.frames)
        buckets = list(cost.buckets)
        over_p95 = sum(buckets[_COST_P95_FIRST_OVER_BUCKET:])
        outliers = buckets[_COST_OUTLIER_BUCKET]
        mean_ns = (cost.sum_ns / frames) if frames > 0 else 0
        p95_ceiling = _cost_p95_ceiling_ns(buckets, frames)
        covers_gen = int(cost.generation) == int(graded_generation)
        measurable = covers_gen and frames > 0
        p95_ok = frames > 0 and over_p95 <= COST_BUDGET_P95_FRACTION * frames
        outlier_ok = outliers == 0
        detail = {
            "producer": int(producer),
            "generation": int(cost.generation),
            "covers_graded_generation": covers_gen,
            "frames": frames,
            "mean_ns": mean_ns,
            "max_ns": int(cost.max_ns),
            "buckets": buckets,
            "frames_over_p95_budget": int(over_p95),
            "outlier_frames": int(outliers),
            "p95_ceiling_ns": p95_ceiling,
            "p95_ok": bool(p95_ok),
            "outlier_ok": bool(outlier_ok),
        }
        per_producer.append(detail)
        if not measurable:
            integrity_problems.append(
                f"producer {producer} cost stats do not cover the graded generation "
                f"(generation {cost.generation} vs {graded_generation}, frames {frames})")
        else:
            if not p95_ok:
                budget_problems.append(
                    f"producer {producer} p95 per-frame journal cost exceeds "
                    f"{COST_BUDGET_P95_NS} ns ({over_p95}/{frames} frames over budget)")
            if not outlier_ok:
                budget_problems.append(
                    f"producer {producer} produced {outliers} frame(s) >= "
                    f"{COST_BUDGET_OUTLIER_NS} ns (max {cost.max_ns} ns)")
    if integrity_problems:
        status = 2
        reason = "; ".join(integrity_problems)
    elif budget_problems:
        status = 1
        reason = "; ".join(budget_problems)
    else:
        status = 0
        reason = "cost budget met"
    return {
        "status": status,
        "reason": reason,
        "budget_p95_ns": COST_BUDGET_P95_NS,
        "budget_outlier_ns": COST_BUDGET_OUTLIER_NS,
        "graded_generation": int(graded_generation),
        "producers": per_producer,
    }


# --- Merge and evaluation ---------------------------------------------------

@dataclass
class ScenarioSpec:
    """What a scenario expects, so the evaluator can grade its trace."""

    scenario_id: int
    name: str = ""
    expected_mode: int = 0            # 0 = do not assert a specific terminal mode
    expected_role: int = 0            # 0 = do not assert a specific terminal role
    dwell: str = "quiescent"          # "quiescent" | "active_capture"
    original_view_exclusive: bool = False
    title_bar_move: bool = False
    # Boundaries whose evidence MUST be present in the interval (beyond the
    # CLIENT/BRIDGE that expected_mode already requires). A missing required
    # boundary fails closed at that boundary -- an absent trace never passes.
    required_boundaries: tuple = ()
    # True when the expected transition is client-authored with a stationary
    # pointer, so its v59 publication must carry input_fence 0 and no
    # POST_DISPATCH flag. False when the scenario expects a post-dispatch commit,
    # which must then carry a nonzero fence AND the POST_DISPATCH flag.
    client_authored: bool = True
    # The AcCursorCertWin32Kind the scenario must terminate on (CUSTOM for a
    # visible install, NONE for a mouse-look hide). None = do not assert a
    # terminal cursor. When set (including NONE, which is 0), it is asserted
    # independent of expected_mode and implies a required WIN32 boundary.
    expected_terminal_win32: int | None = None
    # C1b-2 record-tier hardening. When True, the WIN32 boundary is graded beyond
    # kind: WIN32 events must be UE-produced, a CUSTOM must carry a valid nonzero
    # fingerprint + handle, and the terminal CUSTOM handle must correlate with the
    # answering UE resolution. Left False by the C0 kind-only fixtures so they are
    # unaffected; set True by stance_scenario(require_win32=True).
    require_win32_provenance: bool = False
    # C1b-3 record-tier hardening. When True, OWNERSHIP events must be UE-produced,
    # carry OWNERSHIP_SAMPLE_VALID (a coherent in-viewport foreground observation) and
    # a nonzero viewport_generation (else status 2); AND -- since this proves only the
    # non-OV producer path -- no OWNERSHIP event may carry OWNERSHIP_ORIGINAL_VIEW (an
    # OV-active trace is out of scope, status 2). Left False by C0 fixtures.
    require_ownership_provenance: bool = False
    # C1d-B fixture-integrity guard. The selected boundary's authoritative
    # producer must carry every bit through DWELL; otherwise the action/target
    # was not proven and the run is invalid (BOUNDARY_NONE/status 2), not a
    # presentation defect. BRIDGE uses active_bridge; UE/WIN32/OWNERSHIP use UE.
    required_fixture_boundary: int = BOUNDARY_NONE
    required_fixture_flags: int = 0
    required_fixture_event_flags: int = 0
    fixture_flags_must_be_absent_in_arm: bool = False
    # C2 busy-family lifecycle. When True, expected_mode is the non-busy mode that
    # must exist before the declared action and be restored after it. The evaluator
    # requires a complete client-authored expected_mode/0 -> BUSY/nonzero ->
    # expected_mode/0 sequence at CLIENT and BRIDGE, a provenance-joined BUSY then
    # restored resolution at UE, and an installed BUSY handle before the terminal
    # restored Win32 handle. expected_busy_source_dids pins the client-resolved
    # hourglass artwork at UE (normal and found-object variants).
    required_busy_lifecycle: bool = False
    expected_busy_source_dids: tuple = ()
    # C2 presenter lifecycle. ARM records the pre-action state; after the
    # controller opens ACTION and the UE producer acknowledges it, the declared
    # stimulus must reach the terminal state within max_lifecycle_transition_ms
    # and remain there through lifecycle_terminal_phase. STATE_VALID is required
    # independently so absent bits from an older producer can never prove clean.
    lifecycle_transition: int = LIFECYCLE_NONE
    lifecycle_arm_required_flags: int = 0
    lifecycle_arm_forbidden_flags: int = 0
    lifecycle_terminal_required_flags: int = 0
    lifecycle_terminal_forbidden_flags: int = 0
    lifecycle_terminal_phase: int = PHASE_DWELL
    max_lifecycle_transition_ms: int = 0
    require_ue_detached: bool = False
    # C2 ADR 0021 system-menu override lifecycle. expected_mode is the underlying
    # client-authored stance. The shell must override it locally, then restore the
    # exact resolved handle without pointer motion within the bounded latency.
    required_shell_lifecycle: bool = False
    shell_override_mode: int = MODE_UNKNOWN
    shell_override_role: int = ROLE_UNKNOWN
    max_shell_restore_ms: int = 0
    # C2 cursor resource/cache coverage. preview_tours requires the exact ordered
    # production preview marker sequence for each tour and proves UE/Win32 identity
    # reuse for every bucket. original_view_scale_cycle proves selected Mattekar ->
    # native 100 -> selected twice with stable cached identities.
    required_cursor_size_buckets: tuple = ()
    cursor_size_preview_tours: int = 0
    required_original_view_scale_cycle: bool = False
    # C2 stopped-pointer semantic lifecycle. ARM must hold DEFAULT on one coherent
    # viewport/pointer surface. One nonce-bound production combat-toggle request
    # must then publish and install expected_mode within the latency budget, with
    # no pointer/HWND/viewport/DPI/scale movement or intermediate semantic repair.
    required_stationary_semantic_transition: bool = False
    max_semantic_transition_ms: int = 0
    # C2 dual-DPI monitor lifecycle. The tuple is the source and target platform
    # DPI bucket discovered from the live desktop; two target visits with a source
    # return in between prove warmed handle/artwork reuse across a real window move.
    required_monitor_dpi_transition: bool = False
    monitor_dpi_buckets: tuple = ()
    monitor_dpi_scale_percent: int = 0
    monitor_dpi_transition_tours: int = 0
    # C2 authored hotspot/click-point binding. expected_catalog_mapping pins the
    # UE resource and installed Win32 artwork to one checked-in mapping at the
    # event's actual DPI/scale. A required click point is a screen-space pointer
    # position that must remain on the coherent ownership surface through DWELL.
    expected_catalog_mapping: str = ""
    required_hotspot_clickpoint: bool = False
    hotspot_click_point: tuple = ()


@dataclass
class Result:
    passed: bool
    boundary: int
    reason: str
    scenario_id: int = 0
    name: str = ""
    evidence: dict = field(default_factory=dict)

    @property
    def boundary_name(self) -> str:
        return BOUNDARY_NAME.get(self.boundary, "unknown")

    def to_dict(self) -> dict:
        return {
            "scenario_id": self.scenario_id,
            "name": self.name,
            "passed": self.passed,
            "boundary": self.boundary_name,
            "reason": self.reason,
            "evidence": self.evidence,
        }


def _require_control(control: Control, expected_token_hash: int | None = None,
                     allow_open: bool = False) -> None:
    if control.magic != CERT_MAGIC:
        raise CursorCertError(f"bad magic 0x{control.magic:08X}")
    if control.version != CERT_PROTOCOL_VERSION:
        raise CursorCertError(f"unsupported version {control.version}")
    if control.event_size != EVENT_SIZE:
        raise CursorCertError(
            f"event_size {control.event_size} != mirror {EVENT_SIZE}"
        )
    if control.producer_count != PRODUCER_COUNT:
        raise CursorCertError(f"producer_count {control.producer_count} != {PRODUCER_COUNT}")
    if control.ring_capacity != RING_CAPACITY:
        raise CursorCertError(f"ring_capacity {control.ring_capacity} != {RING_CAPACITY}")
    if (control.seq & 1) != 0:
        raise CursorCertError("control seqlock caught mid-write (odd seq)")
    if control.controller_heartbeat == 0:
        raise CursorCertError("controller heartbeat is stale (0)")
    if control.spare_active not in (0, 1):
        raise CursorCertError(
            f"spare_active must be 0 or 1, got {control.spare_active}"
        )
    # A journal handed to the evaluator is a finished run; a non-complete phase
    # means the scenario was still in flight and must not be graded as a result.
    if control.phase != PHASE_COMPLETE and not allow_open:
        raise CursorCertError(
            f"scenario did not complete (phase {control.phase})"
        )
    # When the live controller supplies the run's token hash, a mismatch means the
    # mapping is foreign or stale and is rejected. (Heartbeat-liveness and
    # deadline-elapsed are temporal properties the live controller enforces
    # against its own snapshot; they are out of scope for this offline evaluator.)
    if expected_token_hash is not None and control.token_hash != expected_token_hash:
        raise CursorCertError(
            f"token hash 0x{control.token_hash:08X} != expected 0x{expected_token_hash:08X}"
        )


_BRIDGE_PRODUCERS = (PRODUCER_BRIDGE, PRODUCER_BRIDGE_SPARE)
_CORRELATED_BOUNDARIES = (BOUNDARY_CLIENT, BOUNDARY_BRIDGE)


def active_bridge_producer(control: Control) -> int:
    """The producer slot holding the LIVE bridge ring. After the declared reload
    the spare is promoted; the other bridge slot is retired."""
    return PRODUCER_BRIDGE_SPARE if control.spare_active else PRODUCER_BRIDGE


def validate_event_abi_shape(event: Event, expected_producer: int | None = None) -> None:
    """Reject constrained ABI values that an evaluator could otherwise ignore.

    Event flags are additive and deliberately not range-checked. Enum fields and
    reserved words are closed sets in the current protocol and must fail closed in
    both live merges and fixture replay.
    """
    if not (BOUNDARY_CLIENT <= event.boundary <= BOUNDARY_INPUT):
        raise CursorCertError(
            f"event {event.sequence} has out-of-range boundary {event.boundary}")
    if not (PHASE_IDLE <= event.phase <= PHASE_COMPLETE):
        raise CursorCertError(
            f"event {event.sequence} has out-of-range phase {event.phase}")
    if not (PRODUCER_CONTROLLER <= event.producer < PRODUCER_COUNT):
        raise CursorCertError(
            f"event {event.sequence} has out-of-range producer {event.producer}")
    if expected_producer is not None and event.producer != expected_producer:
        raise CursorCertError(
            f"event {event.sequence} producer {event.producer} != its ring slot "
            f"{expected_producer}")
    if event.boundary == BOUNDARY_WIN32 and event.cursor_type not in (
            WIN32_KIND_NONE, WIN32_KIND_WINDOWS, WIN32_KIND_CUSTOM):
        raise CursorCertError(
            f"event {event.sequence} has unknown WIN32 cursor_type {event.cursor_type}")
    if event.boundary == BOUNDARY_UE and not (0 <= event.cursor_type <= UE_CURSOR_TYPE_CUSTOM):
        raise CursorCertError(
            f"event {event.sequence} has unknown UE cursor_type {event.cursor_type}")
    if not (MODE_UNKNOWN <= event.mode <= MODE_BUSY):
        raise CursorCertError(f"event {event.sequence} has unknown mode {event.mode}")
    if not (0 <= event.role <= 12):
        raise CursorCertError(f"event {event.sequence} has unknown role {event.role}")
    if not (0 <= event.classification <= 2):
        raise CursorCertError(
            f"event {event.sequence} has unknown classification {event.classification}")
    if event.reserved0 != 0 or event.reserved1 != 0:
        raise CursorCertError(f"event {event.sequence} has nonzero reserved fields")


def _validate_event_shape(event: Event, control: Control, active_bridge: int,
                          expected_producer: int) -> None:
    """Per-event journal invariants for events attached to the active generation.
    A violation is a malformed journal and fails closed (boundary NONE)."""
    # Coalescing invariants: repeat_count is 1-based, and a coalesced run must set
    # the flag and carry an ordered window that contains this event's timestamp; a
    # single event must not claim the flag.
    validate_event_abi_shape(event, expected_producer)
    if event.repeat_count < 1:
        raise CursorCertError(
            f"event {event.sequence} has repeat_count {event.repeat_count} < 1"
        )
    coalesced = event.has_flag(EVENT_COALESCED)
    if event.repeat_count > 1:
        if not coalesced:
            raise CursorCertError(
                f"event {event.sequence} coalesces {event.repeat_count} but is not "
                "flagged EVENT_COALESCED"
            )
        if not (event.first_ts_ns <= event.last_ts_ns):
            raise CursorCertError(
                f"event {event.sequence} coalesced window is reversed "
                f"({event.first_ts_ns} > {event.last_ts_ns})"
            )
        if not (event.first_ts_ns <= event.timestamp_ns <= event.last_ts_ns):
            raise CursorCertError(
                f"event {event.sequence} timestamp {event.timestamp_ns} is outside its "
                f"coalesced window [{event.first_ts_ns}, {event.last_ts_ns}]"
            )
    elif coalesced:
        raise CursorCertError(
            f"event {event.sequence} flags EVENT_COALESCED with repeat_count 1"
        )
    # The fence class must match the commit class on the boundaries that carry a
    # commit: a post-dispatch commit carries a nonzero proven fence, a purely
    # client-authored commit carries fence zero.
    if event.boundary in _CORRELATED_BOUNDARIES:
        post = event.has_flag(EVENT_POST_DISPATCH)
        if post != (event.input_fence != 0):
            raise CursorCertError(
                f"event {event.sequence} has an invalid fence class "
                f"(post_dispatch={post}, input_fence={event.input_fence})"
            )
        # An event on the LIVE bridge ring must carry the live epoch. The retired
        # bridge slot's pre-reload events keep their old epoch and are not forced.
        if event.producer == active_bridge and (
            event.bridge_epoch != control.active_bridge_epoch
        ):
            raise CursorCertError(
                f"event {event.sequence} carries stale bridge epoch "
                f"{event.bridge_epoch} (active {control.active_bridge_epoch})"
            )


def merge_generation(journal: Journal, scenario_id: int, generation: int,
                     expected_token_hash: int | None = None,
                     allow_open: bool = False) -> list:
    """Return the events for one scenario generation across every producer ring,
    ordered by (timestamp_ns, producer, sequence). Fails closed on stale
    control/ring metadata, ring overflow, a non-monotonic producer sequence or
    timestamp, or a malformed event. Events from a different generation are
    ignored (not reassigned) as legitimate ring history."""
    control = journal.control
    _require_control(control, expected_token_hash, allow_open=allow_open)
    if control.scenario_id != scenario_id:
        raise CursorCertError(
            f"control scenario {control.scenario_id} != requested {scenario_id}"
        )
    if control.scenario_generation != generation:
        raise CursorCertError(
            f"control generation {control.scenario_generation} != requested {generation}"
        )
    active_bridge = active_bridge_producer(control)
    if len(journal.rings) != PRODUCER_COUNT:
        raise CursorCertError(
            f"journal has {len(journal.rings)} rings, expected {PRODUCER_COUNT}"
        )
    if (control.spare_active and
            journal.rings[PRODUCER_BRIDGE].status & RING_STATUS_JOINED):
        raise CursorCertError(
            "retired primary bridge ring is still JOINED after spare promotion"
        )
    merged = []
    for slot, ring in enumerate(journal.rings):
        # The producer directory is fixed: ring N must be producer N.
        if ring.producer != slot:
            raise CursorCertError(
                f"ring slot {slot} is stamped producer {ring.producer}"
            )
        known_ring_status = RING_STATUS_JOINED | RING_STATUS_WAS_JOINED
        if ring.status & ~known_ring_status:
            raise CursorCertError(
                f"producer {ring.producer} ring carries unknown status bits "
                f"0x{ring.status & ~known_ring_status:x}"
            )
        if ring.overflow:
            raise CursorCertError(
                f"producer {ring.producer} ring overflowed within a generation"
            )
        # A producer whose ring generation lags the control is stalled on an old
        # scenario; that is a stale ring, not silently-old history.
        if ring.generation != control.scenario_generation:
            raise CursorCertError(
                f"producer {ring.producer} ring is on generation {ring.generation}, "
                f"control is on {control.scenario_generation}"
            )
        # Only the live bridge ring must match the active epoch; the retired slot
        # legitimately holds the pre-reload epoch.
        if ring.producer == active_bridge and (
            ring.bridge_epoch != control.active_bridge_epoch
        ):
            raise CursorCertError(
                f"active bridge ring epoch {ring.bridge_epoch} != active "
                f"{control.active_bridge_epoch}"
            )
        last_seq = -1
        last_ts = -1
        for event in ring.events:
            if event.producer != ring.producer:
                raise CursorCertError(
                    f"event stamped producer {event.producer} in producer {ring.producer} ring"
                )
            if event.sequence <= last_seq:
                raise CursorCertError(
                    f"producer {ring.producer} sequence not monotonic "
                    f"({event.sequence} after {last_seq})"
                )
            # Timestamps must not go backwards; equal timestamps are allowed and
            # are tie-broken by the per-producer sequence in the merge sort.
            if event.timestamp_ns < last_ts:
                raise CursorCertError(
                    f"producer {ring.producer} timestamp went backwards "
                    f"({event.timestamp_ns} after {last_ts})"
                )
            last_seq = event.sequence
            last_ts = event.timestamp_ns
            if event.scenario_id != scenario_id or event.scenario_generation != generation:
                # An event tagged with a different generation is never attached to
                # this scenario; it is ignored, not silently reassigned.
                continue
            _validate_event_shape(event, control, active_bridge, slot)
            merged.append(event)
    merged.sort(key=lambda e: (e.timestamp_ns, e.producer, e.sequence))
    return merged


def interval_events(events: list) -> list:
    """The events inside the assertion interval. It opens at ARM and closes after
    DWELL, so an IDLE or COMPLETE observation is outside the assertion and must
    not be graded -- nor used as corroboration by the live controller."""
    return [e for e in events if e.phase in (PHASE_ARM, PHASE_ACTION, PHASE_DWELL)]


_interval = interval_events
