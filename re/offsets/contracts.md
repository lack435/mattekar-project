# Contracts tracker and Abandon action (2015 client)

ADR 0037 reads the retail client's retained Contract tracker and uses its semantic
Abandon function (`bridge/src/journal_capture.cpp`). The bridge never edits Contract
rows or evaluates quest state. Addresses are module-relative RVAs.

## Semantic function

| RVA | Function/use |
|---:|---|
| `0x2a6450` | `int __cdecl CM_Social_Event_AbandonContract(uint32 contract_id)` |

- The retail `gmContractsUI` Abandon element calls this directly, with no
  confirmation dialog.
- It serializes action opcode `0x0316` followed by the unsigned 32-bit Contract ID
  and sends it through `Proto_UI_SendToWeenie`; the server removes the row
  (ACE `ContractManager.Abandon`). The retained tracker layout is described in ADR 0037;
  the native UI rebuilds from it after the server processes the action.
- The return value proves only local dispatch acceptance. Success is a newer complete
  authoritative Contract snapshot that no longer contains the requested ID.

## Catalog fields read

The client's contract catalog (`CContractTable`, portal `0x0E00001D`, through
`DBObj::GetByEnum(0x17, 2, 0x10000010)`) holds `CContract` objects. Offsets from the
object:

| Offset | Field |
|---:|---|
| `+0x08` | contract id |
| `+0x0C`, `+0x10`, `+0x14` | name, description, description_progress (AC1Legacy strings) |
| `+0x18`, `+0x1C` | start and end NPC names |
| `+0x30` | questflag_timer: set means the contract is timed (`AC_JOURNAL_CONTRACT_TIMER_DEFINED`) |
| `+0x34` | questflag_repeat_time: set means a finished contract is available again (`AC_JOURNAL_CONTRACT_REPEATABLE`, v194) |
| `+0x3C`, `+0x84`, `+0xCC` | the start NPC's, end NPC's and quest area's cell |

## Bridge contract

Each request is bound to the bridge epoch, player epoch/IID, and exact source snapshot
generation. The bridge rejects stale or absent rows before dispatch, retains one
terminal result until exact acknowledgement, and reports a timeout as indeterminate
because the server may still apply an accepted request later. Mattekar adds a
two-click confirmation in its own UI (Abandon destroys quest progress); the extra guard
does not change gameplay authority. Original View's retail Contracts tab sends Abandon
at its first click, as retail does (re/wire/ui-journal.md).
