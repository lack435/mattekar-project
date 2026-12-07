# Decal plugin text probe layout

Layout of the installed Decal Hotkey System (DHS) and DecalControls binaries, used by
the ADR 0022 P0.4 probe `re/tools/frida/original_view_plugin_text_probe.js` and its
policy test `tools/harness/original_view_plugin_text_policy_test.js`. Diagnostic
compatibility facts, not a general plugin ABI: unknown builds must fail closed
before a native interface call or input post.

## DHS WindowMessage

- `DHS.dll` PE image size: `0x24000`.
- `WindowMessage` RVA: `0xac60`.
- Six-argument stdcall entry with an explicit plugin object at stack argument zero.
  It reads the message from `[ebp+0x10]`, `wParam` from `[ebp+0x14]`, and returns
  with `RET 0x18` at function offset `0x6b`.
- The consumed out-parameter is a 16-bit `VARIANT_BOOL*`: the function writes `-1`
  with `mov word ptr [eax], cx` at RVAs `0xad69` and `0xad77`.
- The probe signature pins the image size, non-relocated prologue bytes, the
  object/message argument loads, and the stdcall epilogue; relocated absolute
  operands are excluded.

## Hotkey System view and controls

Fields of the DHS plugin object whose interface vtables belong to `Inject.dll`
(`SizeOfImage 0x6b000`) or `decalcontrols.dll` (`SizeOfImage 0x78000`):

| DHS object offset | Interface | Vtable RVA |
|---:|---|---:|
| `0x48` | Inject `IView` | `0x47a4c` |
| `0x4c` | `IEdit` | `0x4c56c` |
| `0x50` | `IListDisp` | `0x4c25c` |
| `0x54` | `IPushButton` | `0x4cc40` |
| `0x58` | `IPushButton` | `0x4cc40` |

- The editor is the `IEdit` at `0x4c`, not the `0x50` list. Require its exact
  vtable, query `IID_IDispatch` (same identity and vtable), resolve `Text` by name
  (DISPID 101), and invoke the getter. Bound the BSTR with `SysStringLen`, clear
  the result with `VariantClear`, and release the queried interface.
- `IView` is dual: `Activate`, `Deactivate`, `get_Activated` are vtable slots 14,
  15, 21. `IEdit::set_Text` and `IEdit::Capture` are slots 12 and 25; restore Text
  through the name-resolved IDispatch put, and use only the Capture slot directly.
- Every Decal COM call and `Release` must run on the client thread: an off-thread
  `Deactivate` closed the client. Do preparation and restoration only inside the
  validated DHS `WindowMessage` hook; RPC cleanup may post key/IME releases but
  never touches a Decal COM interface.

## Input behavior

- With the view activated and captured, `WM_CHAR` (a repeat count of two appends
  one character) and translated key-downs edit the Text. Character events,
  Shift-down and key-down do not reach `Device::WndProc`; the key-ups do, but
  neither `CallKeyHit` nor `FireAction` runs.
- `WM_IME_STARTCOMPOSITION` / `COMPOSITION` / `ENDCOMPOSITION` pass through DHS
  unconsumed to the retail WndProc, change no Text, and dispatch no gameplay
  action. Neither DHS nor DecalControls imports IME APIs; this is a pass-through
  baseline, not evidence of real composition handling.
- Bracket preparation through restore with global `CallKeyHit` and `FireAction`
  counters so translated characters outside the explicit message matrix are
  covered.
