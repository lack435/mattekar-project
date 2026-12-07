# Decal GiveItem

`IACHooks.GiveItem(long item, long recipient)` submits the ordinary inventory
give action. It does not require the source item to be the current selection.

## Public stock control

The installed Decal SDK was called from a minimal observer on a generated
character in hidden simulation mode, with a separate generated recipient nearby.
The observer recorded the public selection/count getters, the exact HRESULT and
the outgoing action; the recipient independently confirmed ownership.

| Source and selection | Give amount | HRESULT |
|---|---:|---|
| Six Apples, source selected with SelectedStackCount set to two | 2 | S_OK |
| Remaining four Apples, player selected with SelectedStackCount one | 4 | S_OK |
| Fresh empty Sack, no stack-count key, player selected | 1 | S_OK |

The stock request is the normal F7B1 action `0x00CD`: recipient ID, source item
ID and amount, each a little-endian u32. See [inventory-events.md](inventory-events.md).
The source selection and selected amount remain unchanged immediately after the
public call. Following the partial give's server update, SelectedStackCount
becomes the source's remaining count. The call returns before that server update.

Private source and captures are on the LAN share under
`AC/Reports/6898/20261204-stock/`. No plugin method bodies or raw client pointers
were inspected for this control.

## Native route

The sidecar uses SelectedStackCount only when the source is selected; otherwise
it uses the source object's stack count, defaulting to one when absent. A
successful selected give releases the explicit amount override for the next
source-stack update while retaining the immediate selected amount.
Busy or refused backend replies preserve the override even though their public
HRESULT is translated to S_OK.

Action channel v12 appends GiveItem as action 19. First is the source item,
Second the recipient and Quantity the amount. Third, ConfirmationRecord and
AutoStack are zero. Existing request fields and action numbers retain their
meaning; the command-only endpoint mirrors the same version.

The native session validates the active player and request before creating the
ordinary Give inventory intent. The existing inventory planner owns source,
recipient and quantity validation, scheduling and encoding. The existing server
remove or source-stack update completes the request; the sidecar never edits
inventory ownership locally. Busy/refused requests use the existing retail-style
HRESULT translation, while malformed transport arguments and transport failures
remain errors. Both native session and sidecar must be rebuilt for v12.

The matching v12 native session and sidecar passed the same three public calls
under a temporary headless Development probe. Server messages and the recipient's
independent inventory reads confirmed two Apples, four Apples and the empty Sack.
The source-stack update also reset the selected amount to four. Native waits for
its ordinary inventory completion before replying on the pipe; identical call
latency to stock was not established. The temporary probe was removed afterward.
