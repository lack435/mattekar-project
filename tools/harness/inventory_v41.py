"""Deterministic ADR 0017 P0 graph and operation-state fixtures."""
from __future__ import annotations

from dataclasses import dataclass

MAX_NODES = 2304
MAX_DEPTH = 16
RESULT_MAX = 64

PARENT_PLAYER = 1
PARENT_CONTAINER = 2
PARENT_WIELDER = 3


@dataclass(frozen=True)
class Node:
    iid: int
    parent_iid: int
    parent_kind: int
    ordinal: int
    depth: int
    name_terminated: bool = True


def expand_graph_case(case: dict) -> list[Node]:
    recipe = case["recipe"]
    player = 0x50000001
    if recipe == "empty":
        return []
    if recipe == "ordinary":
        return [
            Node(0x80000001, player, PARENT_WIELDER, 0x100000, 0),
            Node(0x80000002, player, PARENT_PLAYER, 0, 0),
            Node(0x80000003, player, PARENT_PLAYER, 0, 0),
            Node(0x80000004, 0x80000003, PARENT_CONTAINER, 0, 1),
        ]
    if recipe == "flat":
        return [Node(0x80000000 + i, player, PARENT_PLAYER, i, 0)
                for i in range(1, case["count"] + 1)]
    if recipe == "maximum_retail":
        result = [Node(0x81000000 + i, player, PARENT_WIELDER, i, 0)
                  for i in range(16)]
        # Loose-item and carried-container capacities are separate. The 102
        # loose slots plus eight Rare Pack objects and their 384 child slots
        # form 494 carried nodes; equipped nodes remain a separate ownership
        # class in the snapshot.
        result.extend(Node(0x82000000 + i, player, PARENT_PLAYER, i + 8, 0)
                      for i in range(102))
        for bag in range(8):
            bag_iid = 0x83000000 + bag
            result.append(Node(bag_iid, player, PARENT_PLAYER, bag, 0))
            result.extend(Node(0x84000000 + bag * 48 + item, bag_iid,
                               PARENT_CONTAINER, item, 1)
                          for item in range(48))
        return result
    if recipe == "nested":
        result = []
        parent = player
        for depth in range(case["depth"] + 1):
            iid = 0x85000000 + depth
            result.append(Node(iid, parent,
                               PARENT_PLAYER if depth == 0 else PARENT_CONTAINER,
                               0, depth))
            parent = iid
        return result
    if recipe == "cycle":
        return [Node(0x86000001, 0x86000002, PARENT_CONTAINER, 0, 1),
                Node(0x86000002, 0x86000001, PARENT_CONTAINER, 0, 1)]
    if recipe == "duplicate":
        return [Node(0x87000001, player, PARENT_PLAYER, 0, 0),
                Node(0x87000001, player, PARENT_PLAYER, 1, 0)]
    if recipe == "missing_parent":
        return [Node(0x88000001, 0xDEADBEEF, PARENT_CONTAINER, 0, 1)]
    if recipe == "unterminated_name":
        return [Node(0x89000001, player, PARENT_PLAYER, 0, 0, False)]
    raise ValueError(f"unknown graph recipe {recipe}")


def validate_graph(nodes: list[Node], player_iid: int = 0x50000001) -> list[str]:
    errors: list[str] = []
    if len(nodes) > MAX_NODES:
        errors.append("overflow")
    by_iid: dict[int, Node] = {}
    for node in nodes[:MAX_NODES]:
        if not node.iid or node.iid in by_iid:
            errors.append("duplicate_or_zero_iid")
        by_iid[node.iid] = node
        if node.depth > MAX_DEPTH:
            errors.append("depth")
        if not node.name_terminated:
            errors.append("unterminated_name")
    for node in nodes[:MAX_NODES]:
        if node.parent_kind in (PARENT_PLAYER, PARENT_WIELDER):
            if node.parent_iid != player_iid or node.depth != 0:
                errors.append("bad_player_parent")
            continue
        if node.parent_kind != PARENT_CONTAINER:
            errors.append("bad_parent_kind")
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
            if cursor.iid in seen or len(seen) > MAX_DEPTH:
                errors.append("cycle")
                break
            seen.add(cursor.iid)
            parent = by_iid.get(cursor.parent_iid)
            if parent is None:
                break
            cursor = parent
    return sorted(set(errors))


@dataclass
class Result:
    result_seq: int
    request_id: int
    state: str
    terminal: bool


class OperationModel:
    """Small executable oracle for the bridge mailbox invariants."""
    def __init__(self) -> None:
        self.publish_seq = 0
        self.accepted_seq = 0
        self.dispatch = "none"
        self.request_id = 0
        self.terminal_ack = 0
        self.results: list[Result] = []
        self.result_publish_seq = 0

    @staticmethod
    def next_seq(value: int) -> int:
        value = (value + 1) & 0xFFFFFFFF
        return value or 1

    def publish(self, request_id: int, seq: int | None = None) -> bool:
        if self.publish_seq != self.accepted_seq or self.dispatch != "none":
            return False
        candidate = self.next_seq(self.publish_seq) if seq is None else seq
        self.publish_seq = candidate
        self.request_id = request_id
        return True

    def retained_result_count(self) -> int:
        return (self.result_publish_seq - self.terminal_ack) & 0xFFFFFFFF

    def publish_result(self, request_id: int, state: str, terminal: bool) -> None:
        self.result_publish_seq = self.next_seq(self.result_publish_seq)
        self.results.append(Result(self.result_publish_seq, request_id, state, terminal))

    def accept(self) -> bool:
        if self.publish_seq == self.accepted_seq:
            return False
        if self.publish_seq != self.next_seq(self.accepted_seq):
            return False
        if self.retained_result_count() + 3 > RESULT_MAX:
            return False
        self.accepted_seq = self.publish_seq
        self.dispatch = "not_dispatched"
        self.publish_result(self.request_id, "accepted", False)
        return True

    def terminal(self, state: str) -> None:
        if any(r.request_id == self.request_id and r.terminal for r in self.results):
            return
        self.publish_result(self.request_id, state, True)
        self.dispatch = "terminal"

    def acknowledge(self) -> None:
        self.terminal_ack = self.result_publish_seq
        self.dispatch = "none"

    def reload(self) -> None:
        existing = next((r for r in self.results
                         if r.request_id == self.request_id and r.terminal), None)
        if existing is not None:
            self.dispatch = "terminal"
        elif self.dispatch in ("none", "validating", "not_dispatched"):
            self.terminal("cancelled")
        elif self.dispatch in ("dispatched", "awaiting"):
            self.terminal("indeterminate")


def run_operation_case(case: dict) -> OperationModel:
    model = OperationModel()
    recipe = case["recipe"]
    if recipe == "backpressure":
        for request_id in range(RESULT_MAX):
            model.publish_result(request_id, "accepted", False)
        model.publish(1001)
        model.accept()
        return model
    if recipe == "foreign":
        model.publish_result(0, "pending", False)
        model.publish_result(0, "succeeded", True)
        return model
    if recipe == "wrapped":
        model.publish_seq = model.accepted_seq = 0xFFFFFFFF
        model.result_publish_seq = model.terminal_ack = 0xFFFFFFFE
    model.publish(1001)
    if recipe == "coalescing":
        model.publish(1002)
    if recipe == "stale_replay":
        model.accept()
        model.terminal("failed")
        model.acknowledge()
        model.publish(1002, model.accepted_seq)
        model.accept()
        return model
    model.accept()
    if recipe == "timeout":
        model.dispatch = "awaiting"
        model.terminal("indeterminate")
    elif recipe == "relog":
        model.terminal("stale_player_epoch")
    elif recipe == "interleaved_foreign":
        model.publish_result(0, "pending", False)
        model.publish_result(0, "succeeded", True)
        model.terminal("failed")
    elif recipe == "reload_before_dispatch":
        model.reload()
    elif recipe == "reload_awaiting":
        model.dispatch = "awaiting"
        model.reload()
    elif recipe == "reload_after_terminal":
        model.terminal("failed")
        model.reload()
    elif recipe == "reload_after_ack":
        model.terminal("failed")
        model.acknowledge()
        model.reload()
    else:
        model.terminal("failed")
    return model
