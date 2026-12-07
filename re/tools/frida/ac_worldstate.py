"""Native (ctypes ReadProcessMemory) in-world detection for the AC client -- the
frida-free replacement for ac_inspect.js `playerPresent` (ADR 0009 P4). NO frida.

acclient.exe has no ASLR (fixed base 0x400000); the CObjectMaint global pointer sits at
RVA 0x442adc (CLAUDE.md / the bridge reads the same global). We read that pointer, walk
the intrusive LongHash<CPhysicsObj> object table, and report whether the local player
(CPlayerSystem's playerID) is in it. Offsets mirror re/offsets/bridge-hot-path.md (same as
ac_inspect.js). A 64-bit Python reads the 32-bit client fine -- ReadProcessMemory crosses
the WOW64 boundary and every address is a 32-bit value in the low 4 GB.

  py re/tools/frida/ac_worldstate.py <pid>     # one-shot probe for debugging
"""

import ctypes
import sys
from ctypes import wintypes

BASE = 0x400000                 # acclient.exe fixed load base (no ASLR)
OBJMAINT_GLOBAL_RVA = 0x442adc  # module-relative address holding CObjectMaint*
# CPlayerSystem (its instance, or a pointer to it -- the bridge accepts either) and its playerID,
# the local player's object id. Mirrors bridge/src/object_walk_internal.h and
# re/offsets/bridge-hot-path.md "Local player".
PLAYER_SYSTEM_RVA = 0x47119c
PLAYER_SYSTEM_PLAYER_ID = 488
UI_FLOW_GLOBAL_RVA = 0x43e72c
UI_FLOW_MODE = 0x8c
UI_FLOW_FRAMEWORK = 0x94
UI_FLOW_PERSISTENT = 0x98
RECEIVED_CHARACTER_SET = 0x48
CHARACTER_FRAMEWORK_RVA = 0x3c3fb0
CHARACTER_MANAGEMENT_UI = 0x1000000a
DISCONNECTED_UI = 0x10000002
DATA_PATCH_UI = 0x10000003
CLIENT_NET_GLOBAL_RVA = 0x446f18
CURRENT_SERVER_ID_WORD = 0x8a6c  # currServerRecID_ is the upper uint16_t
RECEIVER_TABLE = 0x20
RECEIVER_SIZE = 0x88
RECEIVER_COUNT = 256
RECEIVER_SEQUENCE = 0x04
RECEIVER_CONNECTION_STATE = 0x48
AWAITING_COOKIE_CONFIRMATION = 4

# LongHash / node offsets (mirror ac_inspect.js).
OBJMAINT_TABLE = 132            # CObjectMaint.object_table (LongHash base)
HASHBASE_MASK = 4              # table_mask (== table_size - 1)
HASHBASE_BUCKETS = 12          # buckets (T**)
HASHBASE_TABLESIZE = 16        # table_size
NODE_HASHNEXT = 4             # HashBaseData.hash_next
NODE_ID = 8                   # HashBaseData.id (== CPhysicsObj+8)

PROCESS_VM_READ = 0x0010
PROCESS_QUERY_INFORMATION = 0x0400

_k32 = ctypes.WinDLL("kernel32", use_last_error=True)
_k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
_k32.OpenProcess.restype = wintypes.HANDLE
_k32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                   ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
_k32.ReadProcessMemory.restype = wintypes.BOOL
_k32.CloseHandle.argtypes = [wintypes.HANDLE]


class _Reader:
    """Thin ReadProcessMemory wrapper. read/u32 return None on any failure (unmapped
    address, torn read) so callers fail safe instead of publishing garbage."""

    def __init__(self, pid):
        self.h = _k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
        if not self.h:
            raise OSError(f"OpenProcess({pid}) failed (err {ctypes.get_last_error()})")

    def close(self):
        if self.h:
            _k32.CloseHandle(self.h)
            self.h = None

    def read(self, addr, size):
        buf = (ctypes.c_char * size)()
        got = ctypes.c_size_t(0)
        ok = _k32.ReadProcessMemory(self.h, ctypes.c_void_p(addr & 0xFFFFFFFF), buf, size,
                                    ctypes.byref(got))
        return bytes(buf) if ok and got.value == size else None

    def u32(self, addr):
        b = self.read(addr, 4)
        return None if b is None else int.from_bytes(b, "little")


def _walk_table(r, objmaint, limit=200000):
    """Walk the LongHash at objmaint+OBJMAINT_TABLE, returning a list of object ids, or
    None if it does not look like a valid table (same discriminators as ac_inspect.js:
    power-of-two size, mask == size-1)."""
    hb = objmaint + OBJMAINT_TABLE
    table_size = r.u32(hb + HASHBASE_TABLESIZE)
    if not table_size or table_size > 65536 or (table_size & (table_size - 1)) != 0:
        return None
    if r.u32(hb + HASHBASE_MASK) != (table_size - 1):
        return None
    buckets = r.u32(hb + HASHBASE_BUCKETS)
    if not buckets:
        return None
    ids = []
    for i in range(table_size):
        node = r.u32(buckets + i * 4)
        if node is None:
            return None
        guard = 0
        while node and guard < 2000:
            guard += 1
            nid = r.u32(node + NODE_ID)
            if nid is None:
                return None
            ids.append(nid)
            if len(ids) > limit:
                return ids
            node = r.u32(node + NODE_HASHNEXT)
            if node is None:
                break
    return ids


def _is_player_id(value):
    return value is not None and 0x50000000 <= value < 0x60000000


def _local_player_id(r):
    """The local player's object id from CPlayerSystem, or 0 when it cannot be read. Mirrors
    the bridge's ReadLocalPlayerId: the global is either the instance or a pointer to it."""
    system = BASE + PLAYER_SYSTEM_RVA
    direct = r.u32(system + PLAYER_SYSTEM_PLAYER_ID)
    if _is_player_id(direct):
        return direct
    instance = r.u32(system)
    if instance and instance > 0x10000:
        via_pointer = r.u32(instance + PLAYER_SYSTEM_PLAYER_ID)
        if _is_player_id(via_pointer):
            return via_pointer
    return 0


def player_present(pid):
    """Return {inWorld, player, count, rva} for client `pid`. Frida-free.

    player is the LOCAL player's id (CPlayerSystem), and inWorld is True iff that id is in
    the object table. Every character in view has a player-range id (0x5xxxxxxx), so the
    first such id in the table can be a nearby stranger (#5156)."""
    miss = {"inWorld": False, "player": 0, "count": 0, "rva": None}
    r = _Reader(pid)
    try:
        objmaint = r.u32(BASE + OBJMAINT_GLOBAL_RVA)
        if not objmaint:
            return miss
        ids = _walk_table(r, objmaint)
        if ids is None:
            return miss
        local = _local_player_id(r)
        in_world = local != 0 and local in ids
        return {"inWorld": in_world, "player": local if in_world else 0, "count": len(ids),
                "rva": hex(OBJMAINT_GLOBAL_RVA)}
    finally:
        r.close()


def startup_phase(pid):
    """Sample native startup without injecting or inspecting any packet bodies."""
    try:
        reader = _Reader(pid)
    except OSError:
        return "waiting"
    try:
        flow = reader.u32(BASE + UI_FLOW_GLOBAL_RVA)
        if not flow:
            return "waiting"
        mode = reader.u32(flow + UI_FLOW_MODE)
        if mode == CHARACTER_MANAGEMENT_UI:
            # Mirror bridge/tools/host_startup.h. A received empty roster is ready, too.
            framework = reader.u32(flow + UI_FLOW_FRAMEWORK)
            persistent = reader.u32(flow + UI_FLOW_PERSISTENT)
            if (framework and reader.u32(framework) == BASE + CHARACTER_FRAMEWORK_RVA
                    and persistent and reader.read(persistent + RECEIVED_CHARACTER_SET, 1) == b"\x01"):
                return "ready"
        elif mode == DISCONNECTED_UI:
            return "disconnected"
        elif mode == DATA_PATCH_UI:
            client_net = reader.u32(BASE + CLIENT_NET_GLOBAL_RVA)
            server_word = reader.u32(client_net + CURRENT_SERVER_ID_WORD) if client_net else None
            server_id = (server_word or 0) >> 16
            if 0 < server_id < RECEIVER_COUNT:
                receiver = client_net + RECEIVER_TABLE + server_id * RECEIVER_SIZE
                receiver_id = reader.u32(receiver)
                if (receiver_id is not None and receiver_id & 0xffff == server_id
                        and reader.u32(receiver + RECEIVER_SEQUENCE) == 1
                        and reader.u32(receiver + RECEIVER_CONNECTION_STATE)
                        == AWAITING_COOKIE_CONFIRMATION):
                    return "cookie-pending"
        return "waiting"
    finally:
        reader.close()


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: py ac_worldstate.py <pid>")
    print(player_present(int(sys.argv[1])))
