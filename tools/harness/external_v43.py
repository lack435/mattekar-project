"""Deterministic ADR 0017 P4a external-container session fixtures."""
from __future__ import annotations

import struct
from dataclasses import dataclass

MAX_NODES = 4096
MAX_DIRECT = 512
MAX_DEPTH = 16
PARENT_CONTAINER = 2
PARENT_EXTERNAL = 4

CLOSE_NONE = 0
CLOSE_USER = 1
CLOSE_RANGE = 2
CLOSE_SERVER = 3
CLOSE_PLAYER_EPOCH = 4

HEADER_SIZE = 192
NODE_SIZE = 192
SNAPSHOT_SIZE = HEADER_SIZE + NODE_SIZE * MAX_NODES
PLAYER_IID = 0x50000016


@dataclass(frozen=True)
class Node:
    iid: int
    parent_iid: int
    parent_kind: int
    ordinal: int
    depth: int
    name_terminated: bool = True
    is_container: bool = False


@dataclass(frozen=True)
class Snapshot:
    bridge_epoch: int = 7
    player_epoch: int = 1
    generation: int = 1
    player_iid: int = PLAYER_IID
    active: bool = False
    opening: bool = False
    house_storage: bool = False
    house_hook: bool = False
    root_iid: int = 0
    requested_iid: int = 0
    session_generation: int = 0
    close_reason: int = CLOSE_NONE
    complete: bool = False
    root_name_terminated: bool = True
    nodes: tuple[Node, ...] = ()


def expand_case(case: dict) -> Snapshot:
    recipe = case["recipe"]
    root = 0x80001000
    if recipe == "inactive":
        return Snapshot()
    if recipe == "opening":
        return Snapshot(opening=True, root_iid=root, requested_iid=root,
                        session_generation=1)
    if recipe == "closed":
        return Snapshot(root_iid=root, session_generation=1,
                        close_reason=case["reason"])
    if recipe == "empty":
        return Snapshot(active=True, root_iid=root, requested_iid=root,
                        session_generation=1, complete=True)
    if recipe == "corpse":
        nodes = tuple(Node(0x80002000 + index, root, PARENT_EXTERNAL,
                           index, 0) for index in range(3))
        return Snapshot(active=True, root_iid=root, requested_iid=root,
                        session_generation=1, complete=True, nodes=nodes)
    if recipe == "nested":
        bag = 0x80002000
        nodes = (
            Node(0x80002001, root, PARENT_EXTERNAL, 0, 0),
            Node(bag, root, PARENT_EXTERNAL, 0, 0, is_container=True),
            Node(0x80002002, bag, PARENT_CONTAINER, 0, 1),
        )
        return Snapshot(active=True, root_iid=root, requested_iid=root,
                        session_generation=1, complete=True, nodes=nodes)
    if recipe == "duplicate":
        nodes = (Node(0x80002001, root, PARENT_EXTERNAL, 0, 0),
                 Node(0x80002001, root, PARENT_EXTERNAL, 1, 0))
    elif recipe == "missing_parent":
        nodes = (Node(0x80002001, 0xDEADBEEF, PARENT_CONTAINER, 0, 1),)
    elif recipe == "cycle":
        nodes = (Node(0x80002001, 0x80002002, PARENT_CONTAINER, 0, 1),
                 Node(0x80002002, 0x80002001, PARENT_CONTAINER, 0, 1))
    elif recipe == "overflow":
        nodes = tuple(Node(0x81000000 + index, root, PARENT_EXTERNAL,
                           index, 0) for index in range(MAX_NODES + 1))
    elif recipe == "direct_overflow":
        nodes = tuple(Node(0x82000000 + index, root, PARENT_EXTERNAL,
                           index, 0) for index in range(MAX_DIRECT + 1))
    elif recipe == "unterminated_root":
        return Snapshot(active=True, root_iid=root, requested_iid=root,
                        session_generation=1, complete=True,
                        root_name_terminated=False)
    elif recipe == "unterminated_name":
        nodes = (Node(0x80002001, root, PARENT_EXTERNAL, 0, 0, False),)
    elif recipe == "zero_player":
        return Snapshot(player_iid=0, active=True, root_iid=root,
                        requested_iid=root, session_generation=1, complete=True)
    elif recipe == "zero_epoch":
        return Snapshot(player_epoch=0, active=True, root_iid=root,
                        requested_iid=root, session_generation=1, complete=True)
    elif recipe == "depth_overflow":
        nodes = (Node(0x80002001, root, PARENT_EXTERNAL, 0, MAX_DEPTH + 1),)
    elif recipe == "bad_ordinal":
        nodes = (Node(0x80002001, root, PARENT_EXTERNAL, 0, 0),
                 Node(0x80002002, root, PARENT_EXTERNAL, 2, 0))
    elif recipe == "bad_terminal":
        return Snapshot(root_iid=0, session_generation=1,
                        close_reason=CLOSE_SERVER)
    else:
        raise ValueError(f"unknown external recipe {recipe}")
    return Snapshot(active=True, root_iid=root, requested_iid=root,
                    session_generation=1, complete=True, nodes=nodes)


def validate_snapshot(snapshot: Snapshot) -> list[str]:
    errors: list[str] = []
    if snapshot.active and snapshot.opening:
        errors.append("conflicting_state")
    if (snapshot.active or snapshot.opening) and (
            not snapshot.player_iid or not snapshot.player_epoch):
        errors.append("missing_player_epoch")
    if snapshot.active and (not snapshot.root_iid or snapshot.close_reason):
        errors.append("bad_active")
    if snapshot.opening and (not snapshot.requested_iid or
                             snapshot.root_iid != snapshot.requested_iid or
                             snapshot.close_reason):
        errors.append("bad_opening")
    if snapshot.close_reason and not snapshot.root_iid:
        errors.append("bad_terminal")
    if (snapshot.active or snapshot.opening or snapshot.close_reason) and not snapshot.session_generation:
        errors.append("missing_session")
    if not snapshot.active and snapshot.nodes:
        errors.append("inactive_nodes")
    if snapshot.active and not snapshot.root_name_terminated:
        errors.append("unterminated_root")
    if len(snapshot.nodes) > MAX_NODES:
        errors.append("overflow")

    by_iid: dict[int, Node] = {}
    ordinal_namespaces: dict[tuple[int, int, bool], list[int]] = {}
    direct = 0
    for node in snapshot.nodes[:MAX_NODES]:
        if not node.iid or node.iid == snapshot.root_iid or node.iid in by_iid:
            errors.append("duplicate_or_root_iid")
        by_iid[node.iid] = node
        ordinal_namespaces.setdefault(
            (node.parent_iid, node.parent_kind, node.is_container), []).append(
                node.ordinal)
        if node.depth > MAX_DEPTH:
            errors.append("depth")
        if not node.name_terminated:
            errors.append("unterminated_name")
        if node.parent_kind == PARENT_EXTERNAL:
            direct += 1
            if node.parent_iid != snapshot.root_iid or node.depth != 0:
                errors.append("bad_external_parent")
        elif node.parent_kind != PARENT_CONTAINER:
            errors.append("bad_parent_kind")
    if direct > MAX_DIRECT:
        errors.append("direct_overflow")
    for ordinals in ordinal_namespaces.values():
        if sorted(ordinals) != list(range(len(ordinals))):
            errors.append("bad_ordinal")

    for node in snapshot.nodes[:MAX_NODES]:
        if node.parent_kind != PARENT_CONTAINER:
            continue
        parent = by_iid.get(node.parent_iid)
        if parent is None:
            errors.append("missing_parent")
            continue
        if node.depth != parent.depth + 1:
            errors.append("bad_depth")
        seen: set[int] = set()
        cursor = node
        while cursor.parent_kind == PARENT_CONTAINER:
            if cursor.iid in seen or len(seen) >= MAX_DEPTH:
                errors.append("cycle")
                break
            seen.add(cursor.iid)
            parent = by_iid.get(cursor.parent_iid)
            if parent is None:
                break
            cursor = parent
    return sorted(set(errors))


def validate_transition(previous: Snapshot, current: Snapshot) -> list[str]:
    """Apply the UE consumer's epoch-scoped session transition guards."""
    if (previous.bridge_epoch != current.bridge_epoch or
            previous.player_epoch != current.player_epoch):
        return []
    errors: list[str] = []
    if current.generation <= previous.generation:
        errors.append("stale_generation")
    if current.session_generation < previous.session_generation:
        errors.append("session_regressed")
    same_session = (current.session_generation != 0 and
                    current.session_generation == previous.session_generation)
    if (same_session and previous.root_iid and current.root_iid and
            previous.root_iid != current.root_iid):
        errors.append("root_replaced")
    if (same_session and previous.close_reason and
            (current.active or current.opening)):
        errors.append("terminal_reopened")
    return sorted(errors)


def should_present(snapshot: Snapshot) -> bool:
    """A requested approach is not an opened external-container surface."""
    return snapshot.active


class OpenLifecycle:
    """Model the bridge's server-confirmed external UI activation seam."""

    def __init__(self) -> None:
        self.requested_iid = 0
        self.open_iid = 0
        self.notice_iid = 0

    def approach(self, iid: int) -> None:
        self.requested_iid = iid

    def cancel_approach(self) -> None:
        # The retail requested field may remain stale. It is never authority.
        pass

    def begin_server_notice(self, iid: int) -> None:
        self.notice_iid = iid

    def setter_return(self, iid: int, committed_iid: int) -> None:
        if iid and self.notice_iid == iid and committed_iid == iid:
            self.open_iid = iid

    def end_server_notice(self) -> None:
        self.notice_iid = 0

    def close(self, iid: int) -> None:
        if self.open_iid == iid:
            self.open_iid = 0

    @property
    def active(self) -> bool:
        return self.open_iid != 0


class CloseReasonLatches:
    """Deterministic model of the bridge's bounded IID-keyed reason latches."""

    def __init__(self, capacity: int = 16) -> None:
        self.capacity = capacity
        self.order = 0
        self.active_iid = 0
        self.active_session = 0
        self.entries: dict[int, tuple[int, int, int]] = {}

    def begin(self, iid: int, session: int) -> None:
        if not iid or not session:
            return
        if (iid, session) != (self.active_iid, self.active_session):
            self.entries.pop(iid, None)
            self.active_iid = iid
            self.active_session = session

    def clear(self) -> None:
        self.entries.clear()
        self.order = 0
        self.active_iid = 0
        self.active_session = 0

    def record(self, iid: int, reason: int) -> None:
        if not iid or reason == CLOSE_NONE:
            return
        old = self.entries.get(iid)
        if old is not None and old[1] != CLOSE_NONE and reason != CLOSE_RANGE:
            return
        self.order += 1
        if iid not in self.entries and len(self.entries) >= self.capacity:
            candidates = [key for key, value in self.entries.items()
                          if (key, value[0]) !=
                          (self.active_iid, self.active_session)]
            if not candidates:
                return
            oldest_iid = min(candidates, key=lambda key: self.entries[key][2])
            del self.entries[oldest_iid]
        session = self.active_session if iid == self.active_iid else 0
        self.entries[iid] = (session, reason, self.order)

    def consume(self, iid: int, session: int) -> int:
        entry = self.entries.pop(iid, (0, CLOSE_NONE, 0))
        reason = entry[1] if entry[0] == session else CLOSE_NONE
        if (iid, session) == (self.active_iid, self.active_session):
            self.active_iid = 0
            self.active_session = 0
        return reason


def pack_snapshot(snapshot: Snapshot, seq: int = 2) -> bytes:
    """Pack the exact v43 external header/node ABI used by production readers."""
    result = bytearray(SNAPSHOT_SIZE)
    flags = (1 if snapshot.active else 0) | (2 if snapshot.complete else 0)
    external_flags = ((1 if snapshot.active else 0) |
                      (2 if snapshot.opening else 0) |
                      (4 if snapshot.house_storage else 0) |
                      (8 if snapshot.house_hook else 0))
    direct = sum(node.parent_kind == PARENT_EXTERNAL for node in snapshot.nodes)
    header = [0] * 32
    header[0:11] = [seq, 2, SNAPSHOT_SIZE, snapshot.player_epoch,
                    snapshot.generation & 0xFFFFFFFF, snapshot.generation >> 32,
                    flags, len(snapshot.nodes), len(snapshot.nodes), direct,
                    len(snapshot.nodes) - direct]
    header[15:20] = [snapshot.player_iid, snapshot.root_iid,
                     snapshot.requested_iid, snapshot.session_generation,
                     snapshot.close_reason]
    header[27] = external_flags
    struct.pack_into("<32I", result, 0, *header)
    result[128:192] = (b"root\0" + b"\0" * 59) if snapshot.root_name_terminated else b"x" * 64
    for index, node in enumerate(snapshot.nodes[:MAX_NODES]):
        offset = HEADER_SIZE + index * NODE_SIZE
        fields = [0] * 32
        fields[0] = node.iid
        fields[2:6] = [node.parent_iid, node.parent_kind, node.ordinal, node.depth]
        fields[24] = 1
        fields[27] = 2 if node.is_container else 1
        struct.pack_into("<32I", result, offset, *fields)
        result[offset + 128:offset + 192] = (
            b"item\0" + b"\0" * 59 if node.name_terminated else b"x" * 64)
    return bytes(result)


def parse_packed_snapshot(data: bytes) -> Snapshot:
    if len(data) != SNAPSHOT_SIZE:
        raise ValueError("bad external snapshot size")
    header = struct.unpack_from("<32I", data, 0)
    if header[1] != 2 or header[2] != SNAPSHOT_SIZE or header[8] > MAX_NODES:
        raise ValueError("bad external snapshot header")
    nodes = []
    for index in range(header[8]):
        offset = HEADER_SIZE + index * NODE_SIZE
        fields = struct.unpack_from("<32I", data, offset)
        nodes.append(Node(fields[0], fields[2], fields[3], fields[4], fields[5],
                          b"\0" in data[offset + 128:offset + 192],
                          fields[27] == 2))
    return Snapshot(
        player_epoch=header[3], generation=(header[5] << 32) | header[4],
        player_iid=header[15], active=bool(header[27] & 1),
        opening=bool(header[27] & 2), house_storage=bool(header[27] & 4),
        house_hook=bool(header[27] & 8),
        root_iid=header[16],
        requested_iid=header[17], session_generation=header[18],
        close_reason=header[19], complete=bool(header[6] & 2),
        root_name_terminated=b"\0" in data[128:192], nodes=tuple(nodes))
