# Original View targeted-use cursor

2015 retail client, fixed image base `0x00400000`, image size `0x0056D000`
(ADR 0022 P0.6; `bridge/src/legacy_input.cpp`, `cursor_cert.cpp`).

Original View must reproduce the retail cursor selected during a real targeted
use, including the unavailable state. Declaring a cursor asset or forcing a DID
is not evidence: correlate one client-owned compatibility decision with the
cursor the client selects on the same update.

## Client state

| Symbol | RVA / offset | Role |
|---|---:|---|
| `ClientUISystem::GetUISystem` | `0x00164D30` | Returns the client UI singleton. |
| `ClientUISystem::SetTargetMode` | `0x001656E0` | Leaves targeted-use mode during cleanup. |
| `ClientUISystem::UpdateCursorState` | `0x001653D0` | Commits the cursor after target picking. |
| `DBObj::GetDIDByEnum` | `0x00015640` | Resolves category 6 cursor enums. |
| `ItemHolder::IsTargetCompatibleWithTargetingObject` | `0x00188EA0` | Classifies the picked object for the active targeting item. |
| `UIElementManager*` | `0x0043E03C` | Owns the last selected cursor DID and hotspot. |
| SmartBox `click_object_id` / picked object iid | `0x0043DA44` | Found-object result under the current logical pointer: zero at a no-target point, the found IID at a target point. Despite the Chorizite name it is not the selection channel or a last-click latch. |
| targeting item iid | `0x00471AE4` | Item that opened the current target mode. |
| `ClientUISystem::targetMode` | `+0x2C` | Value 3 is targeted use; value 0 is none. |
| last cursor DID | `UIElementManager + 0x234` | Cursor selected by the completed update. |

Cursor enums (resolve the DID through the client lookup every time; never carry an
assumed DID as the verdict source):

| Enum | Meaning | DID |
|---:|---|---:|
| `0x27` | no target under pointer | `0x06004D73` |
| `0x28` | compatible target | `0x06005E6B` |
| `0x29` | incompatible/unavailable target | `0x06005E6A` |

A raw nonzero `0x0043DA44` read is insufficient: prove the zero negative control in
the same run before trusting a later positive sample. An oil (e.g. Oil of
Rendering) enters target mode 3 without applying or consuming the item, which
makes it a safe stimulus.

## Timing and fail-closed rules

- Sampling immediately after the outer WndProc returns is too early: cursor
  picking and the compatibility call may run on the following client update, so
  the previous cursor gets attached to the new pointer coordinate. Hook
  `UpdateCursorState` and read the committed DID on leave. Accept a non-empty-target
  sample only when the compatibility call occurred after that update began, on the
  same thread, for the same picked object and the same targeting item.
- Pointer coordinates in a trace are scan-progress diagnostics, not certified
  object locations: the timer may post the next logical point before the prior
  point's update begins. Correlate identity, compatibility, and DID within the
  accepted update itself.
- Clean up with the client-owned `SetTargetMode` on the client thread and confirm
  target mode 3 -> 0.
- `re/tools/frida/original_view_cursor_target_probe.js` pins the image size and
  function prefixes before hooking, and fails closed on signature drift, missing
  states, an unobserved predicate, any DID correlation mismatch, or cleanup that
  does not reach target mode 0.
